// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/web_ai/browsing_model.h"

#include <array>
#include <set>
#include <string>
#include <vector>

#include "testing/gtest/include/gtest/gtest.h"

namespace molt_ai::web_ai {
namespace {

constexpr uint64_t kGB = 1024ull * 1024 * 1024;

ModelCandidate Model(std::string id, uint64_t ram_gb, bool downloaded) {
  ModelCandidate m;
  m.model_id = std::move(id);
  m.ram_required_bytes = ram_gb * kGB;
  m.downloaded = downloaded;
  return m;
}

// A ranking of three measured models and one not measured.
constexpr std::array<BrowsingModelRank, 4> kTest = {{
    {"big", true},
    {"mid", true},
    {"untried", false},
    {"small", true},
}};

std::vector<ModelCandidate> Models(bool big, bool mid, bool small) {
  return {Model("big", 16, big), Model("mid", 10, mid),
          Model("untried", 6, true), Model("small", 6, small),
          Model("tiny", 2, true)};
}

TEST(BrowsingModelTest, TheBestThatFitsAndIsDownloaded) {
  // 32 GB, all downloaded: the best.
  BrowsingModelChoice c =
      PickBrowsingModel("", Models(true, true, true), 32 * kGB, kTest);
  EXPECT_EQ(c.best, "big");
  EXPECT_EQ(c.use, "big");
  EXPECT_FALSE(c.use_loaded);
  // 12 GB: the big one doesn't fit.
  c = PickBrowsingModel("", Models(true, true, true), 12 * kGB, kTest);
  EXPECT_EQ(c.best, "mid");
  EXPECT_EQ(c.use, "mid");
  // 8 GB: the small one.
  c = PickBrowsingModel("", Models(true, true, true), 8 * kGB, kTest);
  EXPECT_EQ(c.best, "small");
  EXPECT_EQ(c.use, "small");
}

TEST(BrowsingModelTest, NotDownloadedIsTheOneToGet) {
  // The best isn't downloaded: the next best downloaded runs, and the
  // best is named for download.
  BrowsingModelChoice c =
      PickBrowsingModel("", Models(false, false, true), 32 * kGB, kTest);
  EXPECT_EQ(c.best, "big");
  EXPECT_EQ(c.use, "small");
  // Nothing measured downloaded: nothing to use, even with models
  // downloaded that aren't measured or aren't ranked.
  c = PickBrowsingModel("", Models(false, false, false), 32 * kGB, kTest);
  EXPECT_EQ(c.best, "big");
  EXPECT_EQ(c.use, "");
}

TEST(BrowsingModelTest, NeverAModelOffTheMeasuredList) {
  // Loaded: one not ranked (too weak) and one not measured. Neither is
  // used; the best downloaded is loaded in their place.
  for (const char* loaded : {"tiny", "untried"}) {
    BrowsingModelChoice c =
        PickBrowsingModel(loaded, Models(false, false, true), 32 * kGB, kTest);
    EXPECT_EQ(c.use, "small") << loaded;
    EXPECT_FALSE(c.use_loaded) << loaded;
  }
  // None measured at all fits: nothing.
  BrowsingModelChoice c =
      PickBrowsingModel("tiny", Models(true, true, true), 4 * kGB, kTest);
  EXPECT_EQ(c.best, "");
  EXPECT_EQ(c.use, "");
}

TEST(BrowsingModelTest, TheLoadedModelWhenItIsAsGood) {
  // The chat has the best downloaded loaded: no swap.
  BrowsingModelChoice c =
      PickBrowsingModel("mid", Models(false, true, true), 32 * kGB, kTest);
  EXPECT_EQ(c.use, "mid");
  EXPECT_TRUE(c.use_loaded);
  EXPECT_EQ(c.best, "big");
  // A better one is downloaded: it replaces the loaded one.
  c = PickBrowsingModel("small", Models(false, true, true), 32 * kGB, kTest);
  EXPECT_EQ(c.use, "mid");
  EXPECT_FALSE(c.use_loaded);
  // Unknown memory: everything fits.
  c = PickBrowsingModel("", Models(true, true, true), 0, kTest);
  EXPECT_EQ(c.use, "big");
}

TEST(BrowsingModelTest, TheShippedRanking) {
  // Every entry once, at least one measured, and never the models too
  // weak to plan or made for images and audio.
  std::set<std::string_view> seen;
  bool any_measured = false;
  for (const BrowsingModelRank& r : BrowsingModelRanking()) {
    EXPECT_TRUE(seen.insert(r.model_id).second) << r.model_id;
    any_measured = any_measured || r.measured;
  }
  EXPECT_TRUE(any_measured);
  for (std::string_view never :
       {"tinyllama-1.1b", "qwen3-vl-2b", "voxtral-mini-3b"}) {
    EXPECT_FALSE(seen.count(never)) << never;
  }
  EXPECT_EQ(BrowsingRank(BrowsingModelRanking(), "qwen3.5-4b"), 0);
  EXPECT_EQ(BrowsingRank(BrowsingModelRanking(), "tinyllama-1.1b"), -1);
}

}  // namespace
}  // namespace molt_ai::web_ai
