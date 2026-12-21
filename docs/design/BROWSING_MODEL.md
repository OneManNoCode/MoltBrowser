# The browsing model

December 2026. The model MoltBrowser uses for its own browsing work is
chosen by the browser, not by the user.

## What changed

Before, voice mode used whatever model the AI chat had loaded. With none
loaded, it used the smallest model downloaded. If the user had picked
TinyLlama for the chat, TinyLlama planned their voice commands, and it
can't. Each user had to know which model suits which job.

Now voice mode always uses the **browsing model**. That covers voice
mode's planner, questions about a page, "ask the AI", rewriting a field,
summarizing a video and comparing tabs. The browsing model is the best
model that:

1. has passed the browsing suite (below) on a real build, and
2. fits this computer's memory (the registry's `ram_required_bytes`
   against the total memory).

The rules:

- **The loaded model:** if the chat already has a model loaded that is
  measured and ranks at least as high as the best one downloaded,
  browsing uses it, so nothing is swapped for no gain. Any other loaded
  model is replaced.
- **Not downloaded:** if the best measured model isn't downloaded, the
  best one that is downloaded runs. If none is downloaded, voice mode
  names the model chosen for this computer ("The on-device AI needs
  Qwen3.5 4B, the model chosen for this computer.").
- **Never used for browsing:** models that are too weak to plan
  (TinyLlama), models that have never been measured, and the image and
  audio models (Qwen3-VL 2B, Voxtral Mini).
- **Unchanged:** the AI chat keeps its own model menu. Pages' built-in AI
  APIs keep their own rules (`web_ai_policy.h`).

Code:

- `web_ai/browsing_model.h`: the ranking and `PickBrowsingModel()`.
  Standard library only, and unit-tested.
- `runtime/browsing_model_loader.h`: `EnsureBrowsingModel()`, the one
  place that loads it. Used by `VoiceAgentPlanner`, `VoicePageQuestions`
  and `VoiceAiAnswers`.

## How a model gets into the ranking

The ranking is data, changed only from runs of the spoken suite
(`tools/voice_e2e`) with that model. The suite's "model" scenarios are
real browsing tasks, run against a real build:

- a question about a page;
- requests that go to the planner (fill a field; an order or a delete,
  where it must ask first);
- the newer features as their scenarios land (rewrite, compare tabs,
  summarize a video).

To measure a model, start a test build with `"e2e_only": true`,
`"resume_run"` set to a saved build, and `"e2e_model": "<registry id>"`.
A model ranks by the tasks it passes, then by its time per task on the
runner's CPU. A model is marked `measured` only when it passes every
"model" scenario that the current entry passes.

## Results

| Model | Measured | Result |
|---|---|---|
| Qwen3.5 4B | Yes | Planner requests and page questions, typed and spoken, passed on builds 57 to 59 and every build since. Chosen on every computer with 6 GB of memory or more. |
| gpt-oss 20B | Not yet | Next to measure. A mixture of experts (about 3.6B active), so it may be about as fast as a 4B model on a CPU. Needs 16 GB. Its reasoning format under constrained JSON is untested. |
| Qwen3 8B | Not yet | |
| Gemma 3 12B | Not yet | |
| Phi-4 14B | Not yet | |
| Mistral Nemo 12B | Not yet | |
| Llama 3.1 8B | Not yet | |
| Gemma 4 E4B | Not yet | Hidden in the registry until pinned. The suite can measure hidden models. |

Until a larger model passes, every computer with enough memory gets
Qwen3.5 4B. That model has passed the suite; the larger ones only might
do better.
