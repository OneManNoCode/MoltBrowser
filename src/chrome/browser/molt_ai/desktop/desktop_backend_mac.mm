// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// Desktop control's macOS backend (docs/design/DESKTOP_CONTROL.md §4.2,
// §4.4): the front app's window read through the accessibility interface
// (AXUIElement), pressed with AXPress, typed in and its keys pressed with
// keyboard events posted to that app alone, scrolled with a wheel event
// posted to it, and clicked at a point (the mouse grid) with mouse events
// in the system's own mouse stream once the window on top there is
// checked to be the app's.
//
// The UI thread asks NSWorkspace which app is in front, does the app
// switching (AppKit) and reads the keyboard layout. Everything that calls
// into another app's process runs on |core_|'s own sequence (MayBlock):
// each call waits at most kMessagingTimeoutSeconds, a whole reading (or
// finding what a click at a point presses) at most kReadBudget. The core
// keeps the elements of its last reading only;
// an action names that reading's id and an element of it, and the app it
// was read from must still be in front.
//
// What the other app answers is untrusted: every string is cut to
// kMaxElementTextBytes, a secure text field's value is never read, and the
// browser checks the window again (IsWellFormed()) before using it.

#include <AppKit/AppKit.h>
#include <ApplicationServices/ApplicationServices.h>
#include <Carbon/Carbon.h>
#include <unistd.h>

#include <algorithm>
#include <array>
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
#include "chrome/browser/molt_ai/desktop/desktop_grid.h"
#include "chrome/browser/molt_ai/desktop/desktop_tree.h"

namespace molt_ai {
namespace desktop {

namespace {

using base::apple::CFCast;
using base::apple::ScopedCFTypeRef;

// Each call into another app waits at most this (AX messaging timeout).
constexpr float kMessagingTimeoutSeconds = 0.25f;
// A whole reading of a window, or of what is at a point (ElementAt()), at
// most.
constexpr base::TimeDelta kReadBudget = base::Seconds(2);
// The installed apps listed, at most.
constexpr size_t kMaxInstalledApps = 1000;
// Keyboard events carry this many UTF-16 units each.
constexpr size_t kTypedChunk = 16;
// How far up from an element its window is looked for: an element nested
// deeper than this (a reading stops at kMaxDesktopDepth) is taken as
// outside the window read.
constexpr int kMaxParentSteps = 256;
// How far a window on top may reach past the window read (a rounding of its
// bounds) and still count as inside it.
constexpr double kBoundsSlack = 1;

// The keys by their place on a US keyboard (HIToolbox/Events.h): a to z,
// 0 to 9, F1 to F12.
constexpr std::array<CGKeyCode, 26> kLetterKeys = {
    kVK_ANSI_A, kVK_ANSI_B, kVK_ANSI_C, kVK_ANSI_D, kVK_ANSI_E, kVK_ANSI_F,
    kVK_ANSI_G, kVK_ANSI_H, kVK_ANSI_I, kVK_ANSI_J, kVK_ANSI_K, kVK_ANSI_L,
    kVK_ANSI_M, kVK_ANSI_N, kVK_ANSI_O, kVK_ANSI_P, kVK_ANSI_Q, kVK_ANSI_R,
    kVK_ANSI_S, kVK_ANSI_T, kVK_ANSI_U, kVK_ANSI_V, kVK_ANSI_W, kVK_ANSI_X,
    kVK_ANSI_Y, kVK_ANSI_Z,
};
constexpr std::array<CGKeyCode, 10> kDigitKeys = {
    kVK_ANSI_0, kVK_ANSI_1, kVK_ANSI_2, kVK_ANSI_3, kVK_ANSI_4,
    kVK_ANSI_5, kVK_ANSI_6, kVK_ANSI_7, kVK_ANSI_8, kVK_ANSI_9,
};
constexpr std::array<CGKeyCode, 12> kFunctionKeys = {
    kVK_F1, kVK_F2, kVK_F3, kVK_F4,  kVK_F5,  kVK_F6,
    kVK_F7, kVK_F8, kVK_F9, kVK_F10, kVK_F11, kVK_F12,
};
// The main block's character keys end here; the keypad's come after.
constexpr CGKeyCode kLastMainBlockKey = kVK_ANSI_Grave;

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

// |point| is inside |rect| (not on its right or bottom edge).
bool Inside(const DesktopRect& rect, const DesktopPoint& point) {
  return !rect.empty() && std::isfinite(point.x) && std::isfinite(point.y) &&
         point.x >= rect.x && point.x < rect.right() && point.y >= rect.y &&
         point.y < rect.bottom();
}

// A key press as posted: the key, the modifier flags each of its events
// carries, and how many times.
struct PostedKeys {
  CGKeyCode code = 0;
  CGEventFlags flags = 0;
  int count = 1;
  // It types a character (KeyChord::types_character()), or it is command
  // C, X or V: refused where the focus is secure (nothing typed, pasted
  // into a password field, or copied out of it), whatever the reading
  // found focused (it may have stopped before the focused field).
  bool touches_text = false;
};

// The key that types |character| (a lowercase letter or a digit) in the
// keyboard layout in use, read as the layout reads it with command held
// when |command| (a layout can move the letters for shortcuts, as "Dvorak
// - QWERTY Command" does). The US place alone isn't enough: on a French
// keyboard the US A key types Q, so "command A" (select all) sent by place
// would quit the app. |us|, the US place, when no key of the main block
// types it, as in a non-Latin layout, whose shortcuts the system reads by
// the US places. UI thread: the text input source functions want the main
// thread.
CGKeyCode KeyTyping(char character, bool command, CGKeyCode us) {
  ScopedCFTypeRef<TISInputSourceRef> source(
      TISCopyCurrentKeyboardLayoutInputSource());
  if (!source) {
    return us;
  }
  CFDataRef data = static_cast<CFDataRef>(TISGetInputSourceProperty(
      source.get(), kTISPropertyUnicodeKeyLayoutData));
  if (!data || CFDataGetLength(data) <= 0) {
    return us;
  }
  const UCKeyboardLayout* layout =
      reinterpret_cast<const UCKeyboardLayout*>(CFDataGetBytePtr(data));
  const UInt32 modifiers =
      command ? static_cast<UInt32>((cmdKey >> 8) & 0xFF) : 0u;
  const UInt32 keyboard = LMGetKbdType();
  const OptionBits options = kUCKeyTranslateNoDeadKeysMask;
  auto types = [&](CGKeyCode code) {
    UInt32 dead_keys = 0;
    std::array<UniChar, 4> typed = {};
    UniCharCount length = 0;
    return UCKeyTranslate(layout, code, kUCKeyActionDown, modifiers, keyboard,
                          options, &dead_keys, typed.size(), &length,
                          typed.data()) == noErr &&
           length == 1 && typed[0] == static_cast<UniChar>(character);
  };
  if (types(us)) {
    return us;
  }
  for (CGKeyCode code = 0; code <= kLastMainBlockKey; ++code) {
    if (types(code)) {
      return code;
    }
  }
  return us;
}

// |press| as key events; nullopt for a chord no key makes or a count out
// of range. Each event carries the flags a real one does: the arrows the
// numeric pad's and the function key's, the other navigation keys and F1
// to F12 the function key's. UI thread (KeyTyping()).
std::optional<PostedKeys> KeysFor(const voice::KeyPress& press) {
  if (press.count < 1 || press.count > voice::kMaxKeyRepeat) {
    return std::nullopt;
  }
  const voice::KeyChord& chord = press.chord;
  constexpr CGEventFlags kFunctionFlag = kCGEventFlagMaskSecondaryFn;
  constexpr CGEventFlags kArrowFlags =
      kCGEventFlagMaskNumericPad | kCGEventFlagMaskSecondaryFn;
  // -1: no key.
  int code = -1;
  CGEventFlags flags = 0;
  switch (chord.key) {
    case voice::KeyName::kNone:
      break;
    case voice::KeyName::kLetter:
      if (chord.character >= 'a' && chord.character <= 'z') {
        code = KeyTyping(
            chord.character, chord.command,
            kLetterKeys[static_cast<size_t>(chord.character - 'a')]);
      }
      break;
    case voice::KeyName::kDigit:
      if (chord.character >= '0' && chord.character <= '9') {
        code = KeyTyping(
            chord.character, chord.command,
            kDigitKeys[static_cast<size_t>(chord.character - '0')]);
      }
      break;
    case voice::KeyName::kReturn:
      code = kVK_Return;
      break;
    case voice::KeyName::kTab:
      code = kVK_Tab;
      break;
    case voice::KeyName::kSpace:
      code = kVK_Space;
      break;
    case voice::KeyName::kEscape:
      code = kVK_Escape;
      break;
    case voice::KeyName::kDelete:
      code = kVK_Delete;
      break;
    case voice::KeyName::kForwardDelete:
      code = kVK_ForwardDelete;
      flags = kFunctionFlag;
      break;
    case voice::KeyName::kUp:
      code = kVK_UpArrow;
      flags = kArrowFlags;
      break;
    case voice::KeyName::kDown:
      code = kVK_DownArrow;
      flags = kArrowFlags;
      break;
    case voice::KeyName::kLeft:
      code = kVK_LeftArrow;
      flags = kArrowFlags;
      break;
    case voice::KeyName::kRight:
      code = kVK_RightArrow;
      flags = kArrowFlags;
      break;
    case voice::KeyName::kHome:
      code = kVK_Home;
      flags = kFunctionFlag;
      break;
    case voice::KeyName::kEnd:
      code = kVK_End;
      flags = kFunctionFlag;
      break;
    case voice::KeyName::kPageUp:
      code = kVK_PageUp;
      flags = kFunctionFlag;
      break;
    case voice::KeyName::kPageDown:
      code = kVK_PageDown;
      flags = kFunctionFlag;
      break;
    case voice::KeyName::kFunction:
      if (chord.function >= 1 && chord.function <= 12) {
        code = kFunctionKeys[static_cast<size_t>(chord.function - 1)];
        flags = kFunctionFlag;
      }
      break;
  }
  if (code < 0) {
    return std::nullopt;
  }
  if (chord.command) {
    flags |= kCGEventFlagMaskCommand;
  }
  if (chord.control) {
    flags |= kCGEventFlagMaskControl;
  }
  if (chord.option) {
    flags |= kCGEventFlagMaskAlternate;
  }
  if (chord.shift) {
    flags |= kCGEventFlagMaskShift;
  }
  PostedKeys keys;
  keys.code = static_cast<CGKeyCode>(code);
  keys.flags = flags;
  keys.count = press.count;
  keys.touches_text =
      chord.types_character() ||
      (chord.command && !chord.control &&
       chord.key == voice::KeyName::kLetter &&
       (chord.character == 'c' || chord.character == 'x' ||
        chord.character == 'v'));
  return keys;
}

// A CFNumber's value, or |otherwise|.
int64_t IntegerOf(CFTypeRef value, int64_t otherwise) {
  int64_t n = 0;
  CFNumberRef number = CFCast<CFNumberRef>(value);
  return number && CFNumberGetValue(number, kCFNumberSInt64Type, &n)
             ? n
             : otherwise;
}

double DoubleOf(CFTypeRef value, double otherwise) {
  double n = 0;
  CFNumberRef number = CFCast<CFNumberRef>(value);
  return number && CFNumberGetValue(number, kCFNumberDoubleType, &n)
             ? n
             : otherwise;
}

// Whether the window on top at |point| is |pid|'s and lies within
// |window| (the window read: it, or a sheet attached inside it): the
// windows on screen from front to back, past this browser's own
// click-through ones (|pass_through|: the numbers and the grid) and fully
// transparent ones, which a click goes through. Another window above it
// (an alert, a notification, another app's floating panel or another
// window of the same app, this browser's own), or none at all: false.
bool OnTopAt(pid_t pid,
             CGPoint point,
             const DesktopRect& window,
             const std::vector<CGWindowID>& pass_through) {
  ScopedCFTypeRef<CFArrayRef> windows(CGWindowListCopyWindowInfo(
      kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements,
      kCGNullWindowID));
  if (!windows) {
    return false;
  }
  const CFIndex count = CFArrayGetCount(windows.get());
  for (CFIndex i = 0; i < count; ++i) {
    CFDictionaryRef info =
        CFCast<CFDictionaryRef>(CFArrayGetValueAtIndex(windows.get(), i));
    if (!info) {
      continue;
    }
    CFDictionaryRef bounds_value =
        CFCast<CFDictionaryRef>(CFDictionaryGetValue(info, kCGWindowBounds));
    CGRect bounds = CGRectZero;
    if (!bounds_value ||
        !CGRectMakeWithDictionaryRepresentation(bounds_value, &bounds) ||
        !CGRectContainsPoint(bounds, point)) {
      continue;
    }
    const int64_t number =
        IntegerOf(CFDictionaryGetValue(info, kCGWindowNumber), -1);
    if (std::any_of(pass_through.begin(), pass_through.end(),
                    [number](CGWindowID id) {
                      return static_cast<int64_t>(id) == number;
                    })) {
      continue;
    }
    if (DoubleOf(CFDictionaryGetValue(info, kCGWindowAlpha), 1) <= 0) {
      continue;
    }
    if (IntegerOf(CFDictionaryGetValue(info, kCGWindowOwnerPID), -1) != pid) {
      return false;
    }
    return bounds.origin.x >= window.x - kBoundsSlack &&
           bounds.origin.y >= window.y - kBoundsSlack &&
           CGRectGetMaxX(bounds) <= window.right() + kBoundsSlack &&
           CGRectGetMaxY(bounds) <= window.bottom() + kBoundsSlack;
  }
  return false;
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

  ActionResult Keys(uint64_t snapshot_id, PostedKeys keys, pid_t front) {
    if (snapshot_id != snapshot_id_ || pid_ == 0 || elements_.empty()) {
      return ActionResult::kStale;
    }
    if (front != pid_) {
      return ActionResult::kAppChanged;
    }
    // Keys go to the app's focused window: the one read, not another of
    // its windows that came forward since (a "yes" to command W closes
    // the window it was asked about, or none).
    if (!FocusedWindowIsRead()) {
      return ActionResult::kStale;
    }
    if (keys.touches_text && FocusIsSecure()) {
      return ActionResult::kSecure;
    }
    for (int i = 0; i < keys.count; ++i) {
      // Both made before either is posted: a key is never left down.
      ScopedCFTypeRef<CGEventRef> down(
          CGEventCreateKeyboardEvent(nullptr, keys.code, true));
      ScopedCFTypeRef<CGEventRef> up(
          CGEventCreateKeyboardEvent(nullptr, keys.code, false));
      if (!down || !up) {
        return ActionResult::kFailed;
      }
      CGEventSetFlags(down.get(), keys.flags);
      CGEventSetFlags(up.get(), keys.flags);
      CGEventPostToPid(pid_, down.get());
      CGEventPostToPid(pid_, up.get());
    }
    return ActionResult::kDone;
  }

  // What a click at |point| presses (PressedElement()), read as a
  // reading's elements are; not kept. UnknownElement() when that can't be
  // told, so the click asks first; nullopt only when the app answers that
  // nothing is there.
  std::optional<DesktopElement> ElementAt(uint64_t snapshot_id,
                                          DesktopPoint point) {
    if (snapshot_id != snapshot_id_ || pid_ == 0 || bounds_.empty() ||
        !Inside(bounds_[0], point)) {
      return UnknownElement();
    }
    // All of it within a reading's budget: what a slow app has there is
    // unknown.
    const base::TimeTicks deadline = base::TimeTicks::Now() + kReadBudget;
    ScopedCFTypeRef<AXUIElementRef> application(
        AXUIElementCreateApplication(pid_));
    if (!application) {
      return UnknownElement();
    }
    AXUIElementSetMessagingTimeout(application.get(), kMessagingTimeoutSeconds);
    // Asked of the app, not of the whole system: only its windows are hit.
    ScopedCFTypeRef<AXUIElementRef> hit;
    const AXError error = AXUIElementCopyElementAtPosition(
        application.get(), static_cast<float>(point.x),
        static_cast<float>(point.y), hit.InitializeInto());
    if (error == kAXErrorNoValue) {
      // The app answered: no element there.
      return std::nullopt;
    }
    if (error != kAXErrorSuccess || !hit) {
      return UnknownElement();
    }
    // Only the window read (a sheet in it included): another of the app's
    // windows over the point is not what was read or shown. The element
    // may be another process's: WebKit draws a WKWebView's content in its
    // own (Safari's pages, Mail's messages), and the app hosting it gives
    // it parents that lead into the window. An element whose parents don't
    // lead there by the deadline is unknown.
    if (!InWindowRead(hit.get(), deadline)) {
      return UnknownElement();
    }
    return PressedAt(hit.get(), deadline).value_or(UnknownElement());
  }

  ActionResult Click(uint64_t snapshot_id,
                     DesktopPoint point,
                     ClickKind kind,
                     std::vector<CGWindowID> pass_through,
                     pid_t front) {
    if (snapshot_id != snapshot_id_ || pid_ == 0 || bounds_.empty()) {
      return ActionResult::kStale;
    }
    if (front != pid_) {
      return ActionResult::kAppChanged;
    }
    if (!Inside(bounds_[0], point)) {
      return ActionResult::kFailed;
    }
    const CGPoint where = CGPointMake(point.x, point.y);
    const bool right = kind == ClickKind::kRightClick;
    const CGMouseButton button =
        right ? kCGMouseButtonRight : kCGMouseButtonLeft;
    const int clicks = kind == ClickKind::kDoubleClick ? 2 : 1;
    // Every event is made before any is posted, so a click is never left
    // half done (a button pressed and not released).
    ScopedCFTypeRef<CGEventRef> move(CGEventCreateMouseEvent(
        nullptr, kCGEventMouseMoved, where, kCGMouseButtonLeft));
    if (!move) {
      return ActionResult::kFailed;
    }
    // A plain click, whatever modifier keys are held.
    CGEventSetFlags(move.get(), 0);
    std::vector<ScopedCFTypeRef<CGEventRef>> presses;
    for (int click = 1; click <= clicks; ++click) {
      for (bool down : {true, false}) {
        const CGEventType type =
            right ? (down ? kCGEventRightMouseDown : kCGEventRightMouseUp)
                  : (down ? kCGEventLeftMouseDown : kCGEventLeftMouseUp);
        ScopedCFTypeRef<CGEventRef> event(
            CGEventCreateMouseEvent(nullptr, type, where, button));
        if (!event) {
          return ActionResult::kFailed;
        }
        // 1, then 2 for the second click of a double click.
        CGEventSetIntegerValueField(event.get(), kCGMouseEventClickState,
                                    click);
        CGEventSetFlags(event.get(), 0);
        presses.push_back(std::move(event));
      }
    }
    // What the app has at the point is in the window read: not another
    // of its windows, an alert or a panel over it. An app that doesn't
    // answer is left to the check below.
    if (!HitInWindowRead(point)) {
      return ActionResult::kFailed;
    }
    // The clicks go into the system's own mouse stream (kCGHIDEventTap),
    // not to the app alone as keys do (CGEventPostToPid): the window
    // server is what routes a click to the window under it and brings
    // that window forward, and a mouse event posted straight to a process
    // names no window, so many apps drop it. That stream delivers to
    // whatever window is on top at the point, so the pointer goes there
    // first and the window on top is checked right before the button goes
    // down: the window read (or a sheet inside it), or nothing is clicked.
    CGEventPost(kCGHIDEventTap, move.get());
    if (!OnTopAt(pid_, where, bounds_[0], pass_through)) {
      return ActionResult::kFailed;
    }
    for (const ScopedCFTypeRef<CGEventRef>& event : presses) {
      CGEventPost(kCGHIDEventTap, event.get());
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

  // |element| is the window read or inside it: its parents lead to it
  // within kMaxParentSteps, by |deadline|.
  bool InWindowRead(AXUIElementRef element, base::TimeTicks deadline) const {
    if (elements_.empty() || !element) {
      return false;
    }
    AXUIElementRef window = elements_[0].get();
    ScopedCFTypeRef<AXUIElementRef> at(element, base::scoped_policy::RETAIN);
    for (int step = 0; step < kMaxParentSteps && at; ++step) {
      if (CFEqual(at.get(), window)) {
        return true;
      }
      if (base::TimeTicks::Now() > deadline) {
        return false;
      }
      AXUIElementSetMessagingTimeout(at.get(), kMessagingTimeoutSeconds);
      ScopedCFTypeRef<CFTypeRef> parent =
          Attribute(at.get(), kAXParentAttribute);
      if (!parent || CFGetTypeID(parent.get()) != AXUIElementGetTypeID()) {
        return false;
      }
      at = ScopedCFTypeRef<AXUIElementRef>(
          static_cast<AXUIElementRef>(const_cast<void*>(parent.get())),
          base::scoped_policy::RETAIN);
    }
    return false;
  }

  // What the app has at |point| is inside the window read; true too when
  // the app doesn't say (OnTopAt() still checks the window on top).
  bool HitInWindowRead(DesktopPoint point) const {
    ScopedCFTypeRef<AXUIElementRef> application(
        AXUIElementCreateApplication(pid_));
    if (!application) {
      return false;
    }
    AXUIElementSetMessagingTimeout(application.get(), kMessagingTimeoutSeconds);
    ScopedCFTypeRef<AXUIElementRef> hit;
    if (AXUIElementCopyElementAtPosition(
            application.get(), static_cast<float>(point.x),
            static_cast<float>(point.y),
            hit.InitializeInto()) != kAXErrorSuccess ||
        !hit) {
      return true;
    }
    // Not bounded by time, as before: ElementAt() walked the same way
    // within its budget just before.
    return InWindowRead(hit.get(), base::TimeTicks::Max());
  }

  // |hit| and its parents up to kMaxPressSteps above it, read until a
  // control (IsControl()), the window read or a sheet or dialog in it, for
  // PressedElement() to choose from. nullopt when the app didn't answer,
  // or not by |deadline|.
  std::optional<DesktopElement> PressedAt(AXUIElementRef hit,
                                          base::TimeTicks deadline) {
    if (elements_.empty() || !hit) {
      return std::nullopt;
    }
    AXUIElementRef window = elements_[0].get();
    std::vector<DesktopElement> chain;
    ScopedCFTypeRef<AXUIElementRef> at(hit, base::scoped_policy::RETAIN);
    for (int step = 0;; ++step) {
      if (base::TimeTicks::Now() > deadline) {
        return std::nullopt;
      }
      std::optional<DesktopElement> element = TryReadElement(at.get());
      if (!element) {
        return std::nullopt;
      }
      const bool last = step >= kMaxPressSteps || IsControl(element->role) ||
                        element->role == ElementRole::kWindow ||
                        element->role == ElementRole::kSheet ||
                        element->role == ElementRole::kDialog ||
                        CFEqual(at.get(), window);
      chain.push_back(std::move(*element));
      if (last) {
        break;
      }
      ScopedCFTypeRef<CFTypeRef> parent =
          Attribute(at.get(), kAXParentAttribute);
      if (!parent || CFGetTypeID(parent.get()) != AXUIElementGetTypeID()) {
        // InWindowRead() found the way up: the app stopped answering.
        return std::nullopt;
      }
      at = ScopedCFTypeRef<AXUIElementRef>(
          static_cast<AXUIElementRef>(const_cast<void*>(parent.get())),
          base::scoped_policy::RETAIN);
    }
    return PressedElement(chain);
  }

  // The app's focused window (else its main one, as Read() takes it) is
  // still the window read.
  bool FocusedWindowIsRead() const {
    ScopedCFTypeRef<AXUIElementRef> application(
        AXUIElementCreateApplication(pid_));
    if (!application || elements_.empty()) {
      return false;
    }
    AXUIElementSetMessagingTimeout(application.get(), kMessagingTimeoutSeconds);
    ScopedCFTypeRef<CFTypeRef> window =
        Attribute(application.get(), kAXFocusedWindowAttribute);
    if (!window) {
      window = Attribute(application.get(), kAXMainWindowAttribute);
    }
    return window && CFEqual(window.get(), elements_[0].get());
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

  // An element left unread (an empty one) when the app doesn't answer.
  DesktopElement ReadElement(AXUIElementRef element) {
    return TryReadElement(element).value_or(DesktopElement());
  }

  // nullopt when the app doesn't answer.
  std::optional<DesktopElement> TryReadElement(AXUIElementRef element) {
    // The timeout is each element's own: one set on the app's element
    // doesn't carry to the elements it gives.
    AXUIElementSetMessagingTimeout(element, kMessagingTimeoutSeconds);
    DesktopElement out;
    ScopedCFTypeRef<CFArrayRef> values;
    if (AXUIElementCopyMultipleAttributeValues(element, AttributeNames(), 0,
                                               values.InitializeInto()) !=
            kAXErrorSuccess ||
        !values || CFArrayGetCount(values.get()) != kAttributeCount) {
      return std::nullopt;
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

  void PressKeys(uint64_t snapshot_id,
                 const voice::KeyPress& press,
                 ActionCallback callback) override {
    // The key is found here: the keyboard layout is read on the main
    // thread.
    std::optional<PostedKeys> keys = KeysFor(press);
    if (!keys) {
      std::move(callback).Run(ActionResult::kFailed);
      return;
    }
    core_.AsyncCall(&Core::Keys)
        .WithArgs(snapshot_id, *keys, FrontPid())
        .Then(std::move(callback));
  }

  void ElementAt(uint64_t snapshot_id,
                 const DesktopPoint& point,
                 ElementCallback callback) override {
    core_.AsyncCall(&Core::ElementAt)
        .WithArgs(snapshot_id, point)
        .Then(std::move(callback));
  }

  void ClickAt(uint64_t snapshot_id,
               const DesktopPoint& point,
               ClickKind kind,
               ActionCallback callback) override {
    core_.AsyncCall(&Core::Click)
        .WithArgs(snapshot_id, point, kind, ClickThroughWindows(), FrontPid())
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

  // This browser's own windows a click goes through (the numbers and the
  // grid take no clicks), passed over when checking which window is on
  // top at a point.
  static std::vector<CGWindowID> ClickThroughWindows() {
    std::vector<CGWindowID> windows;
    for (NSWindow* window in NSApp.windows) {
      if (window.visible && window.ignoresMouseEvents &&
          window.windowNumber > 0) {
        windows.push_back(static_cast<CGWindowID>(window.windowNumber));
      }
    }
    return windows;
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
