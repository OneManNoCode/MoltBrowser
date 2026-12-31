// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// A DesktopBackend for tests: a window and an app list set by the test,
// answered at once, and a log of what was done.

#ifndef CHROME_BROWSER_MOLT_AI_DESKTOP_FAKE_DESKTOP_BACKEND_H_
#define CHROME_BROWSER_MOLT_AI_DESKTOP_FAKE_DESKTOP_BACKEND_H_

#include <optional>
#include <string>
#include <vector>

#include "chrome/browser/molt_ai/desktop/desktop_backend.h"

namespace molt_ai {
namespace desktop {

class FakeDesktopBackend : public DesktopBackend {
 public:
  FakeDesktopBackend();
  ~FakeDesktopBackend() override;

  // What the test sets.
  bool permission = true;
  int permission_prompts = 0;
  // The app in front; the window's app when unset.
  std::optional<DesktopApp> front;
  // The window ReadFrontWindow() gives (each reading a new snapshot id);
  // nullopt: no window.
  std::optional<DesktopWindow> window;
  std::vector<DesktopAppEntry> apps;
  // What ElementAt() finds at any point inside the window: an element (a
  // static text with its label as its value, as in a Chromium-based app;
  // UnknownElement() when the app couldn't say), or nullopt when the app
  // says nothing is there, as over a canvas.
  std::optional<DesktopElement> element_at;
  // What the next action answers.
  ActionResult result = ActionResult::kDone;

  // What was done, a line each:
  //   "press 3", "focus 2", "type hello", "scroll 4 down" (or up, top,
  //   bottom), "activate 1", "open 0";
  //   "keys <chord>", then " x<count>" when the count is above 1. The
  //   chord is its modifiers in the order command, control, option,
  //   shift, then the key, joined with '+', all lowercase: "keys
  //   command+s", "keys command+shift+4", "keys escape", "keys down x3",
  //   "keys f5", "keys a". The keys are a letter or a digit, "return",
  //   "tab", "space", "escape", "delete", "forward delete", "up", "down",
  //   "left", "right", "home", "end", "page up", "page down" and "f1" to
  //   "f12";
  //   "element at <x>,<y>": the point, each coordinate rounded to the
  //   nearest integer;
  //   "click <x>,<y>", "double click <x>,<y>", "right click <x>,<y>",
  //   rounded the same way.
  // An action is logged only when it answers kDone; ElementAt() when the
  // snapshot is the last and the point is inside the window.
  std::vector<std::string> log;

  // DesktopBackend:
  bool HasPermission(bool prompt) override;
  std::optional<DesktopApp> FrontmostApp() override;
  void ReadFrontWindow(WindowCallback callback) override;
  void Press(uint64_t snapshot_id,
             int element,
             ActionCallback callback) override;
  void Focus(uint64_t snapshot_id,
             int element,
             ActionCallback callback) override;
  void TypeText(uint64_t snapshot_id,
                const std::string& text,
                ActionCallback callback) override;
  // kFailed for a chord no key makes or a count outside 1..kMaxKeyRepeat;
  // kSecure for a chord that types a character, or command C, X or V,
  // while the window's focused element is secure.
  void PressKeys(uint64_t snapshot_id,
                 const voice::KeyPress& press,
                 ActionCallback callback) override;
  // |element_at|, or UnknownElement() for another snapshot than the last
  // or a point outside the window's bounds (the backend can't tell what is
  // there).
  void ElementAt(uint64_t snapshot_id,
                 const DesktopPoint& point,
                 ElementCallback callback) override;
  // kFailed for a point outside the window's bounds.
  void ClickAt(uint64_t snapshot_id,
               const DesktopPoint& point,
               ClickKind kind,
               ActionCallback callback) override;
  void Scroll(uint64_t snapshot_id,
              int element,
              ScrollDirection direction,
              ActionCallback callback) override;
  void ListApps(AppsCallback callback) override;
  void ActivateApp(size_t index, ActionCallback callback) override;
  void OpenApp(size_t index, ActionCallback callback) override;

 private:
  // The snapshot an action may name: the last reading's.
  ActionResult Check(uint64_t snapshot_id, int element) const;
  // |point| is inside the window's bounds.
  bool InWindow(const DesktopPoint& point) const;

  uint64_t last_snapshot_ = 0;
};

}  // namespace desktop
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_DESKTOP_FAKE_DESKTOP_BACKEND_H_
