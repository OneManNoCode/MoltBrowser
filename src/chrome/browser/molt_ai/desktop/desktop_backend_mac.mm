// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// Desktop control's macOS backend (docs/design/DESKTOP_CONTROL.md §4.2,
// §4.4): the front app's window read through the accessibility interface
// (AXUIElement), pressed with AXPress, typed in with keyboard events posted
// to that app alone, scrolled with a wheel event posted to it.
//
// The UI thread asks NSWorkspace which app is in front and does the app
// switching (AppKit). Everything that calls into another app's process
// runs on |core_|'s own sequence (MayBlock): each call waits at most
// kMessagingTimeoutSeconds, a whole reading at most kReadBudget. The core
// keeps the elements of its last reading only; an action names that
// reading's id and an element of it, and the app it was read from must
// still be in front.
//
// What the other app answers is untrusted: every string is cut to
// kMaxElementTextBytes, a secure text field's value is never read, and the
// browser checks the window again (IsWellFormed()) before using it.

#include <AppKit/AppKit.h>
#include <ApplicationServices/ApplicationServices.h>
#include <Carbon/Carbon.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/apple/foundation_util.h"
#include "base/apple/scoped_cftyperef.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_util.h"
#include "base/strings/sys_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/threading/sequence_bound.h"
#include "base/time/time.h"
#include "chrome/browser/molt_ai/desktop/desktop_backend.h"
#include "chrome/browser/molt_ai/desktop/desktop_tree.h"

namespace molt_ai {
namespace desktop {

namespace {

using base::apple::CFCast;
using base::apple::ScopedCFTypeRef;

// Each call into another app waits at most this (AX messaging timeout).
constexpr float kMessagingTimeoutSeconds = 0.25f;
// A whole reading of a window, at most.
constexpr base::TimeDelta kReadBudget = base::Seconds(2);
// The installed apps listed, at most.
constexpr size_t kMaxInstalledApps = 1000;
// Keyboard events carry this many UTF-16 units each.
constexpr size_t kTypedChunk = 16;

// macOS virtual key codes (HIToolbox/Events.h).
constexpr CGKeyCode kKeyReturn = 36;
constexpr CGKeyCode kKeyTab = 48;
constexpr CGKeyCode kKeyEscape = 53;

std::string Cut(std::string text) {
  if (text.size() > kMaxElementTextBytes) {
    std::string cut;
    base::TruncateUTF8ToByteSize(text, kMaxElementTextBytes, &cut);
    return cut;
  }
  return text;
}

std::string StringOf(CFTypeRef value) {
  if (CFStringRef string = CFCast<CFStringRef>(value)) {
    return Cut(base::SysCFStringRefToUTF8(string));
  }
  return std::string();
}

ElementRole RoleFor(const std::string& role, const std::string& subrole) {
  if (role == "AXButton") {
    return ElementRole::kButton;
  }
  if (role == "AXMenuItem" || role == "AXMenuBarItem") {
    return ElementRole::kMenuItem;
  }
  if (role == "AXMenuButton") {
    return ElementRole::kMenuButton;
  }
  if (role == "AXPopUpButton") {
    return ElementRole::kPopUpButton;
  }
  if (role == "AXCheckBox") {
    return ElementRole::kCheckBox;
  }
  if (role == "AXRadioButton") {
    return subrole == "AXTabButton" ? ElementRole::kTab
                                    : ElementRole::kRadioButton;
  }
  if (role == "AXTextField" || role == "AXSearchField") {
    return ElementRole::kTextField;
  }
  if (role == "AXTextArea") {
    return ElementRole::kTextArea;
  }
  if (role == "AXComboBox") {
    return ElementRole::kComboBox;
  }
  if (role == "AXLink") {
    return ElementRole::kLink;
  }
  if (role == "AXSlider") {
    return ElementRole::kSlider;
  }
  if (role == "AXRow" || role == "AXOutlineRow") {
    return ElementRole::kRow;
  }
  if (role == "AXCell") {
    return ElementRole::kCell;
  }
  if (role == "AXStaticText" || role == "AXHeading") {
    return ElementRole::kStaticText;
  }
  if (role == "AXImage") {
    return ElementRole::kImage;
  }
  if (role == "AXGroup" || role == "AXSplitGroup" || role == "AXTabGroup" ||
      role == "AXLayoutArea" || role == "AXList" || role == "AXTable" ||
      role == "AXOutline" || role == "AXBrowser") {
    return ElementRole::kGroup;
  }
  if (role == "AXScrollArea" || role == "AXWebArea") {
    return ElementRole::kScrollArea;
  }
  if (role == "AXToolbar") {
    return ElementRole::kToolbar;
  }
  if (role == "AXSheet") {
    return ElementRole::kSheet;
  }
  if (role == "AXWindow") {
    return subrole == "AXDialog" || subrole == "AXSystemDialog"
               ? ElementRole::kDialog
               : ElementRole::kWindow;
  }
  return ElementRole::kOther;
}

// One attribute, or null (missing, an error, or the app didn't answer).
ScopedCFTypeRef<CFTypeRef> Attribute(AXUIElementRef element,
                                     CFStringRef name) {
  ScopedCFTypeRef<CFTypeRef> value;
  if (AXUIElementCopyAttributeValue(element, name, value.InitializeInto()) !=
      kAXErrorSuccess) {
    return ScopedCFTypeRef<CFTypeRef>();
  }
  return value;
}

std::optional<CGPoint> PointOf(CFTypeRef value) {
  if (!value || CFGetTypeID(value) != AXValueGetTypeID()) {
    return std::nullopt;
  }
  CGPoint point;
  if (!AXValueGetValue(static_cast<AXValueRef>(const_cast<void*>(value)),
                       kAXValueTypeCGPoint, &point)) {
    return std::nullopt;
  }
  return point;
}

std::optional<CGSize> SizeOf(CFTypeRef value) {
  if (!value || CFGetTypeID(value) != AXValueGetTypeID()) {
    return std::nullopt;
  }
  CGSize size;
  if (!AXValueGetValue(static_cast<AXValueRef>(const_cast<void*>(value)),
                       kAXValueTypeCGSize, &size)) {
    return std::nullopt;
  }
  return size;
}

bool BoolOf(CFTypeRef value, bool otherwise) {
  if (CFBooleanRef boolean = CFCast<CFBooleanRef>(value)) {
    return CFBooleanGetValue(boolean);
  }
  return otherwise;
}

DesktopRect RectOf(CFTypeRef position, CFTypeRef size) {
  const std::optional<CGPoint> p = PointOf(position);
  const std::optional<CGSize> s = SizeOf(size);
  if (!p || !s || !std::isfinite(p->x) || !std::isfinite(p->y) ||
      !std::isfinite(s->width) || !std::isfinite(s->height)) {
    return DesktopRect();
  }
  return DesktopRect{p->x, p->y, s->width, s->height};
}

bool HasAction(AXUIElementRef element, CFStringRef action) {
  ScopedCFTypeRef<CFArrayRef> actions;
  if (AXUIElementCopyActionNames(element, actions.InitializeInto()) !=
      kAXErrorSuccess ||
      !actions) {
    return false;
  }
  return CFArrayContainsValue(actions.get(),
                              CFRangeMake(0, CFArrayGetCount(actions.get())),
                              action);
}

// The attributes read of each element, in one call.
enum AttributeIndex {
  kRole,
  kSubrole,
  kTitle,
  kDescription,
  kPlaceholder,
  kValue,
  kPosition,
  kSize,
  kEnabled,
  kFocused,
  kAttributeCount,
};

CFArrayRef AttributeNames() {
  static CFArrayRef names = [] {
    const void* values[kAttributeCount] = {
        kAXRoleAttribute,        kAXSubroleAttribute,
        kAXTitleAttribute,       kAXDescriptionAttribute,
        CFSTR("AXPlaceholderValue"), kAXValueAttribute,
        kAXPositionAttribute,    kAXSizeAttribute,
        kAXEnabledAttribute,     kAXFocusedAttribute,
    };
    return CFArrayCreate(kCFAllocatorDefault, values, kAttributeCount,
                         &kCFTypeArrayCallBacks);
  }();
  return names;
}

// ---------------------------------------------------------------------------
// The core: every call into another app, on its own sequence.
// ---------------------------------------------------------------------------

class Core {
 public:
  Core() = default;
  Core(const Core&) = delete;
  Core& operator=(const Core&) = delete;
  ~Core() = default;

  std::optional<DesktopWindow> Read(DesktopApp app) {
    elements_.clear();
    bounds_.clear();
    pid_ = 0;
    ++snapshot_id_;
    ScopedCFTypeRef<AXUIElementRef> application(
        AXUIElementCreateApplication(app.pid));
    if (!application) {
      return std::nullopt;
    }
    AXUIElementSetMessagingTimeout(application.get(), kMessagingTimeoutSeconds);
    ScopedCFTypeRef<CFTypeRef> window_value =
        Attribute(application.get(), kAXFocusedWindowAttribute);
    if (!window_value) {
      window_value = Attribute(application.get(), kAXMainWindowAttribute);
    }
    if (!window_value || CFGetTypeID(window_value.get()) !=
                             AXUIElementGetTypeID()) {
      return std::nullopt;
    }
    AXUIElementRef root =
        static_cast<AXUIElementRef>(const_cast<void*>(window_value.get()));

    DesktopWindow window;
    window.snapshot_id = snapshot_id_;
    window.app = std::move(app);
    window.app.name = Cut(window.app.name);
    window.app.bundle_id = Cut(window.app.bundle_id);

    const base::TimeTicks deadline = base::TimeTicks::Now() + kReadBudget;
    struct Pending {
      ScopedCFTypeRef<AXUIElementRef> element;
      int parent;
      int depth;
    };
    // Depth first, in order: a stack with each element's children pushed
    // in reverse.
    std::vector<Pending> stack;
    stack.push_back(
        {ScopedCFTypeRef<AXUIElementRef>(root, base::scoped_policy::RETAIN),
         -1, 0});
    while (!stack.empty()) {
      if (window.elements.size() >= kMaxDesktopElements ||
          base::TimeTicks::Now() > deadline) {
        window.truncated = true;
        break;
      }
      Pending next = std::move(stack.back());
      stack.pop_back();
      const int id = static_cast<int>(window.elements.size());
      DesktopElement element = ReadElement(next.element.get());
      element.id = id;
      element.parent = next.parent;
      element.depth = next.depth;
      if (element.focused) {
        window.focused = id;
      }
      if (id == 0) {
        window.title = element.name;
        window.bounds = element.bounds;
      }
      bounds_.push_back(element.bounds);
      window.elements.push_back(std::move(element));
      elements_.push_back(std::move(next.element));

      if (next.depth >= kMaxDesktopDepth) {
        window.truncated = true;
        continue;
      }
      const size_t room = kMaxDesktopElements - window.elements.size();
      if (room == 0) {
        continue;
      }
      ScopedCFTypeRef<CFArrayRef> children;
      if (AXUIElementCopyAttributeValues(
              elements_.back().get(), kAXChildrenAttribute, 0,
              static_cast<CFIndex>(room),
              children.InitializeInto()) != kAXErrorSuccess ||
          !children) {
        continue;
      }
      for (CFIndex i = CFArrayGetCount(children.get()) - 1; i >= 0; --i) {
        CFTypeRef child = CFArrayGetValueAtIndex(children.get(), i);
        if (!child || CFGetTypeID(child) != AXUIElementGetTypeID()) {
          continue;
        }
        stack.push_back(
            {ScopedCFTypeRef<AXUIElementRef>(
                 static_cast<AXUIElementRef>(const_cast<void*>(child)),
                 base::scoped_policy::RETAIN),
             id, next.depth + 1});
      }
    }
    if (window.elements.empty()) {
      return std::nullopt;
    }
    pid_ = window.app.pid;
    return window;
  }

  ActionResult Press(uint64_t snapshot_id, int element, pid_t front) {
    AXUIElementRef target = Element(snapshot_id, element);
    if (!target) {
      return ActionResult::kStale;
    }
    if (front != pid_) {
      return ActionResult::kAppChanged;
    }
    if (HasAction(target, kAXPressAction) &&
        AXUIElementPerformAction(target, kAXPressAction) == kAXErrorSuccess) {
      return ActionResult::kDone;
    }
    if (HasAction(target, kAXConfirmAction) &&
        AXUIElementPerformAction(target, kAXConfirmAction) ==
            kAXErrorSuccess) {
      return ActionResult::kDone;
    }
    // A row or cell: selected.
    if (AXUIElementSetAttributeValue(target, kAXSelectedAttribute,
                                     kCFBooleanTrue) == kAXErrorSuccess) {
      return ActionResult::kDone;
    }
    return ActionResult::kFailed;
  }

  ActionResult Focus(uint64_t snapshot_id, int element, pid_t front) {
    AXUIElementRef target = Element(snapshot_id, element);
    if (!target) {
      return ActionResult::kStale;
    }
    if (front != pid_) {
      return ActionResult::kAppChanged;
    }
    return AXUIElementSetAttributeValue(target, kAXFocusedAttribute,
                                        kCFBooleanTrue) == kAXErrorSuccess
               ? ActionResult::kDone
               : ActionResult::kFailed;
  }

  ActionResult Type(uint64_t snapshot_id,
                    std::u16string text,
                    pid_t front) {
    if (snapshot_id != snapshot_id_ || pid_ == 0) {
      return ActionResult::kStale;
    }
    if (front != pid_) {
      return ActionResult::kAppChanged;
    }
    if (FocusIsSecure()) {
      return ActionResult::kSecure;
    }
    for (size_t at = 0; at < text.size();) {
      size_t length = std::min(kTypedChunk, text.size() - at);
      // A surrogate pair stays whole.
      if (length > 1 && at + length < text.size() &&
          (text[at + length - 1] & 0xFC00) == 0xD800) {
        --length;
      }
      for (bool down : {true, false}) {
        ScopedCFTypeRef<CGEventRef> event(
            CGEventCreateKeyboardEvent(nullptr, 0, down));
        if (!event) {
          return ActionResult::kFailed;
        }
        CGEventKeyboardSetUnicodeString(
            event.get(), length,
            reinterpret_cast<const UniChar*>(text.data() + at));
        CGEventPostToPid(pid_, event.get());
      }
      at += length;
    }
    return ActionResult::kDone;
  }

  ActionResult Key(uint64_t snapshot_id, DesktopKey key, pid_t front) {
    if (snapshot_id != snapshot_id_ || pid_ == 0) {
      return ActionResult::kStale;
    }
    if (front != pid_) {
      return ActionResult::kAppChanged;
    }
    if (FocusIsSecure()) {
      return ActionResult::kSecure;
    }
    const CGKeyCode code = key == DesktopKey::kReturn ? kKeyReturn
                           : key == DesktopKey::kTab  ? kKeyTab
                                                      : kKeyEscape;
    for (bool down : {true, false}) {
      ScopedCFTypeRef<CGEventRef> event(
          CGEventCreateKeyboardEvent(nullptr, code, down));
      if (!event) {
        return ActionResult::kFailed;
      }
      CGEventPostToPid(pid_, event.get());
    }
    return ActionResult::kDone;
  }

  ActionResult Scroll(uint64_t snapshot_id,
                      int element,
                      ScrollDirection direction,
                      pid_t front) {
    if (snapshot_id != snapshot_id_ || pid_ == 0) {
      return ActionResult::kStale;
    }
    if (front != pid_) {
      return ActionResult::kAppChanged;
    }
    AXUIElementRef target =
        element >= 0 ? Element(snapshot_id, element) : nullptr;
    if (target && (direction == ScrollDirection::kToTop ||
                   direction == ScrollDirection::kToBottom)) {
      ScopedCFTypeRef<CFTypeRef> bar =
          Attribute(target, kAXVerticalScrollBarAttribute);
      if (bar && CFGetTypeID(bar.get()) == AXUIElementGetTypeID()) {
        const double to = direction == ScrollDirection::kToTop ? 0.0 : 1.0;
        ScopedCFTypeRef<CFNumberRef> number(
            CFNumberCreate(kCFAllocatorDefault, kCFNumberDoubleType, &to));
        if (AXUIElementSetAttributeValue(
                static_cast<AXUIElementRef>(const_cast<void*>(bar.get())),
                kAXValueAttribute, number.get()) == kAXErrorSuccess) {
          return ActionResult::kDone;
        }
      }
    }
    // Lines: negative scrolls down. A screenful, or the whole way.
    int32_t lines = direction == ScrollDirection::kDown ? -10 : 10;
    if (direction == ScrollDirection::kToTop) {
      lines = 100000;
    } else if (direction == ScrollDirection::kToBottom) {
      lines = -100000;
    }
    ScopedCFTypeRef<CGEventRef> event(CGEventCreateScrollWheelEvent(
        nullptr, kCGScrollEventUnitLine, 1, lines));
    if (!event) {
      return ActionResult::kFailed;
    }
    // Where the wheel turns: the scroll area's centre, else the window's.
    const DesktopRect where =
        target ? bounds_[static_cast<size_t>(element)] : bounds_[0];
    CGEventSetLocation(event.get(),
                       CGPointMake(where.x + where.width / 2,
                                   where.y + where.height / 2));
    CGEventPostToPid(pid_, event.get());
    return ActionResult::kDone;
  }

 private:
  AXUIElementRef Element(uint64_t snapshot_id, int element) const {
    if (snapshot_id != snapshot_id_ || element < 0 ||
        static_cast<size_t>(element) >= elements_.size()) {
      return nullptr;
    }
    return elements_[static_cast<size_t>(element)].get();
  }

  // The app's focused element is a secure text field, or the system's
  // secure input is on (a password is being typed somewhere).
  bool FocusIsSecure() const {
    if (IsSecureEventInputEnabled()) {
      return true;
    }
    ScopedCFTypeRef<AXUIElementRef> application(
        AXUIElementCreateApplication(pid_));
    if (!application) {
      return true;
    }
    AXUIElementSetMessagingTimeout(application.get(), kMessagingTimeoutSeconds);
    ScopedCFTypeRef<CFTypeRef> focused =
        Attribute(application.get(), kAXFocusedUIElementAttribute);
    if (!focused || CFGetTypeID(focused.get()) != AXUIElementGetTypeID()) {
      // Nothing focused: the keys go nowhere secret.
      return false;
    }
    ScopedCFTypeRef<CFTypeRef> subrole = Attribute(
        static_cast<AXUIElementRef>(const_cast<void*>(focused.get())),
        kAXSubroleAttribute);
    return StringOf(subrole.get()) == "AXSecureTextField";
  }

  DesktopElement ReadElement(AXUIElementRef element) {
    DesktopElement out;
    ScopedCFTypeRef<CFArrayRef> values;
    if (AXUIElementCopyMultipleAttributeValues(element, AttributeNames(), 0,
                                               values.InitializeInto()) !=
            kAXErrorSuccess ||
        !values || CFArrayGetCount(values.get()) != kAttributeCount) {
      return out;
    }
    auto at = [&](int index) -> CFTypeRef {
      CFTypeRef value = CFArrayGetValueAtIndex(values.get(), index);
      // A missing attribute comes back as an AXValue holding the error.
      if (value && CFGetTypeID(value) == AXValueGetTypeID() &&
          AXValueGetType(static_cast<AXValueRef>(const_cast<void*>(value))) ==
              kAXValueTypeAXError) {
        return nullptr;
      }
      return value;
    };
    const std::string role = StringOf(at(kRole));
    const std::string subrole = StringOf(at(kSubrole));
    out.role = RoleFor(role, subrole);
    out.secure = subrole == "AXSecureTextField";
    out.name = StringOf(at(kTitle));
    if (out.name.empty()) {
      out.name = StringOf(at(kDescription));
    }
    if (out.name.empty()) {
      out.name = StringOf(at(kPlaceholder));
    }
    if (!out.secure) {
      CFTypeRef value = at(kValue);
      if (CFNumberRef number = CFCast<CFNumberRef>(value)) {
        double n = 0;
        if (CFNumberGetValue(number, kCFNumberDoubleType, &n) &&
            std::isfinite(n)) {
          out.value = n == 0 ? "0" : n == 1 ? "1" : "";
        }
      } else {
        out.value = StringOf(value);
      }
    }
    out.bounds = RectOf(at(kPosition), at(kSize));
    out.enabled = BoolOf(at(kEnabled), true);
    out.focused = BoolOf(at(kFocused), false);
    out.can_press = HasAction(element, kAXPressAction) ||
                    HasAction(element, kAXConfirmAction);
    return out;
  }

  uint64_t snapshot_id_ = 0;
  pid_t pid_ = 0;
  std::vector<ScopedCFTypeRef<AXUIElementRef>> elements_;
  // Their bounds, as read.
  std::vector<DesktopRect> bounds_;
};

// The installed apps (blocking: reads the Applications folders).
std::vector<std::pair<std::string, base::FilePath>> InstalledApps() {
  std::vector<base::FilePath> roots = {
      base::FilePath("/Applications"),
      base::FilePath("/Applications/Utilities"),
      base::FilePath("/System/Applications"),
      base::FilePath("/System/Applications/Utilities"),
  };
  if (const char* home = getenv("HOME"); home && home[0] == '/') {
    roots.push_back(base::FilePath(home).Append("Applications"));
  }
  std::vector<std::pair<std::string, base::FilePath>> apps;
  for (const base::FilePath& root : roots) {
    base::FileEnumerator found(root, /*recursive=*/false,
                               base::FileEnumerator::DIRECTORIES);
    for (base::FilePath path = found.Next();
         !path.empty() && apps.size() < kMaxInstalledApps;
         path = found.Next()) {
      if (path.Extension() != ".app") {
        continue;
      }
      apps.emplace_back(
          Cut(path.BaseName().RemoveExtension().value()), path);
    }
  }
  return apps;
}

// ---------------------------------------------------------------------------
// The backend (UI thread).
// ---------------------------------------------------------------------------

class DesktopBackendMac : public DesktopBackend {
 public:
  DesktopBackendMac()
      : core_(base::ThreadPool::CreateSequencedTaskRunner(
            {base::MayBlock(), base::TaskPriority::USER_BLOCKING,
             base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN})) {}
  DesktopBackendMac(const DesktopBackendMac&) = delete;
  DesktopBackendMac& operator=(const DesktopBackendMac&) = delete;
  ~DesktopBackendMac() override = default;

  bool HasPermission(bool prompt) override {
    if (AXIsProcessTrusted()) {
      return true;
    }
    // The system's dialog at most once per launch.
    static bool prompted = false;
    if (prompt && !prompted) {
      prompted = true;
      NSDictionary* options =
          @{(__bridge NSString*)kAXTrustedCheckOptionPrompt : @YES};
      return AXIsProcessTrustedWithOptions(
          (__bridge CFDictionaryRef)options);
    }
    return false;
  }

  std::optional<DesktopApp> FrontmostApp() override {
    NSRunningApplication* front =
        NSWorkspace.sharedWorkspace.frontmostApplication;
    if (!front) {
      return std::nullopt;
    }
    DesktopApp app;
    app.pid = front.processIdentifier;
    app.name = Cut(base::SysNSStringToUTF8(front.localizedName ?: @""));
    app.bundle_id =
        Cut(base::SysNSStringToUTF8(front.bundleIdentifier ?: @""));
    app.is_browser = front.processIdentifier == getpid();
    return app;
  }

  void ReadFrontWindow(WindowCallback callback) override {
    std::optional<DesktopApp> app = FrontmostApp();
    if (!app || app->is_browser || !AXIsProcessTrusted()) {
      std::move(callback).Run(std::nullopt);
      return;
    }
    core_.AsyncCall(&Core::Read)
        .WithArgs(std::move(*app))
        .Then(std::move(callback));
  }

  void Press(uint64_t snapshot_id,
             int element,
             ActionCallback callback) override {
    core_.AsyncCall(&Core::Press)
        .WithArgs(snapshot_id, element, FrontPid())
        .Then(std::move(callback));
  }

  void Focus(uint64_t snapshot_id,
             int element,
             ActionCallback callback) override {
    core_.AsyncCall(&Core::Focus)
        .WithArgs(snapshot_id, element, FrontPid())
        .Then(std::move(callback));
  }

  void TypeText(uint64_t snapshot_id,
                const std::string& text,
                ActionCallback callback) override {
    if (text.size() > kMaxTypedBytes) {
      std::move(callback).Run(ActionResult::kFailed);
      return;
    }
    // Plain text: control characters (a newline would press Return) go.
    std::u16string typed = base::SysNSStringToUTF16(
        base::SysUTF8ToNSString(text) ?: @"");
    std::erase_if(typed, [](char16_t c) { return c < 0x20 || c == 0x7f; });
    core_.AsyncCall(&Core::Type)
        .WithArgs(snapshot_id, std::move(typed), FrontPid())
        .Then(std::move(callback));
  }

  void PressKey(uint64_t snapshot_id,
                DesktopKey key,
                ActionCallback callback) override {
    core_.AsyncCall(&Core::Key)
        .WithArgs(snapshot_id, key, FrontPid())
        .Then(std::move(callback));
  }

  void Scroll(uint64_t snapshot_id,
              int element,
              ScrollDirection direction,
              ActionCallback callback) override {
    core_.AsyncCall(&Core::Scroll)
        .WithArgs(snapshot_id, element, direction, FrontPid())
        .Then(std::move(callback));
  }

  void ListApps(AppsCallback callback) override {
    // The running apps with a Dock icon (not this browser), then the
    // installed ones not running.
    std::vector<Entry> running;
    for (NSRunningApplication* app in NSWorkspace.sharedWorkspace
             .runningApplications) {
      if (app.activationPolicy != NSApplicationActivationPolicyRegular ||
          app.processIdentifier == getpid() || !app.localizedName) {
        continue;
      }
      Entry entry;
      entry.name = Cut(base::SysNSStringToUTF8(app.localizedName));
      entry.pid = app.processIdentifier;
      running.push_back(std::move(entry));
    }
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
        base::BindOnce(&InstalledApps),
        base::BindOnce(&DesktopBackendMac::OnInstalled,
                       weak_factory_.GetWeakPtr(), std::move(running),
                       std::move(callback)));
  }

  void ActivateApp(size_t index, ActionCallback callback) override {
    if (index >= apps_.size() || apps_[index].pid == 0) {
      std::move(callback).Run(ActionResult::kFailed);
      return;
    }
    NSRunningApplication* app = [NSRunningApplication
        runningApplicationWithProcessIdentifier:apps_[index].pid];
    if (!app) {
      std::move(callback).Run(ActionResult::kFailed);
      return;
    }
    if (@available(macOS 14.0, *)) {
      [NSApp yieldActivationToApplication:app];
    }
    const bool ok = [app activateWithOptions:NSApplicationActivateAllWindows];
    std::move(callback).Run(ok ? ActionResult::kDone : ActionResult::kFailed);
  }

  void OpenApp(size_t index, ActionCallback callback) override {
    if (index >= apps_.size()) {
      std::move(callback).Run(ActionResult::kFailed);
      return;
    }
    if (apps_[index].pid != 0) {
      ActivateApp(index, std::move(callback));
      return;
    }
    NSURL* url = base::apple::FilePathToNSURL(apps_[index].path);
    if (!url) {
      std::move(callback).Run(ActionResult::kFailed);
      return;
    }
    if (@available(macOS 14.0, *)) {
      // The app opened comes to the front: this one lets it.
      [NSApp yieldActivationToApplicationWithBundleIdentifier:
                 [NSBundle bundleWithURL:url].bundleIdentifier ?: @""];
    }
    NSWorkspaceOpenConfiguration* configuration =
        [NSWorkspaceOpenConfiguration configuration];
    configuration.activates = YES;
    // The answer comes on another thread: back here.
    scoped_refptr<base::SequencedTaskRunner> reply =
        base::SequencedTaskRunner::GetCurrentDefault();
    // Shared, so the block (copied by AppKit) can hold it.
    auto done = std::make_shared<ActionCallback>(std::move(callback));
    [NSWorkspace.sharedWorkspace
        openApplicationAtURL:url
               configuration:configuration
           completionHandler:^(NSRunningApplication* app, NSError* error) {
             reply->PostTask(
                 FROM_HERE,
                 base::BindOnce(std::move(*done),
                                app && !error ? ActionResult::kDone
                                              : ActionResult::kFailed));
           }];
  }

 private:
  struct Entry {
    std::string name;
    pid_t pid = 0;        // running
    base::FilePath path;  // installed, not running
  };

  static pid_t FrontPid() {
    NSRunningApplication* front =
        NSWorkspace.sharedWorkspace.frontmostApplication;
    return front ? front.processIdentifier : 0;
  }

  void OnInstalled(
      std::vector<Entry> running,
      AppsCallback callback,
      std::vector<std::pair<std::string, base::FilePath>> installed) {
    apps_ = std::move(running);
    const size_t running_count = apps_.size();
    for (auto& [name, path] : installed) {
      bool seen = false;
      for (size_t i = 0; i < running_count && !seen; ++i) {
        seen = apps_[i].name == name;
      }
      if (seen) {
        continue;
      }
      Entry entry;
      entry.name = std::move(name);
      entry.path = std::move(path);
      apps_.push_back(std::move(entry));
    }
    std::vector<DesktopAppEntry> listed;
    listed.reserve(apps_.size());
    for (const Entry& entry : apps_) {
      listed.push_back({entry.name, entry.pid != 0});
    }
    std::move(callback).Run(std::move(listed));
  }

  base::SequenceBound<Core> core_;
  std::vector<Entry> apps_;
  base::WeakPtrFactory<DesktopBackendMac> weak_factory_{this};
};

}  // namespace

// static
std::unique_ptr<DesktopBackend> DesktopBackend::Create() {
  return std::make_unique<DesktopBackendMac>();
}

}  // namespace desktop
}  // namespace molt_ai
