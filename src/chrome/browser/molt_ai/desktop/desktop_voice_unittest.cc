// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/desktop/desktop_voice.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/bind.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/molt_ai/desktop/desktop_grid.h"
#include "chrome/browser/molt_ai/desktop/desktop_logic.h"
#include "chrome/browser/molt_ai/desktop/fake_desktop_backend.h"
#include "chrome/browser/molt_ai/voice/voice_command.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace molt_ai {
namespace desktop {
namespace {

using voice::Language;
using voice::ParseContext;
using voice::ParseVoiceCommand;
using voice::VoiceCommand;

class Recorder : public DesktopVoice::Delegate {
 public:
  void DesktopSay(const std::string& text) override { said.push_back(text); }
  void DesktopRead(const std::string& text) override { read.push_back(text); }
  void DesktopShowBrowser() override { ++browser_shown; }
  void DesktopRunInBrowser(const VoiceCommand& command) override {
    in_browser.push_back(command);
  }
  Language DesktopLanguage() const override { return language; }

  std::vector<std::string> said;
  std::vector<std::string> read;
  std::vector<VoiceCommand> in_browser;
  int browser_shown = 0;
  Language language = Language::kEnglish;
};

class FakeNumbersUi : public DesktopNumbersUi {
 public:
  void Show(const DesktopRect& window_bounds,
            const std::vector<DesktopBadge>& shown_badges) override {
    badges = shown_badges;
    cells.clear();
  }
  void ShowGrid(const DesktopRect& area,
                const std::vector<DesktopRect>& shown_cells) override {
    badges.clear();
    grid_area = area;
    cells = shown_cells;
  }
  void Hide() override {
    badges.clear();
    cells.clear();
  }
  bool shown() const override { return !badges.empty() || !cells.empty(); }

  std::vector<DesktopBadge> badges;
  DesktopRect grid_area;
  std::vector<DesktopRect> cells;
};

class DesktopVoiceTest : public testing::Test {
 protected:
  DesktopVoiceTest() {
    auto backend = std::make_unique<FakeDesktopBackend>();
    backend_ = backend.get();
    voice_ = std::make_unique<DesktopVoice>(&delegate_, std::move(backend));
    voice_->SetEnabled(true);
    DesktopNumbersUi::Install(&numbers_);

    DesktopWindow w;
    w.app.name = "Mail";
    w.app.bundle_id = "com.apple.mail";
    w.app.pid = 100;
    w.title = "Inbox";
    w.bounds = {0, 0, 1000, 800};
    Add(w, ElementRole::kWindow, "", {0, 0, 1000, 800}, -1);
    Add(w, ElementRole::kButton, "Reply", {10, 10, 60, 24}, 0);
    Add(w, ElementRole::kButton, "Send", {80, 10, 60, 24}, 0);
    Add(w, ElementRole::kTextField, "Subject", {10, 50, 400, 24}, 0);
    Add(w, ElementRole::kTextField, "Password", {10, 90, 400, 24}, 0)
        .secure = true;
    Add(w, ElementRole::kScrollArea, "", {0, 120, 1000, 680}, 0);
    Add(w, ElementRole::kStaticText, "Lunch on Friday?", {10, 130, 300, 20},
        5);
    backend_->window = w;
  }

  ~DesktopVoiceTest() override {
    // |voice_| owns the backend |backend_| points to.
    backend_ = nullptr;
    voice_.reset();
    DesktopNumbersUi::Install(nullptr);
  }

  static DesktopElement& Add(DesktopWindow& w,
                             ElementRole role,
                             std::string name,
                             DesktopRect bounds,
                             int parent) {
    DesktopElement e;
    e.id = static_cast<int>(w.elements.size());
    e.parent = parent;
    e.depth = parent < 0 ? 0 : w.elements[static_cast<size_t>(parent)].depth + 1;
    e.role = role;
    e.name = std::move(name);
    e.bounds = bounds;
    e.can_press = role == ElementRole::kButton;
    w.elements.push_back(std::move(e));
    return w.elements.back();
  }

  // As VoiceController::PlanAndRunUtterance() does.
  DesktopVoice::Outcome Say(const char* utterance) {
    voice_->HideStaleNumbers();
    const bool other_app = voice_->OtherAppInFront();
    ParseContext context;
    context.language = delegate_.language;
    context.expecting_yes_no = voice_->expecting_yes_no();
    context.expecting_choice =
        other_app && (voice_->numbers_shown() || voice_->grid_shown());
    context.text_field_focused = voice_->TextFieldFocusedInFront();
    return voice_->Handle(ParseVoiceCommand(utterance, context));
  }

  // Focuses element |id| (-1: none) of the app's window, as the user does by
  // hand, and has it read (the controller knows the focus from a reading).
  void FocusAndRead(int id) {
    backend_->window->focused = id;
    Say("where am I");
    backend_->log.clear();
  }

  // The app in front becomes another one (the user switched by hand).
  void SwitchToAnotherApp() {
    DesktopApp notes;
    notes.name = "Notes";
    notes.bundle_id = "com.apple.Notes";
    notes.pid = 200;
    backend_->front = notes;
  }

  void UseTerminal() {
    backend_->window->app.name = "Terminal";
    backend_->window->app.bundle_id = "com.apple.Terminal";
  }

  // A message body (several lines), as a new element; its id.
  int AddMessageBody() {
    Add(*backend_->window, ElementRole::kTextArea, "Message body",
        {10, 300, 900, 400}, 0);
    return static_cast<int>(backend_->window->elements.size()) - 1;
  }

  // "Clear" said with the focus in |body|, as read: what was said back.
  static constexpr char kClearQuestion[] =
      "Should I clear all the text in Mail? Say yes or no.";
  std::string AskToClear(int body) {
    FocusAndRead(body);
    Say("clear");
    return LastSaid();
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};

  std::string LastSaid() const {
    return delegate_.said.empty() ? std::string() : delegate_.said.back();
  }

  Recorder delegate_;
  FakeNumbersUi numbers_;
  raw_ptr<FakeDesktopBackend> backend_;
  std::unique_ptr<DesktopVoice> voice_;
};

TEST_F(DesktopVoiceTest, OtherAppInFront) {
  EXPECT_TRUE(voice_->OtherAppInFront());
  DesktopApp browser;
  browser.name = "MoltBrowser";
  browser.is_browser = true;
  backend_->front = browser;
  EXPECT_FALSE(voice_->OtherAppInFront());
  backend_->front.reset();
  voice_->SetEnabled(false);
  EXPECT_FALSE(voice_->OtherAppInFront());
  EXPECT_EQ(DesktopVoice::Outcome::kNotHandled, Say("click Reply"));
}

TEST_F(DesktopVoiceTest, ClicksByName) {
  EXPECT_EQ(DesktopVoice::Outcome::kHandled, Say("click Reply"));
  EXPECT_EQ((std::vector<std::string>{"press 1"}), backend_->log);
  EXPECT_EQ("Pressed Reply.", LastSaid());
}

TEST_F(DesktopVoiceTest, RiskyPressWaitsForYes) {
  Say("click Send");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("Should I press Send in Mail? Say yes or no.", LastSaid());
  EXPECT_TRUE(voice_->expecting_yes_no());
  Say("no");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("Okay, I didn't press it.", LastSaid());

  Say("click Send");
  Say("yes");
  EXPECT_EQ((std::vector<std::string>{"press 2"}), backend_->log);
  EXPECT_FALSE(voice_->expecting_yes_no());

  // Anything else drops the question: "yes" later presses nothing.
  backend_->log.clear();
  Say("click Send");
  Say("scroll down");
  Say("yes");
  EXPECT_EQ((std::vector<std::string>{"scroll 5 down"}), backend_->log);
}

TEST_F(DesktopVoiceTest, NumbersThenANumber) {
  Say("show numbers");
  // Reply, Send, Subject and Password (focused by name or number; never
  // typed in).
  ASSERT_EQ(4u, numbers_.badges.size());
  EXPECT_EQ("Say a number.", LastSaid());
  Say("1");
  EXPECT_EQ((std::vector<std::string>{"press 1"}), backend_->log);
  // Pressing hides them.
  EXPECT_FALSE(numbers_.shown());
}

TEST_F(DesktopVoiceTest, NumbersThatMovedAreShownAgain) {
  Say("show numbers");
  // The window changes: a button comes before Reply.
  DesktopWindow& w = *backend_->window;
  w.elements[1].name = "Archive";
  Say("click 1");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("The numbers changed. Say the number again.", LastSaid());
  EXPECT_TRUE(numbers_.shown());
}

TEST_F(DesktopVoiceTest, TypesButNotIntoPasswords) {
  Say("click Subject");
  EXPECT_EQ((std::vector<std::string>{"focus 3"}), backend_->log);
  backend_->window->focused = 3;
  backend_->log.clear();
  Say("type lunch plans");
  EXPECT_EQ((std::vector<std::string>{"type lunch plans"}), backend_->log);

  backend_->log.clear();
  Say("click Password");
  EXPECT_TRUE(backend_->log.empty());
  backend_->window->focused = 4;
  Say("type hunter two");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ(
      "That's a password or code field. I don't type there; use the "
      "keyboard.",
      LastSaid());
}

TEST_F(DesktopVoiceTest, ReadsTheWindowAsPageText) {
  Say("read this page");
  ASSERT_EQ(1u, delegate_.read.size());
  EXPECT_NE(std::string::npos, delegate_.read[0].find("Lunch on Friday?"));
  Say("what's on my screen");
  EXPECT_NE(std::string::npos, LastSaid().find("You're in Mail"));
}

TEST_F(DesktopVoiceTest, BlockedAndReadOnlyApps) {
  backend_->window->app.name = "Keychain Access";
  backend_->window->app.bundle_id = "com.apple.keychainaccess";
  Say("click Reply");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_NE(std::string::npos, LastSaid().find("I don't act in Keychain"));
  Say("read this page");
  EXPECT_TRUE(delegate_.read.empty());

  backend_->window->app.name = "Terminal";
  backend_->window->app.bundle_id = "com.apple.Terminal";
  Say("click Reply");
  Say("type rm everything");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("I only read Terminal; I don't press or type there.", LastSaid());
  Say("read this page");
  EXPECT_EQ(1u, delegate_.read.size());
}

TEST_F(DesktopVoiceTest, NoPermission) {
  backend_->permission = false;
  Say("click Reply");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_NE(std::string::npos, LastSaid().find("Accessibility"));
  EXPECT_EQ(1, backend_->permission_prompts);
}

TEST_F(DesktopVoiceTest, AppChangedBeforeThePress) {
  // Another app comes to the front between the reading and the press: the
  // fake answers as the real backend does.
  backend_->result = ActionResult::kAppChanged;
  Say("click Reply");
  EXPECT_EQ("Another app came to the front, so I stopped.", LastSaid());
}

TEST_F(DesktopVoiceTest, SwitchesAndOpensApps) {
  backend_->apps = {{"Notes", true}, {"Calculator", false}};
  Say("switch to the Notes app");
  EXPECT_EQ((std::vector<std::string>{"activate 0"}), backend_->log);
  EXPECT_EQ("Here's Notes.", LastSaid());
  Say("open the Calculator app");
  EXPECT_EQ("open 1", backend_->log.back());
  EXPECT_EQ("Opening Calculator.", LastSaid());
  Say("switch to the Photoshop app");
  EXPECT_EQ("I can't find an app called Photoshop.", LastSaid());
  // "Switch to Notes" in another app: an app.
  Say("switch to Notes");
  EXPECT_EQ("activate 0", backend_->log.back());

  Say("go back to the browser");
  EXPECT_EQ(1, delegate_.browser_shown);
  EXPECT_EQ("Back in the browser.", LastSaid());
}

TEST_F(DesktopVoiceTest, WebCommandsGoToTheBrowser) {
  backend_->apps = {{"Notes", true}};
  // A site that isn't an app: the browser opens it.
  Say("open YouTube");
  ASSERT_EQ(1u, delegate_.in_browser.size());
  EXPECT_EQ(voice::VoiceCommandKind::kOpenSite, delegate_.in_browser[0].kind);
  // A search: the browser comes to the front and plans it.
  EXPECT_EQ(DesktopVoice::Outcome::kNotHandled, Say("search for pizza"));
  EXPECT_EQ(1, delegate_.browser_shown);
  // Voice mode's own commands stay with it.
  EXPECT_EQ(DesktopVoice::Outcome::kNotHandled, Say("stop"));
  // A tab's command: said, nothing done.
  EXPECT_EQ(DesktopVoice::Outcome::kHandled, Say("close this tab"));
  EXPECT_EQ("That works in the browser. Say go back to the browser first.",
            LastSaid());
}

TEST_F(DesktopVoiceTest, Spanish) {
  delegate_.language = Language::kSpanish;
  Say("haz clic en Send");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_TRUE(voice_->expecting_yes_no());
  Say("sí");
  EXPECT_EQ((std::vector<std::string>{"press 2"}), backend_->log);
}

// ---- Keys ------------------------------------------------------------------

TEST_F(DesktopVoiceTest, PressesKeys) {
  Say("press command s");
  EXPECT_EQ((std::vector<std::string>{"keys command+s"}), backend_->log);
  EXPECT_EQ("Pressed Command S.", LastSaid());
  Say("press down arrow 3 times");
  EXPECT_EQ("keys down x3", backend_->log.back());
  EXPECT_EQ("Pressed Down Arrow 3 times.", LastSaid());
  Say("press escape");
  EXPECT_EQ("keys escape", backend_->log.back());
}

TEST_F(DesktopVoiceTest, KeysThatNeedAYes) {
  Say("press command q");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("Should I press Command Q in Mail? Say yes or no.", LastSaid());
  EXPECT_TRUE(voice_->expecting_yes_no());
  Say("no");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("Okay, I didn't press it.", LastSaid());

  Say("press command q");
  Say("yes");
  EXPECT_EQ((std::vector<std::string>{"keys command+q"}), backend_->log);
  EXPECT_EQ("Pressed Command Q.", LastSaid());

  // One "yes" covers the count.
  backend_->log.clear();
  Say("press command w 3 times");
  Say("yes");
  EXPECT_EQ((std::vector<std::string>{"keys command+w x3"}), backend_->log);
}

TEST_F(DesktopVoiceTest, ALateYesPressesNothing) {
  Say("press command q");
  ASSERT_TRUE(voice_->expecting_yes_no());
  task_environment_.FastForwardBy(DesktopVoice::kConfirmationTimeout +
                                  base::Seconds(1));
  EXPECT_FALSE(voice_->expecting_yes_no());
  // The controller no longer parses "yes" as an answer; even a kYes made by
  // hand presses nothing.
  voice::VoiceCommand yes;
  yes.kind = voice::VoiceCommandKind::kYes;
  voice_->Handle(yes);
  EXPECT_TRUE(backend_->log.empty());
  Say("yes");
  EXPECT_TRUE(backend_->log.empty());
}

TEST_F(DesktopVoiceTest, AnotherAppBeforeTheYes) {
  Say("press command q");
  SwitchToAnotherApp();
  Say("yes");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("Another app came to the front, so I stopped.", LastSaid());
}

TEST_F(DesktopVoiceTest, SystemShortcutsAreRefused) {
  Say("press command option escape");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ(
      "I don't press Command Option Escape: it's the system's own shortcut.",
      LastSaid());
  EXPECT_FALSE(voice_->expecting_yes_no());
  Say("press control command q");
  EXPECT_TRUE(backend_->log.empty());
}

TEST_F(DesktopVoiceTest, KeysInAReadOnlyApp) {
  UseTerminal();
  Say("press command c");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ(
      "In Terminal I only press the arrows, Page Up and Page Down, Home and "
      "End.",
      LastSaid());
  Say("press return");
  EXPECT_TRUE(backend_->log.empty());
  Say("press page down");
  EXPECT_EQ((std::vector<std::string>{"keys page down"}), backend_->log);
  Say("copy");
  EXPECT_EQ(1u, backend_->log.size());
  EXPECT_EQ("I only read Terminal; I don't press or type there.", LastSaid());
}

TEST_F(DesktopVoiceTest, KeysInABlockedApp) {
  backend_->window->app.name = "Keychain Access";
  backend_->window->app.bundle_id = "com.apple.keychainaccess";
  Say("press escape");
  Say("select all");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_NE(std::string::npos, LastSaid().find("I don't act in Keychain"));
}

TEST_F(DesktopVoiceTest, KeysThatArentKeys) {
  // The grammar makes kPressKeys only of keys; anything else is refused
  // here too.
  voice::VoiceCommand command;
  command.kind = voice::VoiceCommandKind::kPressKeys;
  command.text = "the purple key";
  EXPECT_EQ(DesktopVoice::Outcome::kHandled, voice_->Handle(command));
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("I don't know that key.", LastSaid());
}

// Option alone, said "option", with a digit names a thing (a quiz's
// "Option 2"); said "alt", or as a key, it is the key.
TEST_F(DesktopVoiceTest, OptionAndADigitIsAThing) {
  Add(*backend_->window, ElementRole::kRadioButton, "Option 2",
      {150, 10, 60, 24}, 0)
      .can_press = true;
  Say("press option 2");
  EXPECT_EQ((std::vector<std::string>{"press 7"}), backend_->log);
  EXPECT_EQ("Pressed Option 2.", LastSaid());
  backend_->log.clear();
  Say("press alt 2");
  Say("press the option 2 key");
  EXPECT_EQ((std::vector<std::string>{"keys option+2", "keys option+2"}),
            backend_->log);
  // "A" and "one", which the choice grammar drops, name nothing: the keys,
  // as before, with the app still in front.
  backend_->log.clear();
  EXPECT_EQ(DesktopVoice::Outcome::kHandled, Say("press option a"));
  EXPECT_EQ(DesktopVoice::Outcome::kHandled, Say("press option one"));
  EXPECT_EQ((std::vector<std::string>{"keys option+a", "keys option+1"}),
            backend_->log);
  EXPECT_EQ(0, delegate_.browser_shown);
}

TEST_F(DesktopVoiceTest, NoKeysTypedIntoAPasswordField) {
  backend_->window->focused = 4;
  Say("press the a key");
  Say("paste");
  Say("copy");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ(
      "That's a password or code field. I don't type there; use the "
      "keyboard.",
      LastSaid());
  // Moving and selecting are not typing.
  Say("press tab");
  Say("select all");
  EXPECT_EQ((std::vector<std::string>{"keys tab", "keys command+a"}),
            backend_->log);
}

TEST_F(DesktopVoiceTest, ReturnInADialogThatCantBeUndone) {
  Add(*backend_->window, ElementRole::kStaticText,
      "This item will be deleted immediately. You can't undo this action "
      "permanently.",
      {10, 200, 300, 20}, 0);
  Say("press return");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("Should I press Return in Mail? Say yes or no.", LastSaid());
  Say("yes");
  EXPECT_EQ((std::vector<std::string>{"keys return"}), backend_->log);
  // Escape is how to get out of it: never asked.
  Say("press escape");
  EXPECT_EQ("keys escape", backend_->log.back());
}

TEST_F(DesktopVoiceTest, ReturnInASheetWithARiskyButton) {
  // "Are you sure you want to delete this photo?": Delete is the default
  // button, nothing is focused, and nothing says it can't be undone.
  DesktopWindow& w = *backend_->window;
  Add(w, ElementRole::kSheet, "", {300, 40, 400, 200}, 0);
  const int sheet = static_cast<int>(w.elements.size()) - 1;
  Add(w, ElementRole::kStaticText,
      "Are you sure you want to delete this photo?", {310, 50, 380, 20},
      sheet);
  Add(w, ElementRole::kButton, "Cancel", {400, 200, 80, 24}, sheet);
  Add(w, ElementRole::kButton, "Delete", {500, 200, 80, 24}, sheet);
  Say("press return");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("Should I press Return in Mail? Say yes or no.", LastSaid());
  Say("no");
  EXPECT_TRUE(backend_->log.empty());
  // Finder's wording counts as can't be undone, sheet or not.
  w.elements[static_cast<size_t>(sheet) + 3].name = "OK";
  Say("press return");
  EXPECT_EQ((std::vector<std::string>{"keys return"}), backend_->log);
  w.elements[static_cast<size_t>(sheet) + 1].name =
      "This item will be deleted immediately. You can\u2019t undo this "
      "action.";
  Say("press return");
  EXPECT_EQ("Should I press Return in Mail? Say yes or no.", LastSaid());
}

TEST_F(DesktopVoiceTest, ReturnAfterARightClickAsks) {
  Say("show the grid");
  Say("right click");
  EXPECT_EQ("right click 500,400", backend_->log.back());
  // The menu isn't in the window read: what return would choose is unseen.
  Say("press down arrow 3 times");
  EXPECT_EQ("keys down x3", backend_->log.back());
  Say("press return");
  EXPECT_EQ("Should I press Return in Mail? Say yes or no.", LastSaid());
  Say("yes");
  EXPECT_EQ("keys return", backend_->log.back());
  // The menu is closed now.
  Say("press return");
  EXPECT_EQ("Pressed Return.", LastSaid());
  // Escape closes it too.
  Say("show the grid");
  Say("right click");
  Say("press escape");
  backend_->log.clear();
  Say("press space");
  EXPECT_EQ((std::vector<std::string>{"keys space"}), backend_->log);
}

TEST_F(DesktopVoiceTest, DeleteKeysOutsideAFieldAsk) {
  // A message list: "select all", then the delete key, would trash every
  // message.
  Say("select all");
  EXPECT_EQ((std::vector<std::string>{"keys command+a"}), backend_->log);
  Say("press the delete key");
  EXPECT_EQ("Should I press Delete in Mail? Say yes or no.", LastSaid());
  Say("no");
  Say("press delete 5 times");
  EXPECT_EQ("Should I press Delete 5 times in Mail? Say yes or no.",
            LastSaid());
  Say("no");
  Say("press the forward delete key");
  Say("no");
  EXPECT_EQ(1u, backend_->log.size());
  // In a field they delete text: no question.
  FocusAndRead(3);
  Say("press the delete key");
  EXPECT_EQ((std::vector<std::string>{"keys delete"}), backend_->log);
  // "Press delete" alone is the Delete button, asked about as ever.
  Add(*backend_->window, ElementRole::kButton, "Delete", {150, 10, 60, 24},
      0);
  backend_->log.clear();
  Say("press delete");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("Should I press Delete in Mail? Say yes or no.", LastSaid());
  Say("yes");
  EXPECT_EQ((std::vector<std::string>{"press 7"}), backend_->log);
}

TEST_F(DesktopVoiceTest, SpaceOnARiskyButton) {
  backend_->window->focused = 2;  // Send
  Say("press space");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("Should I press Space in Mail? Say yes or no.", LastSaid());
  Say("no");
  EXPECT_TRUE(backend_->log.empty());
}

// Return in a field sends the message or the form however it was said,
// not only as "submit" or "press enter": asked the same way.
TEST_F(DesktopVoiceTest, ReturnInAFieldAsksHoweverItIsSaid) {
  FocusAndRead(3);  // Subject
  for (const char* said :
       {"tap return", "push enter", "tap the enter key", "press enter once",
        "hit return", "press shift return", "press control return"}) {
    Say(said);
    EXPECT_TRUE(voice_->expecting_yes_no()) << said;
    EXPECT_NE(std::string::npos, LastSaid().find("Should I press")) << said;
    Say("no");
  }
  Say("tap return");
  EXPECT_EQ("Should I press Return in Mail? Say yes or no.", LastSaid());
  Say("no");
  Say("press return twice");
  EXPECT_EQ("Should I press Return 2 times in Mail? Say yes or no.",
            LastSaid());
  Say("no");
  Say("press return 3 times");
  EXPECT_EQ("Should I press Return 3 times in Mail? Say yes or no.",
            LastSaid());
  Say("no");
  EXPECT_TRUE(backend_->log.empty());
  Say("push enter");
  Say("yes");
  EXPECT_EQ((std::vector<std::string>{"keys return"}), backend_->log);
  EXPECT_EQ("Pressed Return.", LastSaid());
  // Option return is the line break: never asked.
  backend_->log.clear();
  Say("new line");
  Say("press option return");
  EXPECT_EQ(
      (std::vector<std::string>{"keys option+return", "keys option+return"}),
      backend_->log);
  EXPECT_FALSE(voice_->expecting_yes_no());
  // Outside a field return presses a button: asked only when that is
  // risky, as before.
  backend_->log.clear();
  FocusAndRead(-1);
  Say("tap return");
  EXPECT_EQ((std::vector<std::string>{"keys return"}), backend_->log);
}

TEST_F(DesktopVoiceTest, SpanishReturnInAFieldAsks) {
  FocusAndRead(3);  // Subject
  delegate_.language = Language::kSpanish;
  for (const char* said : {"toca intro", "aprieta intro", "oprime intro",
                           "pulsa intro una vez", "pulsa intro"}) {
    Say(said);
    EXPECT_EQ("¿Pulso Intro en Mail? Di sí o no.", LastSaid()) << said;
    Say("no");
  }
  Say("pulsa intro dos veces");
  EXPECT_EQ("¿Pulso Intro 2 veces en Mail? Di sí o no.", LastSaid());
  EXPECT_TRUE(backend_->log.empty());
  Say("sí");
  EXPECT_EQ((std::vector<std::string>{"keys return x2"}), backend_->log);
  // "Nueva línea" (option return) isn't asked.
  backend_->log.clear();
  Say("nueva línea");
  EXPECT_EQ((std::vector<std::string>{"keys option+return"}), backend_->log);
}

// A menu or pop-up button opens a menu, which isn't in the window read:
// return then chooses an item unseen, as after a right click.
TEST_F(DesktopVoiceTest, AMenuButtonOpensAMenu) {
  DesktopWindow& w = *backend_->window;
  Add(w, ElementRole::kMenuButton, "Action", {150, 10, 60, 24}, 0).can_press =
      true;
  const int action = static_cast<int>(w.elements.size()) - 1;
  Say("click action");
  EXPECT_EQ((std::vector<std::string>{"press " + std::to_string(action)}),
            backend_->log);
  Say("press down arrow");
  EXPECT_EQ("keys down", backend_->log.back());
  EXPECT_FALSE(voice_->expecting_yes_no());
  Say("press return");
  EXPECT_EQ("Should I press Return in Mail? Say yes or no.", LastSaid());
  EXPECT_EQ(2u, backend_->log.size());
  Say("yes");
  EXPECT_EQ("keys return", backend_->log.back());
  // Return closed it.
  Say("press return");
  EXPECT_EQ("Pressed Return.", LastSaid());

  // A pop-up button pressed after a "yes" opens one too.
  Add(w, ElementRole::kPopUpButton, "Delete", {220, 10, 60, 24}, 0).can_press =
      true;
  backend_->log.clear();
  Say("click delete");
  ASSERT_EQ("Should I press Delete in Mail? Say yes or no.", LastSaid());
  Say("yes");
  EXPECT_EQ(1u, backend_->log.size());
  Say("press space");
  EXPECT_EQ("Should I press Space in Mail? Say yes or no.", LastSaid());
  Say("press escape");
  Say("press space");
  EXPECT_EQ("keys space", backend_->log.back());

  // So does one clicked through the grid.
  DesktopElement action_button = w.elements[static_cast<size_t>(action)];
  backend_->element_at = action_button;
  Say("show the grid");
  Say("click");
  EXPECT_EQ("click 500,400", backend_->log.back());
  Say("press return");
  EXPECT_EQ("Should I press Return in Mail? Say yes or no.", LastSaid());
}

// Pressing or clicking something else, by name or on the grid, may leave
// a menu open: return still asks until return, space or escape is sent.
TEST_F(DesktopVoiceTest, AMenuStaysNotedUntilAKeyClosesIt) {
  Say("show the grid");
  Say("right click");
  Say("click reply");
  EXPECT_EQ("press 1", backend_->log.back());
  Say("press return");
  EXPECT_EQ("Should I press Return in Mail? Say yes or no.", LastSaid());
  Say("no");
  // Choosing a field by name.
  Say("click Subject");
  EXPECT_EQ("focus 3", backend_->log.back());
  Say("press space");
  EXPECT_EQ("Should I press Space in Mail? Say yes or no.", LastSaid());
  Say("no");
  // A click through the grid (onto one of its items, perhaps opening a
  // submenu).
  Say("show the grid");
  Say("click");
  EXPECT_EQ("click 500,400", backend_->log.back());
  Say("press return");
  EXPECT_EQ("Should I press Return in Mail? Say yes or no.", LastSaid());
  Say("no");
  // A key that doesn't choose leaves it open; escape closes it.
  Say("press tab");
  Say("press escape");
  backend_->log.clear();
  Say("press return");
  EXPECT_EQ((std::vector<std::string>{"keys return"}), backend_->log);
  // Another app in front forgets it, as before.
  Say("show the grid");
  Say("right click");
  SwitchToAnotherApp();
  voice_->HideStaleNumbers();
  backend_->front.reset();
  backend_->log.clear();
  Say("press return");
  EXPECT_EQ((std::vector<std::string>{"keys return"}), backend_->log);
}

// With Full Keyboard Access on (or a web page's list box reached with
// tab), the space bar or an arrow opens the focused menu or pop-up
// button's menu: noted as a press by name notes it.
TEST_F(DesktopVoiceTest, TheKeyboardOpensAFocusedMenu) {
  DesktopWindow& w = *backend_->window;
  Add(w, ElementRole::kMenuButton, "Action", {150, 10, 60, 24}, 0).can_press =
      true;
  w.focused = static_cast<int>(w.elements.size()) - 1;
  Say("press space");
  EXPECT_FALSE(voice_->expecting_yes_no());
  Say("press down arrow");
  Say("press down arrow");
  EXPECT_EQ((std::vector<std::string>{"keys space", "keys down", "keys down"}),
            backend_->log);
  Say("press return");
  EXPECT_EQ("Should I press Return in Mail? Say yes or no.", LastSaid());
  EXPECT_EQ(3u, backend_->log.size());
  Say("yes");
  EXPECT_EQ("keys return", backend_->log.back());
  // Return closed it.
  Say("press return");
  EXPECT_EQ("Pressed Return.", LastSaid());
  // The up arrow opens it too; the space bar then chooses in it.
  Say("press up arrow");
  EXPECT_FALSE(voice_->expecting_yes_no());
  Say("press space");
  EXPECT_EQ("Should I press Space in Mail? Say yes or no.", LastSaid());
  Say("no");
  // Escape closes it; the space bar said twice opens it, then chooses.
  Say("press escape");
  backend_->log.clear();
  Say("press space twice");
  EXPECT_EQ("Should I press Space 2 times in Mail? Say yes or no.", LastSaid());
  Say("no");
  EXPECT_TRUE(backend_->log.empty());
  // An arrow with a modifier is a shortcut, not the menu.
  Say("press shift down arrow");
  Say("press return");
  EXPECT_EQ((std::vector<std::string>{"keys shift+down", "keys return"}),
            backend_->log);

  // A pop-up button, risky by name: the space bar asks, and once it is
  // pressed after the "yes" its menu is noted.
  Add(w, ElementRole::kPopUpButton, "Delete", {220, 10, 60, 24}, 0).can_press =
      true;
  w.focused = static_cast<int>(w.elements.size()) - 1;
  backend_->log.clear();
  Say("press space");
  ASSERT_EQ("Should I press Space in Mail? Say yes or no.", LastSaid());
  Say("yes");
  Say("press down arrow");
  EXPECT_EQ((std::vector<std::string>{"keys space", "keys down"}),
            backend_->log);
  Say("press return");
  EXPECT_EQ("Should I press Return in Mail? Say yes or no.", LastSaid());
  EXPECT_EQ(2u, backend_->log.size());

  // Anything else focused opens no menu.
  Say("press escape");
  w.focused = 1;  // Reply
  Say("press space");
  backend_->log.clear();
  Say("press return");
  EXPECT_EQ((std::vector<std::string>{"keys return"}), backend_->log);
}

// A read that stopped (too many elements, too deep, or out of time) before
// it found the focus: the focus may be a chat's message field past where it
// stopped, so return asks however it is said, as in a field.
TEST_F(DesktopVoiceTest, ReturnWhereTheReadStoppedBeforeTheFocusAsks) {
  DesktopWindow& w = *backend_->window;
  w.truncated = true;
  w.focused = -1;
  for (const char* said :
       {"tap return", "push enter", "press enter", "submit the form"}) {
    Say(said);
    EXPECT_EQ("Should I press Return in Mail? Say yes or no.", LastSaid())
        << said;
    Say("no");
  }
  Say("press enter twice");
  EXPECT_EQ("Should I press Return 2 times in Mail? Say yes or no.",
            LastSaid());
  Say("no");
  EXPECT_TRUE(backend_->log.empty());
  // Still not found at the "yes": pressed, or a chat's message could never
  // be sent in a window too big to read whole.
  Say("tap return");
  Say("yes");
  EXPECT_EQ((std::vector<std::string>{"keys return"}), backend_->log);
  EXPECT_EQ("Pressed Return.", LastSaid());
  // Found at the "yes" (the message list): the focus moved.
  backend_->log.clear();
  Say("tap return");
  w.truncated = false;
  w.focused = 5;
  Say("yes");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("The focus moved. Say it again.", LastSaid());
  // Option return (a new line) isn't asked; nor is return when the whole
  // window was read and nothing in it has the focus.
  w.focused = -1;
  w.truncated = true;
  Say("press option return");
  w.truncated = false;
  Say("tap return");
  EXPECT_EQ((std::vector<std::string>{"keys option+return", "keys return"}),
            backend_->log);
  EXPECT_FALSE(voice_->expecting_yes_no());
}

// ---- Edit commands ----------------------------------------------------------

TEST_F(DesktopVoiceTest, EditCommands) {
  Say("select all");
  EXPECT_EQ("Selected all.", LastSaid());
  Say("copy that");
  EXPECT_EQ("Copied.", LastSaid());
  Say("cut");
  EXPECT_EQ("Cut.", LastSaid());
  Say("paste");
  EXPECT_EQ("Pasted.", LastSaid());
  Say("undo");
  EXPECT_EQ("Undone.", LastSaid());
  EXPECT_EQ((std::vector<std::string>{"keys command+a", "keys command+c",
                                      "keys command+x", "keys command+v",
                                      "keys command+z"}),
            backend_->log);
}

TEST_F(DesktopVoiceTest, DictationCommandsInAField) {
  FocusAndRead(3);  // Subject
  Say("delete the last word");
  EXPECT_EQ("Deleted the last word.", LastSaid());
  Say("clear the field");
  EXPECT_EQ("Cleared.", LastSaid());
  Say("new line");
  EXPECT_EQ("New line.", LastSaid());
  // Return in a field sends the message or the form: asked first.
  Say("submit");
  EXPECT_EQ("Should I press Return in Mail? Say yes or no.", LastSaid());
  EXPECT_EQ(4u, backend_->log.size());
  Say("yes");
  EXPECT_EQ("Pressed Return.", LastSaid());
  EXPECT_EQ((std::vector<std::string>{"keys option+delete", "keys command+a",
                                      "keys delete", "keys option+return",
                                      "keys return"}),
            backend_->log);
}

TEST_F(DesktopVoiceTest, DeletingOnlyInAField) {
  // Read with the focus in a field, then the user clicked a list or a
  // button by hand: command A then delete would empty it, and return
  // would press it.
  FocusAndRead(3);
  backend_->window->focused = 5;
  Say("clear the field");
  Say("delete the last word");
  Say("new line");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("That works in a text field. Click one first.", LastSaid());
  backend_->window->focused = 1;
  Say("clear");
  EXPECT_TRUE(backend_->log.empty());
}

TEST_F(DesktopVoiceTest, ClearingAWholeDocumentAsksFirst) {
  Add(*backend_->window, ElementRole::kTextArea, "Message body",
      {10, 300, 900, 400}, 0);
  FocusAndRead(7);
  // "Delete that" meant for a selected word would take all of it.
  Say("delete that");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("Should I clear all the text in Mail? Say yes or no.", LastSaid());
  Say("no");
  EXPECT_TRUE(backend_->log.empty());
  Say("clear");
  Say("yes");
  EXPECT_EQ((std::vector<std::string>{"keys command+a", "keys delete"}),
            backend_->log);
  EXPECT_EQ("Cleared.", LastSaid());
}

// Between the question and the "yes" the user may click elsewhere: the
// window is read again, and nothing is pressed unless what the question
// was about still holds. Here: what has the focus.
TEST_F(DesktopVoiceTest, ConfirmedKeysNeedTheSameFocus) {
  DesktopWindow& w = *backend_->window;
  const int body = AddMessageBody();
  // The user clicked the message list after the question, where command A
  // then delete would empty the mailbox.
  ASSERT_EQ(kClearQuestion, AskToClear(body));
  w.focused = 5;
  Say("yes");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("The focus moved. Say it again.", LastSaid());
  EXPECT_FALSE(voice_->expecting_yes_no());
  // Another field, or none.
  for (int focused : {3, -1}) {
    ASSERT_EQ(kClearQuestion, AskToClear(body));
    w.focused = focused;
    Say("yes");
    EXPECT_TRUE(backend_->log.empty()) << focused;
    EXPECT_EQ("The focus moved. Say it again.", LastSaid()) << focused;
  }
  // "Submit" in the Subject field, then the focus on a button.
  FocusAndRead(3);
  Say("submit");
  ASSERT_EQ("Should I press Return in Mail? Say yes or no.", LastSaid());
  w.focused = 1;
  Say("yes");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("The focus moved. Say it again.", LastSaid());
  // Space asked about on Send; the focus then on another button.
  w.focused = 2;
  Say("press space");
  ASSERT_EQ("Should I press Space in Mail? Say yes or no.", LastSaid());
  w.focused = 1;
  Say("yes");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("The focus moved. Say it again.", LastSaid());

  // Keys whose effect doesn't depend on the focus: pressed wherever it is.
  FocusAndRead(body);
  Say("press command q");
  ASSERT_TRUE(voice_->expecting_yes_no());
  w.focused = 5;
  Say("yes");
  EXPECT_EQ((std::vector<std::string>{"keys command+q"}), backend_->log);
}

// The same app's window, where it was, or nothing is pressed; then the
// keys go to the new reading.
TEST_F(DesktopVoiceTest, ConfirmedKeysNeedTheSameWindow) {
  DesktopWindow& w = *backend_->window;
  const int body = AddMessageBody();
  // Another app's window in front.
  ASSERT_EQ(kClearQuestion, AskToClear(body));
  w.app.name = "Notes";
  w.app.bundle_id = "com.apple.Notes";
  w.app.pid = 200;
  Say("yes");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("Another app came to the front, so I stopped.", LastSaid());
  w.app.name = "Mail";
  w.app.bundle_id = "com.apple.mail";
  w.app.pid = 100;

  // The window moved or resized.
  ASSERT_EQ(kClearQuestion, AskToClear(body));
  w.bounds = {50, 0, 1000, 800};
  Say("yes");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("The window changed. Say it again.", LastSaid());
  w.bounds = {0, 0, 1000, 800};

  // Nothing moved: pressed, in the new reading's snapshot (the one asked
  // in is no longer the app's last).
  ASSERT_EQ(kClearQuestion, AskToClear(body));
  backend_->ReadFrontWindow(
      base::BindOnce([](std::optional<DesktopWindow>) {}));
  Say("yes");
  EXPECT_EQ((std::vector<std::string>{"keys command+a", "keys delete"}),
            backend_->log);
  EXPECT_EQ("Cleared.", LastSaid());
}

// The same field, now a password field ("show password" turned off): a
// space typed after the "yes" is refused.
TEST_F(DesktopVoiceTest, ConfirmedKeysIntoAFieldThatTurnedSecure) {
  FocusAndRead(3);
  // A right click's menu has the space bar asked about.
  Say("show the grid");
  Say("right click");
  backend_->log.clear();
  Say("press space");
  ASSERT_EQ("Should I press Space in Mail? Say yes or no.", LastSaid());
  backend_->window->elements[3].secure = true;
  // Refused here, before the backend is asked: a backend asked would
  // answer that it failed.
  backend_->result = ActionResult::kFailed;
  Say("yes");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ(
      "That's a password or code field. I don't type there; use the "
      "keyboard.",
      LastSaid());
}

// The dictation words ("send", "done", "clear", a misheard "type") are the
// app's only while its focus is in a field, as its last reading found it.
TEST_F(DesktopVoiceTest, DictationWordsOnlyWithAFieldFocused) {
  EXPECT_FALSE(voice_->TextFieldFocusedInFront());
  // Nothing read yet: "send" isn't the app's.
  EXPECT_EQ(DesktopVoice::Outcome::kNotHandled, Say("send"));
  FocusAndRead(3);
  EXPECT_TRUE(voice_->TextFieldFocusedInFront());
  Say("send");
  EXPECT_EQ("Should I press Return in Mail? Say yes or no.", LastSaid());
  Say("no");
  // With the numbers or the grid shown a word names a thing to press:
  // "send" is the Send button, asked about.
  Say("show numbers");
  EXPECT_FALSE(voice_->TextFieldFocusedInFront());
  Say("send");
  EXPECT_EQ("Should I press Send in Mail? Say yes or no.", LastSaid());
  Say("no");
  Say("hide numbers");
  EXPECT_TRUE(voice_->TextFieldFocusedInFront());
  // Another app in front, or a reading with no field focused: not.
  SwitchToAnotherApp();
  EXPECT_FALSE(voice_->TextFieldFocusedInFront());
  backend_->front.reset();
  FocusAndRead(1);
  EXPECT_FALSE(voice_->TextFieldFocusedInFront());
  // Choosing a field focuses it.
  Say("click Subject");
  EXPECT_TRUE(voice_->TextFieldFocusedInFront());
  EXPECT_EQ((std::vector<std::string>{"focus 3"}), backend_->log);
}

TEST_F(DesktopVoiceTest, MisheardTypeOnlyIntoAField) {
  FocusAndRead(3);
  // The user clicked a list by hand since: "take the next one" is no
  // typing there (its letters would be the list's shortcuts).
  backend_->window->focused = 5;
  Say("take the next one");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("Say type, then the words.", LastSaid());
  // Said as "type", it types wherever the focus is, as before.
  Say("type hello");
  EXPECT_EQ((std::vector<std::string>{"type hello"}), backend_->log);
  // In the field, the misheard "type" types.
  backend_->log.clear();
  FocusAndRead(3);
  Say("take the next one");
  EXPECT_EQ((std::vector<std::string>{"type the next one"}), backend_->log);
}

TEST_F(DesktopVoiceTest, AStepThatFailsStopsTheRest) {
  FocusAndRead(3);
  backend_->result = ActionResult::kFailed;
  Say("clear the field");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("That didn't work in this app.", LastSaid());
}

TEST_F(DesktopVoiceTest, UndoWithTheBrowserInFrontIsTheBrowsers) {
  DesktopApp browser;
  browser.name = "MoltBrowser";
  browser.is_browser = true;
  backend_->front = browser;
  voice::VoiceCommand undo;
  undo.kind = voice::VoiceCommandKind::kUndo;
  EXPECT_EQ(DesktopVoice::Outcome::kNotHandled, voice_->Handle(undo));
  // Even right after a question of desktop control's (dropped by it).
  backend_->front.reset();
  Say("press command q");
  backend_->front = browser;
  EXPECT_EQ(DesktopVoice::Outcome::kNotHandled, voice_->Handle(undo));
  EXPECT_FALSE(voice_->expecting_yes_no());
  EXPECT_TRUE(backend_->log.empty());
}

TEST(DesktopRouteTest, KeysEditingAndTheGridGoToTheApp) {
  using K = voice::VoiceCommandKind;
  voice::VoiceCommand command;
  for (K kind : {K::kPressKeys, K::kSelectAll, K::kCopy, K::kCut, K::kPaste,
                 K::kUndo, K::kDeleteLastWord, K::kClearField, K::kNewLine,
                 K::kSubmit, K::kShowGrid, K::kClickHere, K::kRightClickHere,
                 K::kHideNumbers}) {
    command.kind = kind;
    EXPECT_EQ(DesktopRoute::kDesktop, RouteDesktopCommand(command))
        << voice::VoiceCommandKindName(kind);
  }
  // "Go back" is the page's, unless the grid shows (DesktopVoice).
  command.kind = K::kBack;
  EXPECT_EQ(DesktopRoute::kBrowserOnly, RouteDesktopCommand(command));
}

// ---- The mouse grid ---------------------------------------------------------

TEST_F(DesktopVoiceTest, GridZoomThenClick) {
  EXPECT_EQ(DesktopVoice::Outcome::kHandled, Say("show the grid"));
  EXPECT_TRUE(voice_->grid_shown());
  EXPECT_FALSE(voice_->numbers_shown());
  ASSERT_EQ(9u, numbers_.cells.size());
  EXPECT_EQ((DesktopRect{0, 0, 1000, 800}), numbers_.grid_area);
  EXPECT_EQ("Say a number to zoom in, or say click.", LastSaid());

  Say("1");
  EXPECT_EQ(numbers_.grid_area, DesktopGrid({0, 0, 1000, 800}).Cells()[0]);
  EXPECT_EQ("Say a number, or say click.", LastSaid());
  Say("go back");
  EXPECT_EQ((DesktopRect{0, 0, 1000, 800}), numbers_.grid_area);

  Say("5");
  Say("click");
  EXPECT_EQ((std::vector<std::string>{"element at 500,400", "click 500,400"}),
            backend_->log);
  EXPECT_EQ("Clicked.", LastSaid());
  // Clicking hides it.
  EXPECT_FALSE(voice_->grid_shown());
  EXPECT_FALSE(numbers_.shown());
}

TEST_F(DesktopVoiceTest, GridDoubleAndRightClicks) {
  Say("show the grid");
  Say("double click");
  EXPECT_EQ("double click 500,400", backend_->log.back());
  EXPECT_EQ("Double clicked.", LastSaid());
  Say("mouse grid");
  Say("1");
  Say("right click");
  EXPECT_EQ("right click 167,133", backend_->log.back());
  EXPECT_EQ("Right clicked.", LastSaid());
}

TEST_F(DesktopVoiceTest, GridGetsNoSmallerThanItCan) {
  Say("show the grid");
  // 1000 by 800: squares of 333, 111, 37 and 12 points; then too small.
  Say("5");
  Say("5");
  Say("5");
  EXPECT_EQ("Say a number, or say click.", LastSaid());
  Say("5");
  EXPECT_EQ("Say click, double click or right click.", LastSaid());
  const DesktopRect smallest = numbers_.grid_area;
  Say("5");
  EXPECT_EQ("It can't get smaller. Say click, double click or right click.",
            LastSaid());
  EXPECT_EQ(smallest, numbers_.grid_area);
  Say("12");
  EXPECT_EQ("Say a number from 1 to 9.", LastSaid());
  Say("click");
  EXPECT_EQ("click 500,400", backend_->log.back());
}

TEST_F(DesktopVoiceTest, GoingBackFromTheWholeWindowHidesTheGrid) {
  Say("show the grid");
  Say("go back");
  EXPECT_FALSE(voice_->grid_shown());
  EXPECT_FALSE(numbers_.shown());
  EXPECT_EQ("I hid the grid.", LastSaid());
  // Without it, "go back" is the page's again.
  Say("go back");
  EXPECT_EQ("That works in the browser. Say go back to the browser first.",
            LastSaid());
}

TEST_F(DesktopVoiceTest, HideTheGrid) {
  Say("show the grid");
  Say("hide the grid");
  EXPECT_FALSE(voice_->grid_shown());
  EXPECT_FALSE(numbers_.shown());
  // "Click" is a choice word only while the grid or the numbers show.
  backend_->log.clear();
  voice::VoiceCommand click;
  click.kind = voice::VoiceCommandKind::kClickHere;
  voice_->Handle(click);
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("Say show the grid, then a number, then click.", LastSaid());
}

TEST_F(DesktopVoiceTest, NumbersAndTheGridTakeTurns) {
  Say("show numbers");
  EXPECT_TRUE(voice_->numbers_shown());
  Say("show the grid");
  EXPECT_FALSE(voice_->numbers_shown());
  EXPECT_TRUE(voice_->grid_shown());
  EXPECT_TRUE(numbers_.badges.empty());
  EXPECT_EQ(9u, numbers_.cells.size());
  Say("show numbers");
  EXPECT_TRUE(voice_->numbers_shown());
  EXPECT_FALSE(voice_->grid_shown());
  EXPECT_TRUE(numbers_.cells.empty());
  EXPECT_EQ(4u, numbers_.badges.size());
  // "Click" with the numbers: no grid to click on.
  Say("click");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("Say show the grid, then a number, then click.", LastSaid());
}

TEST_F(DesktopVoiceTest, ANameWhileTheGridShows) {
  Say("show the grid");
  Say("click Reply");
  EXPECT_EQ((std::vector<std::string>{"press 1"}), backend_->log);
  EXPECT_FALSE(voice_->grid_shown());
}

TEST_F(DesktopVoiceTest, RiskyClickWaitsForYes) {
  DesktopElement trash;
  trash.role = ElementRole::kButton;
  trash.name = "Delete";
  trash.bounds = {400, 300, 200, 200};
  trash.can_press = true;
  backend_->element_at = trash;
  Say("show the grid");
  Say("click");
  EXPECT_EQ((std::vector<std::string>{"element at 500,400"}), backend_->log);
  EXPECT_EQ("Should I click Delete in Mail? Say yes or no.", LastSaid());
  // The grid stays, to show where.
  EXPECT_TRUE(voice_->grid_shown());
  Say("no");
  EXPECT_EQ("Okay, I didn't click.", LastSaid());
  EXPECT_EQ(1u, backend_->log.size());
  EXPECT_TRUE(voice_->grid_shown());
  // "Cancel" answers no, and ends the grid.
  Say("click");
  Say("cancel");
  EXPECT_EQ("Okay, I didn't click.", LastSaid());
  EXPECT_FALSE(voice_->grid_shown());
  EXPECT_EQ(2u, backend_->log.size());
  Say("show the grid");

  Say("double click");
  EXPECT_EQ("Should I double click Delete in Mail? Say yes or no.",
            LastSaid());
  Say("yes");
  EXPECT_EQ("double click 500,400", backend_->log.back());
  EXPECT_FALSE(voice_->grid_shown());

  // A right click only opens a menu: no question.
  Say("show the grid");
  Say("right click");
  EXPECT_EQ("right click 500,400", backend_->log.back());
}

// Between the question and the "yes" the app may change what is under the
// point: read again, and nothing clicked unless it is the same.
TEST_F(DesktopVoiceTest, AConfirmedClickIsCheckedAgain) {
  DesktopElement trash;
  trash.role = ElementRole::kButton;
  trash.name = "Delete";
  trash.bounds = {400, 300, 200, 200};
  backend_->element_at = trash;
  Say("show the grid");
  Say("click");
  ASSERT_EQ("Should I click Delete in Mail? Say yes or no.", LastSaid());
  // Another window of the app, or an alert, is there now.
  DesktopElement erase = trash;
  erase.name = "Erase All";
  backend_->element_at = erase;
  Say("yes");
  EXPECT_EQ((std::vector<std::string>{"element at 500,400",
                                      "element at 500,400"}),
            backend_->log);
  EXPECT_EQ("The window changed. Say it again.", LastSaid());
  EXPECT_FALSE(voice_->grid_shown());

  // The window moved.
  backend_->log.clear();
  backend_->element_at = trash;
  Say("show the grid");
  Say("click");
  backend_->window->bounds = {50, 0, 1000, 800};
  Say("yes");
  EXPECT_EQ((std::vector<std::string>{"element at 500,400"}), backend_->log);
  EXPECT_EQ("The window changed. Say it again.", LastSaid());

  // Another app came to the front.
  backend_->window->bounds = {0, 0, 1000, 800};
  backend_->log.clear();
  Say("show the grid");
  Say("click");
  SwitchToAnotherApp();
  Say("yes");
  EXPECT_EQ("element at 500,400", backend_->log.back());
  EXPECT_EQ("Another app came to the front, so I stopped.", LastSaid());
}

TEST_F(DesktopVoiceTest, ClickInAWindowThatCantBeUndone) {
  Add(*backend_->window, ElementRole::kStaticText,
      "This can't be undone.", {10, 200, 300, 20}, 0);
  Say("show the grid");
  Say("click");
  EXPECT_EQ("Should I click there in Mail? Say yes or no.", LastSaid());
  Say("yes");
  EXPECT_EQ("click 500,400", backend_->log.back());
}

// What the grid's click would press: a label in a Chromium-based app is
// static text whose text is its value, and asks as the button does; what
// the app couldn't say asks with "there"; nothing there, or an ordinary
// button, is clicked at once.
TEST_F(DesktopVoiceTest, GridClickOnALabelOrSomethingUnknown) {
  DesktopElement label;
  label.role = ElementRole::kStaticText;
  label.value = "Send";
  label.bounds = {480, 390, 40, 20};
  backend_->element_at = label;
  Say("show the grid");
  Say("click");
  EXPECT_EQ("Should I click Send in Mail? Say yes or no.", LastSaid());
  Say("yes");
  EXPECT_EQ((std::vector<std::string>{"element at 500,400",
                                      "element at 500,400", "click 500,400"}),
            backend_->log);

  backend_->log.clear();
  backend_->element_at = UnknownElement();
  Say("show the grid");
  Say("double click");
  EXPECT_EQ("Should I double click there in Mail? Say yes or no.", LastSaid());
  // Read again and still unknown: the same, so the "yes" holds.
  Say("yes");
  EXPECT_EQ(
      (std::vector<std::string>{"element at 500,400", "element at 500,400",
                                "double click 500,400"}),
      backend_->log);

  backend_->log.clear();
  backend_->element_at.reset();
  Say("show the grid");
  Say("click");
  EXPECT_EQ((std::vector<std::string>{"element at 500,400", "click 500,400"}),
            backend_->log);

  backend_->log.clear();
  DesktopElement reply;
  reply.role = ElementRole::kButton;
  reply.name = "Reply";
  reply.bounds = {450, 380, 100, 40};
  reply.can_press = true;
  backend_->element_at = reply;
  Say("show the grid");
  Say("click");
  EXPECT_EQ((std::vector<std::string>{"element at 500,400", "click 500,400"}),
            backend_->log);
  EXPECT_EQ("Clicked.", LastSaid());
}

// Between the question and the "yes", what the app couldn't say became
// something it can: nothing is clicked.
TEST_F(DesktopVoiceTest, AnUnknownElementThatChangesIsNotClicked) {
  backend_->element_at = UnknownElement();
  Say("show the grid");
  Say("click");
  ASSERT_EQ("Should I click there in Mail? Say yes or no.", LastSaid());
  DesktopElement trash;
  trash.role = ElementRole::kButton;
  trash.name = "Delete";
  trash.bounds = {400, 300, 200, 200};
  backend_->element_at = trash;
  Say("yes");
  EXPECT_EQ(
      (std::vector<std::string>{"element at 500,400", "element at 500,400"}),
      backend_->log);
  EXPECT_EQ("The window changed. Say it again.", LastSaid());
}

// A label is named by its text: the "yes" was for "Send", so a "Delete"
// that took its place, the same size, isn't clicked.
TEST_F(DesktopVoiceTest, ALabelWhoseTextChangedIsNotClicked) {
  DesktopElement label;
  label.role = ElementRole::kStaticText;
  label.value = "Send";
  label.bounds = {480, 390, 40, 20};
  backend_->element_at = label;
  Say("show the grid");
  Say("click");
  ASSERT_EQ("Should I click Send in Mail? Say yes or no.", LastSaid());
  backend_->element_at->value = "Delete";
  Say("yes");
  EXPECT_EQ(
      (std::vector<std::string>{"element at 500,400", "element at 500,400"}),
      backend_->log);
  EXPECT_EQ("The window changed. Say it again.", LastSaid());

  // A field's value is what was typed in it: not compared.
  DesktopElement field;
  field.role = ElementRole::kTextField;
  field.name = "Send to";
  field.value = "ana@example.com";
  field.bounds = {400, 380, 300, 40};
  backend_->element_at = field;
  backend_->log.clear();
  Say("show the grid");
  Say("click");
  ASSERT_EQ("Should I click Send to in Mail? Say yes or no.", LastSaid());
  backend_->element_at->value = "ana@example.co";
  Say("yes");
  EXPECT_EQ("click 500,400", backend_->log.back());
}

// What the app couldn't say may have been a pop-up button (a web page's
// list box in Safari): after it is clicked, return asks as it does in an
// open menu.
TEST_F(DesktopVoiceTest, AnUnknownElementClickedMayOpenAMenu) {
  backend_->element_at = UnknownElement();
  Say("show the grid");
  Say("click");
  ASSERT_EQ("Should I click there in Mail? Say yes or no.", LastSaid());
  Say("yes");
  EXPECT_EQ("click 500,400", backend_->log.back());
  backend_->log.clear();
  Say("press return");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_EQ("Should I press Return in Mail? Say yes or no.", LastSaid());
  Say("no");
  Say("press escape");
  backend_->log.clear();
  Say("press return");
  EXPECT_EQ((std::vector<std::string>{"keys return"}), backend_->log);

  // Nothing there (a canvas): no menu.
  backend_->element_at.reset();
  Say("show the grid");
  Say("click");
  backend_->log.clear();
  Say("press return");
  EXPECT_EQ((std::vector<std::string>{"keys return"}), backend_->log);
}

TEST_F(DesktopVoiceTest, LateYesForAClick) {
  DesktopElement send;
  send.role = ElementRole::kButton;
  send.name = "Send";
  backend_->element_at = send;
  Say("show the grid");
  Say("click");
  ASSERT_TRUE(voice_->expecting_yes_no());
  task_environment_.FastForwardBy(DesktopVoice::kConfirmationTimeout +
                                  base::Seconds(1));
  voice::VoiceCommand yes;
  yes.kind = voice::VoiceCommandKind::kYes;
  voice_->Handle(yes);
  EXPECT_EQ((std::vector<std::string>{"element at 500,400"}), backend_->log);
}

TEST_F(DesktopVoiceTest, GridInReadOnlyAndBlockedApps) {
  UseTerminal();
  Say("show the grid");
  EXPECT_FALSE(voice_->grid_shown());
  EXPECT_EQ("I only read Terminal; I don't press or type there.", LastSaid());
  backend_->window->app.name = "1Password";
  backend_->window->app.bundle_id = "com.1password.1password";
  Say("show the grid");
  EXPECT_FALSE(voice_->grid_shown());
  EXPECT_NE(std::string::npos, LastSaid().find("I don't act in 1Password"));
}

TEST_F(DesktopVoiceTest, NoGridOverAWindowWithNoArea) {
  backend_->window->bounds = {0, 0, 2, 2};
  backend_->window->elements[0].bounds = {0, 0, 2, 2};
  Say("show the grid");
  EXPECT_FALSE(voice_->grid_shown());
  EXPECT_EQ("I can't show the grid over this window.", LastSaid());
}

TEST_F(DesktopVoiceTest, StaleGrid) {
  Say("show the grid");
  // The user switches apps by hand: the grid goes before anything is said.
  SwitchToAnotherApp();
  voice_->HideStaleNumbers();
  EXPECT_FALSE(voice_->grid_shown());
  EXPECT_FALSE(numbers_.shown());

  // The window moves or resizes under it: nothing is clicked.
  backend_->front.reset();
  Say("show the grid");
  backend_->window->bounds = {100, 0, 1000, 800};
  Say("click");
  EXPECT_TRUE(backend_->log.empty());
  EXPECT_FALSE(voice_->grid_shown());
  EXPECT_EQ("The window moved, so I hid the grid. Say show the grid again.",
            LastSaid());
}

TEST_F(DesktopVoiceTest, CancelDropsQuestionsAndTheGrid) {
  Say("show the grid");
  Say("press command q");
  ASSERT_TRUE(voice_->expecting_yes_no());
  voice_->Cancel();
  EXPECT_FALSE(voice_->expecting_yes_no());
  EXPECT_FALSE(voice_->grid_shown());
  EXPECT_FALSE(numbers_.shown());

  // "Stop" said: the same, and voice mode stops too.
  Say("show the grid");
  EXPECT_EQ(DesktopVoice::Outcome::kNotHandled, Say("stop"));
  EXPECT_FALSE(voice_->grid_shown());
  EXPECT_TRUE(backend_->log.empty());
}

TEST_F(DesktopVoiceTest, SpanishKeysEditingAndGrid) {
  delegate_.language = Language::kSpanish;
  Say("pulsa comando s");
  EXPECT_EQ("keys command+s", backend_->log.back());
  EXPECT_EQ("He pulsado Comando S.", LastSaid());
  Say("copia eso");
  EXPECT_EQ("keys command+c", backend_->log.back());
  EXPECT_EQ("Copiado.", LastSaid());
  Say("pulsa comando q");
  EXPECT_EQ("¿Pulso Comando Q en Mail? Di sí o no.", LastSaid());
  Say("sí");
  EXPECT_EQ("keys command+q", backend_->log.back());
  Say("pulsa comando opción escape");
  EXPECT_EQ("No pulso Comando Opción Escape: es un atajo del propio sistema.",
            LastSaid());

  backend_->log.clear();
  Say("muestra la cuadrícula");
  EXPECT_TRUE(voice_->grid_shown());
  EXPECT_EQ("Di un número para acercarte, o di clic.", LastSaid());
  Say("5");
  Say("vuelve");
  EXPECT_EQ((DesktopRect{0, 0, 1000, 800}), numbers_.grid_area);
  Say("haz clic");
  EXPECT_EQ("click 500,400", backend_->log.back());
  EXPECT_EQ("He hecho clic.", LastSaid());
}

}  // namespace
}  // namespace desktop
}  // namespace molt_ai
