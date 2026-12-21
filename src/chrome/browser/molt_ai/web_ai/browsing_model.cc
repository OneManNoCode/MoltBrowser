// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/web_ai/browsing_model.h"

#include <array>

namespace molt_ai::web_ai {

namespace {

// docs/design/BROWSING_MODEL.md has each entry's results. Not listed, so
// never used for browsing: TinyLlama 1.1B (too weak to plan), and the
// image and audio models (Qwen3-VL 2B, Voxtral Mini), which serve pages'
// image and audio requests.
constexpr std::array<BrowsingModelRank, 8> kRanking = {{
    // Measured. The spoken suite's planner requests and questions about
    // a page, typed and spoken, passed on builds 57 to 59 and since.
    {"qwen3.5-4b", /*measured=*/true},

    // Not yet measured, in the order the suite measures them.
    {"gpt-oss-20b", false},
    {"qwen3-8b", false},
    {"gemma3-12b", false},
    {"phi-4", false},
    {"mistral-nemo-12b", false},
    {"llama3.1-8b", false},
    {"gemma4-e4b", false},
}};

const ModelCandidate* Find(const std::vector<ModelCandidate>& models,
                           std::string_view model_id) {
  for (const ModelCandidate& m : models) {
    if (m.model_id == model_id) {
      return &m;
    }
  }
  return nullptr;
}

bool Fits(const ModelCandidate& m, uint64_t total_ram_bytes) {
  return total_ram_bytes == 0 || m.ram_required_bytes <= total_ram_bytes;
}

}  // namespace

std::span<const BrowsingModelRank> BrowsingModelRanking() {
  return kRanking;
}

int BrowsingRank(std::span<const BrowsingModelRank> ranking,
                 std::string_view model_id) {
  if (model_id.empty()) {
    return -1;
  }
  for (size_t i = 0; i < ranking.size(); ++i) {
    if (ranking[i].model_id == model_id) {
      return ranking[i].measured ? static_cast<int>(i) : -1;
    }
  }
  return -1;
}

BrowsingModelChoice PickBrowsingModel(
    std::string_view loaded_model_id,
    const std::vector<ModelCandidate>& models,
    uint64_t total_ram_bytes,
    std::span<const BrowsingModelRank> ranking) {
  BrowsingModelChoice choice;
  int best_downloaded = -1;
  for (size_t i = 0; i < ranking.size(); ++i) {
    if (!ranking[i].measured) {
      continue;
    }
    const ModelCandidate* m = Find(models, ranking[i].model_id);
    if (!m || !Fits(*m, total_ram_bytes)) {
      continue;
    }
    if (choice.best.empty()) {
      choice.best = m->model_id;
    }
    if (m->downloaded && best_downloaded < 0) {
      best_downloaded = static_cast<int>(i);
    }
  }
  // The loaded model is running already, so it fits; it is kept when it is
  // at least as good as anything else downloaded (no swap for nothing).
  const int loaded = BrowsingRank(ranking, loaded_model_id);
  if (loaded >= 0 && (best_downloaded < 0 || loaded <= best_downloaded)) {
    choice.use = std::string(loaded_model_id);
    choice.use_loaded = true;
    if (choice.best.empty()) {
      choice.best = choice.use;
    }
    return choice;
  }
  if (best_downloaded >= 0) {
    choice.use = std::string(ranking[best_downloaded].model_id);
  }
  return choice;
}

}  // namespace molt_ai::web_ai
