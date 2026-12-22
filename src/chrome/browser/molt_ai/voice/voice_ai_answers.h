// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// "Ask the AI ..." in a window's voice mode (ai_questions.h): the question
// goes to the on-device model, through BrowserAIRuntime as the AI chat and
// questions about the page do, and its answer comes back as words to say.
//
//   - The answer is model output: hostile, cleaned and checked
//     (AiAnswerFromModel()), and read as page text is
//     (VoiceReader::ReadText()); nothing in it is ever run.
//   - One question at a time: a new one, Cancel() ("stop", barge-in, any new
//     command) ends the one running, its inference request cancelled. A
//     generation past kTimeLimit is stopped and said to be.
//   - Without a model, plainly: what to do instead.
//   - Nothing is stored. Voice mode is off in MoltNet windows.

#ifndef CHROME_BROWSER_MOLT_AI_VOICE_VOICE_AI_ANSWERS_H_
#define CHROME_BROWSER_MOLT_AI_VOICE_VOICE_AI_ANSWERS_H_

#include <cstdint>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/molt_ai/runtime/browser_ai_runtime.h"
#include "chrome/browser/molt_ai/voice/spoken_text.h"
#include "chrome/browser/molt_ai/voice/voice_compare_tabs.h"
#include "chrome/browser/molt_ai/voice/voice_mail.h"
#include "chrome/browser/molt_ai/voice/voice_rewrite.h"
#include "chrome/browser/molt_ai/voice/voice_web_answer.h"

namespace molt_ai {
namespace voice {

class VoiceAiAnswers {
 public:
  // What the browser says once the question is done: speech-safe; |model|
  // when it is the model's answer (read as page text), else the browser's
  // own words.
  using DoneCallback = base::OnceCallback<void(std::string text, bool model)>;
  // Words the browser says while it works ("Let me think.").
  using ProgressCallback = base::RepeatingCallback<void(const std::string&)>;

  // A model in place of the on-device runtime, for browser tests (as
  // VoicePageQuestions::ModelForTesting).
  using ModelForTesting =
      base::RepeatingCallback<GenerationResult(const ChatPrompt& prompt,
                                               const PromptOptions& options)>;
  static void SetModelForTesting(ModelForTesting model);
  static bool HasModelForTesting();

  // How long an answer may take: a 4B model on a CPU takes minutes (the
  // spoken suite on build 52 gave up at 40 s); "stop" ends it at any time.
  static constexpr base::TimeDelta kTimeLimit = base::Minutes(3);
  // "Still working on it." after this, then after twice as long each time,
  // at most kStillWorkingLongest apart, as the planner says it
  // (voice_controller.h): a wait is never silent for long.
  static constexpr base::TimeDelta kStillWorking = base::Seconds(12);
  static constexpr base::TimeDelta kStillWorkingLongest = base::Seconds(60);

  VoiceAiAnswers();
  VoiceAiAnswers(const VoiceAiAnswers&) = delete;
  VoiceAiAnswers& operator=(const VoiceAiAnswers&) = delete;
  ~VoiceAiAnswers();

  // Asks |question| in |language|. |progress| may run while it works;
  // |done| runs once, unless Cancel() comes first. Ends the one running.
  void Ask(const std::string& question,
           Language language,
           ProgressCallback progress,
           DoneCallback done);

  // Rewrites |text| (a field's value) in |style| (voice_rewrite.h). |done|
  // gets the rewrite with |model| true (cleaned, not yet speech-safe: it is
  // typed), else the browser's words, or "" when the model gave no usable
  // rewrite. Ends the one running.
  void Rewrite(const std::string& text,
               RewriteStyle style,
               Language language,
               ProgressCallback progress,
               DoneCallback done);

  // Compares |tabs| (voice_compare_tabs.h), or asks them about |topic|
  // when it isn't empty. |done| gets "Across your tabs: ..." with |model|
  // true, else the browser's words. Ends the one running.
  void CompareTabs(std::vector<TabText> tabs,
                   const std::string& topic,
                   Language language,
                   ProgressCallback progress,
                   DoneCallback done);

  // The page of |site| (the user's webmail or web calendar; its |title| and
  // visible |text|, voice_mail.h) summed up, or asked about |topic| when it
  // isn't empty. |done| gets "From your email: ..." with |model| true, else
  // the browser's words. Ends the one running.
  void ReadMail(const MailSite& site,
                const std::string& title,
                const std::string& text,
                const std::string& topic,
                Language language,
                ProgressCallback progress,
                DoneCallback done);

  // |question| answered from |pages| (the top search results' text,
  // voice_web_answer.h). |done| gets "From the web: ... Sources: ..." with
  // |model| true, else the browser's words. Ends the one running.
  void AnswerFromWeb(const std::vector<WebSourceText>& pages,
                     const std::string& question,
                     Language language,
                     ProgressCallback progress,
                     DoneCallback done);

  void Cancel();

  bool running() const { return run_ != 0 && static_cast<bool>(done_); }

 private:
  struct ModelCheck;

  static ModelCheck EnsureModel();
  // Runs |chat| with |options| (Ask() and Rewrite()).
  void Start(ChatPrompt chat, PromptOptions options);
  void OnModelChecked(int run,
                      ChatPrompt prompt,
                      PromptOptions options,
                      ModelCheck check);
  void Generate(int run, ChatPrompt prompt, PromptOptions options);
  void OnReply(int run, GenerationResult result);
  void OnStillWorking(int run);
  void OnTimeLimit(int run);
  void Finish(std::string text, bool model);
  void FinishSoon(std::string text);
  void CancelRequest();

  int run_ = 0;
  int next_run_ = 0;
  Language language_ = Language::kEnglish;
  // What the run is: a question (Ask()), a rewrite (Rewrite()), a
  // comparison of tabs (CompareTabs(), about |topic_|) or the user's mail
  // or calendar read (ReadMail(), of |mail_kind_|), or a question answered
  // from the web (AnswerFromWeb(), from |web_sources_|).
  enum class Mode { kAsk, kRewrite, kTabs, kMail, kWeb };
  Mode mode_ = Mode::kAsk;
  MailKind mail_kind_ = MailKind::kMail;
  std::vector<WebSource> web_sources_;
  std::string topic_;
  uint64_t request_id_ = 0;
  bool generating_ = false;
  ProgressCallback progress_;
  DoneCallback done_;
  base::OneShotTimer still_working_timer_;
  // The wait before the next "Still working on it.".
  base::TimeDelta still_working_after_ = kStillWorking;
  base::OneShotTimer time_limit_timer_;
  base::WeakPtrFactory<VoiceAiAnswers> weak_factory_{this};
};

}  // namespace voice
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_VOICE_VOICE_AI_ANSWERS_H_
