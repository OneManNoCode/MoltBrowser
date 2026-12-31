// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/desktop/desktop_logic.h"

#include <string>
#include <vector>

#include "chrome/browser/molt_ai/voice/spoken_choice.h"
#include "chrome/browser/molt_ai/voice/voice_command.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace molt_ai {
namespace desktop {
namespace {

using voice::ChoiceOutcome;
using voice::Language;
using voice::VoiceCommandKind;

class WindowBuilder {
 public:
  WindowBuilder() {
    window_.snapshot_id = 7;
    window_.app.name = "Notes";
    window_.app.bundle_id = "com.apple.Notes";
    window_.app.pid = 42;
    window_.title = "Shopping";
    window_.bounds = {0, 0, 800, 600};
    DesktopElement root;
    root.role = ElementRole::kWindow;
    root.bounds = window_.bounds;
    window_.elements.push_back(root);
  }

  DesktopElement& Add(ElementRole role,
                      std::string name,
                      DesktopRect bounds,
                      int parent = 0) {
    DesktopElement e;
    e.id = static_cast<int>(window_.elements.size());
    e.parent = parent;
    e.depth = window_.elements[static_cast<size_t>(parent)].depth + 1;
    e.role = role;
    e.name = std::move(name);
    e.bounds = bounds;
    e.can_press = role == ElementRole::kButton;
    window_.elements.push_back(std::move(e));
    return window_.elements.back();
  }

  DesktopWindow& window() { return window_; }

 private:
  DesktopWindow window_;
};

TEST(DesktopTreeTest, WellFormed) {
  WindowBuilder b;
  b.Add(ElementRole::kButton, "New Note", {10, 10, 40, 20});
  EXPECT_TRUE(IsWellFormed(b.window()));

  DesktopWindow bad = b.window();
  bad.elements[1].parent = 1;  // its own parent
  EXPECT_FALSE(IsWellFormed(bad));

  bad = b.window();
  bad.elements[1].depth = 5;
  EXPECT_FALSE(IsWellFormed(bad));

  bad = b.window();
  bad.focused = 9;
  EXPECT_FALSE(IsWellFormed(bad));

  bad = b.window();
  bad.elements[1].name.assign(kMaxElementTextBytes + 1, 'a');
  EXPECT_FALSE(IsWellFormed(bad));

  bad = b.window();
  bad.elements[1].secure = true;
  bad.elements[1].value = "hunter2";  // a backend never reads a secure value
  EXPECT_FALSE(IsWellFormed(bad));

  bad = b.window();
  bad.elements[1].bounds.x = 1.0 / 0.0;
  EXPECT_FALSE(IsWellFormed(bad));
}

TEST(DesktopTreeTest, Intersect) {
  const DesktopRect a{0, 0, 100, 100};
  EXPECT_EQ((DesktopRect{50, 50, 50, 50}), a.Intersect({50, 50, 200, 200}));
  EXPECT_TRUE(a.Intersect({200, 200, 10, 10}).empty());
}

TEST(DesktopLogicTest, AppAccess) {
  DesktopApp app;
  app.name = "Notes";
  app.bundle_id = "com.apple.Notes";
  EXPECT_EQ(AppAccess::kFull, AccessFor(app));

  app.name = "Terminal";
  app.bundle_id = "com.apple.Terminal";
  EXPECT_EQ(AppAccess::kReadOnly, AccessFor(app));

  for (const char* id :
       {"com.apple.keychainaccess", "com.apple.SecurityAgent",
        "com.apple.systempreferences", "com.bitwarden.desktop"}) {
    app.name = "Something";
    app.bundle_id = id;
    EXPECT_EQ(AppAccess::kBlocked, AccessFor(app)) << id;
  }

  // Any app calling itself a password manager, and any keychain.
  app.bundle_id = "com.example.vault";
  app.name = "Super Password Vault";
  EXPECT_EQ(AppAccess::kBlocked, AccessFor(app));
  app.name = "Vault";
  app.bundle_id = "com.example.passwords.mac";
  EXPECT_EQ(AppAccess::kBlocked, AccessFor(app));

  // The browser's own windows never go through the desktop path.
  app = DesktopApp();
  app.name = "MoltBrowser";
  app.is_browser = true;
  EXPECT_EQ(AppAccess::kBlocked, AccessFor(app));
}

TEST(DesktopLogicTest, MatchAppName) {
  const std::vector<std::string> apps = {"Notes", "Calculator",
                                         "Microsoft Excel", "Mail",
                                         "Microsoft Word"};
  EXPECT_EQ(0u, MatchAppName("notes", apps, Language::kEnglish));
  EXPECT_EQ(0u, MatchAppName("the Notes app", apps, Language::kEnglish));
  EXPECT_EQ(2u, MatchAppName("excel", apps, Language::kEnglish));
  EXPECT_EQ(1u, MatchAppName("calculator", apps, Language::kEnglish));
  // By sound: "calculater".
  EXPECT_EQ(1u, MatchAppName("calculater", apps, Language::kEnglish));
  // "Microsoft" names two apps.
  EXPECT_FALSE(MatchAppName("microsoft", apps, Language::kEnglish));
  EXPECT_FALSE(MatchAppName("photoshop", apps, Language::kEnglish));
  EXPECT_FALSE(MatchAppName("", apps, Language::kEnglish));
  EXPECT_FALSE(MatchAppName("the browser", apps, Language::kEnglish));
}

TEST(DesktopLogicTest, NamesTheBrowser) {
  EXPECT_TRUE(NamesTheBrowser("the browser", Language::kEnglish));
  EXPECT_TRUE(NamesTheBrowser("MoltBrowser", Language::kEnglish));
  EXPECT_TRUE(NamesTheBrowser("navegador", Language::kSpanish));
  EXPECT_FALSE(NamesTheBrowser("Safari", Language::kEnglish));
}

TEST(DesktopLogicTest, SensitiveFields) {
  DesktopElement field;
  field.role = ElementRole::kTextField;
  field.name = "Email";
  EXPECT_FALSE(IsSensitiveField(field));
  for (const char* name :
       {"Password", "Verification code", "Card number", "CVV", "PIN",
        "Contraseña", "Código de seguridad", "One-time code"}) {
    field.name = name;
    EXPECT_TRUE(IsSensitiveField(field)) << name;
  }
  field.name = "Note";
  field.secure = true;
  EXPECT_TRUE(IsSensitiveField(field));

  // A button named "Password" isn't a field.
  DesktopElement button;
  button.role = ElementRole::kButton;
  button.name = "Forgot password";
  EXPECT_FALSE(IsSensitiveField(button));
}

TEST(DesktopLogicTest, NumberedInReadingOrder) {
  WindowBuilder b;
  // Second row, right then left; first row (a few points off).
  b.Add(ElementRole::kButton, "D", {300, 100, 40, 20});
  b.Add(ElementRole::kButton, "C", {10, 102, 40, 20});
  b.Add(ElementRole::kButton, "B", {200, 13, 40, 20});
  b.Add(ElementRole::kButton, "A", {10, 10, 40, 20});
  // Not numbered: disabled, off-window, tiny, plain text.
  b.Add(ElementRole::kButton, "Off", {10, 200, 40, 20}).enabled = false;
  b.Add(ElementRole::kButton, "Away", {900, 10, 40, 20});
  b.Add(ElementRole::kButton, "Dot", {10, 300, 2, 2});
  b.Add(ElementRole::kStaticText, "Label", {10, 400, 80, 20});
  const DesktopWindow& w = b.window();
  std::vector<std::string> names;
  for (int id : NumberedElements(w)) {
    names.push_back(w.elements[static_cast<size_t>(id)].name);
  }
  EXPECT_EQ((std::vector<std::string>{"A", "B", "C", "D"}), names);
}

TEST(DesktopLogicTest, ChoosesByNameAndNumber) {
  WindowBuilder b;
  b.Add(ElementRole::kButton, "New Note", {10, 10, 60, 20});
  b.Add(ElementRole::kButton, "Delete", {100, 10, 60, 20});
  b.Add(ElementRole::kTextField, "Search", {200, 10, 100, 20});
  const DesktopWindow& w = b.window();
  const std::vector<int> numbered = NumberedElements(w);
  const auto candidates = DesktopCandidates(w, numbered, true);
  ASSERT_EQ(3u, candidates.size());
  EXPECT_EQ(3, candidates[2].screen_number);
  EXPECT_EQ(voice::ChoiceRole::kTextField, candidates[2].role);

  auto ref = voice::ParseChoiceRef("new note", Language::kEnglish, false);
  ASSERT_TRUE(ref);
  voice::ChoiceMatch match =
      voice::MatchSpokenChoice(*ref, candidates, voice::MatchOptions());
  ASSERT_EQ(ChoiceOutcome::kUnique, match.outcome);
  EXPECT_EQ("New Note",
            w.elements[static_cast<size_t>(numbered[match.index])].name);

  ref = voice::ParseChoiceRef("number 2", Language::kEnglish, true);
  ASSERT_TRUE(ref);
  match = voice::MatchSpokenChoice(*ref, candidates, voice::MatchOptions());
  ASSERT_EQ(ChoiceOutcome::kUnique, match.outcome);
  EXPECT_EQ("Delete",
            w.elements[static_cast<size_t>(numbered[match.index])].name);
}

TEST(DesktopLogicTest, Confirmation) {
  WindowBuilder b;
  DesktopElement& keep = b.Add(ElementRole::kButton, "New Note", {0, 0, 9, 9});
  const DesktopElement keep_copy = keep;
  EXPECT_FALSE(NeedsConfirmation(keep_copy, b.window()));
  for (const char* name :
       {"Send", "Delete", "Empty Trash", "Pay now", "Sign Out", "Don't Save",
        "Enviar", "Eliminar", "Cerrar sesión", "Buy", "Transfer"}) {
    DesktopElement e;
    e.role = ElementRole::kButton;
    e.name = name;
    EXPECT_TRUE(NeedsConfirmation(e, b.window())) << name;
  }
  // A dialog that says it can't be undone: any press in it. Finder's
  // wording ("You can’t undo this action.") and its Spanish too.
  for (const char* text :
       {"This action can't be undone.",
        "This item will be deleted immediately. You can’t undo this "
        "action.",
        "You cannot undo this.",
        "Este ítem se eliminará inmediatamente. No podrás deshacer esta "
        "acción."}) {
    WindowBuilder dialog;
    dialog.Add(ElementRole::kStaticText, text, {0, 20, 9, 9});
    EXPECT_TRUE(NeedsConfirmation(keep_copy, dialog.window())) << text;
  }
  b.Add(ElementRole::kStaticText, "You can undo this later.", {0, 20, 9, 9});
  EXPECT_FALSE(NeedsConfirmation(keep_copy, b.window()));
}

TEST(DesktopLogicTest, WindowTextLeavesOutSecrets) {
  WindowBuilder b;
  b.Add(ElementRole::kStaticText, "Groceries", {0, 0, 9, 9});
  b.Add(ElementRole::kStaticText, "Groceries", {0, 0, 9, 9});  // repeated
  DesktopElement& pw = b.Add(ElementRole::kTextField, "Password", {0, 0, 9, 9});
  pw.secure = true;
  DesktopElement& pin = b.Add(ElementRole::kTextField, "PIN", {0, 0, 9, 9});
  pin.value = "1234";
  DesktopElement& note = b.Add(ElementRole::kTextArea, "", {0, 0, 9, 9});
  note.value = "Milk and eggs";
  const std::string text = WindowText(b.window(), 1000);
  EXPECT_EQ("Shopping. Groceries. Milk and eggs", text);
  EXPECT_EQ(std::string::npos, text.find("1234"));
  EXPECT_LE(WindowText(b.window(), 12).size(), 12u);
}

TEST(DesktopLogicTest, SpokenName) {
  DesktopElement e;
  e.role = ElementRole::kButton;
  EXPECT_EQ("button", SpokenName(e));
  e.name = "Save\n\nnow";
  EXPECT_EQ("Save now", SpokenName(e));
  DesktopElement pin;
  pin.role = ElementRole::kTextField;
  pin.name = "";
  pin.value = "1234";
  pin.secure = true;
  EXPECT_EQ("text field", SpokenName(pin));
}

TEST(DesktopLogicTest, ScrollTarget) {
  WindowBuilder b;
  EXPECT_FALSE(ScrollTarget(b.window()));
  b.Add(ElementRole::kScrollArea, "", {0, 0, 100, 100});
  const int big = b.Add(ElementRole::kScrollArea, "", {0, 0, 500, 500}).id;
  EXPECT_EQ(big, ScrollTarget(b.window()));
}

TEST(DesktopLogicTest, Describe) {
  WindowBuilder b;
  b.Add(ElementRole::kButton, "New Note", {10, 10, 60, 20});
  b.Add(ElementRole::kTextField, "Search", {200, 10, 100, 20});
  EXPECT_EQ(
      "You're in Notes, in the window Shopping. It has 1 things to press and "
      "1 text fields. Say show numbers to see them, or read this to hear its "
      "text.",
      DescribeWindow(b.window(), Language::kEnglish));
}

TEST(DesktopLogicTest, Routes) {
  voice::VoiceCommand command;
  command.kind = VoiceCommandKind::kChoose;
  EXPECT_EQ(DesktopRoute::kDesktop, RouteDesktopCommand(command));
  command.kind = VoiceCommandKind::kStop;
  EXPECT_EQ(DesktopRoute::kBrowser, RouteDesktopCommand(command));
  command.kind = VoiceCommandKind::kSearch;
  EXPECT_EQ(DesktopRoute::kBrowserInFront, RouteDesktopCommand(command));
  command.kind = VoiceCommandKind::kOpenSite;
  command.site_is_address = true;
  EXPECT_EQ(DesktopRoute::kBrowserInFront, RouteDesktopCommand(command));
  command.site_is_address = false;
  EXPECT_EQ(DesktopRoute::kDesktop, RouteDesktopCommand(command));
  command.kind = VoiceCommandKind::kCloseTab;
  EXPECT_EQ(DesktopRoute::kBrowserOnly, RouteDesktopCommand(command));
}

TEST(DesktopLogicTest, ParsesAppCommands) {
  voice::ParseContext context;
  auto parse = [&](const char* text) {
    return voice::ParseVoiceCommand(text, context);
  };
  voice::VoiceCommand c = parse("switch to the Notes app");
  EXPECT_EQ(VoiceCommandKind::kSwitchApp, c.kind);
  EXPECT_EQ("Notes", c.text);
  c = parse("go back to the browser");
  EXPECT_EQ(VoiceCommandKind::kSwitchApp, c.kind);
  EXPECT_EQ("", c.text);
  c = parse("open the Calculator app");
  EXPECT_EQ(VoiceCommandKind::kOpenApp, c.kind);
  EXPECT_EQ("Calculator", c.text);
  // A tab is still a tab.
  EXPECT_EQ(VoiceCommandKind::kSwitchTab, parse("switch to tab 2").kind);

  context.language = Language::kSpanish;
  c = parse("abre la aplicacion Calculadora");
  EXPECT_EQ(VoiceCommandKind::kOpenApp, c.kind);
  EXPECT_EQ("Calculadora", c.text);
  c = parse("vuelve al navegador");
  EXPECT_EQ(VoiceCommandKind::kSwitchApp, c.kind);
  EXPECT_EQ("", c.text);
}

}  // namespace
}  // namespace desktop
}  // namespace molt_ai
