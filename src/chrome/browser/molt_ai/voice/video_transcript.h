// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// "Summarize this video": the video's transcript, as the page shows it
// (docs/design/TOUCHLESS_BROWSING.md, "Questions about the page").
//
// A video site's transcript panel lists timestamped lines ("0:02" then
// "Hello everyone"). Reading leaves them out (each line is a button there),
// so FindTranscript() looks for them in the page's tree itself: its texts
// in document order, a timestamp followed by its words, or the two in one
// text ("0:02 Hello everyone"). Only a long, dense run counts: at least
// kMinTranscriptLines lines in time order, a few seconds apart on average,
// so a description's list of chapters ("0:00 Intro", "4:12 Setup") or a
// comment's timestamp is not taken for one. Frames are not looked in: what
// an embedded frame (an ad) shows can't pass for the video's words.
//
// TranscriptExcerpt() gives the model as much as fits its budget: all of
// it, or evenly spaced stretches of it, so the summary covers the whole
// video rather than its first minutes.
//
// The transcript is the page's text: speech-safe and capped here, and given
// to the model only inside the untrusted fence (page_questions.h). Linear
// in the tree; no std::regex. Std-only.

#ifndef CHROME_BROWSER_MOLT_AI_VOICE_VIDEO_TRANSCRIPT_H_
#define CHROME_BROWSER_MOLT_AI_VOICE_VIDEO_TRANSCRIPT_H_

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "chrome/browser/molt_ai/voice/page_map.h"

namespace molt_ai {
namespace voice {

// A transcript is at least this many lines.
inline constexpr size_t kMinTranscriptLines = 8;
// ... at most this many seconds apart on average (a transcript's lines are
// a few seconds apart; chapters are minutes apart).
inline constexpr int kMaxTranscriptAverageGap = 30;
// Lines kept at most, and one line's words, in code points.
inline constexpr size_t kMaxTranscriptLines = 6000;
inline constexpr size_t kMaxTranscriptLineChars = 300;
// Texts that may come between one line and the next (a section's heading
// in the panel) without ending the run.
inline constexpr size_t kMaxTranscriptSkip = 3;
// Stretches of the transcript given when all of it doesn't fit.
inline constexpr size_t kTranscriptStretches = 6;

struct TranscriptLine {
  // From the video's start.
  int seconds = 0;
  // Speech-safe, at most kMaxTranscriptLineChars.
  std::string text;
};

// "0:02", "12:05", "1:02:03" (the whole of |text|, spaces around it
// aside), in seconds; nullopt for anything else.
std::optional<int> ParseTimestamp(std::string_view text);

// "0:02", "12:05", "1:02:03".
std::string FormatTimestamp(int seconds);

// The page's transcript, in order; empty when it shows none.
std::vector<TranscriptLine> FindTranscript(const PageTree& tree);

// |lines| as the model reads them, one "[m:ss] words" a line, within
// |max_bytes|: all of them, or kTranscriptStretches evenly spaced stretches
// with "[...]" between them. Empty for no lines.
std::string TranscriptExcerpt(const std::vector<TranscriptLine>& lines,
                              size_t max_bytes);

}  // namespace voice
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_VOICE_VIDEO_TRANSCRIPT_H_
