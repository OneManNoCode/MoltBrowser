// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/desktop/desktop_grid.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <limits>

namespace molt_ai {
namespace desktop {

namespace {

// Grid lines fall on 1/64ths of a point: far finer than any display's
// pixels, and coarse enough that adding and subtracting them is exact. So
// the squares tile the area with no gap and no overlap, a square's right
// edge is exactly its neighbour's left, and "go back" returns to exactly
// the area it left.
constexpr double kLattice = 64;

// No arrangement of displays is a million points across. A window said to
// reach further (an app's accessibility interface can report anything) is
// not a window the grid can cover, and within this the arithmetic above
// stays exact (2^21 * 64 is far inside a double's 53 bits).
constexpr double kMaxCoordinate = 1 << 20;

double Snap(double v) {
  return std::round(v * kLattice) / kLattice;
}

// False for NaN and the infinities too.
bool InRange(double v) {
  return std::fabs(v) <= kMaxCoordinate;
}

// |area| with its edges on the lattice, or an empty rectangle when it isn't
// something the grid can cover: not finite, beyond kMaxCoordinate, or
// under kGridSide points a side (a square smaller than a point).
DesktopRect Normalized(const DesktopRect& area) {
  const double left = area.x;
  const double top = area.y;
  const double right = area.x + area.width;
  const double bottom = area.y + area.height;
  if (!InRange(left) || !InRange(top) || !InRange(right) || !InRange(bottom)) {
    return DesktopRect();
  }
  const double snapped_left = Snap(left);
  const double snapped_top = Snap(top);
  const double width = Snap(right) - snapped_left;
  const double height = Snap(bottom) - snapped_top;
  if (!(width >= kGridSide) || !(height >= kGridSide)) {
    return DesktopRect();
  }
  return DesktopRect{snapped_left, snapped_top, width, height};
}

constexpr size_t kSide = kGridSide;

// Where the lines across [start, start + length] go: kSide + 1 of them,
// the first and last on the edges, the others on the lattice.
std::array<double, kSide + 1> Lines(double start, double length) {
  std::array<double, kSide + 1> lines;
  lines[0] = start;
  for (size_t i = 1; i < kSide; ++i) {
    lines[i] = Snap(start + length * static_cast<double>(i) / kSide);
  }
  lines[kSide] = start + length;
  return lines;
}

// All four edges finite and within kMaxCoordinate.
bool InRange(const DesktopRect& r) {
  return InRange(r.x) && InRange(r.y) && InRange(r.right()) &&
         InRange(r.bottom());
}

// |element|'s value is judged as its name is: static text (Chromium and
// WebKit put a label's text in its value, with no name) and anything
// unnamed. Not a field's value, which is what was typed in it, nor a
// secure one's.
bool JudgedByValue(const DesktopElement& element) {
  return !element.value.empty() && !element.secure &&
         !IsTextEntry(element.role) &&
         (element.role == ElementRole::kStaticText || element.name.empty());
}

}  // namespace

DesktopGrid::DesktopGrid(const DesktopRect& area) : areas_{Normalized(area)} {}

DesktopGrid::DesktopGrid(const DesktopGrid&) = default;
DesktopGrid& DesktopGrid::operator=(const DesktopGrid&) = default;
DesktopGrid::~DesktopGrid() = default;

std::vector<DesktopRect> DesktopGrid::Cells() const {
  const DesktopRect& a = area();
  if (a.empty()) {
    return {};
  }
  const auto columns = Lines(a.x, a.width);
  const auto rows = Lines(a.y, a.height);
  std::vector<DesktopRect> cells;
  cells.reserve(kSide * kSide);
  for (size_t row = 0; row < kSide; ++row) {
    for (size_t column = 0; column < kSide; ++column) {
      cells.push_back(DesktopRect{columns[column], rows[row],
                                  columns[column + 1] - columns[column],
                                  rows[row + 1] - rows[row]});
    }
  }
  return cells;
}

bool DesktopGrid::CanZoom() const {
  if (level() >= kMaxGridLevels) {
    return false;
  }
  const std::vector<DesktopRect> cells = Cells();
  if (cells.empty()) {
    return false;
  }
  for (const DesktopRect& cell : cells) {
    if (!(cell.width >= kMinGridCell) || !(cell.height >= kMinGridCell)) {
      return false;
    }
  }
  return true;
}

bool DesktopGrid::Zoom(int number) {
  if (number < 1 || number > kGridSide * kGridSide || !CanZoom()) {
    return false;
  }
  const DesktopRect cell = Cells()[static_cast<size_t>(number - 1)];
  areas_.push_back(cell);
  return true;
}

bool DesktopGrid::Back() {
  if (areas_.size() <= 1) {
    return false;
  }
  areas_.pop_back();
  return true;
}

DesktopPoint DesktopGrid::Target() const {
  const DesktopRect& a = area();
  if (a.empty()) {
    // Not a point: RuleForPoint() refuses it, so nothing is clicked.
    constexpr double kNotANumber = std::numeric_limits<double>::quiet_NaN();
    return DesktopPoint{kNotANumber, kNotANumber};
  }
  return DesktopPoint{a.x + a.width / 2, a.y + a.height / 2};
}

DesktopElement UnknownElement() {
  DesktopElement element;
  element.id = -1;
  element.parent = -1;
  element.depth = 0;
  element.role = ElementRole::kOther;
  return element;
}

bool IsUnknownElement(const DesktopElement& element) {
  return element.role == ElementRole::kOther && element.name.empty() &&
         element.value.empty() && element.bounds.empty();
}

bool IsControl(ElementRole role) {
  switch (role) {
    case ElementRole::kButton:
    case ElementRole::kLink:
    case ElementRole::kMenuItem:
    case ElementRole::kCheckBox:
    case ElementRole::kRadioButton:
    case ElementRole::kTab:
    case ElementRole::kPopUpButton:
    case ElementRole::kMenuButton:
      return true;
    default:
      return false;
  }
}

DesktopElement PressedElement(const std::vector<DesktopElement>& chain) {
  if (chain.empty()) {
    return UnknownElement();
  }
  const size_t count = chain.size();
  // The nearest control or element that can be pressed.
  size_t chosen = count;
  for (size_t i = 0; i < count; ++i) {
    if (IsControl(chain[i].role) || chain[i].can_press) {
      chosen = i;
      break;
    }
  }
  if (chosen == count) {
    chosen = 0;
  } else if (!IsControl(chain[chosen].role) && chain[chosen].name.empty()) {
    // An unnamed part pressed for the control around it: that control.
    for (size_t i = chosen + 1; i < count; ++i) {
      if (IsControl(chain[i].role)) {
        chosen = i;
        break;
      }
    }
  }
  DesktopElement pressed = chain[chosen];
  // The name the user sees: the nearest one below, else the hit's text.
  for (size_t i = chosen; pressed.name.empty() && i > 0; --i) {
    pressed.name = chain[i - 1].name;
  }
  const DesktopElement& hit = chain[0];
  if (pressed.name.empty() && chosen > 0 && !hit.secure &&
      !IsTextEntry(hit.role)) {
    pressed.name = hit.value;
  }
  pressed.id = -1;
  pressed.parent = -1;
  pressed.depth = 0;
  return pressed;
}

PointRule RuleForPoint(const DesktopPoint& point,
                       const std::optional<DesktopElement>& under,
                       const DesktopWindow& window,
                       AppAccess access,
                       ClickKind kind) {
  // Shells are read, never acted in (§6); blocked apps get nothing.
  if (access != AppAccess::kFull) {
    return PointRule::kRefused;
  }
  // Not a point on any display: NaN, infinite or beyond kMaxCoordinate.
  if (!InRange(point.x) || !InRange(point.y)) {
    return PointRule::kRefused;
  }
  // Only inside the window read: a point outside it is another app's or
  // the desktop's. The right and bottom edges belong to what is next to
  // it. A window with no area, or reaching past any display, has no
  // inside.
  const DesktopRect& bounds = window.bounds;
  if (!InRange(bounds) || bounds.empty()) {
    return PointRule::kRefused;
  }
  if (!(point.x >= bounds.x && point.x < bounds.right() &&
        point.y >= bounds.y && point.y < bounds.bottom())) {
    return PointRule::kRefused;
  }
  // A right click only opens a menu. Its items aren't in the window read:
  // return or space while it may be open ask first (desktop_voice.cc).
  if (kind == ClickKind::kRightClick) {
    return PointRule::kAllowed;
  }
  // What the app couldn't say may be anything: a "Send" or "Delete" in
  // web content the app didn't answer for in time.
  if (under && IsUnknownElement(*under)) {
    return PointRule::kConfirm;
  }
  // With nothing found under the point (a canvas), the window still
  // counts: in one that says what it does can't be undone, any click needs
  // a "yes".
  if (!under) {
    return NeedsConfirmation(DesktopElement(), window) ? PointRule::kConfirm
                                                       : PointRule::kAllowed;
  }
  if (NeedsConfirmation(*under, window)) {
    return PointRule::kConfirm;
  }
  // A label's text is judged as a name would be: a stand-alone "Send" in
  // a Chromium-based app is static text with that value and no name.
  if (JudgedByValue(*under)) {
    DesktopElement by_value = *under;
    by_value.name = under->value;
    if (NeedsConfirmation(by_value, window)) {
      return PointRule::kConfirm;
    }
  }
  return PointRule::kAllowed;
}

}  // namespace desktop
}  // namespace molt_ai
