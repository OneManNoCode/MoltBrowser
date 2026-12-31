// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/desktop/desktop_voice.h"

#include <memory>
#include <string>
#include <vector>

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
  }
  void Hide() override { badges.clear(); }
  bool shown() const override { return !badges.empty(); }

  std::vector<DesktopBadge> badges;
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

  DesktopVoice::Outcome Say(const char* utterance) {
    ParseContext context;
    context.language = delegate_.language;
    context.expecting_yes_no = voice_->expecting_yes_no();
    context.expecting_choice = numbers_.shown();
    return voice_->Handle(ParseVoiceCommand(utterance, context));
  }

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

}  // namespace
}  // namespace desktop
}  // namespace molt_ai
