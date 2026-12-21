// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/voice/video_transcript.h"

#include <algorithm>
#include <cstdint>
#include <utility>

#include "chrome/browser/molt_ai/voice/page_map_text.h"

namespace molt_ai {
namespace voice {

namespace {

// Texts looked at, at most (a long page's comments included).
constexpr size_t kMaxTexts = 50000;
// The longest video a timestamp can name: 99 hours.
constexpr int kMaxSeconds = 99 * 3600 + 59 * 60 + 59;

bool IsSpace(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

std::string_view Trim(std::string_view text) {
  while (!text.empty() && IsSpace(text.front())) {
    text.remove_prefix(1);
  }
  while (!text.empty() && IsSpace(text.back())) {
    text.remove_suffix(1);
  }
  return text;
}

bool IsDigit(char c) {
  return c >= '0' && c <= '9';
}

// A timestamp at the start of |text| followed by a space and words: its
// length, else 0.
size_t LeadingTimestamp(std::string_view text) {
  size_t end = 0;
  while (end < text.size() && (IsDigit(text[end]) || text[end] == ':')) {
    ++end;
  }
  if (end == 0 || end >= text.size() || !IsSpace(text[end]) ||
      !ParseTimestamp(text.substr(0, end))) {
    return 0;
  }
  return end;
}

// The top-level document's texts in document order (iterative; each node
// once; hidden subtrees, frames and fields left out).
std::vector<std::string_view> Texts(const PageTree& tree) {
  std::vector<std::string_view> texts;
  if (tree.nodes.empty()) {
    return texts;
  }
  std::vector<bool> seen(tree.nodes.size(), false);
  std::vector<uint32_t> stack = {0};
  seen[0] = true;
  while (!stack.empty() && texts.size() < kMaxTexts) {
    const PageNode& node = tree.nodes[stack.back()];
    stack.pop_back();
    if (node.Has(kStateInvisible)) {
      continue;
    }
    switch (node.role) {
      case PageRole::kIframe:
      case PageRole::kTextField:
      case PageRole::kTextArea:
      case PageRole::kSearchBox:
      case PageRole::kComboBox:
        continue;
      default:
        break;
    }
    if (node.role == PageRole::kStaticText) {
      const std::string_view text = Trim(node.name);
      if (!text.empty()) {
        texts.push_back(text);
      }
      continue;
    }
    // Children in reverse, so the first is looked at first.
    for (size_t i = node.children.size(); i > 0; --i) {
      const uint32_t child = node.children[i - 1];
      if (child < tree.nodes.size() && !seen[child]) {
        seen[child] = true;
        stack.push_back(child);
      }
    }
  }
  return texts;
}

std::string LineText(std::string_view text) {
  return SpeechSafeText(text, kMaxTranscriptLineChars);
}

}  // namespace

std::optional<int> ParseTimestamp(std::string_view text) {
  text = Trim(text);
  // m:ss, mm:ss, h:mm:ss, hh:mm:ss.
  int parts[3] = {0, 0, 0};
  int digits[3] = {0, 0, 0};
  int count = 1;
  for (char c : text) {
    if (IsDigit(c)) {
      if (digits[count - 1] == 2) {
        return std::nullopt;
      }
      parts[count - 1] = parts[count - 1] * 10 + (c - '0');
      ++digits[count - 1];
    } else if (c == ':' && count < 3 && digits[count - 1] > 0) {
      ++count;
    } else {
      return std::nullopt;
    }
  }
  if (count < 2) {
    return std::nullopt;
  }
  // The last two parts are two digits under 60; the first, one or two.
  for (int i = 1; i < count; ++i) {
    if (digits[i] != 2 || parts[i] >= 60) {
      return std::nullopt;
    }
  }
  if (digits[0] == 0 || (count == 3 && parts[0] > 99)) {
    return std::nullopt;
  }
  const int seconds = count == 3 ? parts[0] * 3600 + parts[1] * 60 + parts[2]
                                 : parts[0] * 60 + parts[1];
  if (seconds > kMaxSeconds) {
    return std::nullopt;
  }
  return seconds;
}

std::string FormatTimestamp(int seconds) {
  if (seconds < 0) {
    seconds = 0;
  }
  const int hours = seconds / 3600;
  const int minutes = seconds / 60 % 60;
  const int secs = seconds % 60;
  const auto two = [](int n) {
    return std::string(1, static_cast<char>('0' + n / 10)) +
           static_cast<char>('0' + n % 10);
  };
  if (hours > 0) {
    return std::to_string(hours) + ":" + two(minutes) + ":" + two(secs);
  }
  return std::to_string(minutes) + ":" + two(secs);
}

std::vector<TranscriptLine> FindTranscript(const PageTree& tree) {
  const std::vector<std::string_view> texts = Texts(tree);

  // The runs of lines: each line with the text it ends at, a run ending
  // where time goes back or too many texts come between two lines.
  std::vector<TranscriptLine> best;
  std::vector<TranscriptLine> run;
  size_t last_end = 0;
  const auto close_run = [&]() {
    if (run.size() >= kMinTranscriptLines && run.size() > best.size()) {
      const int span = run.back().seconds - run.front().seconds;
      if (span / static_cast<int>(run.size() - 1) <= kMaxTranscriptAverageGap) {
        best = std::move(run);
      }
    }
    run.clear();
  };
  for (size_t i = 0; i < texts.size(); ++i) {
    std::optional<int> seconds;
    std::string_view words;
    size_t end = i;
    if (const std::optional<int> alone = ParseTimestamp(texts[i])) {
      // A timestamp, then its words in the next text.
      if (i + 1 < texts.size() && !ParseTimestamp(texts[i + 1]) &&
          !LeadingTimestamp(texts[i + 1])) {
        seconds = alone;
        words = texts[i + 1];
        end = i + 1;
      }
    } else if (const size_t at = LeadingTimestamp(texts[i])) {
      seconds = ParseTimestamp(texts[i].substr(0, at));
      words = Trim(texts[i].substr(at));
    }
    if (!seconds) {
      continue;
    }
    std::string text = LineText(words);
    if (text.empty()) {
      continue;
    }
    if (!run.empty() && (*seconds < run.back().seconds ||
                         i - last_end > kMaxTranscriptSkip + 1 ||
                         run.size() >= kMaxTranscriptLines)) {
      close_run();
    }
    run.push_back({*seconds, std::move(text)});
    last_end = end;
    i = end;
  }
  close_run();
  return best;
}

std::string TranscriptExcerpt(const std::vector<TranscriptLine>& lines,
                              size_t max_bytes) {
  std::vector<std::string> formatted;
  formatted.reserve(lines.size());
  size_t total = 0;
  for (const TranscriptLine& line : lines) {
    formatted.push_back("[" + FormatTimestamp(line.seconds) + "] " + line.text +
                        "\n");
    total += formatted.back().size();
  }
  std::string out;
  if (total <= max_bytes) {
    for (const std::string& line : formatted) {
      out += line;
    }
    return out;
  }
  // Evenly spaced stretches, each from the start of its share of the lines
  // and within its share of the bytes.
  constexpr std::string_view kGap = "[...]\n";
  const size_t n = formatted.size();
  const size_t stretches = std::min(kTranscriptStretches, n);
  const size_t share = max_bytes > stretches * kGap.size()
                           ? (max_bytes - stretches * kGap.size()) / stretches
                           : 0;
  for (size_t s = 0; s < stretches; ++s) {
    const size_t from = n * s / stretches;
    const size_t to = n * (s + 1) / stretches;
    size_t used = 0;
    size_t i = from;
    if (s > 0 && out.size() + kGap.size() <= max_bytes) {
      out += kGap;
    }
    for (; i < to && used + formatted[i].size() <= share &&
           out.size() + formatted[i].size() <= max_bytes;
         ++i) {
      out += formatted[i];
      used += formatted[i].size();
    }
    if (i < to && s + 1 == stretches && out.size() + kGap.size() <= max_bytes) {
      out += kGap;
    }
  }
  return out;
}

}  // namespace voice
}  // namespace molt_ai
