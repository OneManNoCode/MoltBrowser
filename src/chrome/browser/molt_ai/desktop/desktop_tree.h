// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// Another app's window as desktop control reads it
// (docs/design/DESKTOP_CONTROL.md §4.2): its elements from the operating
// system's accessibility tree (macOS: AXUIElement), flattened in tree
// order.
//
// Everything here comes from another program: names, values, titles and
// bounds are untrusted (a document, an email or a button can carry
// instructions or be built to confuse). They are only compared, numbered,
// spoken as page text and shown; never taken as a command. The backend
// that fills a window caps it (kMaxDesktopElements, kMaxDesktopDepth,
// kMaxElementTextBytes); IsWellFormed() checks the rest, and a window that
// fails it is not acted on.
//
// Std-only, so molt_ai_unittests and molt_desktop_tree_fuzzer build the
// same code.

#ifndef CHROME_BROWSER_MOLT_AI_DESKTOP_DESKTOP_TREE_H_
#define CHROME_BROWSER_MOLT_AI_DESKTOP_DESKTOP_TREE_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace molt_ai {
namespace desktop {

// What a backend reads of one window, at most.
inline constexpr size_t kMaxDesktopElements = 4000;
inline constexpr int kMaxDesktopDepth = 40;
// An element's name or value, and the window's title and app name.
inline constexpr size_t kMaxElementTextBytes = 400;

// Screen coordinates in points (DIPs): the origin at the top left of the
// main display, y downwards. macOS's accessibility API and Chromium's
// screen coordinates on macOS share them.
struct DesktopRect {
  double x = 0;
  double y = 0;
  double width = 0;
  double height = 0;

  bool empty() const { return !(width > 0) || !(height > 0); }
  double right() const { return x + width; }
  double bottom() const { return y + height; }
  // The overlap with |other| (empty when none).
  DesktopRect Intersect(const DesktopRect& other) const;

  friend bool operator==(const DesktopRect&, const DesktopRect&) = default;
};

enum class ElementRole : uint8_t {
  kOther = 0,
  kButton,
  kMenuItem,
  kMenuButton,
  kPopUpButton,
  kCheckBox,
  kRadioButton,
  kTextField,  // one line
  kTextArea,   // several lines
  kComboBox,
  kLink,
  kTab,
  kSlider,
  kRow,
  kCell,
  kStaticText,
  kImage,
  kGroup,
  kScrollArea,
  kToolbar,
  kWindow,
  kSheet,
  kDialog,
};
inline constexpr ElementRole kLastElementRole = ElementRole::kDialog;

struct DesktopElement {
  DesktopElement();
  ~DesktopElement();
  DesktopElement(const DesktopElement&);
  DesktopElement& operator=(const DesktopElement&);
  DesktopElement(DesktopElement&&);
  DesktopElement& operator=(DesktopElement&&);

  // Its index in DesktopWindow::elements.
  int id = 0;
  // Its parent's id; -1 for the window's root.
  int parent = -1;
  int depth = 0;
  ElementRole role = ElementRole::kOther;
  // The accessible name: its title, else its description or label.
  // Untrusted.
  std::string name;
  // Its value (a field's text, a checkbox's state as "0" or "1").
  // Untrusted. Never filled for a secure field.
  std::string value;
  DesktopRect bounds;
  bool enabled = true;
  bool focused = false;
  // A password field (macOS: the AXSecureTextField subrole).
  bool secure = false;
  // It has a press action (macOS: AXPress or AXConfirm).
  bool can_press = false;
};

struct DesktopApp {
  DesktopApp();
  ~DesktopApp();
  DesktopApp(const DesktopApp&);
  DesktopApp& operator=(const DesktopApp&);
  DesktopApp(DesktopApp&&);
  DesktopApp& operator=(DesktopApp&&);

  // As the system shows it ("Notes", "Microsoft Excel"). Untrusted: any
  // app names itself.
  std::string name;
  // "com.apple.Notes"; empty when it has none. Untrusted too, though the
  // system checks signed apps' identifiers.
  std::string bundle_id;
  int pid = 0;
  // MoltBrowser itself.
  bool is_browser = false;

  friend bool operator==(const DesktopApp&, const DesktopApp&) = default;
};

struct DesktopWindow {
  DesktopWindow();
  ~DesktopWindow();
  DesktopWindow(const DesktopWindow&);
  DesktopWindow& operator=(const DesktopWindow&);
  DesktopWindow(DesktopWindow&&);
  DesktopWindow& operator=(DesktopWindow&&);

  // The backend's id for this reading: actions name an element by it and
  // the element's id, and the backend refuses a stale one.
  uint64_t snapshot_id = 0;
  DesktopApp app;
  // Untrusted.
  std::string title;
  DesktopRect bounds;
  // In tree order: a parent before its children.
  std::vector<DesktopElement> elements;
  // More elements than kMaxDesktopElements, or deeper than
  // kMaxDesktopDepth, or the time budget ran out: the rest weren't read.
  bool truncated = false;
  // The focused element's id, -1 for none.
  int focused = -1;
};

// Ids are indices; each parent comes before its child and is in range;
// depths follow the parents and stay within kMaxDesktopDepth; at most
// kMaxDesktopElements; texts within kMaxElementTextBytes; |focused| is -1
// or an element; bounds are finite. A window from the backend is checked
// before it is used.
bool IsWellFormed(const DesktopWindow& window);

// The role as a word for speech ("button", "text field"), English; empty
// for roles that aren't named (kOther, kGroup, ...).
std::string_view RoleWord(ElementRole role);

}  // namespace desktop
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_DESKTOP_DESKTOP_TREE_H_
