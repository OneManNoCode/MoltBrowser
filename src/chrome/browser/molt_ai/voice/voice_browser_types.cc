// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/voice/voice_browser_types.h"

namespace molt_ai {
namespace voice {

bool PageKeyAllowed(const KeyPress& press) {
  const KeyChord& chord = press.chord;
  if (press.count < 1 || press.count > kMaxKeyRepeat || chord.command ||
      chord.control || chord.option) {
    return false;
  }
  switch (chord.key) {
    case KeyName::kTab:
      return true;
    case KeyName::kEscape:
    case KeyName::kSpace:
    case KeyName::kDelete:
    case KeyName::kForwardDelete:
    case KeyName::kUp:
    case KeyName::kDown:
    case KeyName::kLeft:
    case KeyName::kRight:
    case KeyName::kHome:
    case KeyName::kEnd:
    case KeyName::kPageUp:
    case KeyName::kPageDown:
      return !chord.shift;
    case KeyName::kNone:
    case KeyName::kLetter:
    case KeyName::kDigit:
    case KeyName::kReturn:
    case KeyName::kFunction:
      return false;
  }
  return false;
}

BrowserItem::BrowserItem() = default;
BrowserItem::~BrowserItem() = default;
BrowserItem::BrowserItem(const BrowserItem&) = default;
BrowserItem& BrowserItem::operator=(const BrowserItem&) = default;
BrowserItem::BrowserItem(BrowserItem&&) = default;
BrowserItem& BrowserItem::operator=(BrowserItem&&) = default;

BrowserEnvironment::BrowserEnvironment() = default;
BrowserEnvironment::~BrowserEnvironment() = default;
BrowserEnvironment::BrowserEnvironment(const BrowserEnvironment&) = default;
BrowserEnvironment& BrowserEnvironment::operator=(const BrowserEnvironment&) =
    default;
BrowserEnvironment::BrowserEnvironment(BrowserEnvironment&&) = default;
BrowserEnvironment& BrowserEnvironment::operator=(BrowserEnvironment&&) =
    default;

FindMatch::FindMatch() = default;
FindMatch::~FindMatch() = default;
FindMatch::FindMatch(const FindMatch&) = default;
FindMatch& FindMatch::operator=(const FindMatch&) = default;
FindMatch::FindMatch(FindMatch&&) = default;
FindMatch& FindMatch::operator=(FindMatch&&) = default;

BrowserConversation::BrowserConversation() = default;
BrowserConversation::~BrowserConversation() = default;
BrowserConversation::BrowserConversation(const BrowserConversation&) = default;
BrowserConversation& BrowserConversation::operator=(
    const BrowserConversation&) = default;
BrowserConversation::BrowserConversation(BrowserConversation&&) = default;
BrowserConversation& BrowserConversation::operator=(BrowserConversation&&) =
    default;

}  // namespace voice
}  // namespace molt_ai
