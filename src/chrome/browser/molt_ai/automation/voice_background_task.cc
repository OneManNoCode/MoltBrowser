// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/automation/voice_background_task.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "chrome/browser/molt_ai/agents/frame_tools.h"
#include "chrome/browser/molt_ai/agents/voice_agent_speech.h"
#include "chrome/browser/molt_ai/runtime/browser_ai_runtime.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_show_state.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/window_open_disposition.h"
#include "ui/gfx/geometry/rect.h"

namespace molt_ai {
namespace automation {

namespace {
// How long the agent waits for its start page before it starts anyway.
constexpr base::TimeDelta kMaxPageWait = base::Seconds(20);
}  // namespace

VoiceBackgroundTask::VoiceBackgroundTask() = default;

VoiceBackgroundTask::~VoiceBackgroundTask() {
  if (agent_) {
    agent_->Cancel();
  }
}

bool VoiceBackgroundTask::Start(Profile* profile,
                                const GURL& start_url,
                                const std::string& goal,
                                ReportCallback report) {
  Stop();
  if (!profile || profile->IsOffTheRecord() || goal.empty() ||
      goal.size() > kMaxGoalBytes) {
    return false;
  }
  // A page of the web, never one of the browser's own.
  const GURL url =
      start_url.SchemeIsHTTPOrHTTPS() ? start_url : GURL("about:blank");
  BrowserWindowCreateParams params(BrowserWindowInterface::TYPE_POPUP, profile,
                                   /*from_user_gesture=*/true);
  params.is_trusted_source = true;
  // A desktop-sized page, as the run windows of workflows get.
  params.initial_bounds = gfx::Rect(60, 60, 1360, 900);
  params.initial_show_state = ui::mojom::WindowShowState::kMinimized;
  BrowserWindowInterface* window = CreateBrowserWindow(std::move(params));
  if (!window) {
    LOG(WARNING) << "[MoltVoice] the background task's window didn't open";
    return false;
  }
  NavigateParams nav(window, url, ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
  nav.disposition = WindowOpenDisposition::NEW_FOREGROUND_TAB;
  nav.window_action = NavigateParams::WindowAction::kNoAction;
  Navigate(&nav);
  content::WebContents* contents = nav.navigated_or_inserted_contents;
  if (!contents) {
    window->GetWindow()->Close();
    return false;
  }
  window->GetWindow()->Minimize();
  window_ = window->GetWeakPtr();
  contents_ = contents->GetWeakPtr();
  Observe(contents);
  report_ = std::move(report);
  goal_ = goal;
  running_ = true;
  const int run = ++run_;
  if (WebAgent::HasModelForTesting()) {
    // A scripted model (browser tests): nothing to load.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&VoiceBackgroundTask::OnModelChecked,
                       weak_factory_.GetWeakPtr(), run, BrowsingModelLoad()));
    return true;
  }
  BrowserAIRuntime& runtime = BrowserAIRuntime::GetInstance();
  runtime.Initialize();
  runtime.StartMemoryPressureMonitoring();
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce([]() {
        return EnsureBrowsingModel(BrowserAIRuntime::GetInstance());
      }),
      base::BindOnce(&VoiceBackgroundTask::OnModelChecked,
                     weak_factory_.GetWeakPtr(), run));
  return true;
}

void VoiceBackgroundTask::OnModelChecked(int run, BrowsingModelLoad load) {
  if (run != run_ || !running_) {
    return;
  }
  if (!load.ready()) {
    running_ = false;
    Tell(Report::Kind::kNoModel,
         load.problem == BrowsingModelLoad::Problem::kNoModel ? load.model_name
                                                              : std::string());
    return;
  }
  model_ready_ = true;
  // A page that never finishes loading doesn't hold the task forever.
  page_wait_.Start(FROM_HERE, kMaxPageWait,
                   base::BindOnce(&VoiceBackgroundTask::StartAgent,
                                  weak_factory_.GetWeakPtr()));
  MaybeStartAgent();
}

void VoiceBackgroundTask::DidStopLoading() {
  MaybeStartAgent();
}

void VoiceBackgroundTask::MaybeStartAgent() {
  if (!model_ready_ || agent_ || !contents_ || contents_->IsLoading()) {
    return;
  }
  StartAgent();
}

void VoiceBackgroundTask::StartAgent() {
  if (!running_ || !model_ready_ || agent_) {
    return;
  }
  page_wait_.Stop();
  if (!contents_) {
    running_ = false;
    Tell(Report::Kind::kClosed, std::string());
    return;
  }
  const int run = run_;
  agent_ = std::make_unique<WebAgent>(contents_.get(),
                                      &BrowserAIRuntime::GetInstance());
  if (!preferences_.empty()) {
    agent_->SetPreferences(preferences_);
  }
  agent_->Start(goal_,
                base::BindRepeating(&VoiceBackgroundTask::OnStep,
                                    weak_factory_.GetWeakPtr()),
                base::BindOnce(&VoiceBackgroundTask::OnDone,
                               weak_factory_.GetWeakPtr(), run),
                base::BindRepeating(&VoiceBackgroundTask::OnConfirm,
                                    weak_factory_.GetWeakPtr()),
                WebAgent::PlanCallback());
}

void VoiceBackgroundTask::OnStep(const WebAgent::Step& step) {
  if (step.success) {
    ++steps_;
  }
}

void VoiceBackgroundTask::OnConfirm(const WebAgent::ConfirmRequest& request) {
  if (!agent_) {
    return;
  }
  const int run = run_;
  if (request.action == "PAGE_REQUEST" || request.action == "FRAME_TOOLS") {
    // A page's own request is refused, and another site's frame offering
    // tools is left out, as voice mode's planner does (never in the
    // callback's stack).
    const bool tools = request.action == "FRAME_TOOLS";
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(
                       [](base::WeakPtr<VoiceBackgroundTask> self, int run,
                          int id, bool tools) {
                         if (!self || self->run_ != run || !self->agent_) {
                           return;
                         }
                         if (tools) {
                           self->agent_->ResolveFrameTools(
                               id, frame_tools::Grant::kNone);
                         } else {
                           self->agent_->ResolveConfirmation(id, false);
                         }
                       },
                       weak_factory_.GetWeakPtr(), run, request.id, tools));
    return;
  }
  // Never answered for the user: the task waits.
  question_id_ = request.id;
  question_ = request.spoken.empty()
                  ? voice_agent::QuestionWhat(request.message)
                  : request.spoken;
  Tell(Report::Kind::kNeedsYou, question_);
}

bool VoiceBackgroundTask::Answer(bool allowed) {
  if (!agent_ || question_id_ == 0) {
    return false;
  }
  const int id = question_id_;
  question_id_ = 0;
  question_.clear();
  agent_->ResolveConfirmation(id, allowed);
  return true;
}

void VoiceBackgroundTask::OnDone(int run, bool success, std::string result) {
  if (run != run_) {
    return;
  }
  running_ = false;
  question_id_ = 0;
  question_.clear();
  if (agent_) {
    // Not in its own callback's stack.
    base::SequencedTaskRunner::GetCurrentDefault()->DeleteSoon(
        FROM_HERE, std::move(agent_));
  }
  if (!contents_) {
    Tell(Report::Kind::kClosed, std::string());
    return;
  }
  Tell(success ? Report::Kind::kDone : Report::Kind::kFailed,
       std::move(result));
}

void VoiceBackgroundTask::Stop() {
  ++run_;
  weak_factory_.InvalidateWeakPtrs();
  page_wait_.Stop();
  model_ready_ = false;
  Observe(nullptr);
  if (agent_) {
    agent_->Cancel();
    base::SequencedTaskRunner::GetCurrentDefault()->DeleteSoon(
        FROM_HERE, std::move(agent_));
  }
  if (window_ && window_->GetWindow()) {
    window_->GetWindow()->Close();
  }
  window_.reset();
  contents_.reset();
  report_.Reset();
  goal_.clear();
  question_.clear();
  question_id_ = 0;
  steps_ = 0;
  running_ = false;
}

bool VoiceBackgroundTask::Show() {
  if (!window_ || !window_->GetWindow()) {
    return false;
  }
  window_->GetWindow()->Show();
  window_->GetWindow()->Activate();
  return true;
}

bool VoiceBackgroundTask::exists() const {
  return running_ || (window_ && contents_);
}

void VoiceBackgroundTask::Tell(Report::Kind kind, std::string text) {
  if (!report_) {
    return;
  }
  Report report;
  report.kind = kind;
  report.text = std::move(text);
  // The owner may stop the task from its report: a copy of the callback.
  ReportCallback tell = report_;
  tell.Run(report);
}

}  // namespace automation
}  // namespace molt_ai
