// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// Which keys desktop control presses in the app in front
// (docs/design/DESKTOP_CONTROL.md §6), and the keys the edit commands
// press there ("copy", "paste", "select all", "undo", "delete the last
// word", "clear", "new line", "submit"). Std-only.

#ifndef CHROME_BROWSER_MOLT_AI_DESKTOP_DESKTOP_KEYS_H_
#define CHROME_BROWSER_MOLT_AI_DESKTOP_DESKTOP_KEYS_H_

#include <cstdint>
#include <vector>

#include "chrome/browser/molt_ai/desktop/desktop_logic.h"
#include "chrome/browser/molt_ai/desktop/desktop_tree.h"
#include "chrome/browser/molt_ai/voice/spoken_keys.h"
#include "chrome/browser/molt_ai/voice/voice_command.h"

namespace molt_ai {
namespace desktop {

enum class KeyRule : uint8_t {
  kAllowed,
  // Pressed only after a spoken "yes": quitting an app (command Q, command
  // option Q), moving to or emptying the trash or deleting at once
  // (command delete or forward delete, with any of shift and option; in a
  // save sheet, "Don't Save"), command D with any other modifiers ("Don't
  // Save" in a save sheet on older macOS; command shift D sends in Mail),
  // sending (command return with any other modifiers), closing a window or
  // all of them (command W, with any other modifiers). One "yes" covers the count ("command W
  // 3 times").
  kConfirm,
  // Never: the system's own (force quit: command option escape, with
  // anything more; lock the screen: control command Q; log out: command
  // shift Q, command option shift Q; any chord holding those), and in a
  // read-only app (AppAccess::kReadOnly) every key but the arrows, page
  // up/down, home and end, with no modifier but shift. Nothing at all in
  // a blocked app, and no press ParseKeyPress() couldn't make (no key, a
  // character or function number out of range, a count outside
  // 1..kMaxKeyRepeat). Restart, shut down and sleep (control command power
  // or eject) have no KeyName, so they can't be asked for.
  kRefused,
};

// What may be done with |press| in an app read with |access|.
KeyRule RuleForKeys(const voice::KeyPress& press, AppAccess access);

// The keys an edit command presses in another app on macOS, in order:
// kSelectAll command A, kCopy command C, kCut command X, kPaste command V,
// kUndo command Z, kDeleteLastWord option delete, kClearField command A
// then delete, kNewLine option return (a line break, where return would
// send), kSubmit return. Empty for any other kind.
std::vector<voice::KeyPress> KeysForEditCommand(voice::VoiceCommandKind kind);

}  // namespace desktop
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_DESKTOP_DESKTOP_KEYS_H_
