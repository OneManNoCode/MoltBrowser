// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/desktop/desktop_tree.h"

#include <algorithm>
#include <cmath>

namespace molt_ai {
namespace desktop {

namespace {

bool Finite(const DesktopRect& r) {
  return std::isfinite(r.x) && std::isfinite(r.y) && std::isfinite(r.width) &&
         std::isfinite(r.height);
}

}  // namespace

DesktopRect DesktopRect::Intersect(const DesktopRect& other) const {
  const double left = std::max(x, other.x);
  const double top = std::max(y, other.y);
  const double r = std::min(right(), other.right());
  const double b = std::min(bottom(), other.bottom());
  if (!(r > left) || !(b > top)) {
    return DesktopRect();
  }
  return DesktopRect{left, top, r - left, b - top};
}

DesktopElement::DesktopElement() = default;
DesktopElement::~DesktopElement() = default;
DesktopElement::DesktopElement(const DesktopElement&) = default;
DesktopElement& DesktopElement::operator=(const DesktopElement&) = default;
DesktopElement::DesktopElement(DesktopElement&&) = default;
DesktopElement& DesktopElement::operator=(DesktopElement&&) = default;

DesktopApp::DesktopApp() = default;
DesktopApp::~DesktopApp() = default;
DesktopApp::DesktopApp(const DesktopApp&) = default;
DesktopApp& DesktopApp::operator=(const DesktopApp&) = default;
DesktopApp::DesktopApp(DesktopApp&&) = default;
DesktopApp& DesktopApp::operator=(DesktopApp&&) = default;

DesktopWindow::DesktopWindow() = default;
DesktopWindow::~DesktopWindow() = default;
DesktopWindow::DesktopWindow(const DesktopWindow&) = default;
DesktopWindow& DesktopWindow::operator=(const DesktopWindow&) = default;
DesktopWindow::DesktopWindow(DesktopWindow&&) = default;
DesktopWindow& DesktopWindow::operator=(DesktopWindow&&) = default;

bool IsWellFormed(const DesktopWindow& window) {
  if (window.elements.size() > kMaxDesktopElements ||
      window.title.size() > kMaxElementTextBytes ||
      window.app.name.size() > kMaxElementTextBytes ||
      window.app.bundle_id.size() > kMaxElementTextBytes ||
      !Finite(window.bounds)) {
    return false;
  }
  const int count = static_cast<int>(window.elements.size());
  if (window.focused < -1 || window.focused >= count) {
    return false;
  }
  for (int i = 0; i < count; ++i) {
    const DesktopElement& e = window.elements[static_cast<size_t>(i)];
    if (e.id != i || e.name.size() > kMaxElementTextBytes ||
        e.value.size() > kMaxElementTextBytes || !Finite(e.bounds) ||
        static_cast<int>(e.role) < 0 || e.role > kLastElementRole) {
      return false;
    }
    if (e.secure && !e.value.empty()) {
      return false;
    }
    if (e.parent == -1) {
      if (e.depth != 0) {
        return false;
      }
    } else if (e.parent < 0 || e.parent >= i ||
               e.depth != window.elements[static_cast<size_t>(e.parent)].depth +
                              1 ||
               e.depth > kMaxDesktopDepth) {
      return false;
    }
  }
  return true;
}

std::string_view RoleWord(ElementRole role) {
  switch (role) {
    case ElementRole::kButton:
    case ElementRole::kMenuButton:
    case ElementRole::kPopUpButton:
      return "button";
    case ElementRole::kMenuItem:
      return "menu item";
    case ElementRole::kCheckBox:
      return "checkbox";
    case ElementRole::kRadioButton:
      return "option";
    case ElementRole::kTextField:
    case ElementRole::kTextArea:
    case ElementRole::kComboBox:
      return "text field";
    case ElementRole::kLink:
      return "link";
    case ElementRole::kTab:
      return "tab";
    case ElementRole::kSlider:
      return "slider";
    case ElementRole::kRow:
    case ElementRole::kCell:
      return "row";
    case ElementRole::kImage:
      return "image";
    case ElementRole::kOther:
    case ElementRole::kStaticText:
    case ElementRole::kGroup:
    case ElementRole::kScrollArea:
    case ElementRole::kToolbar:
    case ElementRole::kWindow:
    case ElementRole::kSheet:
    case ElementRole::kDialog:
      return "";
  }
  return "";
}

}  // namespace desktop
}  // namespace molt_ai
