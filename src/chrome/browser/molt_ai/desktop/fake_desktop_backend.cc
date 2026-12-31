// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/desktop/fake_desktop_backend.h"

#include <cmath>
#include <utility>

namespace molt_ai {
namespace desktop {

namespace {

// The key as the log names it (fake_desktop_backend.h); empty for a chord
// no key makes.
std::string KeyWord(const voice::KeyChord& chord) {
  switch (chord.key) {
    case voice::KeyName::kNone:
      return std::string();
    case voice::KeyName::kLetter:
      return chord.character >= 'a' && chord.character <= 'z'
                 ? std::string(1, chord.character)
                 : std::string();
    case voice::KeyName::kDigit:
      return chord.character >= '0' && chord.character <= '9'
                 ? std::string(1, chord.character)
                 : std::string();
    case voice::KeyName::kReturn:
      return "return";
    case voice::KeyName::kTab:
      return "tab";
    case voice::KeyName::kSpace:
      return "space";
    case voice::KeyName::kEscape:
      return "escape";
    case voice::KeyName::kDelete:
      return "delete";
    case voice::KeyName::kForwardDelete:
      return "forward delete";
    case voice::KeyName::kUp:
      return "up";
    case voice::KeyName::kDown:
      return "down";
    case voice::KeyName::kLeft:
      return "left";
    case voice::KeyName::kRight:
      return "right";
    case voice::KeyName::kHome:
      return "home";
    case voice::KeyName::kEnd:
      return "end";
    case voice::KeyName::kPageUp:
      return "page up";
    case voice::KeyName::kPageDown:
      return "page down";
    case voice::KeyName::kFunction:
      return chord.function >= 1 && chord.function <= 12
                 ? "f" + std::to_string(chord.function)
                 : std::string();
  }
  return std::string();
}

// "x,y", rounded.
std::string PointWords(const DesktopPoint& point) {
  return std::to_string(std::lround(point.x)) + "," +
         std::to_string(std::lround(point.y));
}

}  // namespace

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

bool FakeDesktopBackend::InWindow(const DesktopPoint& point) const {
  if (!window) {
    return false;
  }
  const DesktopRect& bounds = window->bounds;
  return point.x >= bounds.x && point.x < bounds.right() &&
         point.y >= bounds.y && point.y < bounds.bottom();
}

void FakeDesktopBackend::PressKeys(uint64_t snapshot_id,
                                   const voice::KeyPress& press,
                                   ActionCallback callback) {
  const voice::KeyChord& chord = press.chord;
  const std::string key = KeyWord(chord);
  if (key.empty() || press.count < 1 || press.count > voice::kMaxKeyRepeat) {
    std::move(callback).Run(ActionResult::kFailed);
    return;
  }
  // As the backend checks: a chord that types, or command C, X or V.
  const bool touches_text =
      chord.types_character() ||
      (chord.command && !chord.control && chord.key == voice::KeyName::kLetter &&
       (chord.character == 'c' || chord.character == 'x' ||
        chord.character == 'v'));
  ActionResult checked = Check(snapshot_id, -1);
  if (checked == ActionResult::kDone && touches_text &&
      window->focused >= 0 &&
      static_cast<size_t>(window->focused) < window->elements.size() &&
      window->elements[static_cast<size_t>(window->focused)].secure) {
    checked = ActionResult::kSecure;
  }
  if (checked == ActionResult::kDone) {
    std::string line = "keys ";
    if (chord.command) {
      line += "command+";
    }
    if (chord.control) {
      line += "control+";
    }
    if (chord.option) {
      line += "option+";
    }
    if (chord.shift) {
      line += "shift+";
    }
    line += key;
    if (press.count > 1) {
      line += " x" + std::to_string(press.count);
    }
    log.push_back(std::move(line));
  }
  std::move(callback).Run(checked);
}

void FakeDesktopBackend::ElementAt(uint64_t snapshot_id,
                                   const DesktopPoint& point,
                                   ElementCallback callback) {
  if (snapshot_id != last_snapshot_ || !InWindow(point)) {
    std::move(callback).Run(UnknownElement());
    return;
  }
  log.push_back("element at " + PointWords(point));
  std::optional<DesktopElement> found = element_at;
  if (found) {
    found->id = -1;
    found->parent = -1;
    found->depth = 0;
  }
  std::move(callback).Run(std::move(found));
}

void FakeDesktopBackend::ClickAt(uint64_t snapshot_id,
                                 const DesktopPoint& point,
                                 ClickKind kind,
                                 ActionCallback callback) {
  ActionResult checked = Check(snapshot_id, -1);
  if (checked == ActionResult::kDone && !InWindow(point)) {
    checked = ActionResult::kFailed;
  }
  if (checked == ActionResult::kDone) {
    const char* what = kind == ClickKind::kDoubleClick  ? "double click "
                       : kind == ClickKind::kRightClick ? "right click "
                                                        : "click ";
    log.push_back(what + PointWords(point));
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
