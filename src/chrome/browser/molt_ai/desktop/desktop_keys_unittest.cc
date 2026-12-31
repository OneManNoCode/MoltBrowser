// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/desktop/desktop_keys.h"

#include <optional>
#include <string_view>
#include <vector>

#include "chrome/browser/molt_ai/desktop/desktop_logic.h"
#include "chrome/browser/molt_ai/voice/spoken_keys.h"
#include "chrome/browser/molt_ai/voice/voice_command.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace molt_ai {
namespace desktop {
namespace {

using voice::KeyChord;
using voice::KeyName;
using voice::KeyPress;
using voice::VoiceCommandKind;

// The keys as said in English ("command q"), read by ParseKeyPress().
KeyPress Keys(std::string_view words) {
  const std::optional<KeyPress> press =
      voice::ParseKeyPress(words, voice::Language::kEnglish);
  EXPECT_TRUE(press.has_value()) << words;
  return press.value_or(KeyPress());
}

KeyRule Rule(std::string_view words, AppAccess access = AppAccess::kFull) {
  return RuleForKeys(Keys(words), access);
}

TEST(DesktopKeysTest, OrdinaryKeysAreAllowed) {
  for (std::string_view words : {"command s",
                                 "command c",
                                 "command v",
                                 "command z",
                                 "command shift z",
                                 "command a",
                                 "command t",
                                 "command n",
                                 "command shift 4",
                                 "escape",
                                 "return",
                                 "tab",
                                 "shift tab",
                                 "space",
                                 "down arrow 3 times",
                                 "option delete",
                                 "delete",
                                 "forward delete",
                                 "f5",
                                 "command 1",
                                 "control a",
                                 "a",
                                 "the a key 5 times",
                                 "page down",
                                 "command tab"}) {
    EXPECT_EQ(Rule(words), KeyRule::kAllowed) << words;
  }
}

TEST(DesktopKeysTest, SystemChordsAreRefused) {
  for (std::string_view words :
       {// Force Quit, and force quitting the app in front at once.
        "command option escape", "command option shift escape",
        "control command option escape",
        // Lock the screen.
        "control command q", "control command option q",
        // Log out, with and without asking.
        "command shift q", "command option shift q",
        "control command shift q"}) {
    for (AppAccess access :
         {AppAccess::kFull, AppAccess::kReadOnly, AppAccess::kBlocked}) {
      EXPECT_EQ(Rule(words, access), KeyRule::kRefused) << words;
    }
  }
  // Escape alone or with one of the two is fine.
  EXPECT_EQ(Rule("command escape"), KeyRule::kAllowed);
  EXPECT_EQ(Rule("option escape"), KeyRule::kAllowed);
}

TEST(DesktopKeysTest, RiskyChordsNeedAYes) {
  for (std::string_view words :
       {// Quit, and quit closing every window.
        "command q", "command option q",
        // Close a window, all of them.
        "command w", "command option w", "command shift w",
        // Trash, empty it, delete at once, "Don't Save".
        "command delete", "command backspace", "command shift delete",
        "command option shift delete", "command option delete",
        "command forward delete",
        // Send.
        "command return", "command enter", "command shift return",
        "command shift d",
        // "Don't Save" in a save sheet.
        "command d", "command option d",
        // Repeated, still one "yes" for all of them.
        "command w 3 times"}) {
    EXPECT_EQ(Rule(words), KeyRule::kConfirm) << words;
  }
  // The same letters without command are not.
  EXPECT_EQ(Rule("q"), KeyRule::kAllowed);
  EXPECT_EQ(Rule("shift w"), KeyRule::kAllowed);
  EXPECT_EQ(Rule("d"), KeyRule::kAllowed);
  EXPECT_EQ(Rule("control d"), KeyRule::kAllowed);
  EXPECT_EQ(Rule("control delete"), KeyRule::kAllowed);
  EXPECT_EQ(Rule("option return"), KeyRule::kAllowed);
}

TEST(DesktopKeysTest, ReadOnlyAppsOnlyMove) {
  for (std::string_view words :
       {"up", "down arrow", "left", "right 5 times", "page up", "page down",
        "home", "end", "shift down", "shift end", "shift page up"}) {
    EXPECT_EQ(Rule(words, AppAccess::kReadOnly), KeyRule::kAllowed) << words;
  }
  for (std::string_view words :
       {"return",    "enter",     "tab",        "space",       "escape",
        "delete",    "a",         "the a key",  "5 twice",     "f5",
        "command c", "command v", "command up", "option left", "control a",
        "control c", "command q", "command w",  "command k",   "forward delete",
        "shift a"}) {
    EXPECT_EQ(Rule(words, AppAccess::kReadOnly), KeyRule::kRefused) << words;
  }
}

TEST(DesktopKeysTest, BlockedAppsGetNothing) {
  for (std::string_view words :
       {"up", "down arrow", "page down", "escape", "command c", "a", "f5",
        "return", "command q"}) {
    EXPECT_EQ(Rule(words, AppAccess::kBlocked), KeyRule::kRefused) << words;
  }
}

TEST(DesktopKeysTest, MalformedPressesAreRefused) {
  KeyPress none;
  EXPECT_EQ(RuleForKeys(none, AppAccess::kFull), KeyRule::kRefused);

  KeyPress press = Keys("down arrow");
  press.count = 0;
  EXPECT_EQ(RuleForKeys(press, AppAccess::kFull), KeyRule::kRefused);
  press.count = voice::kMaxKeyRepeat + 1;
  EXPECT_EQ(RuleForKeys(press, AppAccess::kFull), KeyRule::kRefused);
  press.count = voice::kMaxKeyRepeat;
  EXPECT_EQ(RuleForKeys(press, AppAccess::kFull), KeyRule::kAllowed);

  KeyPress letter = Keys("a");
  letter.chord.character = 'A';
  EXPECT_EQ(RuleForKeys(letter, AppAccess::kFull), KeyRule::kRefused);
  letter.chord.character = '\n';
  EXPECT_EQ(RuleForKeys(letter, AppAccess::kFull), KeyRule::kRefused);

  KeyPress digit = Keys("5");
  digit.chord.character = 'x';
  EXPECT_EQ(RuleForKeys(digit, AppAccess::kFull), KeyRule::kRefused);

  KeyPress function = Keys("f5");
  function.chord.function = 13;
  EXPECT_EQ(RuleForKeys(function, AppAccess::kFull), KeyRule::kRefused);
  function.chord.function = 0;
  EXPECT_EQ(RuleForKeys(function, AppAccess::kFull), KeyRule::kRefused);

  KeyPress unknown = Keys("escape");
  unknown.chord.key =
      static_cast<KeyName>(static_cast<int>(voice::kLastKeyName) + 1);
  EXPECT_EQ(RuleForKeys(unknown, AppAccess::kFull), KeyRule::kRefused);
}

TEST(DesktopKeysTest, EditCommands) {
  const auto expect = [](VoiceCommandKind kind,
                         std::vector<std::string_view> words) {
    std::vector<KeyPress> keys;
    for (std::string_view w : words) {
      keys.push_back(Keys(w));
    }
    EXPECT_EQ(KeysForEditCommand(kind), keys) << static_cast<int>(kind);
  };
  expect(VoiceCommandKind::kSelectAll, {"command a"});
  expect(VoiceCommandKind::kCopy, {"command c"});
  expect(VoiceCommandKind::kCut, {"command x"});
  expect(VoiceCommandKind::kPaste, {"command v"});
  expect(VoiceCommandKind::kUndo, {"command z"});
  expect(VoiceCommandKind::kDeleteLastWord, {"option delete"});
  expect(VoiceCommandKind::kClearField, {"command a", "delete"});
  expect(VoiceCommandKind::kNewLine, {"option return"});
  expect(VoiceCommandKind::kSubmit, {"return"});
}

TEST(DesktopKeysTest, OtherCommandsPressNothing) {
  size_t with_keys = 0;
  for (size_t k = 0; k < voice::kVoiceCommandKindCount; ++k) {
    const auto kind = static_cast<VoiceCommandKind>(k);
    const std::vector<KeyPress> keys = KeysForEditCommand(kind);
    if (keys.empty()) {
      continue;
    }
    ++with_keys;
    // Every edit command's keys may be pressed in an ordinary app without
    // a "yes", and none in a read-only or blocked one.
    for (const KeyPress& press : keys) {
      EXPECT_EQ(RuleForKeys(press, AppAccess::kFull), KeyRule::kAllowed) << k;
      EXPECT_EQ(RuleForKeys(press, AppAccess::kReadOnly), KeyRule::kRefused)
          << k;
      EXPECT_EQ(RuleForKeys(press, AppAccess::kBlocked), KeyRule::kRefused)
          << k;
    }
  }
  EXPECT_EQ(with_keys, 9u);
  EXPECT_TRUE(KeysForEditCommand(VoiceCommandKind::kType).empty());
  EXPECT_TRUE(KeysForEditCommand(VoiceCommandKind::kChoose).empty());
  EXPECT_TRUE(KeysForEditCommand(VoiceCommandKind::kReadBack).empty());
}

}  // namespace
}  // namespace desktop
}  // namespace molt_ai
