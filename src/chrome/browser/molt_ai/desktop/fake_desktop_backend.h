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
  // What the next action answers.
  ActionResult result = ActionResult::kDone;

  // What was done: "press 3", "focus 2", "type hello", "key return",
  // "scroll 4 down", "activate 1", "open 0".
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
  void PressKey(uint64_t snapshot_id,
                DesktopKey key,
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

  uint64_t last_snapshot_ = 0;
};

}  // namespace desktop
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_DESKTOP_FAKE_DESKTOP_BACKEND_H_
