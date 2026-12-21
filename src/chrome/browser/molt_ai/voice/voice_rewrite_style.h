// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// The style a rewrite is asked in ("make it shorter", "hazlo más formal"),
// for voice_rewrite.h. Std-only: the planner (voice_loop) reads it.

#ifndef CHROME_BROWSER_MOLT_AI_VOICE_VOICE_REWRITE_STYLE_H_
#define CHROME_BROWSER_MOLT_AI_VOICE_VOICE_REWRITE_STYLE_H_

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace molt_ai {
namespace voice {

// The field's text a rewrite takes, in code points.
inline constexpr size_t kMaxRewriteInputChars = 1500;

enum class RewriteStyle : uint8_t {
  kClearer,  // clearer, mistakes fixed (said with no style)
  kShorter,
  kLonger,
  kFormal,
  kFriendly,
  kGrammar,  // spelling and grammar only
};

// The style |heard| asks for ("make it more formal", "hazlo más corto"),
// by its words; kClearer when it names none.
RewriteStyle RewriteStyleFor(std::string_view heard);

}  // namespace voice
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_VOICE_VOICE_REWRITE_STYLE_H_
