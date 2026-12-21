// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/agents/voice_form_fill.h"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace molt_ai {
namespace voice_form_fill {

namespace {

// The words of an utterance: ASCII letters folded to lower case, split at
// every ASCII character that isn't a letter or a digit (bytes of other
// characters, accented letters among them, stay in their word). At most
// kMaxWords words are looked at.
constexpr size_t kMaxWords = 200;

std::vector<std::string> Words(std::string_view text) {
  std::vector<std::string> words;
  std::string word;
  auto flush = [&] {
    if (!word.empty() && words.size() < kMaxWords) {
      words.push_back(std::move(word));
    }
    word.clear();
  };
  for (char ch : text) {
    const unsigned char c = static_cast<unsigned char>(ch);
    if (c >= 'A' && c <= 'Z') {
      word += static_cast<char>(c - 'A' + 'a');
    } else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c >= 0x80) {
      word += ch;
    } else {
      flush();
    }
  }
  flush();
  return words;
}

template <size_t N>
bool OneOf(const std::string& word,
           const std::array<std::string_view, N>& list) {
  return std::find(list.begin(), list.end(), word) != list.end();
}

constexpr std::array<std::string_view, 12> kFillVerbs = {
    "fill",     "autofill", "complete", "populate", "rellena", "rellenar",
    "rellename", "llena",   "llenar",   "llename",  "completa", "completar"};

// "my" / "mi" / "mis", then within kNounReach words one of these.
constexpr std::array<std::string_view, 3> kPossessives = {"my", "mi", "mis"};
constexpr std::array<std::string_view, 14> kProfileNouns = {
    "details", "detail",    "info",        "information", "profile",
    "address", "data",      "datos",       "informacion", "información",
    "perfil",  "direccion", "dirección",   "contact"};
constexpr size_t kNounReach = 3;

bool IsWordByte(unsigned char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
         (c >= '0' && c <= '9') || c == '_';
}

bool IsBlank(std::string_view text) {
  return std::all_of(text.begin(), text.end(), [](char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
  });
}

// |text| on one line: ASCII control characters and DEL become spaces.
std::string OneLine(std::string_view text) {
  std::string out(text);
  for (char& ch : out) {
    const unsigned char c = static_cast<unsigned char>(ch);
    if (c < 0x20 || c == 0x7F) {
      ch = ' ';
    }
  }
  return out;
}

// The first |max_chars| code points of |text| (cut at a character's
// start, never inside one).
std::string_view TruncateChars(std::string_view text, size_t max_chars) {
  size_t chars = 0;
  for (size_t i = 0; i < text.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    if ((c & 0xC0) != 0x80) {
      if (chars == max_chars) {
        return text.substr(0, i);
      }
      ++chars;
    }
  }
  return text;
}

}  // namespace

bool AsksToFillFromProfile(std::string_view heard) {
  const std::vector<std::string> words = Words(heard);
  bool verb = false;
  bool details = false;
  for (size_t i = 0; i < words.size(); ++i) {
    if (OneOf(words[i], kFillVerbs)) {
      verb = true;
    }
    if (!details && OneOf(words[i], kPossessives)) {
      for (size_t j = i + 1; j < words.size() && j <= i + kNounReach; ++j) {
        if (OneOf(words[j], kProfileNouns)) {
          details = true;
          break;
        }
      }
    }
  }
  return verb && details;
}

std::string FormatProfileData(
    std::vector<std::pair<std::string, std::string>> entries) {
  std::vector<std::pair<std::string, std::string>> kept;
  for (auto& [key, value] : entries) {
    if (key.empty() || key.size() > kMaxKeyChars ||
        !std::all_of(key.begin(), key.end(), [](char c) {
          return IsWordByte(static_cast<unsigned char>(c));
        })) {
      continue;
    }
    if (IsBlank(value)) {
      continue;
    }
    kept.emplace_back(
        std::move(key),
        std::string(TruncateChars(OneLine(value), kMaxValueChars)));
  }
  std::sort(kept.begin(), kept.end());
  if (kept.size() > kMaxEntries) {
    kept.resize(kMaxEntries);
  }
  std::string out;
  for (const auto& [key, value] : kept) {
    out += key + ": " + value + "\n";
  }
  return std::string(TruncateChars(out, kMaxDataChars));
}

}  // namespace voice_form_fill
}  // namespace molt_ai
