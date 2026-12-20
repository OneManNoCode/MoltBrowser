// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// Filling a form from the saved profile by voice (docs/design/
// TOUCHLESS_BROWSING.md §6.2, "Filling a form with saved details";
// docs/design/COMET_PARITY.md): "fill this form with my details" is a run
// of the web agent's planner (voice_agent_planner.h) in fill-only mode:
//
//   - the goal is the browser's own (kProfileFillGoal), not what was heard,
//     so the run's scope is the page's origin alone;
//   - the saved profile (molt_ai/profile) is the run's DATA, read by the
//     browser, never sent by a page; with no profile the browser says so
//     and nothing runs;
//   - the model may only fill text fields, choose options, scroll and stop
//     (no navigation, no click, no submit, no site tool): the user submits
//     with "submit", which asks first as every form submit does;
//   - every fill waits for a spoken "yes" (WebAgent::SetUserData()), and
//     never touches a password, payment-card or one-time-code field, or a
//     field that already holds text.
//
// Std-only: unit-tested in molt_ai_unittests.

#ifndef CHROME_BROWSER_MOLT_AI_AGENTS_VOICE_FORM_FILL_H_
#define CHROME_BROWSER_MOLT_AI_AGENTS_VOICE_FORM_FILL_H_

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace molt_ai {
namespace voice_form_fill {

// The run's goal (the agent's trusted GOAL line). It names no site.
inline constexpr char kProfileFillGoal[] =
    "Fill in the form on this page with my saved details.";

// Caps on the profile as DATA (the chat's /fill ai uses the same).
inline constexpr size_t kMaxEntries = 40;
inline constexpr size_t kMaxKeyChars = 40;
inline constexpr size_t kMaxValueChars = 300;
inline constexpr size_t kMaxDataChars = 4000;

// Whether |heard| asks to fill the page's form from the saved profile:
// a fill verb ("fill", "fill in", "fill out", "complete", "autofill",
// "populate"; Spanish "rellena", "llena", "completa") and the user's saved
// details ("my details", "my info", "my information", "my profile", "my
// address", "my contact details", "my saved details"; Spanish "mis datos",
// "mi información", "mi perfil", "mi dirección"). Case and punctuation
// don't count. Anything else is an ordinary request for the planner.
bool AsksToFillFromProfile(std::string_view heard);

// The profile as DATA: one "key: value" line per entry whose key is 1 to
// kMaxKeyChars ASCII letters, digits or '_' and whose value isn't blank,
// in key order; values put on one line (control characters become spaces)
// and cut to kMaxValueChars code points; at most kMaxEntries entries and
// kMaxDataChars code points in all. "" when nothing is left.
std::string FormatProfileData(
    std::vector<std::pair<std::string, std::string>> entries);

}  // namespace voice_form_fill
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_AGENTS_VOICE_FORM_FILL_H_
