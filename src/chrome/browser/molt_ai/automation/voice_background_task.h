// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// A task voice mode hands to the web agent to do while the user goes on
// ("find flights to Lisbon in the background",
// docs/design/COMET_PARITY.md, build order item 4):
//   - a new window of the same profile (its sign-ins), minimized, opens the
//     page the user was on (an http(s) page; else a blank one), and a
//     WebAgent runs there with what was said as its goal, on the browser's
//     browsing model (runtime/browsing_model_loader.h);
//   - every check the agent makes still applies. Its questions (another
//     site, a form submit, a sensitive field, a site's tool) are never
//     answered for the user: the task waits, the owner says so, and the
//     user answers with "show the background task" and a "yes" (Answer()).
//     A page's own request (the activation guard's) is refused and a frame
//     of another site offering tools is left out, as voice mode's planner
//     does;
//   - when it ends, the owner hears the result (model text: read as page
//     text, never a command) and the window stays, minimized, for the user
//     to look at; "stop the background task" closes it.
// One task per owner (voice mode's window). Standard WebAgent run: the
// on-device model serves one request at a time, so a question asked in the
// foreground meanwhile waits its turn.

#ifndef CHROME_BROWSER_MOLT_AI_AUTOMATION_VOICE_BACKGROUND_TASK_H_
#define CHROME_BROWSER_MOLT_AI_AUTOMATION_VOICE_BACKGROUND_TASK_H_

#include <memory>
#include <string>
#include <utility>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "chrome/browser/molt_ai/agents/web_agent.h"
#include "chrome/browser/molt_ai/runtime/browsing_model_loader.h"
#include "content/public/browser/web_contents_observer.h"
#include "url/gurl.h"

class BrowserWindowInterface;
class Profile;

namespace content {
class WebContents;
}  // namespace content

namespace molt_ai {
namespace automation {

// Watches its window's tab: the agent starts once the start page has
// loaded, so the run's scope is the page's site (WebAgent::Start).
class VoiceBackgroundTask : public content::WebContentsObserver {
 public:
  // What the owner hears about.
  struct Report {
    enum class Kind {
      // Finished: |text| is the agent's result (model text).
      kDone,
      // Stopped short: |text| is why (model or browser text).
      kFailed,
      // Waiting for a "yes": |text| is the question, English, as voice
      // mode asks it after "Say yes to " (WebAgent::ConfirmRequest::spoken).
      kNeedsYou,
      // No browsing model: |text| is the one chosen for this computer
      // (empty when none fits); or the model couldn't run (|text| empty).
      kNoModel,
      // The window was closed under it.
      kClosed,
    };
    Kind kind = Kind::kDone;
    std::string text;
  };
  using ReportCallback = base::RepeatingCallback<void(const Report&)>;

  // The goal's cap, in bytes (as the planner's).
  static constexpr size_t kMaxGoalBytes = 1000;

  VoiceBackgroundTask();
  VoiceBackgroundTask(const VoiceBackgroundTask&) = delete;
  VoiceBackgroundTask& operator=(const VoiceBackgroundTask&) = delete;
  // Stops the agent; the window stays (the user may be looking at it).
  ~VoiceBackgroundTask();

  // Starts |goal| from |start_url| in a new minimized window of |profile|
  // (never an off-the-record one). False when it can't start; a task
  // already there is stopped first.
  bool Start(Profile* profile,
             const GURL& start_url,
             const std::string& goal,
             ReportCallback report);

  // The user's saved preferences (voice_preferences.h:
  // PreferencesForAgent()) for the next Start()'s agent, which gives them
  // to the model apart from the goal (WebAgent::SetPreferences()).
  void SetPreferences(std::string preferences) {
    preferences_ = std::move(preferences);
  }

  // Stops the agent and closes its window.
  void Stop();

  // Shows the window and brings it forward. False when it is gone.
  bool Show();

  // Answers the question the task waits on. False when there is none.
  bool Answer(bool allowed);

  // A task whose window is still open (running or ended).
  bool exists() const;
  // The agent is still at work (waiting for a "yes" included).
  bool running() const { return running_; }
  // The question it waits on (empty when none).
  const std::string& question() const { return question_; }
  // What it was asked to do.
  const std::string& goal() const { return goal_; }
  // How many steps it has carried out.
  int steps() const { return steps_; }

 private:
  void OnModelChecked(int run, BrowsingModelLoad load);
  // Starts the agent once the model is ready and the start page has
  // loaded (or kMaxPageWait has passed).
  void MaybeStartAgent();
  void StartAgent();

  // content::WebContentsObserver:
  void DidStopLoading() override;
  void OnStep(const WebAgent::Step& step);
  void OnConfirm(const WebAgent::ConfirmRequest& request);
  void OnDone(int run, bool success, std::string result);
  void Tell(Report::Kind kind, std::string text);

  base::WeakPtr<BrowserWindowInterface> window_;
  base::WeakPtr<content::WebContents> contents_;
  std::unique_ptr<WebAgent> agent_;
  ReportCallback report_;
  std::string goal_;
  std::string preferences_;
  std::string question_;
  int question_id_ = 0;
  int steps_ = 0;
  int run_ = 0;
  bool running_ = false;
  bool model_ready_ = false;
  base::OneShotTimer page_wait_;
  base::WeakPtrFactory<VoiceBackgroundTask> weak_factory_{this};
};

}  // namespace automation
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_AUTOMATION_VOICE_BACKGROUND_TASK_H_
