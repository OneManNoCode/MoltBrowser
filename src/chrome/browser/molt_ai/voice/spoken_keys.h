// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// Keys said aloud: "press command S", "press escape", "press down arrow 3
// times", "pulsa comando S" (docs/design/DESKTOP_CONTROL.md §2, Phase 2).
// What was said after "press" is read as one key, with or without
// modifiers, and how many times; anything else is not a key press (it is
// then a thing on screen to press, kChoose).
//
// Std-only: the grammar (voice_command.cc), desktop control and the
// fuzzers build the same code. Nothing here sends a key: desktop control
// (desktop/desktop_keys.h) decides whether a key may be pressed in an
// app, and the browser whether on a page.

#ifndef CHROME_BROWSER_MOLT_AI_VOICE_SPOKEN_KEYS_H_
#define CHROME_BROWSER_MOLT_AI_VOICE_SPOKEN_KEYS_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "chrome/browser/molt_ai/voice/spoken_text.h"

namespace molt_ai {
namespace voice {

enum class KeyName : uint8_t {
  kNone,
  kLetter,  // KeyChord::character: 'a'..'z'
  kDigit,   // KeyChord::character: '0'..'9'
  kReturn,  // "enter", "return"
  kTab,
  kSpace,
  kEscape,
  kDelete,         // backspace: "delete", "backspace"
  kForwardDelete,  // "forward delete"
  kUp,             // the arrows: "up", "up arrow", "arrow up"
  kDown,
  kLeft,
  kRight,
  kHome,
  kEnd,
  kPageUp,
  kPageDown,
  kFunction,  // KeyChord::function: 1..12 ("F5", "function 5")
};
inline constexpr KeyName kLastKeyName = KeyName::kFunction;

// One key and its modifiers. macOS names: command, control, option (also
// said "alt"), shift.
struct KeyChord {
  KeyName key = KeyName::kNone;
  char character = 0;  // kLetter, kDigit
  int function = 0;    // kFunction: 1..12
  bool command = false;
  bool control = false;
  bool option = false;
  bool shift = false;

  bool has_modifier() const { return command || control || option || shift; }
  // A letter, a digit or the space bar with no command or control: it
  // types a character. Option counts as typing too, since on macOS it
  // types one ("ß" for option S, "™" for option 2); so does shift. Where
  // typing is refused (a secure field), so is such a chord.
  bool types_character() const;
  friend bool operator==(const KeyChord&, const KeyChord&) = default;
};

// A chord and how many times ("3 times": 3).
inline constexpr int kMaxKeyRepeat = 20;
struct KeyPress {
  KeyChord chord;
  int count = 1;  // 1..kMaxKeyRepeat
  friend bool operator==(const KeyPress&, const KeyPress&) = default;
};

// Reads |words| (what came after "press", folded as spoken_text.h folds
// them) as one key press: "command s", "command shift 4", "control option
// delete", "escape", "f5", "function 5", "down arrow 3 times", "tab twice",
// "letter a", "the a key"; Spanish "comando s", "control opcion borrar",
// "flecha abajo tres veces", "escape dos veces", "la tecla a". Every word
// must be used, the modifiers come before the key, a key is named once,
// and a count above kMaxKeyRepeat (or below 1) is no key press. nullopt
// when it isn't one.
//
// In order: an article ("the"; "la", "el"), Spanish "tecla", the
// modifiers (each once, perhaps joined by "plus" / "más"), the key,
// "key" / "keys" ("tecla" when it wasn't said first), and the count: a
// number and "times" / "veces" (words that sound like a number count
// here, "tab to times"), "once", "twice", "thrice", "una vez". "f 5" is
// F5, but "f 5 times" can only be the letter F five times. A letter is one
// plain ASCII letter as written: "é" or "ñ" (folded to "e", "n") is no
// key. More than 200 bytes or 16 words is no key press; the reading is
// linear and small.
std::optional<KeyPress> ParseKeyPress(std::string_view words,
                                      Language language);

// Whether "press <words>" means keys rather than a thing on screen named
// so: ParseKeyPress() reads it, and it has a modifier, or names a key
// other than a lone letter or digit ("press escape", "press command s",
// "press down arrow 3 times"; not "press a", "press ok", "press send").
// Nor alone the keys named as buttons and links often are: delete and
// forward delete, home and end ("press delete", "pulsa borrar", "pulsa
// inicio" press the thing so named). Nor option alone, said "option" or
// "opción", with a letter or a digit, when ParseChoiceRef() reads the
// words as a thing: a quiz's "Option 2" ("press option 2", "pulsa la
// opción 2"; "press alt 2" is keys, and so is "press option a", whose
// "a" the choice grammar drops as an article). Said as a key ("press
// the a key", "press letter a", "press the delete key", "press the option
// 2 key", "pulsa la tecla a") or with a count ("press a 3 times") it
// always means keys.
bool LooksLikeKeys(std::string_view words, Language language);

// Whether |words| (as ParseKeyPress() reads them) are a key's bare name,
// which a thing on screen may have too: no modifier, once, and not said as
// a key ("the up key", "letter a", "la tecla a") nor with "arrow" or "bar"
// ("up arrow", "space bar", "flecha arriba"). "up", "space", "tab",
// "escape", "enter", "page down"; "arriba", "espacio", "intro".
bool KeyNameAlone(std::string_view words, Language language);

// The chord as said back: "Command S", "Command Shift 4", "Escape", "Down
// Arrow", "F5"; Spanish "Comando S", "Flecha abajo". With a count above 1,
// "Down Arrow 3 times" / "Flecha abajo 3 veces". The modifiers in the
// order they are said: control, command, option, shift ("Control Command
// Q", "Command Option Escape"). ParseKeyPress() reads it back as |press|.
std::string DescribeKeyPress(const KeyPress& press, Language language);

}  // namespace voice
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_VOICE_SPOKEN_KEYS_H_
