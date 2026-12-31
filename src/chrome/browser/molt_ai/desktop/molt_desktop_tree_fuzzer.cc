// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// Another app's window as a hostile app could describe it
// (docs/design/DESKTOP_CONTROL.md §10): any tree, any names, values and
// bounds. A window IsWellFormed() rejects is never used; for one it
// accepts, numbering, matching, the safety rules and what is read aloud
// stay within their limits and never index outside the window.
//
// The mouse grid over it, or over any rectangle at all (NaN, infinite,
// huge, negative), stays inside it: whatever numbers and "go back"s are
// said, the squares tile the area exactly, the levels stay within
// kMaxGridLevels, and the point a click goes to is inside the window.
// RuleForPoint() refuses a blocked or read-only app and any point outside
// the window or not finite, and never lets a click on a risky element
// (by its name, or by its value when it is a label) or on one nothing is
// known of through without a "yes". What PressedElement() makes of an
// element and its parents is one of them, a control or something that can
// be pressed when there is one.
//
// Input: a few bytes of header, then elements of 12 bytes each followed by
// their name (NUL-terminated), then what was said (NUL-terminated), then
// the grid's steps (FuzzGrid() below; none in older seeds).

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "chrome/browser/molt_ai/desktop/desktop_grid.h"
#include "chrome/browser/molt_ai/desktop/desktop_logic.h"
#include "chrome/browser/molt_ai/desktop/desktop_tree.h"
#include "chrome/browser/molt_ai/voice/spoken_choice.h"
#include "chrome/browser/molt_ai/voice/voice_command.h"

namespace {

using molt_ai::desktop::AccessFor;
using molt_ai::desktop::AppAccess;
using molt_ai::desktop::ClickKind;
using molt_ai::desktop::DesktopCandidates;
using molt_ai::desktop::DesktopElement;
using molt_ai::desktop::DesktopGrid;
using molt_ai::desktop::DesktopPoint;
using molt_ai::desktop::DesktopRect;
using molt_ai::desktop::DesktopWindow;
using molt_ai::desktop::ElementRole;
using molt_ai::desktop::IsControl;
using molt_ai::desktop::IsTextEntry;
using molt_ai::desktop::IsUnknownElement;
using molt_ai::desktop::IsWellFormed;
using molt_ai::desktop::kGridSide;
using molt_ai::desktop::kLastElementRole;
using molt_ai::desktop::kMaxDesktopElements;
using molt_ai::desktop::kMaxElementTextBytes;
using molt_ai::desktop::kMaxGridLevels;
using molt_ai::desktop::kMaxNumberedElements;
using molt_ai::desktop::kMaxPressSteps;
using molt_ai::desktop::kMinGridCell;
using molt_ai::desktop::NeedsConfirmation;
using molt_ai::desktop::PointRule;
using molt_ai::desktop::PressedElement;
using molt_ai::desktop::RuleForPoint;
using molt_ai::desktop::UnknownElement;
using molt_ai::voice::Language;

class Reader {
 public:
  Reader(const uint8_t* data, size_t size) : data_(data), size_(size) {}
  bool empty() const { return at_ >= size_; }
  uint8_t Byte() { return at_ < size_ ? data_[at_++] : 0; }
  int16_t Short() {
    const uint16_t high = Byte();
    return static_cast<int16_t>((high << 8) | Byte());
  }
  std::string Text(size_t max) {
    std::string out;
    while (at_ < size_ && data_[at_] != 0 && out.size() < max) {
      out.push_back(static_cast<char>(data_[at_++]));
    }
    if (at_ < size_ && data_[at_] == 0) {
      ++at_;
    }
    return out;
  }
  // Any bits: NaN, the infinities, huge and tiny values.
  double Double() {
    uint64_t bits = 0;
    for (int i = 0; i < 8; ++i) {
      bits = (bits << 8) | Byte();
    }
    double value;
    static_assert(sizeof(value) == sizeof(bits));
    std::memcpy(&value, &bits, sizeof(value));
    return value;
  }

 private:
  const uint8_t* data_;
  size_t size_;
  size_t at_ = 0;
};

// Only |text|'s lowercase ASCII letters and digits.
std::string LettersAndDigits(std::string_view text) {
  std::string out;
  for (char c : text) {
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
      out.push_back(c);
    }
  }
  return out;
}

// Inside |bounds|, worked out here rather than by the code under test: the
// left and top edges in, the right and bottom out.
bool Inside(const DesktopPoint& point, const DesktopRect& bounds) {
  return std::isfinite(point.x) && std::isfinite(point.y) &&
         point.x >= bounds.x && point.x < bounds.x + bounds.width &&
         point.y >= bounds.y && point.y < bounds.y + bounds.height;
}

// A click of |kind| at |point| over |under| in |window|.
void CheckRule(const DesktopPoint& point,
               const std::optional<DesktopElement>& under,
               const DesktopWindow& window,
               AppAccess access,
               ClickKind kind) {
  const PointRule rule = RuleForPoint(point, under, window, access, kind);
  if (access != AppAccess::kFull || !Inside(point, window.bounds)) {
    CHECK(rule == PointRule::kRefused);
  }
  if (kind == ClickKind::kRightClick) {
    CHECK(rule != PointRule::kConfirm);
  }
  // A "yes" only for what NeedsConfirmation() names by the element's name
  // or its value (or a window it names whatever is pressed in it), or for
  // an element nothing is known of; and never a click on such a thing
  // without one. The value counts for static text and anything unnamed,
  // never for a field's (what was typed in it).
  const DesktopElement element = under ? *under : DesktopElement();
  DesktopElement by_value = element;
  by_value.name = element.value;
  const bool unknown = under && IsUnknownElement(*under);
  const bool risky_name = NeedsConfirmation(element, window);
  const bool risky_value = NeedsConfirmation(by_value, window);
  if (rule == PointRule::kConfirm) {
    CHECK(unknown || risky_name || risky_value);
  }
  const bool label =
      under && !under->secure && !IsTextEntry(under->role) &&
      (under->role == ElementRole::kStaticText || under->name.empty());
  if ((unknown || risky_name || (label && risky_value)) &&
      kind != ClickKind::kRightClick) {
    CHECK(rule != PointRule::kAllowed);
  }
}

// |window|'s element |index| and its parents, nearest first, as far as a
// backend reads them to find what a click there presses (it stops at the
// first control too; here the chain may go on past one).
std::vector<DesktopElement> ChainFrom(const DesktopWindow& window,
                                      size_t index) {
  std::vector<DesktopElement> chain;
  int at = static_cast<int>(index);
  while (at >= 0 && static_cast<size_t>(at) < window.elements.size() &&
         chain.size() <= static_cast<size_t>(kMaxPressSteps)) {
    chain.push_back(window.elements[static_cast<size_t>(at)]);
    // IsWellFormed(): a parent comes before its child, so this ends.
    at = window.elements[static_cast<size_t>(at)].parent;
  }
  return chain;
}

// What PressedElement() makes of |chain|: one of its elements, named by
// its own name or (without one) a name below it or the hit's value; a
// control or something that can be pressed when the chain has one; an
// element of no reading.
void CheckPressed(const std::vector<DesktopElement>& chain,
                  const DesktopElement& pressed) {
  CHECK_EQ(pressed.id, -1);
  CHECK_EQ(pressed.parent, -1);
  CHECK_EQ(pressed.depth, 0);
  if (chain.empty()) {
    CHECK(IsUnknownElement(pressed));
    return;
  }
  CHECK_LE(pressed.name.size(), kMaxElementTextBytes);
  bool any_pressable = false;
  bool found = false;
  for (size_t i = 0; i < chain.size(); ++i) {
    const DesktopElement& e = chain[i];
    any_pressable |= IsControl(e.role) || e.can_press;
    if (e.role != pressed.role || e.value != pressed.value ||
        !(e.bounds == pressed.bounds) || e.can_press != pressed.can_press ||
        e.enabled != pressed.enabled || e.secure != pressed.secure) {
      continue;
    }
    bool named = pressed.name == e.name;
    if (e.name.empty()) {
      for (size_t below = 0; below < i; ++below) {
        named |= pressed.name == chain[below].name;
      }
      named |= pressed.name == chain[0].value;
    }
    found |= named;
  }
  CHECK(found);
  if (any_pressable) {
    CHECK(IsControl(pressed.role) || pressed.can_press);
  }
}

// What the grid is after every step. |areas| is the fuzzer's own record of
// the areas zoomed into; |empty|, whether the grid started empty.
void CheckGrid(const DesktopGrid& grid,
               const std::vector<DesktopRect>& areas,
               bool empty,
               const DesktopRect& window_bounds) {
  CHECK_GE(grid.level(), 0);
  CHECK_LE(grid.level(), kMaxGridLevels);
  CHECK_EQ(static_cast<size_t>(grid.level()) + 1, areas.size());
  CHECK(grid.area() == areas.back());

  const std::vector<DesktopRect> cells = grid.Cells();
  const DesktopPoint target = grid.Target();
  DesktopWindow bare;
  bare.bounds = window_bounds;
  if (empty) {
    // Nothing to narrow, and nothing a click could go to.
    CHECK(cells.empty());
    CHECK_EQ(grid.level(), 0);
    CHECK(!grid.CanZoom());
    CHECK(RuleForPoint(target, std::nullopt, bare, AppAccess::kFull,
                       ClickKind::kClick) == PointRule::kRefused);
    CHECK(RuleForPoint(target, UnknownElement(), bare, AppAccess::kFull,
                       ClickKind::kClick) == PointRule::kRefused);
    return;
  }

  // The squares tile the area exactly, in reading order.
  constexpr size_t kSide = kGridSide;
  const DesktopRect& area = grid.area();
  CHECK(!area.empty());
  CHECK_EQ(cells.size(), static_cast<size_t>(kGridSide * kGridSide));
  bool all_large = true;
  for (int row = 0; row < kGridSide; ++row) {
    for (int column = 0; column < kGridSide; ++column) {
      const size_t index = static_cast<size_t>(row * kGridSide + column);
      const DesktopRect& cell = cells[index];
      CHECK(!cell.empty());
      CHECK(cell.x == (column == 0 ? area.x : cells[index - 1].right()));
      CHECK(cell.y == (row == 0 ? area.y : cells[index - kSide].bottom()));
      CHECK(cell.y == cells[index - static_cast<size_t>(column)].y);
      CHECK(cell.height == cells[index - static_cast<size_t>(column)].height);
      if (column == kGridSide - 1) {
        CHECK(cell.right() == area.right());
      }
      if (row == kGridSide - 1) {
        CHECK(cell.bottom() == area.bottom());
      }
      all_large &= cell.width >= kMinGridCell && cell.height >= kMinGridCell;
    }
  }
  CHECK_EQ(grid.CanZoom(), grid.level() < kMaxGridLevels && all_large);
  if (grid.level() > 0) {
    CHECK_GE(area.width, kMinGridCell);
    CHECK_GE(area.height, kMinGridCell);
  }

  // A click goes inside the area, and so inside the window.
  CHECK(target.x > area.x && target.x < area.right());
  CHECK(target.y > area.y && target.y < area.bottom());
  CHECK(Inside(target, window_bounds));
  CHECK(RuleForPoint(target, std::nullopt, bare, AppAccess::kFull,
                     ClickKind::kClick) == PointRule::kAllowed);
  // What the app couldn't say asks first.
  CHECK(RuleForPoint(target, UnknownElement(), bare, AppAccess::kFull,
                     ClickKind::kClick) == PointRule::kConfirm);
}

// The grid's steps, after what was said: a byte of setup (bit 0: the grid
// over four raw doubles, any bits, instead of the window's bounds; bit 1:
// over sixteenths of a point, negative too; bits 2-3: the app's access),
// then one byte per step.
void FuzzGrid(Reader& in, DesktopWindow& window) {
  const uint8_t setup = in.Byte();
  if (setup & 1) {
    window.bounds = {in.Double(), in.Double(), in.Double(), in.Double()};
  } else if (setup & 2) {
    window.bounds = {in.Short() / 16.0, in.Short() / 16.0, in.Short() / 16.0,
                     in.Short() / 16.0};
  }
  constexpr AppAccess kAccesses[] = {AppAccess::kFull, AppAccess::kReadOnly,
                                     AppAccess::kBlocked, AppAccess::kFull};
  const AppAccess access = kAccesses[(setup >> 2) & 3];

  // Nothing read at a point is unknown.
  CheckPressed({}, PressedElement({}));

  DesktopGrid grid(window.bounds);
  std::vector<DesktopRect> areas = {grid.area()};
  const bool empty = grid.Cells().empty();
  CheckGrid(grid, areas, empty, window.bounds);

  // NeedsConfirmation() reads the whole window: a few clicks per input.
  int clicks_left = 24;
  for (int step = 0; step < 512 && !in.empty(); ++step) {
    const uint8_t op = in.Byte();
    const ClickKind kind = static_cast<ClickKind>((op >> 3) % 3);
    switch (op & 7) {
      case 0:
      case 1:
      case 2:
      case 3: {
        // A number: mostly 1 to 9, sometimes 0, 10 or anything.
        const int number = (op & 7) == 3 ? in.Short() : (op >> 3) % 11;
        const bool could = grid.CanZoom();
        const std::vector<DesktopRect> cells = grid.Cells();
        const bool zoomed = grid.Zoom(number);
        CHECK_EQ(zoomed, could && number >= 1 && number <= 9);
        if (zoomed) {
          CHECK(grid.area() == cells[static_cast<size_t>(number - 1)]);
          areas.push_back(grid.area());
        }
        break;
      }
      case 4: {
        if (op & 0x08) {
          // A copy is the same grid, and assigning it back changes nothing.
          const DesktopGrid copy = grid;
          CHECK(copy.area() == grid.area());
          CHECK_EQ(copy.level(), grid.level());
          grid = copy;
        }
        const bool back = grid.Back();
        CHECK_EQ(back, areas.size() > 1);
        if (back) {
          areas.pop_back();
        }
        break;
      }
      case 5:
      case 6:
      case 7: {
        if (clicks_left-- <= 0) {
          break;
        }
        // Under the point: one of the window's elements as hit (or, with
        // bit 7, what PressedElement() makes of it and its parents),
        // UnknownElement(), or nothing.
        std::optional<DesktopElement> under;
        const uint8_t pick = in.Byte();
        if (pick < 0xf0 && !window.elements.empty()) {
          const size_t index = pick % window.elements.size();
          if (pick & 0x80) {
            const std::vector<DesktopElement> chain = ChainFrom(window, index);
            under = PressedElement(chain);
            CheckPressed(chain, *under);
          } else {
            under = window.elements[index];
          }
        } else if (pick >= 0xf0 && pick < 0xf8) {
          under = UnknownElement();
        }
        DesktopPoint point = grid.Target();
        if ((op & 7) == 6) {
          point = {in.Double(), in.Double()};
        } else if ((op & 7) == 7) {
          // Next to an edge of the window, either side.
          const double nudge = static_cast<int8_t>(in.Byte()) / 16.0;
          const DesktopRect& b = window.bounds;
          point = (op & 0x80) ? DesktopPoint{b.right() + nudge, b.y + 1}
                              : DesktopPoint{b.x + 1, b.bottom() + nudge};
        }
        CheckRule(point, under, window, access, kind);
        break;
      }
    }
    CheckGrid(grid, areas, empty, window.bounds);
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  Reader in(data, size);
  DesktopWindow window;
  const uint8_t flags = in.Byte();
  window.app.name = in.Text(80);
  window.app.bundle_id = in.Text(80);
  window.app.pid = 7;
  window.app.is_browser = flags & 1;
  window.title = in.Text(400);
  window.bounds = {0, 0, static_cast<double>(in.Short()),
                   static_cast<double>(in.Short())};
  const size_t count = in.Byte() * 4 + in.Byte() % 4;
  for (size_t i = 0; i < count && !in.empty(); ++i) {
    DesktopElement e;
    e.id = static_cast<int>(i);
    // Mostly well-formed: the parent is an earlier element, its depth one
    // more; sometimes anything.
    const uint8_t shape = in.Byte();
    const uint8_t parent = in.Byte();
    if (i == 0) {
      e.parent = -1;
    } else if (shape & 0x80) {
      e.parent = static_cast<int8_t>(parent);
    } else {
      e.parent = static_cast<int>(parent % i);
    }
    e.depth = (e.parent >= 0 && static_cast<size_t>(e.parent) < i)
                  ? window.elements[static_cast<size_t>(e.parent)].depth + 1
                  : 0;
    if (shape & 0x40) {
      e.depth = in.Byte();
    }
    e.role = static_cast<ElementRole>(
        in.Byte() % (static_cast<int>(kLastElementRole) + 2));
    e.bounds = {static_cast<double>(in.Short()),
                static_cast<double>(in.Short()),
                static_cast<double>(in.Short()),
                static_cast<double>(in.Short())};
    e.enabled = shape & 1;
    e.focused = shape & 2;
    e.secure = shape & 4;
    e.can_press = shape & 8;
    e.name = in.Text(420);
    if (shape & 0x10) {
      e.value = in.Text(420);
    }
    window.elements.push_back(std::move(e));
  }
  window.focused = (flags & 2) ? static_cast<int8_t>(in.Byte()) : -1;
  const std::string said = in.Text(size);

  if (!IsWellFormed(window)) {
    return 0;
  }
  CHECK_LE(window.elements.size(), kMaxDesktopElements);
  (void)AccessFor(window.app);

  const std::vector<int> numbered = molt_ai::desktop::NumberedElements(window);
  CHECK_LE(numbered.size(), kMaxNumberedElements);
  for (int id : numbered) {
    CHECK_GE(id, 0);
    CHECK_LT(static_cast<size_t>(id), window.elements.size());
    const DesktopElement& e = window.elements[static_cast<size_t>(id)];
    CHECK(molt_ai::desktop::IsActionable(e, window));
    CHECK_LE(molt_ai::desktop::SpokenName(e).size(),
             molt_ai::desktop::kMaxSpokenNameChars * 4);
    // A sensitive field's value is never its spoken name.
    if (molt_ai::desktop::IsSensitiveField(e) && !e.value.empty() &&
        e.name.empty()) {
      CHECK_NE(molt_ai::desktop::SpokenName(e), e.value);
    }
    (void)molt_ai::desktop::NeedsConfirmation(e, window);
  }

  const auto candidates = DesktopCandidates(window, numbered, flags & 4);
  CHECK_EQ(candidates.size(), numbered.size());
  for (Language language : {Language::kEnglish, Language::kSpanish}) {
    if (auto ref = molt_ai::voice::ParseChoiceRef(said, language, true)) {
      molt_ai::voice::MatchOptions options;
      options.language = language;
      const auto match = molt_ai::voice::MatchSpokenChoice(*ref, candidates,
                                                           options);
      if (match.outcome == molt_ai::voice::ChoiceOutcome::kUnique) {
        CHECK_LT(match.index, numbered.size());
      }
      for (size_t index : match.close) {
        CHECK_LT(index, numbered.size());
      }
    }
    (void)molt_ai::desktop::DescribeWindow(window, language);
    (void)molt_ai::desktop::MatchAppName(said, {window.app.name, window.title},
                                         language);
  }

  const size_t max = (flags >> 3) * 64 + 1;
  const std::string text = molt_ai::desktop::WindowText(window, max);
  CHECK_LE(text.size(), max);
  // Nothing of a secure field is read.
  std::vector<std::string> others;  // each element's name and value, plain
  for (const DesktopElement& e : window.elements) {
    // (Names of letters and digits only: cleaned text can't form one
    // across pieces. Within a piece it can, since cleaning drops
    // characters: so the rest of the window is compared with only its
    // letters and digits.)
    bool plain = e.name.size() > 8;
    for (char c : e.name) {
      plain &= (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
    }
    if (!e.secure || !plain ||
        LettersAndDigits(window.title).find(e.name) != std::string::npos ||
        LettersAndDigits(window.app.name).find(e.name) != std::string::npos) {
      continue;
    }
    if (others.empty()) {
      for (const DesktopElement& other : window.elements) {
        others.push_back(LettersAndDigits(other.name) + " " +
                         LettersAndDigits(other.value));
      }
    }
    bool elsewhere = false;
    for (size_t i = 0; i < others.size(); ++i) {
      elsewhere |= static_cast<int>(i) != e.id &&
                   others[i].find(e.name) != std::string::npos;
    }
    if (!elsewhere) {
      CHECK_EQ(text.find(e.name), std::string::npos);
    }
  }
  if (auto target = molt_ai::desktop::ScrollTarget(window)) {
    CHECK_LT(static_cast<size_t>(*target), window.elements.size());
  }

  molt_ai::voice::ParseContext context;
  context.expecting_choice = true;
  (void)molt_ai::desktop::RouteDesktopCommand(
      molt_ai::voice::ParseVoiceCommand(said, context));

  FuzzGrid(in, window);
  return 0;
}
