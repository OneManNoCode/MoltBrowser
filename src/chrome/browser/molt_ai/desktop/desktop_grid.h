// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// The mouse grid (docs/design/DESKTOP_CONTROL.md §2, §4.5): for what has
// no name in the app in front (a point in a photo, a canvas, a map). "Show
// the grid" splits the front window into nine numbered squares; saying a
// number narrows to that square, split again; "go back" widens one step;
// "click", "double click" or "right click" acts at the square's centre.
// Std-only.

#ifndef CHROME_BROWSER_MOLT_AI_DESKTOP_DESKTOP_GRID_H_
#define CHROME_BROWSER_MOLT_AI_DESKTOP_DESKTOP_GRID_H_

#include <cstdint>
#include <optional>
#include <vector>

#include "chrome/browser/molt_ai/desktop/desktop_logic.h"
#include "chrome/browser/molt_ai/desktop/desktop_tree.h"

namespace molt_ai {
namespace desktop {

// Squares per side.
inline constexpr int kGridSide = 3;
// A square is split no further below this many points a side.
inline constexpr double kMinGridCell = 6;
// Nor more than this many times.
inline constexpr int kMaxGridLevels = 6;

struct DesktopPoint {
  double x = 0;
  double y = 0;
  friend bool operator==(const DesktopPoint&, const DesktopPoint&) = default;
};

class DesktopGrid {
 public:
  // The grid over |area| (the front window's bounds, in screen points),
  // its edges moved to the nearest 64th of a point so the squares add up
  // exactly. An area that isn't a window makes an empty grid (no cells,
  // nothing to zoom): empty, under kGridSide points a side, not finite, or
  // reaching about a million points from the origin (an app reports
  // its own bounds).
  explicit DesktopGrid(const DesktopRect& area);
  DesktopGrid(const DesktopGrid&);
  DesktopGrid& operator=(const DesktopGrid&);
  ~DesktopGrid();

  // What the grid covers now.
  const DesktopRect& area() const { return areas_.back(); }
  // 0 over the whole window; one more for each number said.
  int level() const { return static_cast<int>(areas_.size()) - 1; }

  // The kGridSide * kGridSide squares of area(), in reading order (rows
  // top to bottom, y growing downwards as in DesktopRect, each row left to
  // right): square n is at index n - 1. They tile area() exactly: each
  // edge is its neighbour's, the outer ones area()'s. Empty for an empty
  // grid.
  std::vector<DesktopRect> Cells() const;

  // Whether a number can narrow it further: below kMaxGridLevels, and its
  // squares are at least kMinGridCell a side.
  bool CanZoom() const;
  // Narrows to square |number| (1..9): area() becomes Cells()[number - 1].
  // False (unchanged) for another number or when !CanZoom().
  bool Zoom(int number);
  // Widens one step, back to exactly the area before. False at level 0.
  bool Back();

  // Where a click goes: the centre of area(), inside the window the grid
  // was made over. For an empty grid, not a point (NaN), which
  // RuleForPoint() refuses.
  DesktopPoint Target() const;

 private:
  std::vector<DesktopRect> areas_;
};

enum class ClickKind : uint8_t { kClick, kDoubleClick, kRightClick };

enum class PointRule : uint8_t {
  kAllowed,
  // After a spoken "yes": a click or double click on an element
  // NeedsConfirmation() names, or anywhere in a window it names whatever
  // is pressed in it (one that says it can't be undone), even with no
  // element found under the point. A right click only opens a menu: never
  // this (the key that then chooses its item asks, DesktopVoice).
  kConfirm,
  // Never: a blocked or read-only app, a point outside |window|'s bounds
  // (the right and bottom edges are outside), a point that isn't finite or
  // is beyond any display, or a window with no area.
  kRefused,
};

// What a click of |kind| at |point| may do. |under| is the element the
// accessibility interface finds there (nullopt: none, as over a canvas,
// or the app didn't answer).
PointRule RuleForPoint(const DesktopPoint& point,
                       const std::optional<DesktopElement>& under,
                       const DesktopWindow& window,
                       AppAccess access,
                       ClickKind kind);

}  // namespace desktop
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_DESKTOP_DESKTOP_GRID_H_
