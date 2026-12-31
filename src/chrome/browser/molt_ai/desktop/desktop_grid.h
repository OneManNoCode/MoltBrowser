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

// ---------------------------------------------------------------------------
// What is under the point
// ---------------------------------------------------------------------------

// What DesktopBackend::ElementAt() gives when it can't tell what is at a
// point: the app didn't answer in time, or what it found there can't be
// tied to the window read. An element of no known role (kOther) with no
// name, no value and no bounds; id and parent -1. A click on it asks first
// (RuleForPoint()), and the question names no element ("there"). Two of
// them are the same element: a second reading that can't tell either
// matches the first.
DesktopElement UnknownElement();

// |element| says nothing of what it is: no known role, no name, no value,
// no bounds. UnknownElement() is one; so is an element an app describes
// that way, which is no better known.
bool IsUnknownElement(const DesktopElement& element);

// A control a click presses as a whole, whatever part of it is hit: a
// button, link, menu item, check box, radio button, tab, pop-up button or
// menu button.
bool IsControl(ElementRole role);

// How many parents of the element hit at a point are read, at most, to
// find the control it is part of (PressedElement()).
inline constexpr int kMaxPressSteps = 6;

// What a click at a point presses, from |chain|: the element the
// accessibility interface hits there (the deepest, at index 0), then its
// parents nearest first, read up to the first control (IsControl()), the
// window or kMaxPressSteps parents. The hit is often a part of a control:
// in Chromium-based apps (Chrome, Slack, Teams, Discord) and WebKit a
// button's label is a text element inside it, carrying its text as its
// value, and an icon is an image inside it.
//
// The nearest element that is a control or can be pressed; if that is
// neither a control nor named (WebKit lets a label or an icon be pressed
// for the control around it), the control above it when there is one.
// With none, the hit itself. Given no name of its own, the one chosen
// takes the nearest name below it, else the hit's value (not a field's:
// that is what was typed), so the rule and the question can name what the
// user sees. As an element of a reading: id and parent -1, depth 0. An
// empty |chain| is UnknownElement().
DesktopElement PressedElement(const std::vector<DesktopElement>& chain);

// ---------------------------------------------------------------------------
// What a click may do
// ---------------------------------------------------------------------------

enum class ClickKind : uint8_t { kClick, kDoubleClick, kRightClick };

enum class PointRule : uint8_t {
  kAllowed,
  // After a spoken "yes": a click or double click on an element
  // NeedsConfirmation() names (by its name; by its value too when it is
  // text or has no name, as a label in a Chromium-based app or WebKit,
  // though not a field's value), on an element nothing is known of
  // (IsUnknownElement()), or anywhere in a window it names whatever is
  // pressed in it (one that says it can't be undone), even with no
  // element found under the point. A right click only opens a menu: never
  // this (the key that then chooses its item asks, DesktopVoice).
  kConfirm,
  // Never: a blocked or read-only app, a point outside |window|'s bounds
  // (the right and bottom edges are outside), a point that isn't finite or
  // is beyond any display, or a window with no area.
  kRefused,
};

// What a click of |kind| at |point| may do. |under| is what
// DesktopBackend::ElementAt() found there: an element (UnknownElement()
// when the app couldn't say), or nullopt when the app said nothing is
// there, as over a canvas.
PointRule RuleForPoint(const DesktopPoint& point,
                       const std::optional<DesktopElement>& under,
                       const DesktopWindow& window,
                       AppAccess access,
                       ClickKind kind);

}  // namespace desktop
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_DESKTOP_DESKTOP_GRID_H_
