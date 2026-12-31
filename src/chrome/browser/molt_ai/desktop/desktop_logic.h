// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// Desktop control's rules (docs/design/DESKTOP_CONTROL.md): which apps it
// acts in (§6), which fields it never types in, which presses need a
// spoken "yes" first, what gets a number and in which order (§4.5), how a
// spoken choice names an element (§4.3, with voice mode's own matcher),
// what is read aloud, and which commands go to the app in front (§4.1).
//
// Std-only, so molt_ai_unittests and molt_desktop_tree_fuzzer build the
// same code.

#ifndef CHROME_BROWSER_MOLT_AI_DESKTOP_DESKTOP_LOGIC_H_
#define CHROME_BROWSER_MOLT_AI_DESKTOP_DESKTOP_LOGIC_H_

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "chrome/browser/molt_ai/desktop/desktop_tree.h"
#include "chrome/browser/molt_ai/voice/spoken_choice.h"
#include "chrome/browser/molt_ai/voice/spoken_text.h"
#include "chrome/browser/molt_ai/voice/voice_command.h"

namespace molt_ai {
namespace desktop {

using voice::Language;

// ---------------------------------------------------------------------------
// Apps
// ---------------------------------------------------------------------------

enum class AppAccess : uint8_t {
  // Read, press and type.
  kFull,
  // Read only: shells, where typed text is a command (§6).
  kReadOnly,
  // Nothing beyond its name: the system's security and login prompts,
  // keychains and password managers, System Settings.
  kBlocked,
};

// By bundle id, then by name ("Passwords", anything named like a password
// manager or keychain). MoltBrowser itself is kBlocked here: its own
// windows are acted on by the browser's voice loop, never through the
// desktop path.
AppAccess AccessFor(const DesktopApp& app);

// The running or installed app |said| names (folded and compared word by
// word, then by sound), from |names|: the index, or nullopt when none is
// close or two are equally close. "browser", "MoltBrowser" and "the
// browser" are never matched here (the caller handles them).
std::optional<size_t> MatchAppName(std::string_view said,
                                   const std::vector<std::string>& names,
                                   Language language);

// |said| names the browser itself: "browser", "the browser", "Molt",
// "MoltBrowser" ("navegador" in Spanish).
bool NamesTheBrowser(std::string_view said, Language language);

// ---------------------------------------------------------------------------
// Elements
// ---------------------------------------------------------------------------

// A field the user types text into.
bool IsTextEntry(ElementRole role);

// A password, code, PIN or card field: secure, or named like one ("Password",
// "Verification code", "CVV", "Contraseña"). Never typed in, never read.
bool IsSensitiveField(const DesktopElement& element);

// Something a voice command can act on: enabled, at least 4 points each
// way, inside the window's bounds, and pressable or a field, checkbox,
// radio button, tab, link, slider or menu item.
bool IsActionable(const DesktopElement& element, const DesktopWindow& window);

// The actionable elements in reading order (top to bottom, rows within 8
// points of each other left to right), at most kMaxNumberedElements: what
// "show numbers" numbers (number n is the n-th) and what a spoken choice is
// matched against.
inline constexpr size_t kMaxNumberedElements = 500;
std::vector<int> NumberedElements(const DesktopWindow& window);

// The element's name as spoken: its name, else its value (not for a
// sensitive field), else its role word; speech-safe, at most
// kMaxSpokenNameChars. Page text: read, never a command.
inline constexpr size_t kMaxSpokenNameChars = 120;
std::string SpokenName(const DesktopElement& element);

// |numbered| (NumberedElements()) as the spoken-choice matcher's
// candidates: position n for the n-th, the number on screen when
// |numbers_shown|.
std::vector<voice::ChoiceCandidate> DesktopCandidates(
    const DesktopWindow& window,
    const std::vector<int>& numbered,
    bool numbers_shown);

// Pressing |element| needs a spoken "yes" first: its name means sending,
// deleting, paying, buying, transferring, publishing, quitting, signing
// out, erasing or discarding (English or Spanish), or the window says
// what it does can't be undone.
bool NeedsConfirmation(const DesktopElement& element,
                       const DesktopWindow& window);

// What "read this" reads: the window's title, then its text in tree order
// (names and values; nothing of a sensitive field), each piece speech-safe
// and the same piece not twice in a row, at most |max_bytes|.
std::string WindowText(const DesktopWindow& window, size_t max_bytes);

// The element "scroll" scrolls: the largest scroll area that is inside the
// window, or nullopt.
std::optional<int> ScrollTarget(const DesktopWindow& window);

// What "what's on my screen" says when the model isn't asked: the app, the
// window's title, how many things it has to press and its fields, in
// |language|. The title is page text.
std::string DescribeWindow(const DesktopWindow& window, Language language);

// ---------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------

enum class DesktopRoute : uint8_t {
  // The browser's voice loop, as with the browser in front: stop, help,
  // the AI, voice mode's settings, routines, background tasks.
  kBrowser,
  // The browser comes to the front, then the command runs there: opening a
  // site, a search, a web answer, the user's mail.
  kBrowserInFront,
  // The app in front: choosing, numbers, typing, keys and the edit
  // commands (undo included), the mouse grid, scrolling, reading,
  // switching and opening apps.
  kDesktop,
  // A command about a web page or a tab ("go back", "close this tab",
  // "pause"): said to work in the browser, nothing done.
  kBrowserOnly,
};

// Where |command| goes while another app is in front and desktop control
// is on.
DesktopRoute RouteDesktopCommand(const voice::VoiceCommand& command);

}  // namespace desktop
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_DESKTOP_DESKTOP_LOGIC_H_
