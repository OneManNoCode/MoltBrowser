// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// The direct-command grammar (voice/voice_command.h) on any bytes: what a
// speech recognizer writes, and so whatever anyone near the microphone, or
// a page's audio that gets past echo cancellation, makes it write. The
// first byte picks the context (a yes/no question asked, a list read, a
// text field focused, a custom wake phrase); the rest is the utterance,
// parsed in every language voice mode has (English, Spanish), each with
// the same checks.
//
// Checks: the same command every time; over kMaxUtteranceBytes or invalid
// UTF-8 is refused (and nothing else is); |heard| and |text| are valid
// UTF-8 without control, bidi or invisible characters, single-spaced and
// trimmed, within their caps; |text| is set exactly for the commands that
// carry free text; a site is host-like text (letters, digits and . - _ /,
// no mark at either end or twice in a row) within kMaxSiteBytes; "yes" and
// "no" only when a yes/no question was asked, the dictation edits only in
// a text field; levels, seconds, counts and choice references are within
// their ranges, and a choice always says what it chooses. A misheard
// command repaired (voice_repair.h) only from what wasn't understood, never
// while a yes or no is awaited, only to a kind safe to run on a guess, and
// as clean as any other command.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "base/check.h"
#include "base/check_op.h"
#include "chrome/browser/molt_ai/voice/spoken_choice.h"
#include "chrome/browser/molt_ai/voice/spoken_keys.h"
#include "chrome/browser/molt_ai/voice/spoken_numbers.h"
#include "chrome/browser/molt_ai/voice/spoken_text.h"
#include "chrome/browser/molt_ai/voice/voice_command.h"
#include "chrome/browser/molt_ai/voice/voice_repair.h"

namespace {

using molt_ai::voice::ChoiceRef;
using molt_ai::voice::ChoiceVerb;
using molt_ai::voice::IsValidUtf8;
using molt_ai::voice::KeyNameAlone;
using molt_ai::voice::KeyPress;
using molt_ai::voice::kMaxChoiceRefWords;
using molt_ai::voice::kMaxCommandTextBytes;
using molt_ai::voice::kMaxKeyRepeat;
using molt_ai::voice::kMaxSiteBytes;
using molt_ai::voice::kMaxSpokenRate;
using molt_ai::voice::kMaxSpokenSeconds;
using molt_ai::voice::kMaxUtteranceBytes;
using molt_ai::voice::kMinSpokenRate;
using molt_ai::voice::Language;
using molt_ai::voice::LooksLikeKeys;
using molt_ai::voice::ParseContext;
using molt_ai::voice::ParseKeyPress;
using molt_ai::voice::ParseVoiceCommand;
using molt_ai::voice::RefusalReason;
using molt_ai::voice::VoiceCommand;
using K = molt_ai::voice::VoiceCommandKind;

// Decodes |text| (valid UTF-8) and checks no code point is a control,
// bidi or invisible character, decoded here independently of
// spoken_text.cc.
void CheckClean(std::string_view text, size_t cap) {
  CHECK_LE(text.size(), cap);
  CHECK(IsValidUtf8(text));
  if (text.empty())
    return;
  CHECK_NE(text.front(), ' ');
  CHECK_NE(text.back(), ' ');
  CHECK_EQ(text.find("  "), std::string_view::npos);
  size_t i = 0;
  while (i < text.size()) {
    const auto b0 = static_cast<uint8_t>(text[i]);
    uint32_t cp = 0;
    size_t length = 1;
    if (b0 < 0x80) {
      cp = b0;
    } else if (b0 < 0xE0) {
      cp = b0 & 0x1F;
      length = 2;
    } else if (b0 < 0xF0) {
      cp = b0 & 0x0F;
      length = 3;
    } else {
      cp = b0 & 0x07;
      length = 4;
    }
    for (size_t k = 1; k < length; ++k) {
      cp = cp << 6 | (static_cast<uint8_t>(text[i + k]) & 0x3F);
    }
    i += length;
    CHECK(cp >= 0x20 && cp != 0x7F);
    CHECK(cp < 0x80 || cp > 0x9F);
    CHECK(cp != 0x200B && cp != 0x200C && cp != 0x200D && cp != 0x200E &&
          cp != 0x200F && cp != 0xFEFF && cp != 0xAD);
    CHECK(cp < 0x202A || cp > 0x202E);
    CHECK(cp < 0x2066 || cp > 0x2069);
    CHECK(cp < 0xE0000 || cp > 0xE007F);
    CHECK(cp != '\t' && cp != '\n' && cp != '\r');
    // Nor what page text loses before it is spoken (SpeechSafeText()):
    // Hangul fillers, private use, noncharacters, U+FFF9 to U+FFFD.
    CHECK(cp != 0x115F && cp != 0x1160 && cp != 0x3164 && cp != 0xFFA0);
    CHECK((cp < 0xE000 || cp > 0xF8FF) && cp < 0xF0000);
    CHECK((cp < 0xFDD0 || cp > 0xFDEF) && (cp & 0xFFFE) != 0xFFFE);
    CHECK(cp < 0xFFF9 || cp > 0xFFFD);
  }
}

bool IsMark(char c) {
  return c == '.' || c == '/' || c == '-' || c == '_';
}

void CheckSite(std::string_view site) {
  CHECK_LE(site.size(), kMaxSiteBytes);
  if (site.empty())
    return;
  CHECK(IsValidUtf8(site));
  CHECK(!IsMark(site.front()));
  CHECK(!IsMark(site.back()));
  for (size_t i = 0; i < site.size(); ++i) {
    const auto c = static_cast<uint8_t>(site[i]);
    if (c < 0x80) {
      CHECK((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            IsMark(static_cast<char>(c)));
    }
    if (i > 0)
      CHECK(!(IsMark(site[i]) && IsMark(site[i - 1])));
  }
}

void CheckChoice(const ChoiceRef& ref) {
  switch (ref.kind) {
    case ChoiceRef::Kind::kNone:
      break;
    case ChoiceRef::Kind::kPosition:
      CHECK_GE(ref.ordinal, 1);
      CHECK_LE(ref.ordinal, 999'999);
      break;
    case ChoiceRef::Kind::kNumber:
      CHECK_GE(ref.number, 1);
      CHECK_LE(ref.number, 999'999);
      break;
    case ChoiceRef::Kind::kRelative:
      break;
    case ChoiceRef::Kind::kDescription: {
      CHECK_GE(ref.ordinal, 0);
      const size_t count =
          ref.words.size() + ref.by_words.size() + ref.from_words.size();
      CHECK_LE(count, kMaxChoiceRefWords);
      CHECK(count > 0 || ref.roles != 0);
      for (const auto* list : {&ref.words, &ref.by_words, &ref.from_words}) {
        for (const std::string& word : *list) {
          CHECK(!word.empty());
          CHECK_EQ(word.find(' '), std::string::npos);
          CHECK(IsValidUtf8(word));
        }
      }
      break;
    }
  }
}

bool CarriesText(K kind) {
  return kind == K::kSearch || kind == K::kFindInPage || kind == K::kType ||
         kind == K::kCorrection || kind == K::kRememberRoutine ||
         kind == K::kForgetRoutine || kind == K::kRunRoutine ||
         kind == K::kReadSection || kind == K::kForgetWord ||
         kind == K::kAskPage ||
         // The rest of the browser: a bookmark's name, what to find in the
         // history, the question for the AI.
         kind == K::kOpenBookmark || kind == K::kOpenFromHistory ||
         kind == K::kAskAI ||
         // Saved preferences: what to remember, what to forget.
         kind == K::kRememberPreference || kind == K::kForgetPreference ||
         // The question asked of the web.
         kind == K::kWebAnswer ||
         // The app opened.
         kind == K::kOpenApp ||
         // The keys pressed.
         kind == K::kPressKeys;
}

// Kinds whose text is said or not ("check my email", "check my email for
// invoices"): the language, the query, what to compare on, the goal, what
// to look for.
bool MayCarryText(K kind) {
  return CarriesText(kind) || kind == K::kTranslatePage ||
         kind == K::kFindInMemory || kind == K::kRewriteField ||
         kind == K::kCompareTabs || kind == K::kBackgroundTask ||
         kind == K::kCheckMail || kind == K::kCheckCalendar ||
         // The app switched to; none for "go back to the browser".
         kind == K::kSwitchApp;
}

// The text is there when the kind needs it, and only when it may.
void CheckText(const VoiceCommand& command) {
  if (CarriesText(command.kind) || command.or_type) {
    CHECK(!command.text.empty());
  } else if (!MayCarryText(command.kind)) {
    CHECK(command.text.empty());
  }
}

bool Same(const VoiceCommand& a, const VoiceCommand& b) {
  return a.kind == b.kind && a.heard == b.heard && a.text == b.text &&
         a.site == b.site && a.site_words == b.site_words &&
         a.whole_query == b.whole_query && a.seconds == b.seconds &&
         a.level == b.level && a.rate == b.rate && a.count == b.count &&
         a.verb == b.verb && a.scope == b.scope && a.or_type == b.or_type &&
         a.choice.kind == b.choice.kind &&
         a.choice.ordinal == b.choice.ordinal &&
         a.choice.number == b.choice.number &&
         a.choice.words == b.choice.words &&
         a.choice.by_words == b.choice.by_words;
}

void CheckUtterance(uint8_t flags,
                    std::string_view utterance,
                    Language language) {
  ParseContext context;
  context.language = language;
  context.expecting_yes_no = flags & 1;
  context.expecting_choice = flags & 2;
  context.text_field_focused = flags & 4;
  if (flags & 8)
    context.wake_phrase = "ok computer";

  const VoiceCommand command = ParseVoiceCommand(utterance, context);
  CHECK(Same(command, ParseVoiceCommand(utterance, context)));

  // Refused exactly when it must be.
  if (utterance.size() > kMaxUtteranceBytes) {
    CHECK(command.kind == K::kRefused);
    CHECK(command.refusal == RefusalReason::kTooLong);
  } else if (!IsValidUtf8(utterance)) {
    CHECK(command.kind == K::kRefused);
    CHECK(command.refusal == RefusalReason::kInvalidUtf8);
  } else {
    CHECK(command.kind != K::kRefused);
    CHECK(command.refusal == RefusalReason::kNone);
  }
  if (command.kind == K::kRefused) {
    CHECK(command.heard.empty());
    return;
  }

  CheckClean(command.heard, kMaxUtteranceBytes);
  CheckClean(command.text, kMaxCommandTextBytes);
  CheckClean(command.site_words, kMaxUtteranceBytes);
  CheckClean(command.whole_query, kMaxUtteranceBytes);
  // Text, too, for "pick ..." into a focused field (VoiceCommand::or_type).
  CheckText(command);
  if (command.or_type) {
    CHECK(command.kind == K::kChoose);
    CHECK(context.text_field_focused);
  }
  CheckSite(command.site);
  if (command.kind == K::kOpenSite)
    CHECK(!command.site.empty());
  if (command.site_is_address) {
    CHECK_NE(command.site.find('.'), std::string::npos);
  }

  // Context-only commands.
  if (command.kind == K::kYes || command.kind == K::kNo) {
    CHECK(context.expecting_yes_no);
  }
  if (command.kind == K::kNewLine || command.kind == K::kDeleteLastWord ||
      command.kind == K::kClearField || command.kind == K::kReadBack) {
    CHECK(context.text_field_focused);
  }
  // The grid's clicks: only while numbers or the grid show; a double click
  // or a single one, and a choice only with a single click's words.
  if (command.kind == K::kClickHere || command.kind == K::kRightClickHere) {
    CHECK(context.expecting_choice);
    CHECK(command.count == 1 ||
          (command.kind == K::kClickHere && command.count == 2));
    if (command.choice.kind != ChoiceRef::Kind::kNone) {
      CHECK(command.kind == K::kClickHere);
      CHECK_EQ(command.count, 1);
      CHECK(command.verb == ChoiceVerb::kClick);
    }
  }
  // Keys only as ParseKeyPress() reads them; said with the verb alone (the
  // click's verb), only what looks like keys.
  if (command.kind == K::kPressKeys) {
    const std::optional<KeyPress> keys = ParseKeyPress(command.text, language);
    CHECK(keys.has_value());
    CHECK_GE(keys->count, 1);
    CHECK_LE(keys->count, kMaxKeyRepeat);
    CHECK(command.verb == ChoiceVerb::kDefault ||
          command.verb == ChoiceVerb::kClick);
    if (command.verb == ChoiceVerb::kClick) {
      CHECK(LooksLikeKeys(command.text, language));
    }
    // A key's bare name is one key, once, with no modifier.
    if (KeyNameAlone(command.text, language)) {
      CHECK_EQ(keys->count, 1);
      CHECK(!keys->chord.has_modifier());
    }
  }

  // Values within range.
  CHECK_GE(command.level, 0);
  CHECK_LE(command.level, 100);
  CHECK_GE(command.seconds, 0);
  CHECK_LE(command.seconds, kMaxSpokenSeconds);
  CHECK_GE(command.count, 1);
  CHECK_LE(command.count, 50);
  CheckChoice(command.choice);
  if (command.kind == K::kChoose || command.kind == K::kOpenDownload) {
    CHECK(command.choice.kind != ChoiceRef::Kind::kNone);
  }
  // A playback speed exactly when one was said, within range.
  if (command.kind == K::kSetSpeed) {
    CHECK_GE(command.rate, kMinSpokenRate);
    CHECK_LE(command.rate, kMaxSpokenRate);
  } else {
    CHECK_EQ(command.rate, 0);
  }
  if (command.kind == K::kUnknown) {
    CHECK(command.text.empty());
    CHECK(command.site.empty());
  }

  // The repair of a misheard command.
  const std::optional<molt_ai::voice::RepairedCommand> repaired =
      molt_ai::voice::RepairMisheardCommand(utterance, context);
  if (repaired) {
    CHECK(command.kind == K::kUnknown);
    CHECK(!context.expecting_yes_no);
    CHECK(language == Language::kEnglish);
    CHECK(repaired->as_said
              ? molt_ai::voice::RepairableAsSaidKind(repaired->command.kind)
              : molt_ai::voice::RepairableKind(repaired->command.kind));
    CHECK_EQ(repaired->command.heard, command.heard);
    CheckClean(repaired->text, kMaxUtteranceBytes);
    CheckClean(repaired->command.text, kMaxCommandTextBytes);
    CheckText(repaired->command);
    CheckSite(repaired->command.site);
    CheckChoice(repaired->command.choice);
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (size == 0)
    return 0;
  const uint8_t flags = data[0];
  const std::string_view utterance(reinterpret_cast<const char*>(data + 1),
                                   size - 1);
  CheckUtterance(flags, utterance, Language::kEnglish);
  CheckUtterance(flags, utterance, Language::kSpanish);
  return 0;
}
