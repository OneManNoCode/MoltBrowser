// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// The operating system's side of desktop control
// (docs/design/DESKTOP_CONTROL.md §4): which app is in front, its window as
// the accessibility interface describes it, and the few things done in it
// (press, type, scroll, bring an app to the front, open one). macOS reads
// and acts through AXUIElement (desktop_backend_mac.mm); the other
// platforms have none yet. Tests use a fake.
//
// Every method is called on the UI thread, and every callback runs there.
// A backend does its blocking work (calls into another app's process)
// elsewhere, and keeps the elements of its last reading only: an action
// names a snapshot and an element of it, and is refused for any other
// snapshot. Nothing here takes a path, a script or a key code from what was
// said.

#ifndef CHROME_BROWSER_MOLT_AI_DESKTOP_DESKTOP_BACKEND_H_
#define CHROME_BROWSER_MOLT_AI_DESKTOP_DESKTOP_BACKEND_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "build/build_config.h"
#include "chrome/browser/molt_ai/desktop/desktop_tree.h"

namespace molt_ai {
namespace desktop {

// This platform has a backend.
constexpr bool DesktopControlSupported() {
#if BUILDFLAG(IS_MAC)
  return true;
#else
  return false;
#endif
}

enum class ScrollDirection : uint8_t { kDown, kUp, kToTop, kToBottom };

// The keys a voice command presses: "new line", "submit"/"press enter".
enum class DesktopKey : uint8_t { kReturn, kTab, kEscape };

// What an action came to.
enum class ActionResult : uint8_t {
  kDone,
  // The snapshot is no longer the backend's last, or the element is gone.
  kStale,
  // The app in front isn't the one read: the user switched.
  kAppChanged,
  // A secure field, or the system's secure input is on (a password is being
  // typed somewhere): nothing was typed.
  kSecure,
  // The element doesn't do that, or the system refused.
  kFailed,
};

// An app "switch to" or "open" can name. |name| is the system's display
// name; |running| when it is running now.
struct DesktopAppEntry {
  std::string name;
  bool running = false;
};

class DesktopBackend {
 public:
  using WindowCallback =
      base::OnceCallback<void(std::optional<DesktopWindow> window)>;
  using ActionCallback = base::OnceCallback<void(ActionResult result)>;
  using AppsCallback =
      base::OnceCallback<void(std::vector<DesktopAppEntry> apps)>;

  // This platform's backend, or null where there is none.
  static std::unique_ptr<DesktopBackend> Create();

  virtual ~DesktopBackend() = default;

  // The user has let this browser use the accessibility interface (macOS:
  // System Settings > Privacy & Security > Accessibility). With |prompt|,
  // when it hasn't, the system asks (macOS shows its dialog once per
  // launch at most).
  virtual bool HasPermission(bool prompt) = 0;

  // The app in front now; nullopt when none is (or it can't be told).
  virtual std::optional<DesktopApp> FrontmostApp() = 0;

  // The front app's focused window (else its main one), read anew: at most
  // kMaxDesktopElements and kMaxDesktopDepth, each text cut to
  // kMaxElementTextBytes, secure fields' values left out. nullopt when
  // there is no window, no permission, or the app didn't answer in time.
  // The result becomes the backend's last snapshot.
  virtual void ReadFrontWindow(WindowCallback callback) = 0;

  // Presses |element| of snapshot |snapshot_id| (macOS: AXPress, else a
  // click at its centre), after checking the same app is still in front.
  virtual void Press(uint64_t snapshot_id,
                     int element,
                     ActionCallback callback) = 0;
  // Gives |element| the keyboard focus.
  virtual void Focus(uint64_t snapshot_id,
                     int element,
                     ActionCallback callback) = 0;
  // Types |text| (at most kMaxTypedBytes, plain text; no key combinations)
  // where the keyboard focus is in the app read in |snapshot_id|. Refused
  // with kSecure when the focused element is a secure field or the
  // system's secure input is on.
  static constexpr size_t kMaxTypedBytes = 2000;
  virtual void TypeText(uint64_t snapshot_id,
                        const std::string& text,
                        ActionCallback callback) = 0;
  virtual void PressKey(uint64_t snapshot_id,
                        DesktopKey key,
                        ActionCallback callback) = 0;
  // Scrolls scroll area |element| (-1: the window under its centre).
  virtual void Scroll(uint64_t snapshot_id,
                      int element,
                      ScrollDirection direction,
                      ActionCallback callback) = 0;

  // The apps "switch to" and "open" choose from: the running ones with a
  // window, then those installed in the Applications folders. The order is
  // the backend's; ActivateApp() and OpenApp() take an index into the last
  // list given.
  virtual void ListApps(AppsCallback callback) = 0;
  virtual void ActivateApp(size_t index, ActionCallback callback) = 0;
  virtual void OpenApp(size_t index, ActionCallback callback) = 0;
};

// The numbers over another app's window (§4.5): a click-through window
// above every other, drawn by the views code
// (ui/views/molt_ai/desktop/desktop_numbers_views.h).
struct DesktopBadge {
  int number = 0;
  DesktopRect bounds;  // the element's, in screen points
};

class DesktopNumbersUi {
 public:
  // The installed implementation, or null.
  static DesktopNumbersUi* Get();
  // |ui| lives for the rest of the process (not owned).
  static void Install(DesktopNumbersUi* ui);

  // Shows |badges| over |window_bounds| (the window they belong to),
  // replacing any shown.
  virtual void Show(const DesktopRect& window_bounds,
                    const std::vector<DesktopBadge>& badges) = 0;
  virtual void Hide() = 0;
  virtual bool shown() const = 0;

 protected:
  virtual ~DesktopNumbersUi() = default;
};

}  // namespace desktop
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_DESKTOP_DESKTOP_BACKEND_H_
