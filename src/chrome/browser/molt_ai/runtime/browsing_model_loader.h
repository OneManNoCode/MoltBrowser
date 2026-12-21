// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// Loads the browser's own browsing model (web_ai/browsing_model.h: the best
// model measured on browsing tasks that fits this computer) for voice
// mode's planner, its questions about pages, "ask the AI", rewriting and
// comparing tabs. One place, so they never pick a model differently.

#ifndef CHROME_BROWSER_MOLT_AI_RUNTIME_BROWSING_MODEL_LOADER_H_
#define CHROME_BROWSER_MOLT_AI_RUNTIME_BROWSING_MODEL_LOADER_H_

#include <string>

namespace molt_ai {

class BrowserAIRuntime;

struct BrowsingModelLoad {
  enum class Problem {
    kNone,
    // The on-device AI can't run here (|detail| says why).
    kUnsupported,
    // No measured model that fits is downloaded. |model_name| is the one
    // to download (empty when none fits this computer's memory).
    kNoModel,
    // The model didn't load (|detail| is the runtime's reason).
    kLoadFailed,
  };
  Problem problem = Problem::kNone;
  std::string detail;
  // The model chosen for this computer, by its display name.
  std::string model_name;
  bool ready() const { return problem == Problem::kNone; }
};

// Makes the browsing model the loaded one: keeps the loaded model when it
// is as good, else loads the best one downloaded. Blocks while a model
// loads, so never on the UI thread.
BrowsingModelLoad EnsureBrowsingModel(BrowserAIRuntime& runtime);

}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_RUNTIME_BROWSING_MODEL_LOADER_H_
