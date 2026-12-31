// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/desktop/fake_desktop_backend.h"

#include <utility>

namespace molt_ai {
namespace desktop {

FakeDesktopBackend::FakeDesktopBackend() = default;
FakeDesktopBackend::~FakeDesktopBackend() = default;

bool FakeDesktopBackend::HasPermission(bool prompt) {
  if (prompt && !permission) {
    ++permission_prompts;
  }
  return permission;
}

std::optional<DesktopApp> FakeDesktopBackend::FrontmostApp() {
  if (front) {
    return front;
  }
  if (window) {
    return window->app;
  }
  return std::nullopt;
}

void FakeDesktopBackend::ReadFrontWindow(WindowCallback callback) {
  if (!window || !permission) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  DesktopWindow read = *window;
  read.snapshot_id = ++last_snapshot_;
  std::move(callback).Run(std::move(read));
}

ActionResult FakeDesktopBackend::Check(uint64_t snapshot_id,
                                       int element) const {
  if (snapshot_id != last_snapshot_ || !window ||
      element >= static_cast<int>(window->elements.size())) {
    return ActionResult::kStale;
  }
  const std::optional<DesktopApp> now = front ? front : window->app;
  if (!now || now->pid != window->app.pid) {
    return ActionResult::kAppChanged;
  }
  return result;
}

void FakeDesktopBackend::Press(uint64_t snapshot_id,
                               int element,
                               ActionCallback callback) {
  const ActionResult checked = Check(snapshot_id, element);
  if (checked == ActionResult::kDone) {
    log.push_back("press " + std::to_string(element));
  }
  std::move(callback).Run(checked);
}

void FakeDesktopBackend::Focus(uint64_t snapshot_id,
                               int element,
                               ActionCallback callback) {
  const ActionResult checked = Check(snapshot_id, element);
  if (checked == ActionResult::kDone) {
    log.push_back("focus " + std::to_string(element));
  }
  std::move(callback).Run(checked);
}

void FakeDesktopBackend::TypeText(uint64_t snapshot_id,
                                  const std::string& text,
                                  ActionCallback callback) {
  ActionResult checked = Check(snapshot_id, -1);
  if (checked == ActionResult::kDone && window && window->focused >= 0 &&
      window->elements[static_cast<size_t>(window->focused)].secure) {
    checked = ActionResult::kSecure;
  }
  if (checked == ActionResult::kDone) {
    log.push_back("type " + text);
  }
  std::move(callback).Run(checked);
}

void FakeDesktopBackend::PressKey(uint64_t snapshot_id,
                                  DesktopKey key,
                                  ActionCallback callback) {
  const ActionResult checked = Check(snapshot_id, -1);
  if (checked == ActionResult::kDone) {
    log.push_back(key == DesktopKey::kReturn ? "key return"
                  : key == DesktopKey::kTab  ? "key tab"
                                             : "key escape");
  }
  std::move(callback).Run(checked);
}

void FakeDesktopBackend::Scroll(uint64_t snapshot_id,
                                int element,
                                ScrollDirection direction,
                                ActionCallback callback) {
  const ActionResult checked = Check(snapshot_id, element);
  if (checked == ActionResult::kDone) {
    const char* way = direction == ScrollDirection::kDown    ? "down"
                      : direction == ScrollDirection::kUp    ? "up"
                      : direction == ScrollDirection::kToTop ? "top"
                                                             : "bottom";
    log.push_back("scroll " + std::to_string(element) + " " + way);
  }
  std::move(callback).Run(checked);
}

void FakeDesktopBackend::ListApps(AppsCallback callback) {
  std::move(callback).Run(apps);
}

void FakeDesktopBackend::ActivateApp(size_t index, ActionCallback callback) {
  log.push_back("activate " + std::to_string(index));
  std::move(callback).Run(index < apps.size() ? result : ActionResult::kFailed);
}

void FakeDesktopBackend::OpenApp(size_t index, ActionCallback callback) {
  log.push_back("open " + std::to_string(index));
  std::move(callback).Run(index < apps.size() ? result : ActionResult::kFailed);
}

}  // namespace desktop
}  // namespace molt_ai
