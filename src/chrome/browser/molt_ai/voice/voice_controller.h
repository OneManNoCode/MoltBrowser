// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// Voice mode for one browser window (docs/design/TOUCHLESS_BROWSING.md §2,
// §5, §6): what the user said (typed for now; the speech service comes
// next) becomes what they meant, done on the page, with a spoken answer.
//
//   HandleUtterance("search for Bohemian Rhapsody")
//     -> the page map of the active tab (VoicePageController),
//        what the window knows (VoiceEnvironment),
//        PlanUtterance() (voice_controller_logic.h): steps and words,
//     -> the steps, in order: accessibility actions through the tab's
//        VoicePageController, browser commands, the media session, the
//        tab's mute; speech through VoiceSpeech.
//
// Navigation and submits are asynchronous: a kWaitForPage step waits until
// the navigation commits, the page stops loading (the tab, and the tree the
// browser holds, which comes apart from it: DecidePageWait()) and its
// accessibility tree has been quiet for a moment (or a deadline passes),
// then plans the follow-up ("20 results. 1: ..."). A page opened to play
// waits briefly for the site's own autoplay before it clicks the video.
//
//   - Stop: a new utterance, "stop" and StopActivity() cancel the steps
//     still to run, a wait, a pending submit, and voice mode's speech.
//   - The active tab only: voice mode holds the accessibility mode on the
//     active tab while it is on (VoicePageController::Start()), and moves
//     it when another tab becomes active.
//   - MoltNet windows: Start() refuses (§7.4), no tree is ever taken, and
//     an utterance only hears "Voice mode is off in MoltNet windows."
//   - Every URL is checked with agent_safety::IsAllowedNavigationURL()
//     before it loads; every page action names a node of the map, which the
//     page controller finds again (and refuses when the page changed).
//
// The planner fallback (voice_planner.h, TOUCHLESS_BROWSING.md §6.2): an
// utterance the grammar has no command for goes to the web agent's
// on-device planner (agents/voice_agent_planner.h), which works in the
// active tab: each planned step is said before it runs, its questions wait
// for a spoken "yes" through the loop's confirmation (30 s at most), and
// anything else the user says, "stop" included, ends its run. What it says
// is cleaned with SpeechSafeText().
//
// The activation guard (molt_ai/security/activation_guard.h,
// TOUCHLESS_BROWSING.md §7.5): voice mode is the asker on the tab it is
// attached to. What a page tries with the activation voice mode's actions
// gave it (a new window, a download, another app) is asked about through
// the loop's confirmation ("The page tried to open a new window to
// ads.example. Say yes to open it, or no to cancel."); what the guard
// refused (full screen, the clipboard, a permission prompt) is said.
//
// Reading aloud (voice_reader.h, TOUCHLESS_BROWSING.md §5.4): the loop's
// kRead steps go to the window's reader, which reads the active tab's text
// a chunk at a time through VoiceSpeech; every chunk is said to observers
// (OnVoiceSpeech) as it starts. A new utterance or "stop" stops it,
// keeping its place (VoiceEnvironment::reading). The speech rate is kept
// as a setting (voice_reading_settings.h).
//
// Questions about the page (voice_page_questions.h): a kAskPage step asks
// the on-device model about the active tab's text; the answer, page-derived,
// is read by the reader as page text is (each chunk said to observers as it
// starts), and nothing in it is ever run. A new utterance or "stop" ends
// the question; so does a page change.
//
// The browser's prompts and a page's dialogs (voice_browser_prompts.h,
// TOUCHLESS_BROWSING.md §7.3): while the window listens, permission
// prompts, alert(), confirm(), prompt(), beforeunload, dangerous downloads
// and the password bubble on the attached tab are read and answered by
// voice; allowing a permission or keeping a dangerous file takes the
// prompt's confirmation word, heard cleanly (HandleHeardUtterance()). What
// is said with the word goes out through Say(), which says it only where
// the word may be said now (voice_gesture_channel.h: through voice mode's
// own voice alone, VoiceSpeech::SpeakPrivately()) and its twin without the
// word otherwise; observers only ever get the twin, and the caption bar
// shows the word itself while it may be shown.
//
// The window owns nothing of it: the controller is created on first use
// and deletes itself when the window closes. The agent side panel's voice
// field and the window's listening (voice_session.h) listen through
// Observer.
//
// Learning (TOUCHLESS_BROWSING.md §6.8, voice_learning_loop.h): routines
// taught and run by voice, personal words and corrections, and site hints,
// joined at a few points (the environment, before planning, after a turn,
// a failed step, idle) and kLearning steps.
//
// The overlay (chrome/browser/ui/views/molt_ai/voice/voice_overlay.h,
// TOUCHLESS_BROWSING.md §5.3, §5.5, §6.6) is driven from here:
//   - the caption bar is up for as long as voice mode is on, with the state
//     (the listening side's waiting or listening, else thinking or
//     speaking), what was heard (live while it is being said) and what is
//     happening;
//   - "show numbers" and "hide numbers" show and hide the numbers on the
//     active tab, and each step that acts on or reads an item rings it
//     (kSetCurrentItem);
//   - when the numbers hide by themselves (the hidden callback), they are
//     shown again from a new map: at once when the page's numbering
//     changed, once the new page's tree has come after a navigation, and on
//     the newly active tab after a tab switch.

#ifndef CHROME_BROWSER_MOLT_AI_VOICE_VOICE_CONTROLLER_H_
#define CHROME_BROWSER_MOLT_AI_VOICE_VOICE_CONTROLLER_H_

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/molt_ai/desktop/desktop_voice.h"
#include "chrome/browser/molt_ai/security/page_request_asker.h"
#include "chrome/browser/molt_ai/voice/page_map.h"
#include "chrome/browser/molt_ai/voice/voice_browser_actions.h"
#include "chrome/browser/molt_ai/voice/voice_browser_prompts.h"
#include "chrome/browser/molt_ai/voice/voice_controller_logic.h"
#include "chrome/browser/molt_ai/voice/voice_planner.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class BrowserWindowInterface;
class GURL;

namespace content {
class WebContents;
}  // namespace content

namespace molt_ai {
namespace voice {

class VoiceLearningLoop;
class VoicePageController;
class VoicePageQuestions;
class VoiceReader;
class VoiceSpeech;
class VoiceTestLog;

// What voice mode is doing, for the caption bar (§5.1).
enum class VoiceActivity {
  kOff,
  kListening,  // on, waiting for the user
  kThinking,   // running the steps of what the user said
  kSpeaking,
};

class VoiceController : public VoicePlanner::Delegate,
                        public activation::PageRequestAsker,
                        public VoiceBrowserPrompts::Delegate,
                        public VoiceBrowserActions::Delegate,
                        public desktop::DesktopVoice::Delegate {
 public:
  DECLARE_USER_DATA(VoiceController);

  class Observer : public base::CheckedObserver {
   public:
    // The caption bar: the state, what was heard ("play the live one by
    // Queen") and what is happening ("Playing: ..."), each cleaned.
    virtual void OnVoiceCaption(VoiceActivity activity,
                                const std::string& heard,
                                const std::string& status) {}
    // What the browser says, as it starts saying it.
    virtual void OnVoiceSpeech(const std::string& text) {}
    // "Show numbers" / "hide numbers".
    virtual void OnVoiceNumbers(bool shown) {}
    // The item (its number in the page map) the browser acts on or reads;
    // 0 for none.
    virtual void OnVoiceCurrentItem(int item_number) {}
    // "Turn on voice mode" / "turn off voice mode" (after its "yes"): the
    // window's listening (voice_session.h) starts or stops.
    virtual void OnVoiceModeRequested(bool on) {}
    // The page map an utterance or a follow-up was planned on (hotwords for
    // the recognizer, voice_session.h).
    virtual void OnVoicePageMapped(const PageMap& map) {}
    // The window is closing: stop observing |controller|.
    virtual void OnVoiceControllerDestroying(VoiceController* controller) {}
    // The window's voice language changed (SetLanguage()).
    virtual void OnVoiceLanguageChanged(Language language) {}
  };

  // What the listening side (voice_session.h) shows in the caption bar.
  struct ListeningCaption {
    // The microphone is on (or starting).
    bool listening = false;
    // Only the wake phrase counts now ("Waiting"), or it is getting ready.
    bool waiting = false;
    bool starting = false;
    // What is being said, live (the recognizer's partial text).
    std::string heard_live;
    // Why it can't listen ("Microphone access is off"), shown while idle.
    std::string problem;
    // How to interrupt the browser ("say stop"), shown before what it says
    // while it speaks.
    std::string speaking_hint;

    friend bool operator==(const ListeningCaption&,
                           const ListeningCaption&) = default;
  };

  // How long a wait for a page lasts at most, how quiet its tree must be,
  // how long it waits for a navigation to start, and for a site's autoplay.
  static constexpr base::TimeDelta kMaxPageWait = base::Seconds(15);
  static constexpr base::TimeDelta kQuietTree = base::Milliseconds(500);
  static constexpr base::TimeDelta kMaxSettle = base::Seconds(4);
  static constexpr base::TimeDelta kNavigationGrace = base::Milliseconds(2500);
  static constexpr base::TimeDelta kAutoplayGrace = base::Milliseconds(1500);
  // An utterance longer than this is refused before it is parsed (the
  // grammar refuses past kMaxUtteranceBytes too).
  static constexpr size_t kMaxUtteranceInputBytes = 4096;

  // The window's controller, created on first use; null for a window that
  // isn't a normal tabbed window, or is closing.
  static VoiceController* GetOrCreateForBrowser(
      BrowserWindowInterface* browser);
  static VoiceController* FromBrowser(BrowserWindowInterface* browser);

  VoiceController(const VoiceController&) = delete;
  VoiceController& operator=(const VoiceController&) = delete;
  ~VoiceController() override;

  // Voice mode on and off for the window. Start() returns false in a
  // MoltNet window (§7.4) and while #molt-voice-mode is off. Stop() cancels
  // what runs, stops the speech and releases the page.
  bool Start();
  void Stop();
  bool active() const { return active_; }

  // One utterance, as typed or recognized. Starts voice mode when it is
  // off (except in MoltNet windows), stops whatever runs, then plans and
  // runs the new one: once the page's tree has come, when the tab is on a
  // web page whose tree hasn't yet (the first thing said turned voice mode
  // on, or the page just loaded), kMaxTreeWait at most, or kMaxPageTreeWait
  // while the page's own tree hasn't come (DecideDeferredWait()). Does
  // nothing while #molt-voice-mode is off.
  void HandleUtterance(const std::string& text);
  // One utterance the listening session heard (voice_session.h), and
  // whether it heard it cleanly enough for the voice gesture
  // (SessionActions::heard_cleanly). Only this can answer a prompt with its
  // confirmation word; typed text (HandleUtterance()) never does. |woke|:
  // the wake detector heard the wake phrase begin it
  // (SessionActions::woke). |list_choice_only|: said over voice mode's own
  // voice, it runs only as a choice from the list the browser read or
  // offered (SessionActions::list_choice_only).
  void HandleHeardUtterance(const std::string& text,
                            bool heard_cleanly,
                            bool woke,
                            bool list_choice_only);
  void HandleHeardUtterance(const std::string& text,
                            bool heard_cleanly,
                            bool woke);
  void HandleHeardUtterance(const std::string& text, bool heard_cleanly);

  // The learning workstream's "confirm these sites" seam
  // (VoiceBrowserPrompts::ConfirmDraftSites()): false when the window
  // doesn't listen.
  bool ConfirmDraftSitesByVoice(const std::string& workflow_id,
                                const std::vector<std::string>& sites,
                                base::OnceCallback<void(bool)> done);

  // Stops the speech and whatever runs, as "stop" does, staying on.
  void StopActivity();

  // Stops voice mode's speech only (barge-in: the user started to speak).
  // A page's speech is left alone (voice_speech.h).
  void StopSpeaking();

  // Whether the speech engine is speaking for someone else (a page's
  // speechSynthesis): the microphone may hear it (voice_speech.h).
  bool OthersSpeaking() const;
  // Whether voice mode speaks through its own voice now, whose audio is in
  // the echo canceller's reference (voice_speech.h).
  bool SpeechInEchoReference() const;

  // Says |text| (what the listening side has to tell: "Voice mode is on",
  // "I can't use the microphone") and shows it as the status.
  void SayNotice(const std::string& text);

  // "Which site would you like me to open?" (PlanSiteQuestion()): asked when
  // the user starts voice mode from the home page's microphone, after
  // |intro| (the greeting, when this starts voice mode; already in the
  // window's language) unless it's empty; what it was doing stops first.
  // Nothing in a MoltNet window.
  void AskWhichSite(const std::string& intro);

  // The language voice mode understands and speaks in this window
  // (voice_language.h): the setting's, read when the window's voice mode is
  // made, else the browser's own language when voice mode has it, else
  // English. SetLanguageForAll() is the setting changing.
  Language language() const { return language_; }
  void SetLanguage(Language language);
  static void SetLanguageForAll(Language language);
  // Whether language() is known yet: SetLanguage() has run (the setting is
  // read on a worker when the window's voice mode is made). Until then the
  // listening session doesn't open the microphone (voice_session.h).
  bool language_known() const { return language_known_; }
  // Tests: as before the setting was read.
  void ForgetLanguageForTesting() { language_known_ = false; }

  // The listening side's part of the caption, and whether it listens
  // (VoiceEnvironment::listening).
  void SetListening(ListeningCaption caption);

  // What the listening side knows of the voice gesture word's channel
  // (voice_gesture_channel.h): whether the microphone has an echo
  // canceller, and the setting to say the word aloud anyway.
  void SetWordChannelSettings(bool echo_cancelled, bool say_aloud_anyway);

  // "Control other apps" (voice_session_settings.h): with another app in
  // front, commands act there (desktop/desktop_voice.h). Off by default;
  // only a click in settings turns it on.
  void SetDesktopControl(bool on);
  desktop::DesktopVoice* desktop_for_testing() { return desktop_.get(); }
  // Tests: desktop control with |backend| instead of the platform's.
  void SetDesktopBackendForTesting(
      std::unique_ptr<desktop::DesktopBackend> backend);

  // The numbers overlay shows numbers without "show numbers" being said
  // (on by default in voice mode, §5.3): lists are then read, and numbers
  // chosen, as they are shown.
  void SetNumbersShown(bool shown);

  // What the microphone gave over the last few seconds, for the spoken
  // test kit's log (voice_test_log.h); nothing without the log.
  void NoteMicrophoneLevels(float peak,
                            int64_t samples,
                            int64_t dropped,
                            std::string_view echo);
  // What the listening session set aside, and why: for the test log only.
  void NoteDroppedUtterance(const std::string& text, std::string_view reason);
  // A speech helper event the listening session saw ("wake",
  // "speech_start", "speech_end"), its audio's lag behind the microphone,
  // and what became of a wake; an earcon it played. The test log only.
  void NoteHelperEvent(std::string_view event,
                       std::optional<int64_t> lag_ms,
                       std::string_view note);
  void NoteEarcon(std::string_view kind);
  // Other tabs' media lowered (|on|) or restored, in |tabs| tabs.
  void NoteDucking(bool on, int tabs);

  // The planner open-ended requests go to (§6.2, layer 3): the web agent's
  // (agents/voice_agent_planner.h) unless replaced; null, the browser says
  // it can't do that yet.
  void SetPlannerForTesting(std::unique_ptr<VoicePlanner> planner);
  // A planner run is in progress (it may be waiting for an answer).
  bool planner_running() const { return planner_running_; }
  // The browser's prompts on the attached tab (null before voice mode first
  // attaches to one), for tests.
  VoiceBrowserPrompts* browser_prompts_for_testing() { return prompts_.get(); }

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  VoiceActivity activity() const;
  const ConversationState& state() const { return state_; }
  // Steps, a wait for a page, a submit or a planner run (not while it waits
  // for the user's answer) are still running.
  bool busy() const;

  // Runs whenever the controller becomes idle (no step, wait or submit
  // left), for tests.
  void SetIdleCallbackForTesting(base::RepeatingClosure callback);
  // The default search engine's results page for |query| (the browser's
  // engine, else the web agent's).
  GURL SearchURLForTesting(const std::string& query);

 private:
  class ReaderHost;
  class TabWatcher;
  struct PageWait;
  // Learning (§6.8) runs its routines through the loop's own steps.
  friend class VoiceLearningLoop;

  explicit VoiceController(BrowserWindowInterface* browser);

  void OnBrowserDidClose(BrowserWindowInterface* browser);
  void OnActiveTabChanged(BrowserWindowInterface* browser);

  // The active tab's contents and page controller (null when there is
  // none or voice mode is off).
  content::WebContents* ActiveContents();
  VoicePageController* ActivePage();
  bool IsMoltNet();
  // The profile's saved preferences for an agent run
  // (PreferencesForAgent()); "" without (off the record, MoltNet).
  std::string PreferencesForPlanner();
  void AttachToActiveTab();
  void DetachFromTab();

  PageMap CurrentMap();
  VoiceEnvironment Environment();

  // Runs |turn|'s steps after what is queued.
  void RunTurn(VoiceTurn turn);
  void RunSteps();
  // Carries out one step; false when it continues asynchronously (the
  // steps resume from its callback) or failed (the rest are dropped).
  bool RunStep(const VoiceStep& step);
  void Fail(StepFailure failure);
  void Say(const std::string& text);
  void Navigate(const GURL& url, bool new_tab);
  GURL DefaultSearchURL(const std::string& query);
  void OnSubmitted(int run, int result);

  // Waiting for a page (kWaitForPage).
  void BeginWait(const VoiceStep& step);
  void RestartQuietTimer();
  void OnQuiet();
  void OnWaitDeadline();
  void FinishWait();
  void OnAutoplayWaitOver();
  void PlanFollowUpNow(const VoiceStep& step);

  // From the active tab (TabWatcher).
  void OnNavigationStarted();
  void OnNavigationCommitted();
  void OnNavigationEnded();
  void OnLoadingStopped();
  void OnTreeChanged();
  void OnMediaStarted();
  void OnTabGone();

  // The caption round NotifyCaption() sends.
  void NotifyCaptionOnce();
  // Hides the caption floating over other apps
  // (desktop/desktop_caption_ui.h) if this controller showed it last.
  void HideDesktopCaption();

  // The utterance's planning: the map, the grammar, the turn.
  void PlanAndRunUtterance(const std::string& text);
  // Whether the active tab is a web page whose tree hasn't come yet: an
  // utterance then waits for it (kMaxTreeWait, or kMaxPageTreeWait while
  // the page's own tree hasn't come).
  bool PageTreeIsComing();
  void OnDeferredTrees();
  // The deferred utterance's wait is over: it is planned, or waits on for
  // the page's own tree (DecideDeferredWait()).
  void OnDeferredWaitOver();
  void RunDeferredUtterance();
  void DropDeferredUtterance();

  void OnSpeakingChanged(bool speaking);

  // The overlay (voice_overlay.h).
  void ShowNumbersOnPage(bool shown);
  void SetCurrentItemOnPage(int number);
  // "Number 5" while numbers are on screen names the item the user sees
  // as 5. |map| was made just now; a page that renumbered since the
  // overlay drew (a frame changed, within its follow interval) would make
  // it name another item. False, having said so and drawn the new numbers,
  // when the item drawn as |command|'s number isn't that number in |map|.
  bool NumberStillOnScreen(const VoiceCommand& command, const PageMap& map);
  void OnOverlayHidden(int run_of_tab, int reason);
  void RefreshNumbers();
  // Voice mode turned itself off ("turn off voice mode"): once it has said
  // so.
  void MaybeStopWhenQuiet();
  // Cancels the steps still to run, a wait, a submit and the speech, and
  // the planner's run unless |keep_planner|.
  void CancelRun(bool keep_planner = false);

  // activation::PageRequestAsker (the tab's ActivationGuard asks):
  bool AskAboutPageRequest(int id,
                           const activation::Question& question) override;
  void TellAboutPageRequest(const std::string& text) override;
  void PageRequestQuestionWithdrawn(int id) override;
  // Whether |command| answers the activation guard's pending question.
  bool AnswersPageRequestQuestion(const VoiceCommand& command,
                                  const PageMap& map,
                                  const VoiceEnvironment& env) const;
  // Tells the guard |allow| for its question, which no longer waits here.
  void AnswerPageRequest(bool allow);
  // The question went unanswered, or another command dropped it.
  void OnPageRequestTimeout();
  void DropPageRequestQuestionIfGone();

  // activation::PageRequestAsker:
  bool TakesPromptsByVoice() const override;

  // VoiceBrowserPrompts::Delegate:
  bool ListensForPrompts() override;
  Language VoiceLanguage() override;
  bool ReadBrowserPrompt(int id,
                         const BrowserPrompt& prompt,
                         const std::string& word) override;
  void EndBrowserPrompt(int id, const std::string& said) override;
  // Page-derived speech (a reading's chunk, an answer about the page, the
  // planner's words) starts being said (PendingPrompt::after_page_text).
  void NotePageTextSaid();
  // The planner's |text|, said in turn; |page_text|: it may hold page text
  // or model output (NotePageTextSaid()).
  void SayForPlanner(const std::string& text, bool page_text);
  void SayAboutBrowserPrompt(const std::string& text) override;
  void SayWordAboutBrowserPrompt(const WordText& text) override;
  WordChannelInputs WordChannelInputsNow() override;
  void WordChannelChanged() override;
  void BrowserPromptWaitsLonger(int id, int64_t at_least_ms) override;

  // Says what holds the waiting prompt's word: |text|.said where the word
  // may be said now, else its twin; observers get the twin.
  void SayWordText(const WordText& text);

  // VoicePlanner::Delegate:
  void PlannerSays(const std::string& text) override;
  void PlannerSaysOwnWords(const std::string& text) override;
  void PlannerAsks(int question, const std::string& what) override;
  void PlannerFinished() override;
  // Routines (planner-routines): the steps the planner carried out go to
  // "this", and a routine's replayed step reports how it went.
  void PlannerCarriedOut(const PlannerStep& step) override;
  void PlannerActed(const PlannerAction& action) override;
  void PlannerReplayed(PlannerReplay outcome) override;
  // A routine's step the planner carried out before, replayed by the
  // planner in the active tab (voice_learning_loop.h). False when there is
  // no planner or no tab.
  bool ReplayPlannerStep(const PlannerStep& step);
  // Ends the planner's run, if one is in progress.
  void CancelPlanner();
  // The planner's question went unanswered.
  void OnPlannerQuestionTimeout();
  // The planner's run goes on with nothing said for a while: "Still working
  // on it." (as an AI answer says), so a long run is never just silence.
  void RestartPlannerStillWorking();
  void StartPlannerStillWorking();
  void OnPlannerStillWorking();
  // Whether |command| answers the planner's pending question (a yes or no
  // the loop takes as the answer).
  bool AnswersPlannerQuestion(const VoiceCommand& command,
                              const PageMap& map,
                              const VoiceEnvironment& env) const;

  // VoiceBrowserActions::Delegate (the rest of the browser,
  // voice_browser_actions.h):
  void BrowserActionSays(const std::string& text) override;
  void BrowserActionReads(const std::string& text) override;

  // desktop::DesktopVoice::Delegate:
  void DesktopSay(const std::string& text) override;
  void DesktopRead(const std::string& text) override;
  void DesktopShowBrowser() override;
  void DesktopRunInBrowser(const VoiceCommand& command) override;
  Language DesktopLanguage() const override;
  void BrowserActionDone(int run) override;
  void BrowserActionFailed(int run, StepFailure failure) override;
  void BrowserItemsReady(int run,
                         const VoiceStep& asked,
                         std::vector<BrowserItem> items) override;
  content::WebContents* BrowserActionContents() override;
  VoicePageController* BrowserActionPage() override;
  Language BrowserActionLanguage() override;

  // Questions about the page (voice_page_questions.h): a kAskPage step is
  // asked of the on-device model; its answer is read as page text is.
  void AskAboutPage(const VoiceStep& step);
  void OnPageQuestionProgress(const std::string& text);
  void OnPageAnswer(int64_t page_id, std::string text, bool from_page);

  void Idle();
  void NotifyCaption();
  void SetStatus(std::string status);

  raw_ptr<BrowserWindowInterface> browser_;
  ui::ScopedUnownedUserData<VoiceController> scoped_data_holder_;
  base::CallbackListSubscription did_close_subscription_;
  base::CallbackListSubscription active_tab_subscription_;

  bool active_ = false;
  std::unique_ptr<VoiceSpeech> speech_;
  // Reading aloud: the reader and its side in the browser (the host
  // outlives the reader).
  std::unique_ptr<ReaderHost> reader_host_;
  std::unique_ptr<VoiceReader> reader_;
  std::unique_ptr<TabWatcher> watcher_;
  // The tab whose page controller voice mode started.
  base::WeakPtr<content::WebContents> attached_;
  // Changes with every committed navigation of the active tab and every
  // change of the active tab.
  int64_t page_id_ = 1;
  // The page an utterance last waited for trees on (PageTreeIsComing()).
  int64_t frames_waited_page_id_ = 0;
  // Committed navigations of the active tab, in all and when the current
  // utterance came, and when the last one committed: a wait that starts
  // after its navigation already committed (a quick submit) knows it.
  int64_t commits_ = 0;
  int64_t commits_at_utterance_ = 0;
  base::TimeTicks last_commit_;

  ConversationState state_;
  // The window's language (SetLanguage()), and whether it was set.
  Language language_ = Language::kEnglish;
  bool language_known_ = false;
  std::deque<VoiceStep> pending_;
  // The run the steps belong to: a new utterance or a stop starts another,
  // and callbacks of an earlier run are dropped.
  int run_ = 0;
  bool submitting_ = false;
  bool interrupt_next_speech_ = true;
  std::unique_ptr<PageWait> wait_;
  base::OneShotTimer quiet_timer_;
  base::OneShotTimer deadline_timer_;
  base::OneShotTimer autoplay_timer_;

  std::string heard_;
  std::string status_;
  ListeningCaption listening_;
  bool stop_when_quiet_ = false;
  // Changes with every tab voice mode attaches to: the hidden callback of
  // an earlier tab's overlay is dropped.
  int tab_run_ = 0;
  // Showing the numbers again once a new page's tree has come.
  base::OneShotTimer refresh_numbers_timer_;
  int refresh_attempts_ = 0;
  // The planner (voice_planner.h), its run, and the question it waits on
  // (0 for none).
  std::unique_ptr<VoicePlanner> planner_;
  bool planner_running_ = false;
  int planner_question_ = 0;
  base::OneShotTimer planner_question_timer_;
  base::OneShotTimer planner_still_working_timer_;
  // How many times in a row it was said (each wait twice the one before).
  int planner_still_working_said_ = 0;
  // The activation guard's question this controller asks (0 for none), and
  // the tab it is about.
  int page_request_question_ = 0;
  base::WeakPtr<content::WebContents> page_request_tab_;
  base::OneShotTimer page_request_timer_;
  // The browser's prompts on the attached tab, and how the utterance being
  // carried out was heard (for the confirmation word).
  std::unique_ptr<VoiceBrowserPrompts> prompts_;
  // The word's channel, as the listening side reports it.
  bool word_echo_cancelled_ = false;
  bool say_word_aloud_ = false;
  HeardEvidence heard_evidence_;
  HeardEvidence next_evidence_;
  // The utterance waiting for the page's tree (PageTreeIsComing()).
  struct DeferredUtterance {
    std::string text;
    HeardEvidence evidence;
    // When it came.
    base::TimeTicks since;
    // The renderers were asked for their trees again in its wait.
    bool tree_asked = false;
  };
  std::optional<DeferredUtterance> deferred_;
  // NotifyCaption() is sending a round; another was asked for meanwhile.
  bool notifying_caption_ = false;
  bool caption_again_ = false;
  base::CallbackListSubscription deferred_trees_;
  base::OneShotTimer deferred_timer_;
  // Reentrant: observers answer synchronously (the listening session
  // stops the voice or says a notice in answer to what it hears), which
  // notifies them again; Chromium's default list refuses that (a CHECK).
  base::ReentrantObserverList<Observer> observers_;
  // Routines, personal words and site hints (voice_learning_loop.h).
  std::unique_ptr<VoiceLearningLoop> learning_;
  // Questions about the page (voice_page_questions.h).
  std::unique_ptr<VoicePageQuestions> page_questions_;
  // The test log, with --molt-voice-test-log only (voice_test_log.h).
  std::unique_ptr<VoiceTestLog> test_log_;
  // Bookmarks, history, downloads, settings, windows, the AI chat, the
  // browser's own buttons, the page's media element
  // (voice_browser_actions.h).
  std::unique_ptr<VoiceBrowserActions> browser_actions_;
  // Desktop control, made when it is first turned on.
  std::unique_ptr<desktop::DesktopVoice> desktop_;
  base::RepeatingClosure idle_for_testing_;
  base::WeakPtrFactory<VoiceController> run_weak_factory_{this};
  base::WeakPtrFactory<VoiceController> weak_factory_{this};
};

}  // namespace voice
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_VOICE_VOICE_CONTROLLER_H_
