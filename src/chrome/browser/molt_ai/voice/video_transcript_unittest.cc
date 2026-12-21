// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/voice/video_transcript.h"

#include <string>

#include "chrome/browser/molt_ai/voice/page_map_test_trees.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace molt_ai {
namespace voice {
namespace {

using test::TreeBuilder;

// A transcript panel as a video site draws it: each line a button holding
// its timestamp and its words.
void AddPanel(TreeBuilder& b, uint32_t parent, int lines, int every = 4) {
  const uint32_t panel = b.Add(parent, PageRole::kRegion, "Transcript");
  for (int i = 0; i < lines; ++i) {
    const uint32_t segment = b.Add(panel, PageRole::kButton);
    b.Text(segment, FormatTimestamp(i * every));
    b.Text(segment, "words of line " + std::to_string(i));
  }
}

TEST(VideoTranscriptTest, Timestamps) {
  EXPECT_EQ(ParseTimestamp("0:02"), 2);
  EXPECT_EQ(ParseTimestamp(" 12:05 "), 12 * 60 + 5);
  EXPECT_EQ(ParseTimestamp("1:02:03"), 3723);
  EXPECT_EQ(ParseTimestamp("01:02:03"), 3723);
  for (const char* not_one :
       {"", ":", "2", "1:2", "1:60", "123:00", "1:02:3", "1:2:03", "a:00",
        "1::02", "1:02:03:04", "0:02 words", "-1:00", "1:02:60"}) {
    EXPECT_FALSE(ParseTimestamp(not_one)) << not_one;
  }
  EXPECT_EQ(FormatTimestamp(2), "0:02");
  EXPECT_EQ(FormatTimestamp(725), "12:05");
  EXPECT_EQ(FormatTimestamp(3723), "1:02:03");
}

TEST(VideoTranscriptTest, FindsThePanelsLines) {
  TreeBuilder b("A video");
  const uint32_t root = b.Add(TreeBuilder::kRoot, PageRole::kRootWebArea);
  b.Heading(root, 1, "A video");
  AddPanel(b, root, 20);
  const std::vector<TranscriptLine> lines = FindTranscript(b.tree());
  ASSERT_EQ(lines.size(), 20u);
  EXPECT_EQ(lines[0].seconds, 0);
  EXPECT_EQ(lines[0].text, "words of line 0");
  EXPECT_EQ(lines[19].seconds, 76);
  EXPECT_EQ(lines[19].text, "words of line 19");
}

TEST(VideoTranscriptTest, LinesInOneText) {
  TreeBuilder b;
  const uint32_t root = b.Add(TreeBuilder::kRoot, PageRole::kRootWebArea);
  for (int i = 0; i < 10; ++i) {
    b.Text(root, FormatTimestamp(i * 3) + " said " + std::to_string(i));
  }
  const std::vector<TranscriptLine> lines = FindTranscript(b.tree());
  ASSERT_EQ(lines.size(), 10u);
  EXPECT_EQ(lines[3].seconds, 9);
  EXPECT_EQ(lines[3].text, "said 3");
}

TEST(VideoTranscriptTest, ChaptersAndCommentsAreNotATranscript) {
  TreeBuilder b;
  const uint32_t root = b.Add(TreeBuilder::kRoot, PageRole::kRootWebArea);
  // A description's chapters: minutes apart.
  for (int i = 0; i < 12; ++i) {
    b.Link(root, FormatTimestamp(i * 240), "#t");
    b.Text(root, "Chapter " + std::to_string(i));
  }
  // A comment with a timestamp in it.
  b.Text(root, "1:23 is the best part");
  // Too few lines.
  AddPanel(b, root, kMinTranscriptLines - 1);
  EXPECT_TRUE(FindTranscript(b.tree()).empty());
}

TEST(VideoTranscriptTest, TheLongestRunAndAHeadingInIt) {
  TreeBuilder b;
  const uint32_t root = b.Add(TreeBuilder::kRoot, PageRole::kRootWebArea);
  // Chapters first, then the panel with a section heading inside it.
  for (int i = 0; i < 4; ++i) {
    b.Text(root, FormatTimestamp(i * 5));
    b.Text(root, "early");
  }
  const uint32_t panel = b.Add(root, PageRole::kRegion, "Transcript");
  for (int i = 0; i < 30; ++i) {
    if (i == 15) {
      b.Heading(panel, 3, "Part two");
    }
    b.Text(panel, FormatTimestamp(i * 2));
    b.Text(panel, "line " + std::to_string(i));
  }
  const std::vector<TranscriptLine> lines = FindTranscript(b.tree());
  ASSERT_EQ(lines.size(), 30u);
  EXPECT_EQ(lines.front().text, "line 0");
}

TEST(VideoTranscriptTest, HiddenAndFramesAreLeftOut) {
  TreeBuilder b;
  const uint32_t root = b.Add(TreeBuilder::kRoot, PageRole::kRootWebArea);
  const uint32_t hidden = b.Add(root, PageRole::kGeneric, "", kStateInvisible);
  AddPanel(b, hidden, 20);
  const uint32_t frame = b.Add(root, PageRole::kIframe, "Ad");
  AddPanel(b, frame, 20);
  EXPECT_TRUE(FindTranscript(b.tree()).empty());
}

TEST(VideoTranscriptTest, TheLinesAreSpeechSafe) {
  TreeBuilder b;
  const uint32_t root = b.Add(TreeBuilder::kRoot, PageRole::kRootWebArea);
  const std::string longer(2 * kMaxTranscriptLineChars, 'a');
  for (int i = 0; i < 10; ++i) {
    b.Text(root, FormatTimestamp(i));
    b.Text(root, "<b>hi</b>\x07 " + longer);
  }
  const std::vector<TranscriptLine> lines = FindTranscript(b.tree());
  ASSERT_EQ(lines.size(), 10u);
  EXPECT_LE(lines[0].text.size(), kMaxTranscriptLineChars + 3);
  EXPECT_EQ(lines[0].text.find('\x07'), std::string::npos);
}

TEST(VideoTranscriptTest, TheExcerptCoversTheWholeVideo) {
  std::vector<TranscriptLine> lines;
  for (int i = 0; i < 600; ++i) {
    lines.push_back({i * 3, "line number " + std::to_string(i)});
  }
  const std::string all = TranscriptExcerpt(
      std::vector<TranscriptLine>(lines.begin(), lines.begin() + 3), 4096);
  EXPECT_EQ(all,
            "[0:00] line number 0\n[0:03] line number 1\n"
            "[0:06] line number 2\n");

  const std::string some = TranscriptExcerpt(lines, 2048);
  EXPECT_LE(some.size(), 2048u);
  EXPECT_NE(some.find("[0:00] line number 0\n"), std::string::npos);
  EXPECT_NE(some.find("[...]"), std::string::npos);
  // The last stretch starts five sixths of the way in.
  EXPECT_NE(some.find("[25:00] line number 500\n"), std::string::npos);
  EXPECT_EQ(some.find("line number 599"), std::string::npos);

  EXPECT_TRUE(TranscriptExcerpt({}, 2048).empty());
  // Never over the budget, however small.
  for (size_t budget : {0u, 5u, 20u, 37u, 100u}) {
    EXPECT_LE(TranscriptExcerpt(lines, budget).size(), budget) << budget;
  }
}

}  // namespace
}  // namespace voice
}  // namespace molt_ai
