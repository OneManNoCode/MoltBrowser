// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/desktop/desktop_grid.h"

#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "chrome/browser/molt_ai/desktop/desktop_logic.h"
#include "chrome/browser/molt_ai/desktop/desktop_tree.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace molt_ai {
namespace desktop {
namespace {

constexpr double kInfinity = std::numeric_limits<double>::infinity();
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

// The squares tile |area| exactly: rows top to bottom, each left to right,
// every edge the next square's, the outer ones the area's own.
void ExpectTiles(const DesktopRect& area,
                 const std::vector<DesktopRect>& cells) {
  ASSERT_EQ(static_cast<size_t>(kGridSide * kGridSide), cells.size());
  for (int row = 0; row < kGridSide; ++row) {
    for (int column = 0; column < kGridSide; ++column) {
      const DesktopRect& cell =
          cells[static_cast<size_t>(row * kGridSide + column)];
      SCOPED_TRACE(testing::Message() << "row " << row << " column " << column);
      EXPECT_FALSE(cell.empty());
      if (column == 0) {
        EXPECT_EQ(area.x, cell.x);
      } else {
        EXPECT_EQ(
            cells[static_cast<size_t>(row * kGridSide + column - 1)].right(),
            cell.x);
      }
      if (column == kGridSide - 1) {
        EXPECT_EQ(area.right(), cell.right());
      }
      if (row == 0) {
        EXPECT_EQ(area.y, cell.y);
      } else {
        EXPECT_EQ(
            cells[static_cast<size_t>((row - 1) * kGridSide + column)].bottom(),
            cell.y);
      }
      if (row == kGridSide - 1) {
        EXPECT_EQ(area.bottom(), cell.bottom());
      }
      // A row's squares line up.
      EXPECT_EQ(cells[static_cast<size_t>(row * kGridSide)].y, cell.y);
      EXPECT_EQ(cells[static_cast<size_t>(row * kGridSide)].height,
                cell.height);
    }
  }
}

void ExpectEmpty(const DesktopGrid& grid) {
  EXPECT_TRUE(grid.area().empty());
  EXPECT_TRUE(grid.Cells().empty());
  EXPECT_FALSE(grid.CanZoom());
  EXPECT_EQ(0, grid.level());
  const DesktopPoint target = grid.Target();
  EXPECT_FALSE(std::isfinite(target.x));
  EXPECT_FALSE(std::isfinite(target.y));
}

DesktopWindow MakeWindow(const DesktopRect& bounds) {
  DesktopWindow window;
  window.snapshot_id = 3;
  window.app.name = "Preview";
  window.app.bundle_id = "com.apple.Preview";
  window.title = "Map.png";
  window.bounds = bounds;
  DesktopElement root;
  root.role = ElementRole::kWindow;
  root.bounds = bounds;
  window.elements.push_back(root);
  return window;
}

DesktopElement Element(ElementRole role, std::string name) {
  DesktopElement e;
  e.id = -1;
  e.parent = -1;
  e.role = role;
  e.name = std::move(name);
  e.can_press = role == ElementRole::kButton;
  return e;
}

// ---------------------------------------------------------------------------
// The grid
// ---------------------------------------------------------------------------

TEST(DesktopGridTest, NineSquaresInReadingOrder) {
  const DesktopRect window{100, 50, 900, 600};
  DesktopGrid grid(window);
  EXPECT_EQ(window, grid.area());
  EXPECT_EQ(0, grid.level());

  const std::vector<DesktopRect> cells = grid.Cells();
  ASSERT_EQ(9u, cells.size());
  // 1 2 3
  // 4 5 6
  // 7 8 9
  EXPECT_EQ((DesktopRect{100, 50, 300, 200}), cells[0]);
  EXPECT_EQ((DesktopRect{400, 50, 300, 200}), cells[1]);
  EXPECT_EQ((DesktopRect{700, 50, 300, 200}), cells[2]);
  EXPECT_EQ((DesktopRect{100, 250, 300, 200}), cells[3]);
  EXPECT_EQ((DesktopRect{400, 250, 300, 200}), cells[4]);
  EXPECT_EQ((DesktopRect{700, 250, 300, 200}), cells[5]);
  EXPECT_EQ((DesktopRect{100, 450, 300, 200}), cells[6]);
  EXPECT_EQ((DesktopRect{400, 450, 300, 200}), cells[7]);
  EXPECT_EQ((DesktopRect{700, 450, 300, 200}), cells[8]);
  ExpectTiles(grid.area(), cells);

  // A click goes to the middle of the window.
  EXPECT_EQ((DesktopPoint{550, 350}), grid.Target());
}

TEST(DesktopGridTest, ZoomNarrowsToTheSquare) {
  DesktopGrid grid({0, 0, 900, 900});
  ASSERT_TRUE(grid.CanZoom());
  ASSERT_TRUE(grid.Zoom(5));
  EXPECT_EQ(1, grid.level());
  EXPECT_EQ((DesktopRect{300, 300, 300, 300}), grid.area());
  EXPECT_EQ((DesktopPoint{450, 450}), grid.Target());

  ASSERT_TRUE(grid.Zoom(1));
  EXPECT_EQ(2, grid.level());
  EXPECT_EQ((DesktopRect{300, 300, 100, 100}), grid.area());
  EXPECT_EQ((DesktopPoint{350, 350}), grid.Target());

  ASSERT_TRUE(grid.Zoom(9));
  EXPECT_EQ(3, grid.level());
  const DesktopRect& area = grid.area();
  // A third of 100 isn't a whole point: the lines fall on the nearest
  // 64th, so adding them up stays exact.
  EXPECT_NEAR(300 + 200.0 / 3, area.x, 1.0 / 128);
  EXPECT_NEAR(300 + 200.0 / 3, area.y, 1.0 / 128);
  EXPECT_EQ(area.x * 64, std::round(area.x * 64));
  EXPECT_EQ(400, area.right());
  EXPECT_EQ(400, area.bottom());
  ExpectTiles(area, grid.Cells());
}

TEST(DesktopGridTest, OnlyNumbersOneToNine) {
  DesktopGrid grid({0, 0, 900, 900});
  for (int number : {0, 10, -1, -9, 99, 1 << 30}) {
    EXPECT_FALSE(grid.Zoom(number)) << number;
  }
  EXPECT_EQ(0, grid.level());
  EXPECT_EQ((DesktopRect{0, 0, 900, 900}), grid.area());
}

TEST(DesktopGridTest, BackWidensExactly) {
  const DesktopRect window{-1440.25, 23.5, 1439.75, 876.3};
  DesktopGrid grid(window);
  EXPECT_FALSE(grid.Back());  // already the whole window
  EXPECT_EQ(0, grid.level());

  std::vector<DesktopRect> seen = {grid.area()};
  for (int number : {7, 3, 5, 2}) {
    ASSERT_TRUE(grid.Zoom(number)) << number;
    // The new area is the square the number named, inside the one before.
    const DesktopRect& before = seen.back();
    EXPECT_GE(grid.area().x, before.x);
    EXPECT_GE(grid.area().y, before.y);
    EXPECT_LE(grid.area().right(), before.right());
    EXPECT_LE(grid.area().bottom(), before.bottom());
    seen.push_back(grid.area());
  }
  EXPECT_EQ(4, grid.level());
  while (seen.size() > 1) {
    seen.pop_back();
    ASSERT_TRUE(grid.Back());
    EXPECT_EQ(seen.back(), grid.area());
  }
  EXPECT_EQ(0, grid.level());
  EXPECT_FALSE(grid.Back());

  // Zooming in again after going back.
  ASSERT_TRUE(grid.Zoom(9));
  EXPECT_EQ(1, grid.level());
  EXPECT_EQ(grid.area().right(), DesktopGrid(window).area().right());
}

TEST(DesktopGridTest, SquaresTileAwkwardSizes) {
  for (const DesktopRect& area :
       {DesktopRect{0, 0, 1000, 700}, DesktopRect{-0.1, 23.45, 1000.3, 777.7},
        DesktopRect{3.3333, 7.77777, 10.1, 11.9},
        DesktopRect{-2560, -1440, 2560, 1440},
        DesktopRect{999000.5, 999000.5, 999.9, 999.9}, DesktopRect{0, 0, 3, 3},
        DesktopRect{0.004, 0.004, 3, 3}, DesktopRect{12, 34, 5000, 7}}) {
    SCOPED_TRACE(testing::Message() << area.x << "," << area.y << " "
                                    << area.width << "x" << area.height);
    DesktopGrid grid(area);
    ASSERT_FALSE(grid.Cells().empty());
    // Within a 64th of a point of the window asked for.
    EXPECT_NEAR(area.x, grid.area().x, 1.0 / 128);
    EXPECT_NEAR(area.y, grid.area().y, 1.0 / 128);
    EXPECT_NEAR(area.right(), grid.area().right(), 1.0 / 128);
    EXPECT_NEAR(area.bottom(), grid.area().bottom(), 1.0 / 128);
    ExpectTiles(grid.area(), grid.Cells());
    // And at every level, wherever the numbers lead.
    int number = 1;
    while (grid.Zoom(number)) {
      ExpectTiles(grid.area(), grid.Cells());
      number = number % 9 + 1;
    }
    ExpectTiles(grid.area(), grid.Cells());
  }
}

TEST(DesktopGridTest, StopsAtTheLevelLimit) {
  // A big window: the squares stay large, the levels run out first.
  DesktopGrid grid({0, 0, 1000000, 1000000});
  for (int i = 0; i < kMaxGridLevels; ++i) {
    EXPECT_TRUE(grid.CanZoom()) << i;
    EXPECT_TRUE(grid.Zoom(5)) << i;
  }
  EXPECT_EQ(kMaxGridLevels, grid.level());
  EXPECT_FALSE(grid.CanZoom());
  EXPECT_FALSE(grid.Zoom(5));
  EXPECT_EQ(kMaxGridLevels, grid.level());
  EXPECT_FALSE(grid.Cells().empty());  // still clickable
  EXPECT_TRUE(grid.Back());
  EXPECT_TRUE(grid.CanZoom());
}

TEST(DesktopGridTest, StopsAtTheSmallestSquare) {
  // 54 points: squares of 18, then 6, then 2 (too small to split).
  DesktopGrid grid({10, 10, 54, 54});
  ASSERT_TRUE(grid.Zoom(1));
  EXPECT_EQ((DesktopRect{10, 10, 18, 18}), grid.area());
  ASSERT_TRUE(grid.CanZoom());  // its squares are 6 a side
  ASSERT_TRUE(grid.Zoom(9));
  EXPECT_EQ((DesktopRect{22, 22, 6, 6}), grid.area());
  EXPECT_FALSE(grid.CanZoom());
  EXPECT_FALSE(grid.Zoom(1));
  EXPECT_EQ(2, grid.level());
  EXPECT_EQ((DesktopPoint{25, 25}), grid.Target());
  ExpectTiles(grid.area(), grid.Cells());

  // Just under: squares of 5.9 are not split.
  DesktopGrid small({0, 0, 17.7, 17.7});
  EXPECT_FALSE(small.CanZoom());
  EXPECT_FALSE(small.Zoom(5));
  EXPECT_EQ(9u, small.Cells().size());

  // One side short is enough to stop.
  DesktopGrid thin({0, 0, 3000, 17});
  EXPECT_FALSE(thin.CanZoom());
  EXPECT_EQ(9u, thin.Cells().size());
}

TEST(DesktopGridTest, WideWindow) {
  DesktopGrid grid({0, 100, 3000, 60});
  const std::vector<DesktopRect> cells = grid.Cells();
  ASSERT_EQ(9u, cells.size());
  EXPECT_EQ((DesktopRect{1000, 120, 1000, 20}), cells[4]);
  ASSERT_TRUE(grid.Zoom(6));
  EXPECT_EQ((DesktopRect{2000, 120, 1000, 20}), grid.area());
  EXPECT_EQ((DesktopPoint{2500, 130}), grid.Target());
}

TEST(DesktopGridTest, EmptyAreas) {
  for (const DesktopRect& area : {
           DesktopRect{0, 0, 0, 0},
           DesktopRect{0, 0, 800, 0},
           DesktopRect{0, 0, 0, 600},
           DesktopRect{100, 100, -800, 600},
           DesktopRect{100, 100, 800, -600},
           DesktopRect{0, 0, 2.9, 600},  // a square under a point
           DesktopRect{0, 0, 600, 2.9},
           DesktopRect{kNaN, 0, 800, 600},
           DesktopRect{0, kNaN, 800, 600},
           DesktopRect{0, 0, kNaN, 600},
           DesktopRect{0, 0, 800, kNaN},
           DesktopRect{kInfinity, 0, 800, 600},
           DesktopRect{-kInfinity, 0, kInfinity, 600},
           DesktopRect{0, 0, kInfinity, 600},
           DesktopRect{0, 0, 800, kInfinity},
           DesktopRect{1e300, 0, 800, 600},
           DesktopRect{0, -1e300, 800, 600},
           DesktopRect{0, 0, 1e300, 600},
           DesktopRect{-1e300, 0, 2e300, 600},
           DesktopRect{1e308, 1e308, 1e308, 1e308},
           DesktopRect{2e6, 0, 800, 600},  // beyond any display
           DesktopRect{-2e6, 0, 800, 600},
           DesktopRect{0, 0, 3e6, 600},
           DesktopRect{1e300, 1e300, -1e300, -1e300},
       }) {
    SCOPED_TRACE(testing::Message() << area.x << "," << area.y << " "
                                    << area.width << "x" << area.height);
    DesktopGrid grid(area);
    ExpectEmpty(grid);
    for (int number = 0; number <= 10; ++number) {
      EXPECT_FALSE(grid.Zoom(number));
    }
    EXPECT_FALSE(grid.Back());
    ExpectEmpty(grid);
  }
}

TEST(DesktopGridTest, CopiesAreIndependent) {
  DesktopGrid grid({0, 0, 900, 900});
  ASSERT_TRUE(grid.Zoom(3));
  DesktopGrid copy = grid;
  EXPECT_EQ(grid.area(), copy.area());
  EXPECT_EQ(1, copy.level());
  ASSERT_TRUE(copy.Zoom(4));
  EXPECT_EQ(2, copy.level());
  EXPECT_EQ(1, grid.level());
  EXPECT_EQ((DesktopRect{600, 0, 300, 300}), grid.area());
  ASSERT_TRUE(copy.Back());
  EXPECT_EQ(grid.area(), copy.area());

  copy = DesktopGrid({0, 0, 0, 0});
  ExpectEmpty(copy);
  grid = copy;
  ExpectEmpty(grid);
}

// ---------------------------------------------------------------------------
// What a click may do
// ---------------------------------------------------------------------------

TEST(DesktopGridTest, ClickInsideTheWindow) {
  const DesktopWindow window = MakeWindow({100, 50, 900, 600});
  const std::optional<DesktopElement> nothing;
  for (ClickKind kind :
       {ClickKind::kClick, ClickKind::kDoubleClick, ClickKind::kRightClick}) {
    EXPECT_EQ(PointRule::kAllowed, RuleForPoint({550, 350}, nothing, window,
                                                AppAccess::kFull, kind));
    // An ordinary element under it.
    EXPECT_EQ(PointRule::kAllowed,
              RuleForPoint({550, 350}, Element(ElementRole::kImage, "Map"),
                           window, AppAccess::kFull, kind));
  }
  // The top left corner is inside; the right and bottom edges are not.
  EXPECT_EQ(PointRule::kAllowed,
            RuleForPoint({100, 50}, nothing, window, AppAccess::kFull,
                         ClickKind::kClick));
  EXPECT_EQ(PointRule::kAllowed,
            RuleForPoint({999.5, 649.5}, nothing, window, AppAccess::kFull,
                         ClickKind::kClick));
  EXPECT_EQ(PointRule::kRefused,
            RuleForPoint({1000, 350}, nothing, window, AppAccess::kFull,
                         ClickKind::kClick));
  EXPECT_EQ(PointRule::kRefused,
            RuleForPoint({550, 650}, nothing, window, AppAccess::kFull,
                         ClickKind::kClick));
}

TEST(DesktopGridTest, NeverOutsideTheWindow) {
  const DesktopWindow window = MakeWindow({100, 50, 900, 600});
  for (const DesktopPoint& point :
       {DesktopPoint{99.9, 300}, DesktopPoint{550, 49.9},
        DesktopPoint{1000.1, 300}, DesktopPoint{550, 700}, DesktopPoint{0, 0},
        DesktopPoint{-550, -350}, DesktopPoint{1e300, 1e300},
        DesktopPoint{-1e300, 300}}) {
    for (ClickKind kind :
         {ClickKind::kClick, ClickKind::kDoubleClick, ClickKind::kRightClick}) {
      EXPECT_EQ(PointRule::kRefused,
                RuleForPoint(point, Element(ElementRole::kButton, "OK"), window,
                             AppAccess::kFull, kind))
          << point.x << "," << point.y;
    }
  }
}

TEST(DesktopGridTest, NeverAtANonFinitePoint) {
  // Even with the window as large as any arrangement of displays.
  const DesktopWindow window = MakeWindow({-1e6, -1e6, 2e6, 2e6});
  ASSERT_EQ(PointRule::kAllowed,
            RuleForPoint({0, 0}, std::nullopt, window, AppAccess::kFull,
                         ClickKind::kClick));
  for (const DesktopPoint& point :
       {DesktopPoint{kNaN, 0}, DesktopPoint{0, kNaN}, DesktopPoint{kNaN, kNaN},
        DesktopPoint{kInfinity, 0}, DesktopPoint{0, -kInfinity},
        DesktopPoint{-kInfinity, -kInfinity}}) {
    EXPECT_EQ(PointRule::kRefused,
              RuleForPoint(point, std::nullopt, window, AppAccess::kFull,
                           ClickKind::kClick));
  }
}

TEST(DesktopGridTest, NeverInAWindowWithoutBounds) {
  // No area, not finite, or reaching past any display (a window's bounds
  // come from the app).
  for (const DesktopRect& bounds :
       {DesktopRect{0, 0, 0, 0}, DesktopRect{0, 0, -800, 600},
        DesktopRect{kNaN, 0, 800, 600}, DesktopRect{0, 0, kInfinity, 600},
        DesktopRect{-kInfinity, -kInfinity, kInfinity, kInfinity},
        DesktopRect{0, 0, 1e308, 1e308},
        DesktopRect{1e308, 1e308, 1e308, 1e308},
        DesktopRect{-1e300, -1e300, 2e300, 2e300},
        DesktopRect{0, 0, 3e6, 600}}) {
    const DesktopWindow window = MakeWindow(bounds);
    EXPECT_EQ(PointRule::kRefused,
              RuleForPoint({10, 10}, std::nullopt, window, AppAccess::kFull,
                           ClickKind::kClick))
        << bounds.x << "," << bounds.y << " " << bounds.width << "x"
        << bounds.height;
  }
}

TEST(DesktopGridTest, NeverInABlockedOrReadOnlyApp) {
  const DesktopWindow window = MakeWindow({0, 0, 800, 600});
  for (AppAccess access : {AppAccess::kBlocked, AppAccess::kReadOnly}) {
    for (ClickKind kind :
         {ClickKind::kClick, ClickKind::kDoubleClick, ClickKind::kRightClick}) {
      EXPECT_EQ(PointRule::kRefused,
                RuleForPoint({400, 300}, std::nullopt, window, access, kind));
      EXPECT_EQ(PointRule::kRefused,
                RuleForPoint({400, 300}, Element(ElementRole::kImage, "Map"),
                             window, access, kind));
      EXPECT_EQ(
          PointRule::kRefused,
          RuleForPoint({400, 300}, Element(ElementRole::kButton, "Delete"),
                       window, access, kind));
    }
  }

  // The app's own access decides, by AccessFor().
  DesktopWindow terminal = MakeWindow({0, 0, 800, 600});
  terminal.app.name = "Terminal";
  terminal.app.bundle_id = "com.apple.Terminal";
  EXPECT_EQ(PointRule::kRefused,
            RuleForPoint({400, 300}, std::nullopt, terminal,
                         AccessFor(terminal.app), ClickKind::kClick));
  DesktopWindow keychain = MakeWindow({0, 0, 800, 600});
  keychain.app.name = "Keychain Access";
  keychain.app.bundle_id = "com.apple.keychainaccess";
  EXPECT_EQ(PointRule::kRefused,
            RuleForPoint({400, 300}, std::nullopt, keychain,
                         AccessFor(keychain.app), ClickKind::kRightClick));
}

TEST(DesktopGridTest, RiskyElementsNeedAYes) {
  const DesktopWindow window = MakeWindow({0, 0, 800, 600});
  for (const char* name :
       {"Send", "Delete", "Empty Trash", "Pay now", "Sign Out", "Don't Save",
        "Enviar", "Eliminar", "Cerrar sesión", "Buy"}) {
    const DesktopElement risky = Element(ElementRole::kButton, name);
    EXPECT_EQ(PointRule::kConfirm,
              RuleForPoint({400, 300}, risky, window, AppAccess::kFull,
                           ClickKind::kClick))
        << name;
    EXPECT_EQ(PointRule::kConfirm,
              RuleForPoint({400, 300}, risky, window, AppAccess::kFull,
                           ClickKind::kDoubleClick))
        << name;
    // A right click only opens its menu.
    EXPECT_EQ(PointRule::kAllowed,
              RuleForPoint({400, 300}, risky, window, AppAccess::kFull,
                           ClickKind::kRightClick))
        << name;
    // Outside the window it is refused all the same.
    EXPECT_EQ(PointRule::kRefused,
              RuleForPoint({900, 300}, risky, window, AppAccess::kFull,
                           ClickKind::kClick))
        << name;
  }
  // A menu item reached by the grid counts as much as a button.
  EXPECT_EQ(PointRule::kConfirm,
            RuleForPoint({400, 300}, Element(ElementRole::kMenuItem, "Delete"),
                         window, AppAccess::kFull, ClickKind::kClick));
}

TEST(DesktopGridTest, AWindowThatCantBeUndone) {
  DesktopWindow window = MakeWindow({0, 0, 800, 600});
  DesktopElement text =
      Element(ElementRole::kStaticText, "This action can't be undone.");
  text.id = 1;
  text.parent = 0;
  text.depth = 1;
  window.elements.push_back(text);
  ASSERT_TRUE(IsWellFormed(window));

  // Any click in it needs a "yes", whatever is (or isn't) under the point.
  EXPECT_EQ(PointRule::kConfirm,
            RuleForPoint({400, 300}, Element(ElementRole::kButton, "OK"),
                         window, AppAccess::kFull, ClickKind::kClick));
  EXPECT_EQ(PointRule::kConfirm,
            RuleForPoint({400, 300}, std::nullopt, window, AppAccess::kFull,
                         ClickKind::kDoubleClick));
  EXPECT_EQ(PointRule::kAllowed,
            RuleForPoint({400, 300}, std::nullopt, window, AppAccess::kFull,
                         ClickKind::kRightClick));
}

// In Chromium-based apps (Chrome, Slack, Teams, Discord) and WebKit a
// label is static text with no name and its text as its value: the hit
// test at a button's label finds that, not the button.
TEST(DesktopGridTest, ALabelIsJudgedByItsText) {
  const DesktopWindow window = MakeWindow({0, 0, 800, 600});
  for (const char* text : {"Send", "Delete", "Eliminar", "Sign Out"}) {
    DesktopElement label = Element(ElementRole::kStaticText, "");
    label.value = text;
    label.bounds = {380, 290, 40, 20};
    EXPECT_EQ(PointRule::kConfirm,
              RuleForPoint({400, 300}, label, window, AppAccess::kFull,
                           ClickKind::kClick))
        << text;
    EXPECT_EQ(PointRule::kConfirm,
              RuleForPoint({400, 300}, label, window, AppAccess::kFull,
                           ClickKind::kDoubleClick))
        << text;
    EXPECT_EQ(PointRule::kAllowed,
              RuleForPoint({400, 300}, label, window, AppAccess::kFull,
                           ClickKind::kRightClick))
        << text;
    // Static text with a name is judged by its text as well.
    label.name = "Toolbar";
    EXPECT_EQ(PointRule::kConfirm,
              RuleForPoint({400, 300}, label, window, AppAccess::kFull,
                           ClickKind::kClick))
        << text;
    // So is anything unnamed.
    DesktopElement other = Element(ElementRole::kOther, "");
    other.value = text;
    EXPECT_EQ(PointRule::kConfirm,
              RuleForPoint({400, 300}, other, window, AppAccess::kFull,
                           ClickKind::kClick))
        << text;
  }
  // An ordinary label, or an ordinary button, is clicked at once.
  DesktopElement reply_label = Element(ElementRole::kStaticText, "");
  reply_label.value = "Reply";
  EXPECT_EQ(PointRule::kAllowed,
            RuleForPoint({400, 300}, reply_label, window, AppAccess::kFull,
                         ClickKind::kClick));
  EXPECT_EQ(PointRule::kAllowed,
            RuleForPoint({400, 300}, Element(ElementRole::kButton, "Reply"),
                         window, AppAccess::kFull, ClickKind::kClick));
  // A field's value is what was typed in it, not what a click does.
  for (ElementRole role : {ElementRole::kTextArea, ElementRole::kTextField,
                           ElementRole::kComboBox}) {
    DesktopElement body = Element(role, "");
    body.value = "Please delete the old files and send me the rest";
    EXPECT_EQ(PointRule::kAllowed,
              RuleForPoint({400, 300}, body, window, AppAccess::kFull,
                           ClickKind::kClick));
  }
  // A named element other than text goes by its name.
  DesktopElement pop_up = Element(ElementRole::kPopUpButton, "Keep mail");
  pop_up.value = "Delete after a week";
  EXPECT_EQ(PointRule::kAllowed,
            RuleForPoint({400, 300}, pop_up, window, AppAccess::kFull,
                         ClickKind::kClick));
}

// ElementAt() gives UnknownElement() when the app couldn't say what is at
// the point (it didn't answer in time, or web content it hosts couldn't be
// tied to the window read): the click asks first.
TEST(DesktopGridTest, WhatTheAppCouldntSayAsksFirst) {
  const DesktopWindow window = MakeWindow({0, 0, 800, 600});
  const DesktopElement unknown = UnknownElement();
  EXPECT_TRUE(IsUnknownElement(unknown));
  EXPECT_EQ(-1, unknown.id);
  EXPECT_EQ(-1, unknown.parent);
  EXPECT_EQ(PointRule::kConfirm,
            RuleForPoint({400, 300}, unknown, window, AppAccess::kFull,
                         ClickKind::kClick));
  EXPECT_EQ(PointRule::kConfirm,
            RuleForPoint({400, 300}, unknown, window, AppAccess::kFull,
                         ClickKind::kDoubleClick));
  // A right click only opens a menu.
  EXPECT_EQ(PointRule::kAllowed,
            RuleForPoint({400, 300}, unknown, window, AppAccess::kFull,
                         ClickKind::kRightClick));
  // Outside the window, or in a read-only app, it is refused all the same.
  EXPECT_EQ(PointRule::kRefused,
            RuleForPoint({900, 300}, unknown, window, AppAccess::kFull,
                         ClickKind::kClick));
  EXPECT_EQ(PointRule::kRefused,
            RuleForPoint({400, 300}, unknown, window, AppAccess::kReadOnly,
                         ClickKind::kClick));
  // Nothing there (the app said so), as over a canvas: unchanged.
  EXPECT_EQ(PointRule::kAllowed,
            RuleForPoint({400, 300}, std::nullopt, window, AppAccess::kFull,
                         ClickKind::kClick));
  // An element that tells anything of itself is not unknown.
  DesktopElement known = UnknownElement();
  known.bounds = {380, 290, 40, 20};
  EXPECT_FALSE(IsUnknownElement(known));
  EXPECT_EQ(PointRule::kAllowed,
            RuleForPoint({400, 300}, known, window, AppAccess::kFull,
                         ClickKind::kClick));
  EXPECT_FALSE(IsUnknownElement(Element(ElementRole::kImage, "")));
  EXPECT_FALSE(IsUnknownElement(Element(ElementRole::kOther, "Map")));
  known = UnknownElement();
  known.value = "3";
  EXPECT_FALSE(IsUnknownElement(known));
  // Read twice, it is the same element (role, name and bounds), so a
  // "yes" to it still holds when the app still can't say.
  const DesktopElement again = UnknownElement();
  EXPECT_EQ(unknown.role, again.role);
  EXPECT_EQ(unknown.name, again.name);
  EXPECT_EQ(unknown.bounds, again.bounds);
}

// ---------------------------------------------------------------------------
// What a click presses
// ---------------------------------------------------------------------------

DesktopElement Part(ElementRole role,
                    std::string name,
                    std::string value,
                    bool can_press,
                    const DesktopRect& bounds) {
  DesktopElement e;
  e.id = 7;
  e.parent = 6;
  e.depth = 9;
  e.role = role;
  e.name = std::move(name);
  e.value = std::move(value);
  e.can_press = can_press;
  e.bounds = bounds;
  return e;
}

TEST(DesktopGridTest, PressedElementIsTheControlAroundTheHit) {
  const DesktopRect label_bounds{390, 295, 30, 12};
  const DesktopRect button_bounds{380, 290, 60, 24};
  const DesktopRect group_bounds{0, 280, 800, 60};

  // Chromium: the label is static text (no name, its text as its value,
  // nothing to press); the button around it holds the name.
  const std::vector<DesktopElement> chromium = {
      Part(ElementRole::kStaticText, "", "Send", false, label_bounds),
      Part(ElementRole::kButton, "Send", "", true, button_bounds)};
  DesktopElement pressed = PressedElement(chromium);
  EXPECT_EQ(ElementRole::kButton, pressed.role);
  EXPECT_EQ("Send", pressed.name);
  EXPECT_EQ(button_bounds, pressed.bounds);
  EXPECT_EQ(-1, pressed.id);
  EXPECT_EQ(-1, pressed.parent);
  EXPECT_EQ(0, pressed.depth);

  // A button with no name of its own takes its label's text.
  std::vector<DesktopElement> unnamed = chromium;
  unnamed[1].name.clear();
  pressed = PressedElement(unnamed);
  EXPECT_EQ(ElementRole::kButton, pressed.role);
  EXPECT_EQ("Send", pressed.name);

  // WebKit: the label can be pressed itself (for the button around it).
  std::vector<DesktopElement> webkit = chromium;
  webkit[0].can_press = true;
  webkit.insert(webkit.begin() + 1,
                Part(ElementRole::kGroup, "", "", false, button_bounds));
  pressed = PressedElement(webkit);
  EXPECT_EQ(ElementRole::kButton, pressed.role);
  EXPECT_EQ("Send", pressed.name);

  // An icon in a named button.
  const std::vector<DesktopElement> icon = {
      Part(ElementRole::kImage, "", "", true, label_bounds),
      Part(ElementRole::kButton, "Delete", "", true, button_bounds),
      Part(ElementRole::kToolbar, "", "", false, group_bounds)};
  pressed = PressedElement(icon);
  EXPECT_EQ(ElementRole::kButton, pressed.role);
  EXPECT_EQ("Delete", pressed.name);

  // A named part that is pressed itself is what is pressed, even inside
  // a link (a "Remove" mark on a card).
  const std::vector<DesktopElement> card = {
      Part(ElementRole::kGroup, "Remove", "", true, label_bounds),
      Part(ElementRole::kLink, "Open the order", "", true, group_bounds)};
  pressed = PressedElement(card);
  EXPECT_EQ(ElementRole::kGroup, pressed.role);
  EXPECT_EQ("Remove", pressed.name);

  // A pressable row with no name of its own takes the nearest name below.
  const std::vector<DesktopElement> row = {
      Part(ElementRole::kStaticText, "", "", false, label_bounds),
      Part(ElementRole::kImage, "Trash", "", false, label_bounds),
      Part(ElementRole::kRow, "", "", true, group_bounds)};
  pressed = PressedElement(row);
  EXPECT_EQ(ElementRole::kRow, pressed.role);
  EXPECT_EQ("Trash", pressed.name);

  // Nothing pressable: the hit itself, as it was read.
  const std::vector<DesktopElement> canvas = {
      Part(ElementRole::kImage, "", "", false, group_bounds),
      Part(ElementRole::kScrollArea, "", "", false, group_bounds),
      Part(ElementRole::kWindow, "Photo.png", "", false, group_bounds)};
  pressed = PressedElement(canvas);
  EXPECT_EQ(ElementRole::kImage, pressed.role);
  EXPECT_EQ("", pressed.name);
  EXPECT_EQ(group_bounds, pressed.bounds);

  // A field's text isn't a control's name.
  const std::vector<DesktopElement> field = {
      Part(ElementRole::kTextField, "", "delete me", false, label_bounds),
      Part(ElementRole::kButton, "", "", true, button_bounds)};
  pressed = PressedElement(field);
  EXPECT_EQ(ElementRole::kButton, pressed.role);
  EXPECT_EQ("", pressed.name);

  // Nothing read: unknown.
  EXPECT_TRUE(IsUnknownElement(PressedElement({})));
}

TEST(DesktopGridTest, ALabelInAButtonAsksAsTheButtonDoes) {
  const DesktopWindow window = MakeWindow({0, 0, 800, 600});
  for (const char* text : {"Send", "Delete"}) {
    // Chromium's label, then the button around it with no name of its own.
    const std::vector<DesktopElement> chain = {
        Part(ElementRole::kStaticText, "", text, false, {390, 295, 30, 12}),
        Part(ElementRole::kButton, "", "", true, {380, 290, 60, 24})};
    const DesktopElement pressed = PressedElement(chain);
    EXPECT_EQ(PointRule::kConfirm,
              RuleForPoint({400, 300}, pressed, window, AppAccess::kFull,
                           ClickKind::kClick))
        << text;
    // Choosing it by name asks too.
    EXPECT_TRUE(NeedsConfirmation(pressed, window)) << text;
  }
  const std::vector<DesktopElement> reply = {
      Part(ElementRole::kStaticText, "", "Reply", false, {390, 295, 30, 12}),
      Part(ElementRole::kButton, "Reply", "", true, {380, 290, 60, 24})};
  EXPECT_EQ(PointRule::kAllowed,
            RuleForPoint({400, 300}, PressedElement(reply), window,
                         AppAccess::kFull, ClickKind::kClick));
}

TEST(DesktopGridTest, TheGridsTargetIsAlwaysInsideItsWindow) {
  for (const DesktopRect& bounds :
       {DesktopRect{0, 25, 1440, 875}, DesktopRect{-1920.3, -0.7, 1919.9, 1080},
        DesktopRect{5.001, 5.001, 3, 3}, DesktopRect{0, 0, 100000, 7},
        DesktopRect{1048000, 1048000, 500, 500}}) {
    SCOPED_TRACE(testing::Message() << bounds.x << "," << bounds.y << " "
                                    << bounds.width << "x" << bounds.height);
    const DesktopWindow window = MakeWindow(bounds);
    // Every path of numbers, three levels deep.
    for (int first = 1; first <= 9; ++first) {
      for (int second = 1; second <= 9; ++second) {
        for (int third = 1; third <= 9; ++third) {
          DesktopGrid grid(bounds);
          for (int number : {first, second, third}) {
            const DesktopPoint target = grid.Target();
            ASSERT_EQ(PointRule::kAllowed,
                      RuleForPoint(target, std::nullopt, window,
                                   AppAccess::kFull, ClickKind::kClick))
                << target.x << "," << target.y << " level " << grid.level();
            grid.Zoom(number);
          }
          ASSERT_EQ(PointRule::kAllowed,
                    RuleForPoint(grid.Target(), std::nullopt, window,
                                 AppAccess::kFull, ClickKind::kDoubleClick));
        }
      }
    }
  }
}

TEST(DesktopGridTest, AnEmptyGridClicksNothing) {
  const DesktopWindow window = MakeWindow({0, 0, 800, 600});
  DesktopGrid grid({0, 0, 0, 0});
  for (ClickKind kind :
       {ClickKind::kClick, ClickKind::kDoubleClick, ClickKind::kRightClick}) {
    EXPECT_EQ(PointRule::kRefused,
              RuleForPoint(grid.Target(), std::nullopt, window,
                           AppAccess::kFull, kind));
  }
}

}  // namespace
}  // namespace desktop
}  // namespace molt_ai
