// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// Saved preferences (docs/design/COMET_PARITY.md, build order 6): what the
// user asked voice mode to remember about them ("remember that I prefer
// aisle seats"), kept on the device in the profile's learning file
// (voice_learning_store.h) and given to the web agent's runs started by
// voice, apart from the goal, as data (agent_prompt.h: MY PREFERENCES).
//
// Kept as said, cleaned (SpeechSafeText()), one line, at most
// kMaxPreferenceChars code points and kMaxPreferences of them (the oldest
// dropped first). Never kept: anything that looks like a password, a code
// or an account, card or phone number (LooksSecret()): those belong in the
// vault, not in a prompt.
//
// Std-only: molt_ai_unittests and the standalone harness build it.

#ifndef CHROME_BROWSER_MOLT_AI_VOICE_VOICE_PREFERENCES_H_
#define CHROME_BROWSER_MOLT_AI_VOICE_VOICE_PREFERENCES_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace molt_ai {
namespace voice {

inline constexpr size_t kMaxPreferences = 50;
inline constexpr size_t kMaxPreferenceChars = 160;
// What the agent is given, at most (the newest preferences first kept).
inline constexpr size_t kMaxPreferencesForAgentBytes = 2048;

struct SavedPreference {
  std::string text;
  // When it was said (Unix seconds).
  int64_t saved = 0;
};

// |said| (the words after "remember that") as it is kept: cleaned, one
// line, capped, "i" written "I" and the first letter a capital. "" when it
// says nothing to keep ("this", "it", a word too short).
std::string PreferenceText(std::string_view said);

// Whether |text| holds what is never kept: a password, PIN, code or
// security answer, or an account, card, routing or social security
// number (English or Spanish words), or a run of 6 digits or more.
bool LooksSecret(std::string_view text);

enum class PreferenceAdded {
  kAdded,
  // The same words (folded) are kept already: its time is refreshed.
  kAlreadyKept,
  // PreferenceText() is empty, or LooksSecret(): nothing is kept.
  kRefused,
};

// |said| kept in |preferences| (oldest first), at |now_unix|; past
// kMaxPreferences the oldest go.
PreferenceAdded AddPreference(std::vector<SavedPreference>& preferences,
                              std::string_view said,
                              int64_t now_unix);

// The indices of the preferences |about| names: each of its words (folded,
// short common words left out when others remain) is one of the
// preference's words, or the start of one (4 letters at least: "seat"
// names "seats"). None when |about| is empty.
std::vector<size_t> MatchPreferences(
    const std::vector<SavedPreference>& preferences,
    std::string_view about);

// Removes the preferences |about| names (MatchPreferences()); returns how
// many.
size_t ForgetPreferences(std::vector<SavedPreference>& preferences,
                         std::string_view about);

// What the web agent is given: one "- text" line per preference, the
// newest kept when they don't all fit kMaxPreferencesForAgentBytes,
// oldest first. "" when there are none.
std::string PreferencesForAgent(
    const std::vector<SavedPreference>& preferences);

}  // namespace voice
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_VOICE_VOICE_PREFERENCES_H_
