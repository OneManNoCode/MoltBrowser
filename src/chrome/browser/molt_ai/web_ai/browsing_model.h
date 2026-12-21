// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// The model the browser itself uses for browsing: voice mode's planner,
// questions about a page, rewriting a field, comparing tabs, "ask the AI".
// The browser chooses it, not the user: the best model that has passed the
// browsing suite (tools/voice_e2e, the "model" scenarios) and fits this
// computer's memory. What the AI chat has loaded is used only when it is
// that model or one ranked above it; anything else (a model too weak to
// plan, or one never measured on these tasks) is not used for browsing.
//
// The ranking is data, kept here and changed only from suite runs:
// docs/design/BROWSING_MODEL.md says how a model is measured and what each
// entry's results were. Standard library only, so molt_ai_unittests tests it
// without a browser.

#ifndef CHROME_BROWSER_MOLT_AI_WEB_AI_BROWSING_MODEL_H_
#define CHROME_BROWSER_MOLT_AI_WEB_AI_BROWSING_MODEL_H_

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "chrome/browser/molt_ai/web_ai/web_ai_policy.h"

namespace molt_ai::web_ai {

// One model of the ranking.
struct BrowsingModelRank {
  // A model registry id (browser_ai_runtime.cc).
  std::string_view model_id;
  // It passed the browsing suite on a real build. Only these are used; the
  // others are listed so the suite measures them next, and stay unused
  // until it has.
  bool measured = false;
};

// Best first. Measured entries are ordered by the suite's results (tasks
// passed, then time per task on the runner's CPU); unmeasured ones by the
// published results that make them worth measuring.
std::span<const BrowsingModelRank> BrowsingModelRanking();

// Where |model_id| is in |ranking| (0 is the best), or -1 when it isn't
// there or isn't measured.
int BrowsingRank(std::span<const BrowsingModelRank> ranking,
                 std::string_view model_id);

struct BrowsingModelChoice {
  // The best measured model this computer can run, downloaded or not:
  // the one to download when |use| is empty. Empty when none fits.
  std::string best;
  // The model to run browsing on now: the loaded model when it is measured
  // and ranks at least as high as the best one downloaded, else the best
  // measured one downloaded that fits. Empty when none is downloaded.
  std::string use;
  // |use| is the loaded model (no model to load).
  bool use_loaded = false;
};

// The choice for a computer with |total_ram_bytes| of memory (0: unknown,
// every model fits). |models| are the registry's, with what is
// downloaded; |loaded_model_id| is the model loaded now, if any.
BrowsingModelChoice PickBrowsingModel(
    std::string_view loaded_model_id,
    const std::vector<ModelCandidate>& models,
    uint64_t total_ram_bytes,
    std::span<const BrowsingModelRank> ranking = BrowsingModelRanking());

}  // namespace molt_ai::web_ai

#endif  // CHROME_BROWSER_MOLT_AI_WEB_AI_BROWSING_MODEL_H_
