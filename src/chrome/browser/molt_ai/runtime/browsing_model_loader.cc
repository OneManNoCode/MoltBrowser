// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/runtime/browsing_model_loader.h"

#include <vector>

#include "base/logging.h"
#include "chrome/browser/molt_ai/runtime/browser_ai_runtime.h"
#include "chrome/browser/molt_ai/web_ai/browsing_model.h"
#include "chrome/browser/molt_ai/web_ai/web_ai_policy.h"

namespace molt_ai {

BrowsingModelLoad EnsureBrowsingModel(BrowserAIRuntime& runtime) {
  BrowsingModelLoad load;
  const std::string unsupported = runtime.GetLocalInferenceUnsupportedReason();
  if (!unsupported.empty()) {
    load.problem = BrowsingModelLoad::Problem::kUnsupported;
    load.detail = unsupported;
    return load;
  }
  runtime.RefreshModelStatus();
  const std::vector<ModelInfo> infos = runtime.GetAvailableModels();
  std::vector<web_ai::ModelCandidate> candidates;
  for (const ModelInfo& info : infos) {
    web_ai::ModelCandidate candidate;
    candidate.model_id = info.model_id;
    candidate.downloaded = info.is_downloaded;
    candidate.ram_required_bytes = info.ram_required_bytes;
    candidates.push_back(std::move(candidate));
  }
  const web_ai::BrowsingModelChoice choice = web_ai::PickBrowsingModel(
      runtime.GetLoadedModelId(), candidates,
      runtime.GetHardwareCapability().total_ram_bytes);
  for (const ModelInfo& info : infos) {
    if (info.model_id == choice.best) {
      load.model_name =
          info.display_name.empty() ? info.model_id : info.display_name;
    }
  }
  if (choice.use_loaded) {
    return load;
  }
  if (choice.use.empty()) {
    load.problem = BrowsingModelLoad::Problem::kNoModel;
    return load;
  }
  std::string error;
  if (!runtime.LoadModel(choice.use, &error)) {
    LOG(WARNING) << "[MoltAI] the browsing model didn't load";
    load.problem = BrowsingModelLoad::Problem::kLoadFailed;
    load.detail = error;
  }
  return load;
}

}  // namespace molt_ai
