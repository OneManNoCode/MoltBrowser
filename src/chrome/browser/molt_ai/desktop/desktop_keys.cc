// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/desktop/desktop_keys.h"

#include <vector>

#include "chrome/browser/molt_ai/desktop/desktop_logic.h"
#include "chrome/browser/molt_ai/voice/spoken_keys.h"
#include "chrome/browser/molt_ai/voice/voice_command.h"

namespace molt_ai {
namespace desktop {

namespace {

using voice::KeyChord;
using voice::KeyName;
using voice::KeyPress;
using voice::VoiceCommandKind;

// A chord ParseKeyPress() could have made: a known key, its letter, digit
// or function number in range. Anything else is refused, wherever it came
// from.
bool IsWellFormed(const KeyPress& press) {
  const KeyChord& chord = press.chord;
  if (press.count < 1 || press.count > voice::kMaxKeyRepeat) {
    return false;
  }
  switch (chord.key) {
    case KeyName::kNone:
      return false;
    case KeyName::kLetter:
      return chord.character >= 'a' && chord.character <= 'z';
    case KeyName::kDigit:
      return chord.character >= '0' && chord.character <= '9';
    case KeyName::kFunction:
      return chord.function >= 1 && chord.function <= 12;
    default:
      return chord.key <= voice::kLastKeyName;
  }
}

bool IsLetter(const KeyChord& chord, char letter) {
  return chord.key == KeyName::kLetter && chord.character == letter;
}

// The system's own chords, never pressed for anyone: Force Quit (command
// option escape; with shift, held, it force quits the app in front), lock
// the screen (control command Q), log out (command shift Q; with option,
// without asking). Any more modifiers on top don't make them safe.
// Restart, shut down and sleep (control command power or eject) have no
// KeyName, so they can't be said at all.
bool IsSystemChord(const KeyChord& chord) {
  if (chord.key == KeyName::kEscape && chord.command && chord.option) {
    return true;
  }
  return IsLetter(chord, 'q') && chord.command &&
         (chord.control || chord.shift);
}

// Chords that do what can't be taken back, pressed after a spoken "yes":
// quit (command Q; with option, closing every window), close a window
// (command W; with option, all of them), move to the trash, empty it or
// delete at once (command delete, with shift and option; in a save sheet,
// "Don't Save"), command D ("Don't Save" in a save sheet on older macOS;
// elsewhere duplicate or bookmark, which a "yes" costs little), and send
// (command return; command shift D in Mail).
bool IsRiskyChord(const KeyChord& chord) {
  if (!chord.command) {
    return false;
  }
  switch (chord.key) {
    case KeyName::kLetter:
      return chord.character == 'q' || chord.character == 'w' ||
             chord.character == 'd';
    case KeyName::kDelete:
    case KeyName::kForwardDelete:
    case KeyName::kReturn:
      return true;
    default:
      return false;
  }
}

// What a read-only app (a shell) may be sent: moving through it, and
// selecting with shift. Nothing that types or runs.
bool OnlyMoves(const KeyChord& chord) {
  if (chord.command || chord.control || chord.option) {
    return false;
  }
  switch (chord.key) {
    case KeyName::kUp:
    case KeyName::kDown:
    case KeyName::kLeft:
    case KeyName::kRight:
    case KeyName::kPageUp:
    case KeyName::kPageDown:
    case KeyName::kHome:
    case KeyName::kEnd:
      return true;
    default:
      return false;
  }
}

KeyPress Chord(KeyName key, char character = 0, bool command = false) {
  KeyPress press;
  press.chord.key = key;
  press.chord.character = character;
  press.chord.command = command;
  return press;
}

KeyPress Command(char letter) {
  return Chord(KeyName::kLetter, letter, /*command=*/true);
}

}  // namespace

KeyRule RuleForKeys(const KeyPress& press, AppAccess access) {
  if (access == AppAccess::kBlocked || !IsWellFormed(press) ||
      IsSystemChord(press.chord)) {
    return KeyRule::kRefused;
  }
  if (access == AppAccess::kReadOnly) {
    return OnlyMoves(press.chord) ? KeyRule::kAllowed : KeyRule::kRefused;
  }
  return IsRiskyChord(press.chord) ? KeyRule::kConfirm : KeyRule::kAllowed;
}

std::vector<KeyPress> KeysForEditCommand(VoiceCommandKind kind) {
  switch (kind) {
    case VoiceCommandKind::kSelectAll:
      return {Command('a')};
    case VoiceCommandKind::kCopy:
      return {Command('c')};
    case VoiceCommandKind::kCut:
      return {Command('x')};
    case VoiceCommandKind::kPaste:
      return {Command('v')};
    case VoiceCommandKind::kUndo:
      return {Command('z')};
    case VoiceCommandKind::kDeleteLastWord: {
      KeyPress press = Chord(KeyName::kDelete);
      press.chord.option = true;
      return {press};
    }
    case VoiceCommandKind::kClearField:
      return {Command('a'), Chord(KeyName::kDelete)};
    case VoiceCommandKind::kNewLine: {
      // Option return: a line break in a macOS text field, in Messages and
      // in Mail, where plain return would send the message or the form.
      KeyPress press = Chord(KeyName::kReturn);
      press.chord.option = true;
      return {press};
    }
    case VoiceCommandKind::kSubmit:
      return {Chord(KeyName::kReturn)};
    default:
      return {};
  }
}

}  // namespace desktop
}  // namespace molt_ai
