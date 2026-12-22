// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/voice/voice_preferences.h"

#include <string>
#include <vector>

#include "testing/gtest/include/gtest/gtest.h"

namespace molt_ai {
namespace voice {
namespace {

TEST(VoicePreferencesTest, KeptAsSaid) {
  EXPECT_EQ("I prefer aisle seats", PreferenceText("i prefer aisle seats"));
  EXPECT_EQ("I prefer aisle seats",
            PreferenceText("that i prefer aisle seats"));
  EXPECT_EQ("My shoe size is 9", PreferenceText("  my shoe size is 9 "));
  EXPECT_EQ("Prefiero asiento de pasillo",
            PreferenceText("que prefiero asiento de pasillo"));
  // "I'm" keeps its capital; "it" and "in" stay as they are.
  EXPECT_EQ("I'm vegetarian, it is in my profile",
            PreferenceText("i'm vegetarian, it is in my profile"));
  // Nothing to keep.
  EXPECT_EQ("", PreferenceText("this"));
  EXPECT_EQ("", PreferenceText("that it"));
  EXPECT_EQ("", PreferenceText("eso"));
  EXPECT_EQ("", PreferenceText("ok"));
  EXPECT_EQ("", PreferenceText(""));
  // One line, no control characters, capped.
  EXPECT_EQ("I like tea and coffee",
            PreferenceText("i like tea\nand\x01 coffee"));
  EXPECT_LE(PreferenceText(std::string(1000, 'a')).size(), kMaxPreferenceChars);
}

TEST(VoicePreferencesTest, SecretsAreNeverKept) {
  EXPECT_TRUE(LooksSecret("My password is hunter2"));
  EXPECT_TRUE(LooksSecret("my PIN is 4321"));
  EXPECT_TRUE(LooksSecret("my card number ends in 12"));
  EXPECT_TRUE(LooksSecret("my phone is 555 123 4567"));
  EXPECT_TRUE(LooksSecret("4111-1111-1111-1111"));
  EXPECT_TRUE(LooksSecret("mi contraseña es gato"));
  EXPECT_TRUE(LooksSecret("el número de tarjeta"));
  EXPECT_FALSE(LooksSecret("I prefer aisle seats"));
  EXPECT_FALSE(LooksSecret("my shoe size is 9 and a half"));
  EXPECT_FALSE(LooksSecret("I like pinot noir"));
  EXPECT_FALSE(LooksSecret("flights before 10 am"));

  std::vector<SavedPreference> kept;
  EXPECT_EQ(PreferenceAdded::kRefused,
            AddPreference(kept, "my password is hunter2", 100));
  EXPECT_EQ(PreferenceAdded::kRefused, AddPreference(kept, "it", 100));
  EXPECT_TRUE(kept.empty());
}

TEST(VoicePreferencesTest, AddedOnceNewestLast) {
  std::vector<SavedPreference> kept;
  EXPECT_EQ(PreferenceAdded::kAdded,
            AddPreference(kept, "i prefer aisle seats", 100));
  EXPECT_EQ(PreferenceAdded::kAdded,
            AddPreference(kept, "I'm vegetarian", 200));
  EXPECT_EQ(PreferenceAdded::kAlreadyKept,
            AddPreference(kept, "I prefer aisle seats.", 300));
  ASSERT_EQ(2u, kept.size());
  EXPECT_EQ("I'm vegetarian", kept[0].text);
  EXPECT_EQ("I prefer aisle seats.", kept[1].text);
  EXPECT_EQ(300, kept[1].saved);

  for (int i = 0; i < 60; ++i) {
    AddPreference(
        kept,
        "I like color " + std::string(1, 'a' + i % 26) + std::to_string(i),
        1000 + i);
  }
  EXPECT_EQ(kMaxPreferences, kept.size());
  EXPECT_EQ("I like color h59", kept.back().text);
}

TEST(VoicePreferencesTest, ForgottenByWhatTheyAreAbout) {
  std::vector<SavedPreference> kept;
  AddPreference(kept, "I prefer aisle seats", 1);
  AddPreference(kept, "I'm vegetarian", 2);
  AddPreference(kept, "Window seats on night flights", 3);

  EXPECT_EQ(std::vector<size_t>({0, 2}), MatchPreferences(kept, "seat"));
  EXPECT_EQ(std::vector<size_t>({0}),
            MatchPreferences(kept, "i prefer aisle seats"));
  EXPECT_EQ(std::vector<size_t>({1}),
            MatchPreferences(kept, "about my vegetarian"));
  EXPECT_TRUE(MatchPreferences(kept, "hotels").empty());
  EXPECT_TRUE(MatchPreferences(kept, "").empty());
  // A short word names only a whole word.
  EXPECT_TRUE(MatchPreferences(kept, "ai").empty());

  EXPECT_EQ(1u, ForgetPreferences(kept, "the aisle"));
  ASSERT_EQ(2u, kept.size());
  EXPECT_EQ("I'm vegetarian", kept[0].text);
  EXPECT_EQ(0u, ForgetPreferences(kept, "aisle"));
}

TEST(VoicePreferencesTest, WhatTheAgentIsGiven) {
  std::vector<SavedPreference> kept;
  EXPECT_EQ("", PreferencesForAgent(kept));
  AddPreference(kept, "I prefer aisle seats", 1);
  AddPreference(kept, "I'm vegetarian", 2);
  EXPECT_EQ("- I prefer aisle seats\n- I'm vegetarian\n",
            PreferencesForAgent(kept));

  // Too many to fit: the newest are kept.
  kept.clear();
  for (int i = 0; i < 50; ++i) {
    kept.push_back(
        {"Preference number " + std::to_string(i) + " " + std::string(100, 'x'),
         i});
  }
  const std::string given = PreferencesForAgent(kept);
  EXPECT_LE(given.size(), kMaxPreferencesForAgentBytes);
  EXPECT_NE(std::string::npos, given.find("Preference number 49 "));
  EXPECT_EQ(std::string::npos, given.find("Preference number 0 "));
}

}  // namespace
}  // namespace voice
}  // namespace molt_ai
