// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/voice/voice_controller.h"

#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/molt_ai/agents/voice_agent_planner.h"
#include "chrome/browser/molt_ai/common/molt_settings_file.h"
#include "chrome/browser/molt_ai/desktop/desktop_caption_ui.h"
#include "chrome/browser/molt_ai/security/activation_guard.h"
#include "chrome/browser/molt_ai/security/agent_safety.h"
#include "chrome/browser/molt_ai/tor/molt_net_profile_id.h"
#include "chrome/browser/molt_ai/voice/page_map_text.h"
#include "chrome/browser/molt_ai/voice/page_reading.h"
#include "chrome/browser/molt_ai/voice/site_skills.h"
#include "chrome/browser/molt_ai/voice/spoken_answers.h"
#include "chrome/browser/molt_ai/voice/voice_controller_features.h"
#include "chrome/browser/molt_ai/voice/voice_language.h"
#include "chrome/browser/molt_ai/voice/voice_language_settings.h"
#include "chrome/browser/molt_ai/voice/voice_learning.h"
#include "chrome/browser/molt_ai/voice/voice_learning_loop.h"
#include "chrome/browser/molt_ai/voice/voice_page_controller.h"
#include "chrome/browser/molt_ai/voice/voice_page_questions.h"
#include "chrome/browser/molt_ai/voice/voice_reader.h"
#include "chrome/browser/molt_ai/voice/voice_reading_settings.h"
#include "chrome/browser/molt_ai/voice/voice_sites.h"
#include "chrome/browser/molt_ai/voice/voice_speech.h"
#include "chrome/browser/molt_ai/voice/voice_test_log.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_muted_utils.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_user_gesture_details.h"
#include "chrome/browser/ui/views/molt_ai/voice/voice_overlay.h"
#include "chrome/browser/ui/views/molt_ai/voice/voice_overlay_layout.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/browser/media_session.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "services/media_session/public/mojom/media_session.mojom.h"
#include "ui/accessibility/ax_updates_and_events.h"
#include "ui/base/base_window.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/window_open_disposition.h"
#include "url/gurl.h"

namespace molt_ai {
namespace voice {

namespace {

using ActionResult = VoicePageController::ActionResult;

// Tab titles the browser reads, in code points, and tabs listed.
constexpr size_t kMaxTabTitleChars = 160;
constexpr size_t kMaxTabsListed = 200;
// A notice the listening side says, in code points.
constexpr size_t kMaxNoticeChars = 400;
// What the planner says, in code points.
constexpr size_t kMaxPlannerSpeechChars = 400;
// What "repeat" keeps of what the planner said.
constexpr size_t kMaxPlannerSpeechRemembered = 8;
// Said when the planner's question went unanswered.
constexpr char kPlannerNoAnswer[] = "I didn't hear yes, so I stopped.";
// Said while the planner works, once this long goes by with nothing said
// (a small on-device model can take minutes over one step), then after
// twice as long each time, up to the longest: less of its own voice for
// the microphone to hear back.
constexpr char kPlannerStillWorking[] = "Still working on it.";
constexpr base::TimeDelta kPlannerStillWorkingAfter = base::Seconds(15);
constexpr base::TimeDelta kPlannerStillWorkingLongest = base::Seconds(60);

// After a navigation hid the numbers: how often, and how many times, to
// look for the new page's tree to number.
constexpr base::TimeDelta kNumbersRefreshDelay = base::Milliseconds(700);
constexpr int kMaxNumbersRefreshAttempts = 10;

// Caption updates an observer asks for while one is being sent, at most
// (each sends the latest caption).
constexpr int kMaxCaptionRounds = 4;

// The controller that showed the caption floating over other apps last
// (there is one for the whole browser, desktop_caption_ui.h), or null: only
// it hides it. Compared, never followed.
const VoiceController* g_desktop_caption_owner = nullptr;

// An utterance that comes before the page's tree (the first thing said
// turned voice mode on, or the tab is on a page that just loaded) waits
// for the tree this long, then is planned with what there is; unless the
// page's own tree still hasn't come (DecideDeferredWait()), and then until
// it has, kMaxPageTreeWait at most.
constexpr base::TimeDelta kMaxTreeWait = base::Milliseconds(2500);
constexpr base::TimeDelta kMaxPageTreeWait = base::Seconds(8);

std::optional<StepFailure> FailureFor(ActionResult result) {
  switch (result) {
    case ActionResult::kDone:
      return std::nullopt;
    case ActionResult::kNotActive:
      return StepFailure::kNotActive;
    case ActionResult::kStale:
      return StepFailure::kStale;
    case ActionResult::kNotAllowed:
      return StepFailure::kNotAllowed;
    case ActionResult::kDisabled:
      return StepFailure::kDisabled;
    case ActionResult::kNotEditable:
      return StepFailure::kNotEditable;
    case ActionResult::kCredentialField:
      return StepFailure::kCredentialField;
    case ActionResult::kTooLong:
      return StepFailure::kTooLong;
    case ActionResult::kNotMedia:
      return StepFailure::kNotMedia;
    case ActionResult::kNoMediaSession:
      return StepFailure::kNoMediaSession;
    case ActionResult::kFocusNotConfirmed:
      return StepFailure::kFocusNotConfirmed;
    case ActionResult::kCancelled:
      return StepFailure::kCancelled;
    case ActionResult::kNoSuchOption:
      return StepFailure::kUnavailable;
  }
  return StepFailure::kUnavailable;
}

std::optional<int> CommandId(BrowserCommand command) {
  switch (command) {
    case BrowserCommand::kBack:
      return IDC_BACK;
    case BrowserCommand::kForward:
      return IDC_FORWARD;
    case BrowserCommand::kReload:
      return IDC_RELOAD;
    case BrowserCommand::kStopLoading:
      return IDC_STOP;
    case BrowserCommand::kHome:
      return IDC_HOME;
    case BrowserCommand::kZoomIn:
      return IDC_ZOOM_PLUS;
    case BrowserCommand::kZoomOut:
      return IDC_ZOOM_MINUS;
    case BrowserCommand::kZoomReset:
      return IDC_ZOOM_NORMAL;
    case BrowserCommand::kToggleFullScreen:
      return IDC_FULLSCREEN;
  }
  return std::nullopt;
}

VoicePageController::PageScrollAction ScrollActionFor(PageScroll scroll) {
  switch (scroll) {
    case PageScroll::kDown:
      return VoicePageController::PageScrollAction::kDown;
    case PageScroll::kUp:
      return VoicePageController::PageScrollAction::kUp;
    case PageScroll::kLeft:
      return VoicePageController::PageScrollAction::kLeft;
    case PageScroll::kRight:
      return VoicePageController::PageScrollAction::kRight;
    case PageScroll::kTop:
      return VoicePageController::PageScrollAction::kTop;
    case PageScroll::kBottom:
      return VoicePageController::PageScrollAction::kBottom;
  }
  return VoicePageController::PageScrollAction::kDown;
}

}  // namespace

// What the active tab does, for the controller: navigations, loading,
// tree updates (the page settling), media starting, and its end.
class VoiceController::TabWatcher : public content::WebContentsObserver {
 public:
  TabWatcher(VoiceController* controller, content::WebContents* contents)
      : content::WebContentsObserver(contents), controller_(controller) {}
  TabWatcher(const TabWatcher&) = delete;
  TabWatcher& operator=(const TabWatcher&) = delete;
  ~TabWatcher() override = default;

  // content::WebContentsObserver:
  void DidStartNavigation(content::NavigationHandle* navigation) override {
    if (navigation->IsInPrimaryMainFrame()) {
      controller_->OnNavigationStarted();
    }
  }
  void DidFinishNavigation(content::NavigationHandle* navigation) override {
    if (!navigation->IsInPrimaryMainFrame()) {
      return;
    }
    if (navigation->HasCommitted()) {
      controller_->OnNavigationCommitted();
    } else {
      controller_->OnNavigationEnded();
    }
  }
  void DidStopLoading() override { controller_->OnLoadingStopped(); }
  void AccessibilityEventReceived(
      const ui::AXUpdatesAndEvents& details) override {
    controller_->OnTreeChanged();
  }
  void MediaStartedPlaying(const MediaPlayerInfo& video_type,
                           const content::MediaPlayerId& id) override {
    controller_->OnMediaStarted();
  }
  void WebContentsDestroyed() override { controller_->OnTabGone(); }

 private:
  raw_ptr<VoiceController> controller_;
};

// The reader's side in the browser (voice_reader.h): the voice, the
// caption, the active tab's page.
class VoiceController::ReaderHost : public VoiceReader::Host {
 public:
  explicit ReaderHost(VoiceController* controller) : controller_(controller) {}
  ReaderHost(const ReaderHost&) = delete;
  ReaderHost& operator=(const ReaderHost&) = delete;
  ~ReaderHost() override = default;

  // VoiceReader::Host:
  uint64_t Speak(const std::string& text, double rate) override {
    return controller_->speech_
               ? controller_->speech_->Speak(text, rate, /*interrupt=*/false)
               : 0;
  }
  void Said(const std::string& text) override {
    for (Observer& observer : controller_->observers_) {
      observer.OnVoiceSpeech(text);
    }
  }
  void SaidPageText() override { controller_->NotePageTextSaid(); }
  void Status(const std::string& status) override {
    controller_->SetStatus(status);
  }
  void ScrollTo(const PageNodeHandle& node) override {
    if (VoicePageController* page = controller_->ActivePage()) {
      // A node gone since is left alone: reading goes on.
      page->ScrollIntoView(node);
    }
  }
  PageTree Tree() override {
    VoicePageController* page = controller_->ActivePage();
    content::WebContents* contents = controller_->ActiveContents();
    // Only http(s) pages are read (as every action is only taken there).
    if (!page || !page->active() || !contents ||
        !agent_safety::IsAllowedNavigationURL(
            contents->GetLastCommittedURL())) {
      return PageTree();
    }
    return page->BuildTree(VoicePageController::kMaxReadingStringBytes);
  }
  const SiteSkill* Skill() override {
    content::WebContents* contents = controller_->ActiveContents();
    if (!contents) {
      return nullptr;
    }
    const GURL& url = contents->GetLastCommittedURL();
    return url.SchemeIsHTTPOrHTTPS() ? BuiltInSkillForHost(url.host())
                                     : nullptr;
  }

 private:
  raw_ptr<VoiceController> controller_;
};

struct VoiceController::PageWait {
  VoiceStep step;
  base::TimeTicks started;
  base::TimeTicks committed;
  bool navigation_started = false;
  bool navigated = false;
  // The page's tree was asked for again (a page back from the back-forward
  // cache may not send it by itself).
  bool tree_asked = false;
  // Waiting for the site's own autoplay (kPlayOpened).
  bool autoplay = false;
};

DEFINE_USER_DATA(VoiceController);

// static
VoiceController* VoiceController::FromBrowser(BrowserWindowInterface* browser) {
  return browser ? Get(browser->GetUnownedUserDataHost()) : nullptr;
}

// static
VoiceController* VoiceController::GetOrCreateForBrowser(
    BrowserWindowInterface* browser) {
  if (!browser || browser->IsDeleteScheduled() ||
      browser->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
    return nullptr;
  }
  if (VoiceController* existing = FromBrowser(browser)) {
    return existing;
  }
  // Owned by itself: deleted when the window closes (OnBrowserDidClose()).
  return new VoiceController(browser);
}

VoiceController::VoiceController(BrowserWindowInterface* browser)
    : browser_(browser),
      scoped_data_holder_(browser->GetUnownedUserDataHost(), *this) {
  did_close_subscription_ =
      browser->RegisterBrowserDidClose(base::BindRepeating(
          &VoiceController::OnBrowserDidClose, base::Unretained(this)));
  active_tab_subscription_ =
      browser->RegisterActiveTabDidChange(base::BindRepeating(
          &VoiceController::OnActiveTabChanged, base::Unretained(this)));
  speech_ = std::make_unique<VoiceSpeech>(browser->GetProfile());
  speech_->SetSpeakingChangedCallback(base::BindRepeating(
      &VoiceController::OnSpeakingChanged, weak_factory_.GetWeakPtr()));
  reader_host_ = std::make_unique<ReaderHost>(this);
  reader_ = std::make_unique<VoiceReader>(reader_host_.get());
  speech_->SetUtteranceDoneCallback(base::BindRepeating(
      [](base::WeakPtr<VoiceController> self, uint64_t id, bool spoken) {
        if (self) {
          self->reader_->OnUtteranceDone(id, spoken);
          // A reading that ended without more to say ends "speaking".
          self->NotifyCaption();
        }
      },
      weak_factory_.GetWeakPtr()));
  // The speech rate the user set (a setting).
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&ReadVoiceSpeechRate),
      base::BindOnce(
          [](base::WeakPtr<VoiceController> self, double rate) {
            if (self) {
              self->state_.speech_rate = rate;
            }
          },
          weak_factory_.GetWeakPtr()));
  // The language voice mode understands and speaks (a setting; else the
  // browser's own language). On settings.json's own sequence, so a change
  // the settings page writes meanwhile is never undone by this read.
  MoltSettingsFileTaskRunner()->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&ReadVoiceLanguageSetting),
      base::BindOnce(
          [](base::WeakPtr<VoiceController> self, std::string stored) {
            if (self) {
              self->SetLanguage(VoiceLanguageFor(
                  stored, g_browser_process->GetApplicationLocale()));
            }
          },
          weak_factory_.GetWeakPtr()));
  // The web agent's on-device planner, for what the grammar can't do.
  planner_ = CreateVoiceAgentPlanner();
  learning_ = std::make_unique<VoiceLearningLoop>(this);
  page_questions_ = std::make_unique<VoicePageQuestions>();
  // The end-to-end kit's log: only with its test switch.
  test_log_ = VoiceTestLog::MaybeCreate(this, IsMoltNet());
  // The rest of the browser by voice (voice_browser_actions.h).
  browser_actions_ = std::make_unique<VoiceBrowserActions>(browser, this);
}

VoiceController::~VoiceController() {
  for (Observer& observer : observers_) {
    observer.OnVoiceControllerDestroying(this);
  }
  CancelRun();
  DetachFromTab();
  HideDesktopCaption();
}

void VoiceController::OnBrowserDidClose(BrowserWindowInterface* browser) {
  delete this;
}

bool VoiceController::IsMoltNet() {
  return browser_ && tor::IsMoltNetProfile(browser_->GetProfile());
}

std::string VoiceController::PreferencesForPlanner() {
  // Null for off-the-record profiles, MoltNet's included.
  VoiceLearning* learning =
      browser_ ? VoiceLearning::Get(browser_->GetProfile()) : nullptr;
  return learning ? PreferencesForAgent(learning->preferences())
                  : std::string();
}

content::WebContents* VoiceController::ActiveContents() {
  TabStripModel* tabs = browser_ ? browser_->GetTabStripModel() : nullptr;
  return tabs ? tabs->GetActiveWebContents() : nullptr;
}

VoicePageController* VoiceController::ActivePage() {
  content::WebContents* contents = ActiveContents();
  if (!active_ || !contents) {
    return nullptr;
  }
  return VoicePageController::FromWebContents(contents);
}

bool VoiceController::Start() {
  if (active_) {
    return true;
  }
  if (!browser_ || IsMoltNet() || !VoiceModeEnabled()) {
    return false;
  }
  active_ = true;
  // Voice mode's own voice runs while voice mode is on.
  if (speech_) {
    speech_->SetActive(true);
  }
  AttachToActiveTab();
  NotifyCaption();
  return true;
}

void VoiceController::Stop() {
  if (learning_) {
    learning_->Stop();
  }
  DropDeferredUtterance();
  CancelRun();
  reader_->Clear();
  page_questions_->Clear();
  stop_when_quiet_ = false;
  refresh_numbers_timer_.Stop();
  DetachFromTab();
  active_ = false;
  if (speech_) {
    speech_->SetActive(false);
  }
  // The user's preferences stay; the conversation doesn't.
  ConversationState fresh;
  fresh.speech_rate = state_.speech_rate;
  fresh.verbosity = state_.verbosity;
  const bool had_numbers = state_.numbers_shown;
  state_ = std::move(fresh);
  heard_.clear();
  status_.clear();
  if (had_numbers) {
    for (Observer& observer : observers_) {
      observer.OnVoiceNumbers(false);
    }
  }
  NotifyCaption();
}

void VoiceController::StopActivity() {
  if (learning_) {
    learning_->Stop();
  }
  CancelRun();
  SetStatus(Localized(language_, "Stopped"));
}

void VoiceController::StopSpeaking() {
  if (speech_) {
    speech_->Stop();
  }
}

bool VoiceController::OthersSpeaking() const {
  return speech_ && speech_->OthersSpeaking();
}

bool VoiceController::SpeechInEchoReference() const {
  return speech_ && speech_->InEchoReference();
}

void VoiceController::SetLanguage(Language language) {
  language_ = language;
  language_known_ = true;
  if (speech_) {
    speech_->SetLanguage(language, g_browser_process->GetApplicationLocale());
  }
  if (reader_) {
    reader_->set_language(language);
  }
  if (page_questions_) {
    page_questions_->set_language(language);
  }
  // A language voice mode can't listen in yet: the microphone closes, and
  // voice mode says why; typed commands go on in the language.
  if (listening_.listening && !ListeningAvailable(language)) {
    SayNotice(std::string(ListeningUnavailableNotice(language)));
    for (Observer& observer : observers_) {
      observer.OnVoiceModeRequested(false);
    }
  }
  // The listening session's wake phrases follow it.
  for (Observer& observer : observers_) {
    observer.OnVoiceLanguageChanged(language);
  }
}

// static
void VoiceController::SetLanguageForAll(Language language) {
  for (BrowserWindowInterface* window : GetAllBrowserWindowInterfaces()) {
    if (VoiceController* controller = FromBrowser(window)) {
      controller->SetLanguage(language);
    }
  }
}

void VoiceController::SayNotice(const std::string& text) {
  const std::string notice = SpeechSafeText(text, kMaxNoticeChars);
  if (notice.empty() || !speech_) {
    return;
  }
  for (Observer& observer : observers_) {
    observer.OnVoiceSpeech(notice);
  }
  speech_->Speak(notice, state_.speech_rate, /*interrupt=*/true);
  SetStatus(notice);
}

void VoiceController::AskWhichSite(const std::string& intro) {
  if (IsMoltNet()) {
    return;
  }
  if (busy()) {
    StopActivity();
  }
  RunTurn(PlanSiteQuestion(intro, Environment(), state_));
}

void VoiceController::SetListening(ListeningCaption caption) {
  if (caption == listening_) {
    return;
  }
  listening_ = std::move(caption);
  NotifyCaption();
}

void VoiceController::NoteMicrophoneLevels(float peak,
                                           int64_t samples,
                                           int64_t dropped,
                                           std::string_view echo) {
  if (test_log_) {
    test_log_->OnMicrophone(peak, samples, dropped, echo);
  }
}

void VoiceController::NoteDroppedUtterance(const std::string& text,
                                           std::string_view reason) {
  if (test_log_) {
    test_log_->OnDropped(text, reason, state_);
  }
}

void VoiceController::NoteHelperEvent(std::string_view event,
                                      std::optional<int64_t> lag_ms,
                                      std::string_view note) {
  if (test_log_) {
    test_log_->OnHelper(event, lag_ms.value_or(-1), note);
  }
}

void VoiceController::NoteEarcon(std::string_view kind) {
  if (test_log_) {
    test_log_->OnEarcon(kind);
  }
}

void VoiceController::NoteDucking(bool on, int tabs) {
  if (test_log_) {
    test_log_->OnDuck(on, tabs);
  }
}

void VoiceController::SetNumbersShown(bool shown) {
  state_.numbers_shown = shown;
}

void VoiceController::CancelRun(bool keep_planner) {
  if (!keep_planner) {
    CancelPlanner();
  }
  ++run_;
  run_weak_factory_.InvalidateWeakPtrs();
  // Reading stops too, keeping its place (before the voice stops).
  reader_->Interrupt();
  // A question about the page ends, its request cancelled.
  if (page_questions_) {
    page_questions_->Cancel();
  }
  // So does what the rest of the browser was doing (a list, the AI).
  if (browser_actions_) {
    browser_actions_->Cancel();
  }
  pending_.clear();
  wait_.reset();
  quiet_timer_.Stop();
  deadline_timer_.Stop();
  autoplay_timer_.Stop();
  submitting_ = false;
  if (speech_) {
    speech_->Stop();
  }
}

void VoiceController::AttachToActiveTab() {
  content::WebContents* contents = ActiveContents();
  if (attached_ && attached_.get() == contents) {
    return;
  }
  DetachFromTab();
  if (!contents) {
    return;
  }
  VoicePageController::CreateForWebContents(contents);
  VoicePageController::FromWebContents(contents)->Start();
  attached_ = contents->GetWeakPtr();
  // What the page tries with the activation voice mode's actions give it is
  // asked about, or said, here (activation_guard.h).
  ActivationGuard::SetAsker(contents, activation::Asker::kVoiceMode, this);
  // The browser's prompts and the page's dialogs, read and answered.
  if (!prompts_) {
    prompts_ = std::make_unique<VoiceBrowserPrompts>(this);
  }
  prompts_->Attach(contents);
  watcher_ = std::make_unique<TabWatcher>(this, contents);
  // The numbers and the ring follow the page; when they hide by
  // themselves, they are shown again from a new map.
  VoiceOverlay::CreateForWebContents(contents);
  VoiceOverlay::FromWebContents(contents)->SetHiddenCallback(
      base::BindRepeating(
          [](base::WeakPtr<VoiceController> self, int run,
             OverlayHidden reason) {
            if (self) {
              self->OnOverlayHidden(run, static_cast<int>(reason));
            }
          },
          weak_factory_.GetWeakPtr(), ++tab_run_));
  if (state_.numbers_shown) {
    refresh_attempts_ = 0;
    RefreshNumbers();
  }
}

void VoiceController::DetachFromTab() {
  watcher_.reset();
  refresh_numbers_timer_.Stop();
  // The tab's prompt is no longer read here.
  if (prompts_) {
    prompts_->Detach();
  }
  // "Repeat" never says its word again (voice_prompts.h).
  ForgetWordTexts(state_.prompt, state_.last_spoken);
  state_.prompt = PendingPrompt();
  if (attached_) {
    // Its question, if any, is answered "no" by the guard.
    page_request_timer_.Stop();
    page_request_question_ = 0;
    ActivationGuard::RemoveAsker(attached_.get(), this);
    if (VoiceOverlay* overlay =
            VoiceOverlay::FromWebContents(attached_.get())) {
      overlay->SetHiddenCallback(VoiceOverlay::HiddenCallback());
      overlay->HideNumbers();
      overlay->ClearCurrentItem();
    }
    if (VoicePageController* page =
            VoicePageController::FromWebContents(attached_.get())) {
      page->Stop();
    }
  }
  attached_.reset();
}

void VoiceController::OnActiveTabChanged(BrowserWindowInterface* browser) {
  ++page_id_;
  reader_->PageChanged(page_id_);
  page_questions_->PageChanged(page_id_);
  if (active_) {
    AttachToActiveTab();
  }
}

void VoiceController::OnTabGone() {
  watcher_.reset();
  attached_.reset();
  page_request_timer_.Stop();
  page_request_question_ = 0;
}

void VoiceController::SetPlannerForTesting(
    std::unique_ptr<VoicePlanner> planner) {
  CancelPlanner();
  planner_ = std::move(planner);
}

void VoiceController::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void VoiceController::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void VoiceController::SetIdleCallbackForTesting(
    base::RepeatingClosure callback) {
  idle_for_testing_ = std::move(callback);
}

bool VoiceController::busy() const {
  return deferred_.has_value() || !pending_.empty() || wait_ || submitting_ ||
         (planner_running_ && planner_question_ == 0) ||
         (page_questions_ && page_questions_->running()) ||
         (browser_actions_ && browser_actions_->busy()) ||
         (desktop_ && desktop_->busy());
}

VoiceActivity VoiceController::activity() const {
  // Speaking first, even while steps wait (DecideLoopActivity()): what the
  // browser says then is its own voice to the listening side. A reading is
  // speaking until its last chunk's end is in, between chunks too.
  switch (DecideLoopActivity(
      active_, (speech_ && speech_->speaking()) || reader_->reading(),
      deferred_.has_value() || !pending_.empty() || wait_ || submitting_,
      busy())) {
    case LoopActivity::kOff:
      return VoiceActivity::kOff;
    case LoopActivity::kListening:
      return VoiceActivity::kListening;
    case LoopActivity::kThinking:
      return VoiceActivity::kThinking;
    case LoopActivity::kSpeaking:
      return VoiceActivity::kSpeaking;
  }
  return VoiceActivity::kOff;
}

void VoiceController::NotifyCaption() {
  // An observer that changes the caption in answer (the listening session
  // sets what it shows, SetListening()) calls back in here, and observer
  // lists don't take a second round inside the first (Chromium's default
  // policy): it waits for the round under way, then gets one of its own.
  if (notifying_caption_) {
    caption_again_ = true;
    return;
  }
  base::WeakPtr<VoiceController> self = weak_factory_.GetWeakPtr();
  int rounds = 0;
  do {
    caption_again_ = false;
    notifying_caption_ = true;
    NotifyCaptionOnce();
    if (!self) {
      return;
    }
    notifying_caption_ = false;
  } while (caption_again_ && ++rounds < kMaxCaptionRounds);
  caption_again_ = false;
}

void VoiceController::NotifyCaptionOnce() {
  const VoiceActivity now = activity();
  if (test_log_) {
    test_log_->OnLoop(now, listening_.listening, listening_.waiting, state_);
  }
  for (Observer& observer : observers_) {
    observer.OnVoiceCaption(now, heard_, status_);
  }
  if (!browser_) {
    return;
  }
  // The caption bar: up for as long as voice mode is on.
  if (!active_) {
    VoiceOverlay::HideCaptionForWindow(browser_);
    HideDesktopCaption();
    return;
  }
  VoiceState state = VoiceState::kListening;
  switch (now) {
    case VoiceActivity::kThinking:
      state = VoiceState::kThinking;
      break;
    case VoiceActivity::kSpeaking:
      state = VoiceState::kSpeaking;
      break;
    case VoiceActivity::kOff:
    case VoiceActivity::kListening:
      if (!listening_.listening && !listening_.problem.empty()) {
        // It can't listen: off, and why.
        state = VoiceState::kOff;
      } else if (listening_.waiting || listening_.starting) {
        state = VoiceState::kWaiting;
      } else {
        state = VoiceState::kListening;
      }
      break;
  }
  const std::string& heard =
      listening_.heard_live.empty() ? heard_ : listening_.heard_live;
  std::string status =
      now == VoiceActivity::kListening && !listening_.problem.empty()
          ? listening_.problem
          : status_;
  if (now == VoiceActivity::kSpeaking && !listening_.speaking_hint.empty()) {
    // First, so the caption's cap keeps it.
    status = status.empty() ? listening_.speaking_hint
                            : listening_.speaking_hint + " " + status;
  }
  // The voice gesture's word, while it may be shown (never as text
  // elsewhere).
  VoiceOverlay::SetCaptionForWindow(
      browser_, state, heard, status,
      prompts_ ? prompts_->ShownWord() : std::string());
  // With another app in front, the window's bar is behind it: the same
  // caption, without the word, floats over that app (OtherAppInFront() is
  // a cheap question to the system, not a reading of the app).
  desktop::DesktopCaptionUi* floating = desktop::DesktopCaptionUi::Get();
  if (floating && desktop_ && desktop_->OtherAppInFront()) {
    g_desktop_caption_owner = this;
    floating->Show(state, heard, status);
  } else {
    HideDesktopCaption();
  }
}

void VoiceController::HideDesktopCaption() {
  if (g_desktop_caption_owner != this) {
    return;
  }
  g_desktop_caption_owner = nullptr;
  if (desktop::DesktopCaptionUi* floating = desktop::DesktopCaptionUi::Get()) {
    floating->Hide();
  }
}

void VoiceController::SetStatus(std::string status) {
  status_ = std::move(status);
  NotifyCaption();
}

void VoiceController::OnSpeakingChanged(bool speaking) {
  if (learning_) {
    learning_->OnSpeakingChanged(speaking);
  }
  NotifyCaption();
  MaybeStopWhenQuiet();
}

void VoiceController::MaybeStopWhenQuiet() {
  if (stop_when_quiet_ && !busy() && !(speech_ && speech_->speaking())) {
    Stop();
  }
}

// ---- The overlay ------------------------------------------------------------

void VoiceController::ShowNumbersOnPage(bool shown) {
  content::WebContents* contents = active_ ? ActiveContents() : nullptr;
  if (!contents) {
    return;
  }
  VoiceOverlay::CreateForWebContents(contents);
  VoiceOverlay* overlay = VoiceOverlay::FromWebContents(contents);
  if (shown) {
    overlay->ShowNumbers(CurrentMap());
  } else {
    overlay->HideNumbers();
  }
}

void VoiceController::SetCurrentItemOnPage(int number) {
  content::WebContents* contents = active_ ? ActiveContents() : nullptr;
  if (!contents) {
    return;
  }
  VoiceOverlay::CreateForWebContents(contents);
  VoiceOverlay* overlay = VoiceOverlay::FromWebContents(contents);
  if (number <= 0) {
    overlay->ClearCurrentItem();
  } else {
    overlay->SetCurrentItem(CurrentMap(), number);
  }
}

bool VoiceController::NumberStillOnScreen(const VoiceCommand& command,
                                          const PageMap& map) {
  // A number in a list of tabs or headings is a position, not one shown.
  if (!state_.numbers_shown || command.kind != VoiceCommandKind::kChoose ||
      command.choice.kind != ChoiceRef::Kind::kNumber ||
      state_.list == ListContext::kTabs ||
      state_.list == ListContext::kHeadings) {
    return true;
  }
  content::WebContents* contents = active_ ? ActiveContents() : nullptr;
  VoiceOverlay* overlay =
      contents ? VoiceOverlay::FromWebContents(contents) : nullptr;
  const int number = command.choice.number;
  const PageItem* now = map.ItemByNumber(number);
  if (overlay && overlay->numbers_shown()) {
    const OverlayItem* drawn = nullptr;
    for (const OverlayItem& item : overlay->items()) {
      if (item.number == number) {
        drawn = &item;
        break;
      }
    }
    // No such number at all: the planner says so.
    if (!drawn && !now) {
      return true;
    }
    if (drawn && now && drawn->handle == now->handle) {
      return true;
    }
  }
  // The numbers on screen are gone (the page changed or navigated) or no
  // longer match the page: nothing is done with a stale number.
  heard_ = SpeechSafeText(command.heard, kMaxNoticeChars);
  ShowNumbersOnPage(true);
  SayNotice(Said(language_,
                 "The page changed, so its numbers moved. Say the number you "
                 "see now.",
                 {}));
  return false;
}

void VoiceController::OnOverlayHidden(int run_of_tab, int reason) {
  if (run_of_tab != tab_run_ || !active_ || !state_.numbers_shown) {
    return;
  }
  switch (static_cast<OverlayHidden>(reason)) {
    case OverlayHidden::kPageChanged:
      // The numbering moved: number the page again now (in this task, so
      // nothing flickers).
      ShowNumbersOnPage(true);
      return;
    case OverlayHidden::kNavigated:
      // Another page: number it once its tree has come.
      refresh_attempts_ = 0;
      refresh_numbers_timer_.Start(
          FROM_HERE, kNumbersRefreshDelay,
          base::BindOnce(&VoiceController::RefreshNumbers,
                         base::Unretained(this)));
      return;
    case OverlayHidden::kTabHidden:
      // The newly active tab gets them (AttachToActiveTab()).
      return;
  }
}

void VoiceController::RefreshNumbers() {
  if (!active_ || !state_.numbers_shown) {
    return;
  }
  VoicePageController* page = ActivePage();
  content::WebContents* contents = ActiveContents();
  const bool ready =
      page && page->HasPageTree() && contents && !contents->IsLoading();
  if (!ready && ++refresh_attempts_ < kMaxNumbersRefreshAttempts) {
    refresh_numbers_timer_.Start(
        FROM_HERE, kNumbersRefreshDelay,
        base::BindOnce(&VoiceController::RefreshNumbers,
                       base::Unretained(this)));
    return;
  }
  ShowNumbersOnPage(true);
}

// ---- Context --------------------------------------------------------------

PageMap VoiceController::CurrentMap() {
  VoicePageController* page = ActivePage();
  if (!page || !page->active()) {
    return PageMap();
  }
  return page->BuildMap();
}

VoiceEnvironment VoiceController::Environment() {
  VoiceEnvironment env;
  env.moltnet = IsMoltNet();
  env.language = language_;
  env.listening = listening_.listening;
  env.wake_heard = heard_evidence_.woke;
  env.list_choice_only = heard_evidence_.list_choice_only;
  env.page_id = page_id_;
  env.reading = reader_->StateFor(page_id_);
  env.now_ms = (base::TimeTicks::Now() - base::TimeTicks()).InMilliseconds();
  if (!browser_) {
    return env;
  }
  if (ui::BaseWindow* window = browser_->GetWindow()) {
    env.fullscreen = window->IsFullscreen();
  }
  if (TabStripModel* tabs = browser_->GetTabStripModel()) {
    const int count = tabs->count();
    for (int i = 0; i < count && env.tabs.size() < kMaxTabsListed; ++i) {
      content::WebContents* tab = tabs->GetWebContentsAt(i);
      if (!tab) {
        continue;
      }
      TabInfo info;
      info.title =
          SpeechSafeText(base::UTF16ToUTF8(tab->GetTitle()), kMaxTabTitleChars);
      info.host = std::string(tab->GetLastCommittedURL().host());
      info.web = tab->GetLastCommittedURL().SchemeIsHTTPOrHTTPS();
      info.pinned = tabs->IsTabPinned(i);
      info.grouped = tabs->GetTabGroupForTab(i).has_value();
      env.tabs.push_back(std::move(info));
    }
    env.active_tab = std::max(tabs->active_index(), 0);
  }
  content::WebContents* contents = ActiveContents();
  if (!contents) {
    env.web_page = false;
    return env;
  }
  const GURL& url = contents->GetLastCommittedURL();
  env.web_page = agent_safety::IsAllowedNavigationURL(url);
  env.host = std::string(url.host());
  env.can_go_back = contents->GetController().CanGoBack();
  env.can_go_forward = contents->GetController().CanGoForward();
  env.muted = contents->IsAudioMuted();
  env.media_playing = contents->GetCurrentlyPlayingVideoCount() > 0;
  if (content::MediaSession* session =
          content::MediaSession::GetIfExists(contents)) {
    media_session::mojom::MediaSessionInfoPtr info =
        session->GetMediaSessionInfoSync();
    if (info) {
      env.media_session =
          info->state !=
          media_session::mojom::MediaSessionInfo::SessionState::kInactive;
      env.media_playing =
          env.media_playing ||
          (env.media_session &&
           info->playback_state ==
               media_session::mojom::MediaPlaybackState::kPlaying);
    }
  }
  // What was learned (§6.8); nothing in MoltNet windows.
  if (learning_ && !env.moltnet) {
    env.learning = learning_->Environment(env.host);
  }
  // Bookmarks, windows, an open menu (voice_browser_actions.h).
  if (browser_actions_ && !env.moltnet) {
    env.browser = browser_actions_->Environment();
  }
  return env;
}

// ---- Running --------------------------------------------------------------

void VoiceController::HandleHeardUtterance(const std::string& text,
                                           bool heard_cleanly,
                                           bool woke,
                                           bool list_choice_only) {
  next_evidence_ = HeardEvidence{/*from_microphone=*/true, heard_cleanly, woke,
                                 list_choice_only};
  HandleUtterance(text);
}

void VoiceController::HandleHeardUtterance(const std::string& text,
                                           bool heard_cleanly,
                                           bool woke) {
  HandleHeardUtterance(text, heard_cleanly, woke, /*list_choice_only=*/false);
}

void VoiceController::HandleHeardUtterance(const std::string& text,
                                           bool heard_cleanly) {
  HandleHeardUtterance(text, heard_cleanly, /*woke=*/false);
}

void VoiceController::HandleUtterance(const std::string& text) {
  // Typed, unless HandleHeardUtterance() said otherwise just now.
  const HeardEvidence before = heard_evidence_;
  heard_evidence_ = std::exchange(next_evidence_, HeardEvidence());
  if (!browser_ || !VoiceModeEnabled()) {
    return;
  }
  // Over voice mode's own voice, words that choose nothing while it works
  // on something are its own words heard back: set aside before anything
  // stops, an utterance waiting for the page included
  // (SetAsideOverOwnVoice()).
  if (heard_evidence_.list_choice_only) {
    const bool working = planner_running_ ||
                         (page_questions_ && page_questions_->running()) ||
                         (browser_actions_ && browser_actions_->busy());
    if (working) {
      const std::string utterance = text.substr(0, kMaxUtteranceInputBytes);
      const VoiceCommandKind kind =
          ParseVoiceCommand(utterance,
                            ContextFor(state_, CurrentMap(), Environment()))
              .kind;
      if (SetAsideOverOwnVoice(kind, /*list_choice_only=*/true, working)) {
        NoteDroppedUtterance(utterance,
                             "over voice mode's voice, and chooses nothing");
        // What the loop works on was heard as it was.
        heard_evidence_ = before;
        return;
      }
    }
  }
  // A newer utterance replaces one still waiting for the page.
  DropDeferredUtterance();
  if (!active_ && !IsMoltNet()) {
    Start();
  }
  if (PageTreeIsComing()) {
    // Barge-in now; planning once the tree has come (OnDeferredTrees()).
    CancelRun(/*keep_planner=*/true);
    deferred_ =
        DeferredUtterance{text, heard_evidence_, base::TimeTicks::Now()};
    VoicePageController* page = ActivePage();
    // One wait a page (it takes in the frames' trees too).
    frames_waited_page_id_ = page_id_;
    deferred_trees_ = page->AddTreesUpdatedCallback(base::BindRepeating(
        &VoiceController::OnDeferredTrees, weak_factory_.GetWeakPtr()));
    deferred_timer_.Start(FROM_HERE, kMaxTreeWait,
                          base::BindOnce(&VoiceController::OnDeferredWaitOver,
                                         weak_factory_.GetWeakPtr()));
    return;
  }
  PlanAndRunUtterance(text);
}

bool VoiceController::PageTreeIsComing() {
  if (!active_) {
    return false;
  }
  VoicePageController* page = ActivePage();
  content::WebContents* contents = ActiveContents();
  if (!page || !page->active() || !contents || contents->IsCrashed()) {
    return false;
  }
  // The page's tree is here: its frames' trees (an embedded player) may
  // still be coming. Waited for once a page, so a frame that never sends
  // one can't slow every command on it.
  if (page->HasPageTree() &&
      (frames_waited_page_id_ == page_id_ || !page->FrameTreesComing())) {
    return false;
  }
  // Only a web page has a tree for voice mode to read (agent_safety.h);
  // the browser's own pages and a blank tab answer at once.
  return agent_safety::IsAllowedNavigationURL(
      contents->GetLastCommittedURL());
}

void VoiceController::OnDeferredTrees() {
  VoicePageController* page = ActivePage();
  // Past the first wait (the trees asked for again), only the page's own
  // tree is waited for: its frames have had theirs.
  if (deferred_ && page && page->HasPageTree() &&
      (deferred_->tree_asked || !page->FrameTreesComing())) {
    // After the observers that are still handling this update.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&VoiceController::RunDeferredUtterance,
                                  weak_factory_.GetWeakPtr()));
  }
}

void VoiceController::OnDeferredWaitOver() {
  if (!deferred_) {
    return;
  }
  VoicePageController* page = ActivePage();
  content::WebContents* contents = ActiveContents();
  if (!page || !page->active() || !contents || contents->IsCrashed()) {
    RunDeferredUtterance();
    return;
  }
  const base::TimeDelta waited = base::TimeTicks::Now() - deferred_->since;
  DeferredWaitFacts facts;
  facts.has_page_tree = page->HasPageTree();
  facts.tree_asked = deferred_->tree_asked;
  facts.page_wait_passed = waited >= kMaxPageTreeWait;
  switch (DecideDeferredWait(facts)) {
    case DeferredWaitDecision::kPlan:
      RunDeferredUtterance();
      return;
    case DeferredWaitDecision::kAskForTrees:
      deferred_->tree_asked = true;
      contents->ResetAccessibility();
      break;
    case DeferredWaitDecision::kKeepWaiting:
      break;
  }
  // OnDeferredTrees() plans it as soon as the page's tree comes.
  deferred_timer_.Start(FROM_HERE, kMaxPageTreeWait - waited,
                        base::BindOnce(&VoiceController::OnDeferredWaitOver,
                                       weak_factory_.GetWeakPtr()));
}

void VoiceController::RunDeferredUtterance() {
  if (!deferred_) {
    return;
  }
  DeferredUtterance utterance = std::move(*deferred_);
  DropDeferredUtterance();
  heard_evidence_ = utterance.evidence;
  PlanAndRunUtterance(utterance.text);
}

void VoiceController::DropDeferredUtterance() {
  deferred_.reset();
  deferred_trees_ = base::CallbackListSubscription();
  deferred_timer_.Stop();
}

void VoiceController::PlanAndRunUtterance(const std::string& text) {
  if (!browser_ || !VoiceModeEnabled()) {
    return;
  }
  // Once the loop has planned it, whatever it was: one that said the
  // waiting prompt's word in passing retires it (voice_browser_prompts.h).
  base::ScopedClosureRunner after_planning(base::BindOnce(
      [](base::WeakPtr<VoiceController> self, std::string heard,
         HeardEvidence evidence) {
        if (self && self->prompts_) {
          self->prompts_->OnUtteranceHeard(heard, evidence);
        }
      },
      weak_factory_.GetWeakPtr(), text.substr(0, kMaxUtteranceInputBytes),
      heard_evidence_));
  // Barge-in: what was being said and done stops (the planner's run too,
  // unless this answers its question: below).
  CancelRun(/*keep_planner=*/true);
  commits_at_utterance_ = commits_;
  // Longer than the grammar takes: it refuses it without reading it all.
  const std::string utterance = text.substr(0, kMaxUtteranceInputBytes);
  const PageMap map = CurrentMap();
  for (Observer& observer : observers_) {
    observer.OnVoicePageMapped(map);
  }
  if (test_log_) {
    // What the utterance is planned on, for the spoken test kit.
    bool selection = false;
    bool selected_text = false;
    if (VoicePageController* page = ActivePage()) {
      const PageTree tree =
          page->BuildTree(VoicePageController::kMaxReadingStringBytes);
      selection = tree.selection.valid();
      selected_text =
          selection &&
          SelectedText(tree, VoiceReader::kMaxSelectionChars, ReadingLimits())
              .has_value();
    }
    test_log_->OnMap(map, selection, selected_text, state_);
  }
  const VoiceEnvironment env = Environment();
  // As PlanUtterance() does, with the numbers on screen checked between.
  ParseContext context = ContextFor(state_, map, env);
  // Desktop control: its "Should I press Send?" waits for a yes, and its
  // numbers or grid over the app in front take a bare number (and the
  // grid "click"). The dictation commands ("new line", "delete the last
  // word", "clear", "submit") are the app's: the page's field doesn't
  // decide them, the app's focused field as last read does
  // (TextFieldFocusedInFront()), and desktop_voice.h checks it again.
  if (desktop_) {
    desktop_->HideStaleNumbers();
  }
  const bool other_app = desktop_ && desktop_->OtherAppInFront();
  if (desktop_ && desktop_->expecting_yes_no()) {
    context.expecting_yes_no = true;
  }
  if (other_app && (desktop_->numbers_shown() || desktop_->grid_shown())) {
    context.expecting_choice = true;
  }
  if (other_app) {
    context.text_field_focused = desktop_->TextFieldFocusedInFront();
  }
  VoiceCommand command = ParseVoiceCommand(utterance, context);
  if (test_log_) {
    test_log_->OnHeard(utterance, command.kind, heard_evidence_, state_);
  }
  // Learning (§6.8): corrections, and the routine that runs.
  std::optional<VoiceCommand> learned =
      learning_->BeforePlanning(utterance, std::move(command), context);
  if (!learned) {
    return;
  }
  command = std::move(*learned);
  // With another app in front, the command acts there (or brings the
  // browser back); switching and opening apps work from anywhere.
  if (desktop_ && desktop_->enabled() &&
      (other_app || desktop_->expecting_yes_no() ||
       command.kind == VoiceCommandKind::kSwitchApp ||
       command.kind == VoiceCommandKind::kOpenApp)) {
    heard_ = command.heard;
    if (desktop_->Handle(command) ==
        desktop::DesktopVoice::Outcome::kHandled) {
      NotifyCaption();
      return;
    }
  }
  // The guard's question, asked during a planner run, is answered without
  // ending the run; so is the browser's prompt (voice_browser_prompts.h).
  if (!AnswersPlannerQuestion(command, map, env) &&
      !AnswersPageRequestQuestion(command, map, env) &&
      !AnswersBrowserPrompt(command, env, state_)) {
    CancelPlanner();
  }
  if (!NumberStillOnScreen(command, map)) {
    return;
  }
  VoiceTurn turn = PlanCommand(command, map, env, state_);
  learning_->OnPlanned(command, turn, state_, map, env);
  heard_ = turn.heard;
  status_ = turn.status;
  base::WeakPtr<VoiceController> self = weak_factory_.GetWeakPtr();
  RunTurn(std::move(turn));
  // A turn that closed this window deleted this controller
  // (OnBrowserDidClose()).
  if (!self) {
    return;
  }
  // Any other command drops the guard's question: a "no" for the page.
  DropPageRequestQuestionIfGone();
}

void VoiceController::RunTurn(VoiceTurn turn) {
  // A new speech rate is kept as a setting.
  if (turn.state.speech_rate != state_.speech_rate) {
    // settings.json's one writer (common/molt_settings_file.h).
    MoltSettingsFileTaskRunner()->PostTask(
        FROM_HERE, base::BindOnce(base::IgnoreResult(&WriteVoiceSpeechRate),
                                  turn.state.speech_rate));
  }
  state_ = std::move(turn.state);
  if (!turn.status.empty()) {
    status_ = std::move(turn.status);
  }
  // The activation guard's question, asked while a page loaded, is heard to
  // its end: what follows is said after it.
  interrupt_next_speech_ = page_request_question_ == 0;
  for (VoiceStep& step : turn.steps) {
    pending_.push_back(std::move(step));
  }
  NotifyCaption();
  RunSteps();
}

void VoiceController::RunSteps() {
  base::WeakPtr<VoiceController> self = weak_factory_.GetWeakPtr();
  while (!pending_.empty()) {
    const VoiceStep step = std::move(pending_.front());
    pending_.pop_front();
    const bool go_on = RunStep(step);
    if (!self) {
      return;  // the window closed
    }
    if (!go_on) {
      if (!busy()) {
        Idle();
      }
      return;
    }
  }
  Idle();
}

void VoiceController::Idle() {
  NotifyCaption();
  if (learning_) {
    learning_->OnIdle();
  }
  base::WeakPtr<VoiceController> self = weak_factory_.GetWeakPtr();
  if (!busy() && idle_for_testing_) {
    idle_for_testing_.Run();
  }
  if (self) {
    MaybeStopWhenQuiet();
  }
}

void VoiceController::Fail(StepFailure failure) {
  pending_.clear();
  if (learning_) {
    learning_->OnStepFailed();
  }
  const std::string_view text = FailureText(failure, language_);
  if (!text.empty()) {
    interrupt_next_speech_ = true;
    Say(std::string(text));
  }
}

void VoiceController::Say(const std::string& text) {
  // What holds the waiting prompt's word ("repeat" included).
  if (const std::string* twin = WordTextTwin(state_.prompt, text)) {
    SayWordText(WordText{text, *twin});
    return;
  }
  for (Observer& observer : observers_) {
    observer.OnVoiceSpeech(text);
  }
  speech_->Speak(text, state_.speech_rate, interrupt_next_speech_);
  interrupt_next_speech_ = false;
}

GURL DefaultSearchURLFor(Profile* profile, const std::string& query) {
  TemplateURLService* service =
      profile ? TemplateURLServiceFactory::GetForProfile(profile) : nullptr;
  const TemplateURL* engine =
      service ? service->GetDefaultSearchProvider() : nullptr;
  if (engine) {
    const GURL url(engine->url_ref().ReplaceSearchTerms(
        TemplateURLRef::SearchTermsArgs(base::UTF8ToUTF16(query)),
        service->search_terms_data()));
    if (agent_safety::IsAllowedNavigationURL(url)) {
      return url;
    }
  }
  // No usable engine: the web agent's (Brave Search).
  const KnownSite* fallback = FindKnownSite("bravesearch");
  return fallback ? GURL(SiteSearchURL(*fallback, query)) : GURL();
}

GURL VoiceController::DefaultSearchURL(const std::string& query) {
  return DefaultSearchURLFor(browser_ ? browser_->GetProfile() : nullptr,
                             query);
}

GURL VoiceController::SearchURLForTesting(const std::string& query) {
  return DefaultSearchURL(query);
}

void VoiceController::Navigate(const GURL& url, bool new_tab) {
  content::WebContents* contents = ActiveContents();
  if (new_tab || !contents) {
    browser_->OpenGURL(url, WindowOpenDisposition::NEW_FOREGROUND_TAB);
    return;
  }
  // What the user asked for, as if typed in the address bar.
  content::NavigationController::LoadURLParams params(url);
  params.transition_type = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_FROM_ADDRESS_BAR);
  contents->GetController().LoadURLWithParams(params);
}

bool VoiceController::RunStep(const VoiceStep& step) {
  content::WebContents* contents = ActiveContents();
  VoicePageController* page = ActivePage();
  // A page action without the page: voice mode is off in this tab.
  auto page_result = [&](ActionResult result) {
    if (std::optional<StepFailure> failure = FailureFor(result)) {
      Fail(*failure);
      return false;
    }
    return true;
  };

  switch (step.kind) {
    case VoiceStepKind::kSpeak:
      Say(step.text);
      return true;

    case VoiceStepKind::kNavigate:
    case VoiceStepKind::kSearchWeb: {
      const GURL url = step.kind == VoiceStepKind::kNavigate
                           ? GURL(step.url)
                           : DefaultSearchURL(step.text);
      // Only http(s), as for every agent (agent_safety.h).
      if (!agent_safety::IsAllowedNavigationURL(url)) {
        Fail(StepFailure::kBlockedURL);
        return false;
      }
      Navigate(url, step.new_tab);
      return true;
    }

    case VoiceStepKind::kNewTab:
      if (!chrome::ExecuteCommand(browser_, IDC_NEW_TAB)) {
        Fail(StepFailure::kUnavailable);
        return false;
      }
      return true;

    case VoiceStepKind::kSetText:
      return page_result(page ? page->SetText(step.target, step.text)
                              : ActionResult::kNotActive);

    case VoiceStepKind::kSubmit: {
      if (!page) {
        Fail(StepFailure::kNotActive);
        return false;
      }
      submitting_ = true;
      page->Submit(step.target,
                   base::BindOnce(
                       [](base::WeakPtr<VoiceController> self, int run,
                          ActionResult result) {
                         if (self) {
                           self->OnSubmitted(run, static_cast<int>(result));
                         }
                       },
                       run_weak_factory_.GetWeakPtr(), run_));
      return false;
    }

    case VoiceStepKind::kPress:
      // A press for full screen or to play lets the page go full screen
      // (activation_policy.h).
      return page_result(page ? page->Press(step.target, step.intent)
                              : ActionResult::kNotActive);
    case VoiceStepKind::kPlayMedia:
      return page_result(page ? page->PlayMedia(step.target)
                              : ActionResult::kNotActive);
    case VoiceStepKind::kSelectOption:
      // The option by its name, as the map read it (PageItem::options).
      return page_result(page ? page->SelectOption(step.target, step.text)
                              : ActionResult::kNotActive);
    case VoiceStepKind::kFocus:
      return page_result(page ? page->Focus(step.target)
                              : ActionResult::kNotActive);
    case VoiceStepKind::kScrollIntoView:
      return page_result(page ? page->ScrollIntoView(step.target)
                              : ActionResult::kNotActive);
    case VoiceStepKind::kIncrement:
    case VoiceStepKind::kDecrement:
      for (int i = 0; i < std::max(step.count, 1); ++i) {
        const ActionResult result =
            !page ? ActionResult::kNotActive
            : step.kind == VoiceStepKind::kIncrement
                ? page->Increment(step.target)
                : page->Decrement(step.target);
        if (!page_result(result)) {
          return false;
        }
      }
      return true;
    case VoiceStepKind::kScrollPage:
      for (int i = 0; i < std::max(step.count, 1); ++i) {
        if (!page_result(page ? page->ScrollPage(ScrollActionFor(step.scroll))
                              : ActionResult::kNotActive)) {
          return false;
        }
        if (step.scroll == PageScroll::kTop ||
            step.scroll == PageScroll::kBottom) {
          break;
        }
      }
      return true;

    case VoiceStepKind::kBrowserCommand: {
      // "Go back" skips the entries a page added with an action's sticky
      // activation (activation_guard.h).
      if (step.command == BrowserCommand::kBack && contents) {
        const int offset = ActivationGuard::VoiceBackOffset(contents);
        if (offset < -1 && contents->GetController().CanGoToOffset(offset)) {
          contents->GetController().GoToOffset(offset);
          return true;
        }
      }
      const std::optional<int> id = CommandId(step.command);
      if (!id || !chrome::ExecuteCommand(browser_, *id)) {
        Fail(StepFailure::kUnavailable);
        return false;
      }
      return true;
    }

    case VoiceStepKind::kMedia: {
      switch (step.media) {
        case MediaCommand::kPause:
          return page_result(page ? page->PauseMedia()
                                  : ActionResult::kNotActive);
        case MediaCommand::kResume:
          return page_result(page ? page->ResumeMedia()
                                  : ActionResult::kNotActive);
        case MediaCommand::kSeek:
        case MediaCommand::kSeekToStart:
        case MediaCommand::kNextTrack:
        case MediaCommand::kPreviousTrack:
          break;
      }
      content::MediaSession* session =
          contents && active_ ? content::MediaSession::GetIfExists(contents)
                              : nullptr;
      if (!session) {
        Fail(StepFailure::kNoMediaSession);
        return false;
      }
      switch (step.media) {
        case MediaCommand::kSeek:
          if (step.seconds != 0) {
            session->Seek(base::Seconds(step.seconds));
          }
          break;
        case MediaCommand::kSeekToStart:
          session->SeekTo(base::TimeDelta());
          break;
        case MediaCommand::kNextTrack:
          session->NextTrack();
          break;
        case MediaCommand::kPreviousTrack:
          session->PreviousTrack();
          break;
        case MediaCommand::kPause:
        case MediaCommand::kResume:
          break;
      }
      return true;
    }

    case VoiceStepKind::kMute:
      if (!contents) {
        Fail(StepFailure::kNoTab);
        return false;
      }
      SetTabAudioMuted(contents, step.flag, TabMutedReason::kAudioIndicator,
                       std::string());
      return true;

    case VoiceStepKind::kSelectTab:
    case VoiceStepKind::kCloseTab: {
      TabStripModel* tabs = browser_->GetTabStripModel();
      if (step.kind == VoiceStepKind::kCloseTab && step.index < 0) {
        if (!chrome::ExecuteCommand(browser_, IDC_CLOSE_TAB)) {
          Fail(StepFailure::kNoTab);
          return false;
        }
        // "Undo" reopens this very tab (voice_browser_actions.h).
        browser_actions_->NoteTabClosed();
        return true;
      }
      if (!tabs || step.index < 0 || step.index >= tabs->count()) {
        Fail(StepFailure::kNoTab);
        return false;
      }
      if (step.kind == VoiceStepKind::kSelectTab) {
        tabs->ActivateTabAt(
            step.index, TabStripUserGestureDetails(
                            TabStripUserGestureDetails::GestureType::kOther));
      } else {
        tabs->CloseWebContentsAt(
            step.index, TabCloseTypes::CLOSE_USER_GESTURE |
                            TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB);
        browser_actions_->NoteTabClosed();
      }
      return true;
    }

    case VoiceStepKind::kShowNumbers:
      ShowNumbersOnPage(step.flag);
      for (Observer& observer : observers_) {
        observer.OnVoiceNumbers(step.flag);
      }
      return true;

    case VoiceStepKind::kSetCurrentItem:
      SetCurrentItemOnPage(step.index);
      for (Observer& observer : observers_) {
        observer.OnVoiceCurrentItem(step.index);
      }
      return true;

    case VoiceStepKind::kSetVoiceMode:
      // Off: the microphone closes now (the listening side); voice mode
      // itself once it has said so.
      stop_when_quiet_ = !step.flag;
      for (Observer& observer : observers_) {
        observer.OnVoiceModeRequested(step.flag);
      }
      return true;

    case VoiceStepKind::kWaitForPage:
      BeginWait(step);
      return false;

    case VoiceStepKind::kToPlanner: {
      if (!planner_) {
        Say(step.preface);
        return true;
      }
      CancelPlanner();
      planner_running_ = true;
      planner_question_ = 0;
      // What the user said is the run's goal; the planner works in the
      // active tab, on the page this map is of.
      planner_->SetPreferences(PreferencesForPlanner());
      planner_->Start(contents, step.text, CurrentMap(), this);
      RestartPlannerStillWorking();
      return true;
    }

    case VoiceStepKind::kRead:
      // The reader says what it reads and does (voice_reader.h).
      reader_->Run(step.read, step.text, page_id_, state_.speech_rate);
      return true;

    case VoiceStepKind::kPageRequestAnswer:
      // Only the guard's question pending now, on the tab it was about.
      if (page_request_question_ != 0 &&
          step.index == page_request_question_) {
        AnswerPageRequest(step.flag);
      }
      return true;

    case VoiceStepKind::kLearning:
      learning_->RunStep(step);
      return true;

    case VoiceStepKind::kPromptAnswer:
      // The browser's prompt: the word is checked with how the utterance
      // was heard, once.
      if (prompts_) {
        prompts_->Answer(step, std::exchange(heard_evidence_, HeardEvidence()));
      }
      return true;

    case VoiceStepKind::kPlannerAnswer:
      // Only the question pending now; an older one's answer is dropped.
      if (planner_ && planner_running_ && planner_question_ != 0 &&
          step.index == planner_question_) {
        planner_question_ = 0;
        planner_question_timer_.Stop();
        planner_->Answer(step.index, step.flag);
        RestartPlannerStillWorking();
      }
      return true;

    case VoiceStepKind::kAskPage:
      // The steps go on (there are none after it); the answer comes later.
      AskAboutPage(step);
      return true;

    case VoiceStepKind::kBrowserAction: {
      // The rest of the browser (voice_browser_actions.h): done now, or it
      // says when (BrowserActionDone(), BrowserItemsReady()).
      const VoiceBrowserActions::Result result =
          browser_actions_->Run(step, run_);
      switch (result.outcome) {
        case VoiceBrowserActions::Outcome::kDone:
          return true;
        case VoiceBrowserActions::Outcome::kPending:
          return false;
        case VoiceBrowserActions::Outcome::kFailed:
          Fail(result.failure);
          return false;
      }
      return true;
    }
  }
  return true;
}

// ---- The rest of the browser ----------------------------------------------

void VoiceController::BrowserActionSays(const std::string& text) {
  if (!active_ || text.empty()) {
    return;
  }
  Say(text);
  SetStatus(text);
  // "Repeat" says it again.
  state_.last_spoken = {text};
}

// ---- Desktop control ----------------------------------------------------------

void VoiceController::SetDesktopControl(bool on) {
  if (!on && !desktop_) {
    return;
  }
  if (!desktop_) {
    std::unique_ptr<desktop::DesktopBackend> backend =
        desktop::DesktopBackend::Create();
    if (!backend) {
      return;
    }
    desktop_ = std::make_unique<desktop::DesktopVoice>(this, std::move(backend));
  }
  desktop_->SetEnabled(on);
  if (!on) {
    // The caption over other apps goes with it.
    HideDesktopCaption();
  }
}

void VoiceController::SetDesktopBackendForTesting(
    std::unique_ptr<desktop::DesktopBackend> backend) {
  desktop_ = std::make_unique<desktop::DesktopVoice>(this, std::move(backend));
  desktop_->SetEnabled(true);
}

void VoiceController::DesktopSay(const std::string& text) {
  BrowserActionSays(text);
}

void VoiceController::DesktopRead(const std::string& text) {
  // Another app's text: read as page text, never a command.
  BrowserActionReads(text);
}

void VoiceController::DesktopShowBrowser() {
  if (browser_) {
    if (ui::BaseWindow* window = browser_->GetWindow()) {
      window->Activate();
    }
  }
}

void VoiceController::DesktopRunInBrowser(const VoiceCommand& command) {
  if (!browser_ || !VoiceModeEnabled()) {
    return;
  }
  DesktopShowBrowser();
  const PageMap map = CurrentMap();
  const VoiceEnvironment env = Environment();
  VoiceTurn turn = PlanCommand(command, map, env, state_);
  heard_ = turn.heard;
  status_ = turn.status;
  RunTurn(std::move(turn));
}

Language VoiceController::DesktopLanguage() const {
  return language_;
}

void VoiceController::BrowserActionReads(const std::string& text) {
  if (!active_ || text.empty()) {
    return;
  }
  // Model output: read as page text is, a chunk at a time, each said to the
  // observers (the listening session) as it starts; never a command.
  reader_->ReadText(text, page_id_, state_.speech_rate);
  state_.last_spoken = {text};
}

void VoiceController::BrowserActionDone(int run) {
  if (run != run_) {
    return;
  }
  // The steps go on from a task, as after a submit.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&VoiceController::RunSteps,
                                run_weak_factory_.GetWeakPtr()));
}

void VoiceController::BrowserActionFailed(int run, StepFailure failure) {
  if (run != run_) {
    return;
  }
  // The steps after it are dropped, as when it fails at once; voice mode
  // goes idle from a task.
  Fail(failure);
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&VoiceController::RunSteps,
                                run_weak_factory_.GetWeakPtr()));
}

void VoiceController::BrowserItemsReady(int run,
                                        const VoiceStep& asked,
                                        std::vector<BrowserItem> items) {
  if (run != run_) {
    return;
  }
  VoiceTurn turn =
      PlanBrowserItems(asked, std::move(items), Environment(), state_);
  if (!turn.status.empty()) {
    status_ = turn.status;
  }
  RunTurn(std::move(turn));
}

content::WebContents* VoiceController::BrowserActionContents() {
  return ActiveContents();
}

VoicePageController* VoiceController::BrowserActionPage() {
  return ActivePage();
}

Language VoiceController::BrowserActionLanguage() {
  return language_;
}

// ---- Questions about the page -----------------------------------------------

void VoiceController::AskAboutPage(const VoiceStep& step) {
  // Voice mode is off in MoltNet windows: no step gets here, and nothing of
  // a MoltNet page ever reaches the model.
  if (IsMoltNet() || step.index < 0 ||
      step.index > static_cast<int>(PageQuestionKind::kVideo)) {
    return;
  }
  // The page's text as reading takes it (the reader's host checks it is an
  // http(s) page of the active tab).
  const PageTree tree = reader_host_->Tree();
  page_questions_->Ask(
      static_cast<PageQuestionKind>(step.index), step.text, page_id_, tree,
      reader_host_->Skill(),
      base::BindRepeating(&VoiceController::OnPageQuestionProgress,
                          run_weak_factory_.GetWeakPtr()),
      base::BindOnce(
          [](base::WeakPtr<VoiceController> self, int64_t page_id,
             VoicePageQuestions::Outcome outcome) {
            if (self) {
              self->OnPageAnswer(page_id, std::move(outcome.text),
                                 outcome.from_page);
            }
          },
          run_weak_factory_.GetWeakPtr(), page_id_));
}

void VoiceController::OnPageQuestionProgress(const std::string& text) {
  if (!active_ || !speech_) {
    return;
  }
  // The browser's words (voice_page_questions.h), in the window's language.
  const std::string said = Localized(language_, text);
  Say(said);
  SetStatus(said);
}

void VoiceController::OnPageAnswer(int64_t page_id,
                                   std::string text,
                                   bool from_page) {
  // An answer about another page than the one shown is dropped.
  if (active_ && speech_ && !text.empty() &&
      (!from_page || page_id == page_id_)) {
    if (from_page) {
      // Page-derived: read as page text is, a chunk at a time, each said
      // to the observers (the listening session) as it starts; never a
      // command.
      reader_->ReadText(text, page_id_, state_.speech_rate);
    } else {
      // The browser's own words (a constant sentence of
      // voice_page_questions.h, or one in the question's language).
      text = Localized(language_, text);
      Say(text);
      SetStatus(text);
    }
    // "Repeat" says it again.
    state_.last_spoken = {std::move(text)};
  }
  if (!busy()) {
    Idle();
  }
}

// ---- The activation guard ---------------------------------------------------

bool VoiceController::AskAboutPageRequest(
    int id,
    const activation::Question& question) {
  if (!active_ || !speech_ || IsMoltNet() || id <= 0) {
    return false;
  }
  // A question of the loop's own (a purchase, the planner's) keeps its
  // place: the page's request is refused instead.
  const VoiceEnvironment env = Environment();
  if (state_.confirming && env.now_ms < state_.confirm_expires_ms &&
      state_.confirm_page_id == env.page_id) {
    return false;
  }
  // The guard's words (activation_policy.h, in English) in the window's
  // language.
  VoiceTurn turn = PlanPageRequestQuestion(
      id, Relocalized(language_, question.said),
      Relocalized(language_, question.verb), env, state_);
  if (PageRequestQuestionHeld(turn.state) != id) {
    return false;
  }
  page_request_question_ = id;
  page_request_tab_ = attached_;
  page_request_timer_.Start(
      FROM_HERE, base::Milliseconds(kConfirmationTimeoutMs),
      base::BindOnce(&VoiceController::OnPageRequestTimeout,
                     base::Unretained(this)));
  state_ = std::move(turn.state);
  if (!turn.status.empty()) {
    status_ = std::move(turn.status);
  }
  // Said after what is being said now; not through the steps, which may be
  // waiting for a page.
  interrupt_next_speech_ = false;
  for (const VoiceStep& step : turn.steps) {
    if (step.kind == VoiceStepKind::kSpeak) {
      Say(step.text);
    }
  }
  NotifyCaption();
  return true;
}

void VoiceController::TellAboutPageRequest(const std::string& text) {
  if (!active_ || !speech_) {
    return;
  }
  // The guard's notice, or the browser's prompts' words, in the window's
  // language (made in English where the language wasn't known).
  const std::string said =
      SpeechSafeText(Relocalized(language_, text), kMaxNoticeChars);
  if (said.empty()) {
    return;
  }
  for (Observer& observer : observers_) {
    observer.OnVoiceSpeech(said);
  }
  speech_->Speak(said, state_.speech_rate, /*interrupt=*/false);
  SetStatus(said);
}

void VoiceController::PageRequestQuestionWithdrawn(int id) {
  if (id == 0 || id != page_request_question_) {
    return;
  }
  page_request_timer_.Stop();
  page_request_question_ = 0;
  if (PageRequestQuestionHeld(state_) == id) {
    state_.confirming = false;
    state_.confirm_steps.clear();
    state_.confirm_what.clear();
  }
}

bool VoiceController::AnswersPageRequestQuestion(
    const VoiceCommand& command,
    const PageMap& map,
    const VoiceEnvironment& env) const {
  return page_request_question_ != 0 &&
         (command.kind == VoiceCommandKind::kYes ||
          command.kind == VoiceCommandKind::kNo) &&
         ContextFor(state_, map, env).expecting_yes_no &&
         PageRequestQuestionHeld(state_) == page_request_question_;
}

void VoiceController::AnswerPageRequest(bool allow) {
  const int id = page_request_question_;
  page_request_question_ = 0;
  page_request_timer_.Stop();
  content::WebContents* tab = page_request_tab_.get();
  ActivationGuard* guard = tab ? ActivationGuard::FromWebContents(tab) : nullptr;
  if (guard && id != 0) {
    guard->Answer(id, allow);
  }
}

void VoiceController::OnPageRequestTimeout() {
  if (page_request_question_ == 0) {
    return;
  }
  if (PageRequestQuestionHeld(state_) == page_request_question_) {
    state_.confirming = false;
    state_.confirm_steps.clear();
    state_.confirm_what.clear();
  }
  AnswerPageRequest(false);
}

void VoiceController::DropPageRequestQuestionIfGone() {
  if (page_request_question_ != 0 &&
      PageRequestQuestionHeld(state_) != page_request_question_) {
    AnswerPageRequest(false);
  }
}

// ---- The browser's prompts --------------------------------------------------

bool VoiceController::ConfirmDraftSitesByVoice(
    const std::string& workflow_id,
    const std::vector<std::string>& sites,
    base::OnceCallback<void(bool)> done) {
  return prompts_ &&
         prompts_->ConfirmDraftSites(workflow_id, sites, std::move(done));
}

bool VoiceController::TakesPromptsByVoice() const {
  return prompts_ && prompts_->TakesPromptsByVoice();
}

bool VoiceController::ListensForPrompts() {
  // The microphone, not only typed text: the user may not see the prompt,
  // and the confirmation word comes only from the listening session.
  return active_ && speech_ && listening_.listening && !listening_.starting &&
         !IsMoltNet();
}

Language VoiceController::VoiceLanguage() {
  return language_;
}

bool VoiceController::ReadBrowserPrompt(int id,
                                        const BrowserPrompt& prompt,
                                        const std::string& word) {
  if (!ListensForPrompts() || id <= 0) {
    return false;
  }
  const VoiceEnvironment env = Environment();
  VoiceTurn turn = PlanBrowserPrompt(id, prompt, word, env, state_);
  if (BrowserPromptHeld(turn.state, env.now_ms) != id) {
    return false;
  }
  // It takes the floor: the loop's own question is dropped, with its "no".
  if (planner_question_ != 0) {
    CancelPlanner();
  }
  state_ = std::move(turn.state);
  DropPageRequestQuestionIfGone();
  if (!turn.status.empty()) {
    status_ = std::move(turn.status);
  }
  // Said after what is being said now; not through the steps, which may be
  // waiting for a page.
  interrupt_next_speech_ = false;
  for (const VoiceStep& step : turn.steps) {
    if (step.kind == VoiceStepKind::kSpeak) {
      Say(step.text);
    }
  }
  NotifyCaption();
  return true;
}

void VoiceController::EndBrowserPrompt(int id, const std::string& said) {
  VoiceTurn turn = PlanBrowserPromptGone(id, said, Environment(), state_);
  state_ = std::move(turn.state);
  if (!active_ || !speech_) {
    return;
  }
  interrupt_next_speech_ = false;
  for (const VoiceStep& step : turn.steps) {
    if (step.kind == VoiceStepKind::kSpeak) {
      Say(step.text);
    }
  }
  NotifyCaption();
}

void VoiceController::SayAboutBrowserPrompt(const std::string& text) {
  TellAboutPageRequest(text);
}

void VoiceController::BrowserPromptWaitsLonger(int id, int64_t at_least_ms) {
  // The loop's copy of the prompt waits as long as the browser's
  // (Environment()'s clock).
  if (state_.prompt.id != id || id == 0) {
    return;
  }
  const int64_t now =
      (base::TimeTicks::Now() - base::TimeTicks()).InMilliseconds();
  state_.prompt.expires_ms = std::max(
      state_.prompt.expires_ms, now + std::max<int64_t>(0, at_least_ms));
}

void VoiceController::NotePageTextSaid() {
  // The waiting prompt takes what allows or accepts only once it is read
  // again (voice_prompts.h).
  if (state_.prompt.id != 0) {
    state_.prompt.after_page_text = true;
  }
}

// ---- The voice gesture's word ---------------------------------------------

void VoiceController::SetWordChannelSettings(bool echo_cancelled,
                                             bool say_aloud_anyway) {
  if (echo_cancelled == word_echo_cancelled_ &&
      say_aloud_anyway == say_word_aloud_) {
    return;
  }
  word_echo_cancelled_ = echo_cancelled;
  say_word_aloud_ = say_aloud_anyway;
  if (prompts_) {
    prompts_->OnWordChannelInputsChanged();
  }
}

WordChannelInputs VoiceController::WordChannelInputsNow() {
  WordChannelInputs inputs;
  inputs.echo_cancelled = word_echo_cancelled_;
  inputs.bundled_voice = speech_ && speech_->CanSpeakPrivately();
  inputs.say_aloud_anyway = say_word_aloud_;
  return inputs;
}

void VoiceController::WordChannelChanged() {
  NotifyCaption();
}

void VoiceController::SayWordText(const WordText& text) {
  if (!speech_ || text.said.empty()) {
    return;
  }
  const WordChannel channel =
      prompts_ ? prompts_->WordChannelNow() : WordChannel();
  // Observers (the agent panel's text, the listening session's memory of
  // what was said) never get the word.
  for (Observer& observer : observers_) {
    observer.OnVoiceSpeech(text.without);
  }
  if (channel.said && channel.privately) {
    speech_->SpeakPrivately(text.said, text.without, state_.speech_rate,
                            interrupt_next_speech_);
  } else if (channel.said) {
    speech_->Speak(text.said, state_.speech_rate, interrupt_next_speech_);
  } else {
    speech_->Speak(text.without, state_.speech_rate, interrupt_next_speech_);
  }
  interrupt_next_speech_ = false;
  if (channel.said && prompts_) {
    prompts_->NoteWordSaid();
  }
}

void VoiceController::SayWordAboutBrowserPrompt(const WordText& text) {
  if (!active_ || !speech_) {
    return;
  }
  const std::string said = SpeechSafeText(text.said, kMaxNoticeChars);
  const std::string without = SpeechSafeText(text.without, kMaxNoticeChars);
  if (said.empty()) {
    return;
  }
  SayWordText(WordText{said, without});
  SetStatus(without);
}

// ---- The planner ------------------------------------------------------------

bool VoiceController::AnswersPlannerQuestion(
    const VoiceCommand& command,
    const PageMap& map,
    const VoiceEnvironment& env) const {
  return planner_running_ && planner_question_ != 0 &&
         (command.kind == VoiceCommandKind::kYes ||
          command.kind == VoiceCommandKind::kNo) &&
         ContextFor(state_, map, env).expecting_yes_no &&
         PlannerQuestionHeld(state_) == planner_question_;
}

void VoiceController::CancelPlanner() {
  planner_question_timer_.Stop();
  planner_still_working_timer_.Stop();
  planner_question_ = 0;
  if (!planner_running_) {
    return;
  }
  planner_running_ = false;
  if (planner_) {
    planner_->Cancel();
  }
}

void VoiceController::PlannerSays(const std::string& text) {
  SayForPlanner(text, /*page_text=*/true);
}

void VoiceController::PlannerSaysOwnWords(const std::string& text) {
  SayForPlanner(text, /*page_text=*/false);
}

void VoiceController::SayForPlanner(const std::string& text, bool page_text) {
  if (!planner_running_ || !speech_) {
    return;
  }
  // Model output and page text: cleaned and capped, as page text is. The
  // browser's own words around them (voice_agent_speech.h) in the window's
  // language.
  const std::string said =
      SpeechSafeText(Relocalized(language_, text), kMaxPlannerSpeechChars);
  if (said.empty()) {
    return;
  }
  if (page_text) {
    NotePageTextSaid();
  }
  for (Observer& observer : observers_) {
    observer.OnVoiceSpeech(said);
  }
  // In turn: each step after the one before.
  speech_->Speak(said, state_.speech_rate, /*interrupt=*/false);
  std::vector<std::string>& last = state_.last_spoken;
  last.push_back(said);
  if (last.size() > kMaxPlannerSpeechRemembered) {
    last.erase(last.begin());
  }
  SetStatus(said);
  RestartPlannerStillWorking();
}

void VoiceController::PlannerAsks(int question, const std::string& what) {
  if (!planner_running_ || question <= 0) {
    return;
  }
  // Asked as the loop asks before pressing Buy, and answered only by a
  // "yes" or "no" heard in that context. The agent's question is made from
  // the catalog's English (voice_agent_speech.h): in the window's language.
  VoiceTurn turn = PlanPlannerQuestion(question, Relocalized(language_, what),
                                       Environment(), state_);
  if (PlannerQuestionHeld(turn.state) != question) {
    CancelPlanner();
    Idle();
    return;
  }
  planner_question_ = question;
  // The question has its own wait (kConfirmationTimeoutMs).
  planner_still_working_timer_.Stop();
  planner_question_timer_.Start(
      FROM_HERE, base::Milliseconds(kConfirmationTimeoutMs),
      base::BindOnce(&VoiceController::OnPlannerQuestionTimeout,
                     base::Unretained(this)));
  interrupt_next_speech_ = false;
  state_ = std::move(turn.state);
  if (!turn.status.empty()) {
    status_ = std::move(turn.status);
  }
  for (VoiceStep& step : turn.steps) {
    pending_.push_back(std::move(step));
  }
  NotifyCaption();
  RunSteps();
}

void VoiceController::OnPlannerQuestionTimeout() {
  if (!planner_running_ || planner_question_ == 0) {
    return;
  }
  CancelPlanner();
  Say(Localized(language_, kPlannerNoAnswer));
  Idle();
}

void VoiceController::RestartPlannerStillWorking() {
  planner_still_working_said_ = 0;
  StartPlannerStillWorking();
}

void VoiceController::StartPlannerStillWorking() {
  if (!planner_running_ || planner_question_ != 0) {
    planner_still_working_timer_.Stop();
    return;
  }
  base::TimeDelta wait = kPlannerStillWorkingAfter;
  for (int i = 0;
       i < planner_still_working_said_ && wait < kPlannerStillWorkingLongest;
       ++i) {
    wait *= 2;
  }
  planner_still_working_timer_.Start(
      FROM_HERE, std::min(wait, kPlannerStillWorkingLongest),
      base::BindOnce(&VoiceController::OnPlannerStillWorking,
                     base::Unretained(this)));
}

void VoiceController::OnPlannerStillWorking() {
  if (!planner_running_ || planner_question_ != 0 || !speech_) {
    return;
  }
  // The browser's own words: not kept for "repeat", which says the
  // planner's steps again.
  const std::string said = Localized(language_, kPlannerStillWorking);
  for (Observer& observer : observers_) {
    observer.OnVoiceSpeech(said);
  }
  speech_->Speak(said, state_.speech_rate, /*interrupt=*/false);
  ++planner_still_working_said_;
  StartPlannerStillWorking();
}

void VoiceController::PlannerFinished() {
  if (!planner_running_) {
    return;
  }
  planner_running_ = false;
  planner_question_ = 0;
  planner_question_timer_.Stop();
  planner_still_working_timer_.Stop();
  if (!busy()) {
    Idle();
  } else {
    NotifyCaption();
  }
}

void VoiceController::PlannerCarriedOut(const PlannerStep& step) {
  if (planner_running_ && learning_) {
    learning_->OnPlannerCarriedOut(step);
  }
}

void VoiceController::PlannerActed(const PlannerAction& action) {
  if (planner_running_ && test_log_) {
    test_log_->OnPlanner(action, state_);
  }
}

void VoiceController::PlannerReplayed(PlannerReplay outcome) {
  if (planner_running_ && learning_) {
    learning_->OnPlannerReplayed(outcome);
  }
}

bool VoiceController::ReplayPlannerStep(const PlannerStep& step) {
  content::WebContents* contents = ActiveContents();
  if (!planner_ || !contents) {
    return false;
  }
  CancelPlanner();
  planner_running_ = true;
  planner_question_ = 0;
  planner_->Replay(contents, step, this);
  return true;
}

void VoiceController::OnSubmitted(int run, int result) {
  if (run != run_) {
    return;
  }
  submitting_ = false;
  if (std::optional<StepFailure> failure =
          FailureFor(static_cast<ActionResult>(result))) {
    Fail(*failure);
    Idle();
    return;
  }
  // Submit() may answer before it returns: the steps go on from a task.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&VoiceController::RunSteps,
                                run_weak_factory_.GetWeakPtr()));
}

// ---- Waiting for a page ---------------------------------------------------

void VoiceController::BeginWait(const VoiceStep& step) {
  wait_ = std::make_unique<PageWait>();
  wait_->step = step;
  wait_->started = base::TimeTicks::Now();
  // The navigation may have committed already (a submit answers once the
  // page has its Enter), or be on its way.
  if (commits_ > commits_at_utterance_) {
    wait_->navigated = true;
    wait_->committed = last_commit_;
  }
  content::WebContents* contents = ActiveContents();
  wait_->navigation_started = contents && contents->IsLoading();
  deadline_timer_.Start(FROM_HERE, kMaxPageWait,
                        base::BindOnce(&VoiceController::OnWaitDeadline,
                                       run_weak_factory_.GetWeakPtr()));
  RestartQuietTimer();
  NotifyCaption();
}

void VoiceController::RestartQuietTimer() {
  if (!wait_ || wait_->autoplay) {
    return;
  }
  quiet_timer_.Start(FROM_HERE, kQuietTree,
                     base::BindOnce(&VoiceController::OnQuiet,
                                    run_weak_factory_.GetWeakPtr()));
}

void VoiceController::OnNavigationStarted() {
  if (wait_) {
    wait_->navigation_started = true;
  }
}

void VoiceController::OnNavigationCommitted() {
  // Another page: lists, fields and questions of the last one are gone
  // (same-document navigations included: the page the user sees changed).
  ++page_id_;
  reader_->PageChanged(page_id_);
  page_questions_->PageChanged(page_id_);
  ++commits_;
  last_commit_ = base::TimeTicks::Now();
  if (wait_) {
    wait_->navigated = true;
    wait_->navigation_started = false;
    wait_->committed = base::TimeTicks::Now();
  }
  RestartQuietTimer();
}

void VoiceController::OnNavigationEnded() {
  if (wait_) {
    wait_->navigation_started = false;
  }
  RestartQuietTimer();
}

void VoiceController::OnLoadingStopped() {
  RestartQuietTimer();
}

void VoiceController::OnTreeChanged() {
  if (!wait_ || wait_->autoplay) {
    return;
  }
  // A page whose tree never rests (a clock, a playing video) is read once
  // it has had a few seconds; so is a transcript panel opened over a
  // playing video, where nothing navigates.
  const base::TimeTicks now = base::TimeTicks::Now();
  if ((wait_->navigated && now - wait_->committed > kMaxSettle) ||
      (!wait_->navigated &&
       wait_->step.follow_up == FollowUpKind::kSummarizeVideo &&
       now - wait_->started > kMaxSettle)) {
    OnQuiet();
    return;
  }
  RestartQuietTimer();
}

void VoiceController::OnQuiet() {
  if (!wait_ || wait_->autoplay) {
    return;
  }
  const base::TimeTicks now = base::TimeTicks::Now();
  content::WebContents* contents = ActiveContents();
  VoicePageController* page = ActivePage();
  PageWaitFacts facts;
  // Still expecting the navigation the steps started.
  facts.navigation_expected =
      !wait_->navigated &&
      (wait_->navigation_started || now - wait_->started < kNavigationGrace);
  facts.loading = contents && contents->IsLoading();
  facts.tree_expected = page != nullptr;
  facts.has_tree = page && page->HasPageTree();
  // The tab can stop loading before the tree of the loaded page has come
  // (DecidePageWait()): the results would be read from the page part way
  // through.
  facts.tree_loaded = page && page->PageTreeLoaded();
  facts.settle_passed = wait_->navigated && now - wait_->committed > kMaxSettle;
  facts.tree_asked = wait_->tree_asked;
  switch (DecidePageWait(facts)) {
    case PageWaitDecision::kAskForTrees:
      wait_->tree_asked = true;
      if (contents) {
        contents->ResetAccessibility();
      }
      RestartQuietTimer();
      return;
    case PageWaitDecision::kKeepWaiting:
      RestartQuietTimer();
      return;
    case PageWaitDecision::kFinish:
      FinishWait();
      return;
  }
}

void VoiceController::OnWaitDeadline() {
  FinishWait();
}

void VoiceController::FinishWait() {
  if (!wait_) {
    return;
  }
  quiet_timer_.Stop();
  deadline_timer_.Stop();
  const VoiceStep step = wait_->step;
  if (step.follow_up == FollowUpKind::kPlayOpened && !wait_->autoplay) {
    // A site that plays what it opens (YouTube does) gets a moment to;
    // clicking its video then would pause it.
    content::WebContents* contents = ActiveContents();
    if (contents && contents->GetCurrentlyPlayingVideoCount() == 0 &&
        !CurrentMap().media.empty()) {
      wait_->autoplay = true;
      autoplay_timer_.Start(FROM_HERE, kAutoplayGrace,
                            base::BindOnce(&VoiceController::OnAutoplayWaitOver,
                                           run_weak_factory_.GetWeakPtr()));
      return;
    }
  }
  wait_.reset();
  PlanFollowUpNow(step);
}

void VoiceController::OnMediaStarted() {
  if (wait_ && wait_->autoplay) {
    OnAutoplayWaitOver();
  }
}

void VoiceController::OnAutoplayWaitOver() {
  autoplay_timer_.Stop();
  if (!wait_) {
    return;
  }
  const VoiceStep step = wait_->step;
  wait_.reset();
  PlanFollowUpNow(step);
}

void VoiceController::PlanFollowUpNow(const VoiceStep& step) {
  const PageMap map = CurrentMap();
  for (Observer& observer : observers_) {
    observer.OnVoicePageMapped(map);
  }
  VoiceTurn turn = PlanFollowUp(step, map, Environment(), state_);
  learning_->OnFollowUp(turn);
  RunTurn(std::move(turn));
}

}  // namespace voice
}  // namespace molt_ai
