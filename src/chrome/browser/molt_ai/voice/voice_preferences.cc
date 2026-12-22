// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/voice/voice_preferences.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <utility>

#include "chrome/browser/molt_ai/voice/page_map_text.h"
#include "chrome/browser/molt_ai/voice/spoken_text.h"

namespace molt_ai {
namespace voice {

namespace {

// Fewer letters than this is no preference ("no", "ok").
constexpr size_t kMinPreferenceBytes = 3;
// A word of |about| this long names the preference's words it starts.
constexpr size_t kMinPrefixBytes = 4;
// Digits in a row (spaces and dashes between them allowed) that read as a
// number never kept.
constexpr size_t kMaxDigitRun = 6;

// What "remember that ..." says when it says nothing.
constexpr std::array<std::string_view, 9> kNothing = {
    "this", "that", "it", "esto", "eso", "lo", "something", "algo", "me"};

// Words (folded) that make a preference a secret.
constexpr std::array<std::string_view, 25> kSecretPhrases = {
    "password",
    "passcode",
    "passphrase",
    "pin",
    "pin code",
    "cvv",
    "cvc",
    "security code",
    "security question",
    "verification code",
    "one time code",
    "ssn",
    "social security",
    "card number",
    "credit card",
    "account number",
    "routing number",
    "iban",
    "contrasena",
    "clave",
    "codigo de seguridad",
    "codigo de verificacion",
    "numero de tarjeta",
    "numero de cuenta",
    "seguro social",
};

// Common words left out of what "forget my preference about ..." names
// when others remain.
constexpr std::array<std::string_view, 24> kCommonWords = {
    "i",  "my",  "me",    "the", "a",   "an",  "that", "to",
    "of", "for", "about", "on",  "in",  "que", "de",   "la",
    "el", "mi",  "mis",   "los", "las", "un",  "una",  "sobre",
};

template <size_t N>
bool Contains(const std::array<std::string_view, N>& list,
              std::string_view word) {
  return std::find(list.begin(), list.end(), word) != list.end();
}

std::vector<std::string_view> Words(std::string_view folded) {
  std::vector<std::string_view> words;
  size_t start = 0;
  while (start < folded.size()) {
    size_t end = folded.find(' ', start);
    if (end == std::string_view::npos) {
      end = folded.size();
    }
    if (end > start) {
      words.push_back(folded.substr(start, end - start));
    }
    start = end + 1;
  }
  return words;
}

// |phrase| (folded, words joined by one space) is words of |folded|.
bool HasPhrase(std::string_view folded, std::string_view phrase) {
  size_t at = 0;
  while ((at = folded.find(phrase, at)) != std::string_view::npos) {
    const bool starts = at == 0 || folded[at - 1] == ' ';
    const size_t end = at + phrase.size();
    const bool ends = end == folded.size() || folded[end] == ' ';
    if (starts && ends) {
      return true;
    }
    at = end;
  }
  return false;
}

bool IsAsciiLower(char c) {
  return c >= 'a' && c <= 'z';
}

// Whether |word| (folded) names |kept| (folded): the same, or the start of
// it, or it the start of |word|, the shorter kMinPrefixBytes at least.
bool Names(std::string_view word, std::string_view kept) {
  if (word == kept) {
    return true;
  }
  const std::string_view shorter = word.size() < kept.size() ? word : kept;
  const std::string_view longer = word.size() < kept.size() ? kept : word;
  return shorter.size() >= kMinPrefixBytes &&
         longer.substr(0, shorter.size()) == shorter;
}

}  // namespace

std::string PreferenceText(std::string_view said) {
  std::string text = SpeechSafeText(said, kMaxPreferenceChars);
  // "remember that ..." heard as "remember that that ...".
  for (std::string_view lead : {"that ", "That ", "que ", "Que "}) {
    if (text.size() > lead.size() &&
        std::string_view(text).substr(0, lead.size()) == lead) {
      text.erase(0, lead.size());
      break;
    }
  }
  const std::string folded = FoldForComparison(text);
  if (folded.size() < kMinPreferenceBytes || Contains(kNothing, folded)) {
    return std::string();
  }
  // "i prefer aisle seats" -> "I prefer aisle seats".
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == 'i' && (i == 0 || text[i - 1] == ' ') &&
        (i + 1 == text.size() || text[i + 1] == ' ' || text[i + 1] == '\'')) {
      text[i] = 'I';
    }
  }
  if (IsAsciiLower(text[0])) {
    text[0] = static_cast<char>(text[0] - 'a' + 'A');
  }
  return text;
}

bool LooksSecret(std::string_view text) {
  size_t run = 0;
  for (char c : text) {
    if (c >= '0' && c <= '9') {
      if (++run >= kMaxDigitRun) {
        return true;
      }
    } else if (c != ' ' && c != '-' && c != '.') {
      run = 0;
    }
  }
  const std::string folded = FoldForComparison(text);
  for (std::string_view phrase : kSecretPhrases) {
    if (HasPhrase(folded, phrase)) {
      return true;
    }
  }
  return false;
}

PreferenceAdded AddPreference(std::vector<SavedPreference>& preferences,
                              std::string_view said,
                              int64_t now_unix) {
  std::string text = PreferenceText(said);
  if (text.empty() || LooksSecret(text)) {
    return PreferenceAdded::kRefused;
  }
  const std::string key = FoldForComparison(text);
  for (auto it = preferences.begin(); it != preferences.end(); ++it) {
    if (FoldForComparison(it->text) == key) {
      // Said again: kept as said now, and the newest.
      SavedPreference again = std::move(*it);
      preferences.erase(it);
      again.text = std::move(text);
      again.saved = std::max(again.saved, now_unix);
      preferences.push_back(std::move(again));
      return PreferenceAdded::kAlreadyKept;
    }
  }
  preferences.push_back({std::move(text), now_unix});
  if (preferences.size() > kMaxPreferences) {
    preferences.erase(
        preferences.begin(),
        preferences.end() - static_cast<std::ptrdiff_t>(kMaxPreferences));
  }
  return PreferenceAdded::kAdded;
}

std::vector<size_t> MatchPreferences(
    const std::vector<SavedPreference>& preferences,
    std::string_view about) {
  std::vector<size_t> matches;
  const std::string folded = FoldForComparison(about);
  std::vector<std::string_view> words = Words(folded);
  std::vector<std::string_view> named;
  std::copy_if(words.begin(), words.end(), std::back_inserter(named),
               [](std::string_view w) { return !Contains(kCommonWords, w); });
  if (!named.empty()) {
    words = std::move(named);
  }
  if (words.empty()) {
    return matches;
  }
  for (size_t i = 0; i < preferences.size(); ++i) {
    const std::string kept_folded = FoldForComparison(preferences[i].text);
    const std::vector<std::string_view> kept = Words(kept_folded);
    const bool all =
        std::all_of(words.begin(), words.end(), [&kept](std::string_view word) {
          return std::any_of(
              kept.begin(), kept.end(),
              [word](std::string_view k) { return Names(word, k); });
        });
    if (all) {
      matches.push_back(i);
    }
  }
  return matches;
}

size_t ForgetPreferences(std::vector<SavedPreference>& preferences,
                         std::string_view about) {
  const std::vector<size_t> matches = MatchPreferences(preferences, about);
  for (auto it = matches.rbegin(); it != matches.rend(); ++it) {
    preferences.erase(preferences.begin() + static_cast<std::ptrdiff_t>(*it));
  }
  return matches.size();
}

std::string PreferencesForAgent(
    const std::vector<SavedPreference>& preferences) {
  // The newest first kept, then written oldest first.
  std::vector<std::string> lines;
  size_t bytes = 0;
  for (auto it = preferences.rbegin(); it != preferences.rend(); ++it) {
    std::string line = "- " + SpeechSafeText(it->text, kMaxPreferenceChars);
    if (line.size() <= 2) {
      continue;
    }
    if (bytes + line.size() + 1 > kMaxPreferencesForAgentBytes) {
      break;
    }
    bytes += line.size() + 1;
    lines.push_back(std::move(line));
  }
  std::string out;
  for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
    out += *it;
    out += '\n';
  }
  return out;
}

}  // namespace voice
}  // namespace molt_ai
