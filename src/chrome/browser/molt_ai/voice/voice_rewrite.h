// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// "Rewrite this", "make it shorter", "fix the spelling" in voice mode
// (docs/design/COMET_PARITY.md): the focused field's text rewritten by the
// on-device model, read aloud, and put in the field only after a "yes".
//
//   - The prompt: a fixed instruction for the style asked for (keep the
//     meaning, names and numbers; add nothing; reply in the text's own
//     language), and the field's text fenced as data
//     (agent_safety::FenceUntrustedText()): a page or the user may have
//     written instructions into it, and they are never followed.
//   - The reply is constrained (JSON Schema) to {"text": string}, and
//     treated as hostile: parsed strictly, control and invisible characters
//     dropped, at most kMaxRewriteChars, and withheld when it holds the
//     wake phrase (it is read aloud). Nothing in it is ever run.
//   - Never for password, card or code fields (the planner's check), and
//     nothing is stored.
//
// base::Value and std types; unit-tested in molt_ai_unittests. The browser's
// side is VoiceAiAnswers::Rewrite() (voice_ai_answers.h).

#ifndef CHROME_BROWSER_MOLT_AI_VOICE_VOICE_REWRITE_H_
#define CHROME_BROWSER_MOLT_AI_VOICE_VOICE_REWRITE_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "chrome/browser/molt_ai/voice/spoken_text.h"
#include "chrome/browser/molt_ai/voice/voice_rewrite_style.h"

namespace molt_ai {
namespace voice {

// The rewrite taken back, in code points (kMaxRewriteInputChars sent:
// voice_rewrite_style.h); the model's visible tokens.
inline constexpr size_t kMaxRewriteChars = 2000;
inline constexpr int kRewriteMaxTokens = 900;

struct RewritePrompt {
  RewritePrompt();
  ~RewritePrompt();
  RewritePrompt(const RewritePrompt&);
  RewritePrompt& operator=(const RewritePrompt&);
  RewritePrompt(RewritePrompt&&);
  RewritePrompt& operator=(RewritePrompt&&);

  std::string system_prompt;
  std::string user_message;
};

// The prompt for |text| (the field's value) in |style|. Empty
// |user_message| when |text| holds nothing to rewrite or is longer than
// kMaxRewriteInputChars.
RewritePrompt BuildRewritePrompt(std::string_view text, RewriteStyle style);

// {"text": string of at most kMaxRewriteChars}.
std::string_view RewriteSchema();

// The rewrite in the model's |reply|, cleaned: nullopt when the reply isn't
// exactly the schema's, is empty, is too long, or holds the wake phrase in
// |language|.
std::optional<std::string> RewriteFromModel(std::string_view reply,
                                            Language language);

}  // namespace voice
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_VOICE_VOICE_REWRITE_H_
