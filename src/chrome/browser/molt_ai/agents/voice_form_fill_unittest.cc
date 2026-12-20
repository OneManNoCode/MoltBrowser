// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/agents/voice_form_fill.h"

#include <string>
#include <utility>
#include <vector>

#include "testing/gtest/include/gtest/gtest.h"

namespace molt_ai {
namespace voice_form_fill {
namespace {

TEST(VoiceFormFillTest, AsksToFillFromProfile) {
  for (const char* said : {
           "fill this form with my details",
           "Fill in the form with my details, please.",
           "fill out my info",
           "please fill it in with my saved details",
           "autofill my address",
           "complete the form using my contact details",
           "populate the fields with my personal information",
           "FILL THE FORM WITH MY PROFILE",
           "rellena el formulario con mis datos",
           "completa el formulario con mi información",
           "llena esto con mi dirección",
       }) {
    EXPECT_TRUE(AsksToFillFromProfile(said)) << said;
  }
}

TEST(VoiceFormFillTest, OtherRequestsAreNotProfileFills) {
  for (const char* said : {
           "",
           "fill this form",                       // whose details?
           "show me my details",                   // no fill
           "fill the cart with my favourite snacks",
           "find a train to Lyon tomorrow morning",
           "type my details",                      // the grammar's TYPE
           "fill in the email with ada at example dot com",
       }) {
    EXPECT_FALSE(AsksToFillFromProfile(said)) << said;
  }
}

TEST(VoiceFormFillTest, DetailsMustFollowMyClosely) {
  EXPECT_TRUE(AsksToFillFromProfile("fill with my own saved details"));
  EXPECT_FALSE(
      AsksToFillFromProfile("fill my very long list of saved details"));
}

TEST(VoiceFormFillTest, ProfileDataIsSortedAndCleaned) {
  std::vector<std::pair<std::string, std::string>> entries = {
      {"email", "ada@example.com"},
      {"full_name", "Ada\nLovelace"},
      {"city", "   "},              // blank: left out
      {"bad key", "x"},             // not a key: left out
      {"", "y"},                    // empty key: left out
      {"phone", "+1 555 0100\t"},
  };
  EXPECT_EQ(FormatProfileData(std::move(entries)),
            "email: ada@example.com\n"
            "full_name: Ada Lovelace\n"
            "phone: +1 555 0100 \n");
  EXPECT_EQ(FormatProfileData({}), "");
  EXPECT_EQ(FormatProfileData({{"city", ""}}), "");
}

TEST(VoiceFormFillTest, ProfileDataIsCapped) {
  // A long value is cut at a character, never inside one.
  std::string long_value;
  for (int i = 0; i < 400; ++i) {
    long_value += "\xC3\xA9";  // é
  }
  const std::string data = FormatProfileData({{"city", long_value}});
  ASSERT_EQ(data.substr(0, 6), "city: ");
  EXPECT_EQ(data.size(), 6u + 2 * kMaxValueChars + 1);

  std::vector<std::pair<std::string, std::string>> many;
  for (int i = 0; i < 60; ++i) {
    many.emplace_back("k" + std::to_string(100 + i), "v");
  }
  const std::string capped = FormatProfileData(std::move(many));
  size_t lines = 0;
  for (char c : capped) {
    lines += c == '\n';
  }
  EXPECT_EQ(lines, kMaxEntries);
}

}  // namespace
}  // namespace voice_form_fill
}  // namespace molt_ai
