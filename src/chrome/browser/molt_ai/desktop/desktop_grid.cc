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
  // With nothing found under the point (a canvas, or an app that didn't
  // answer), the window still counts: in one that says what it does can't
  // be undone, any click needs a "yes".
  const bool risky = under ? NeedsConfirmation(*under, window)
                           : NeedsConfirmation(DesktopElement(), window);
  return risky ? PointRule::kConfirm : PointRule::kAllowed;
}

}  // namespace desktop
}  // namespace molt_ai
