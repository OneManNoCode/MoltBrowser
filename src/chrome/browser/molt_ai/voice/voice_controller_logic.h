// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// The voice loop's decisions (docs/design/TOUCHLESS_BROWSING.md §2, §5,
// §6.2, §6.5, §7): from what the user said, the page map, what the
// browser knows about the window and the conversation so far, the steps
// to run and the words to say. Pure and std-only, so every decision is
// unit-tested; voice_controller.h runs the steps in a browser window.
//
//   PlanUtterance("search for Bohemian Rhapsody", map, env, state)
//     -> [SetText(search box, "Bohemian Rhapsody"), Submit(search box),
//         WaitForPage(read the results of "Bohemian Rhapsody")]
//   PlanFollowUp(that wait step, the results page's map, ...)
//     -> [Speak("20 results. 1: ... Say a number or a name.")]
//   PlanUtterance("play the fourth one", ...)
//     -> [Press(the fourth result's link), WaitForPage(play what opens)]
//
// What it holds to:
//   - Trust stays with the browser. A site's name or address becomes a URL
//     only through voice_sites.h (the browser checks it with agent_safety
//     before loading it); a name it doesn't know is searched for with the
//     default search engine, and the browser says so. Choices are resolved
//     against the page map by the matcher; an action names a node of the
//     map, which the page controller finds again before acting.
//   - Page text is only ever read out. It never becomes a command, a URL
//     or a step: the steps come from the grammar's command and the map's
//     structure.
//   - Before pressing anything that can't be undone (buy, pay, order,
//     delete, send, post, subscribe, sign out, ...; NeedsConfirmation()),
//     and before submitting a form that isn't a search, the browser says
//     "Say yes to press <name>" and acts only on a "yes" heard in that
//     context, on the same page, within kConfirmationTimeoutMs.
//   - Nothing from a credential field is spoken or typed by voice.
//   - In a MoltNet window voice mode is off (§7.4): nothing is done, and
//     the browser says so.
//
// Learning (§6.8, voice_routines_logic.h): "remember this as my news" reads
// back what it would save (VoiceEnvironment::learning) and holds a kLearning
// step for the "yes"; "run my news" (or the name alone) and "what are my
// routines" answer from the routines' names; "forget my news", "forget the
// word X" and "forget everything you learned" wait for a "yes". The site's
// search field, results list and player are found through
// LocateSitePart() (a site skill, then a learned hint, then the generic
// map), and each turn says which it used (VoiceTurn::site_parts).
//
// The planner (voice_planner.h): anything the grammar leaves kUnknown gets
// a kToPlanner step, where the web agent's on-device planner
// takes the utterance and the map (without a planner the browser says it
// can't do that yet). Its questions go through the same confirmation:
// PlanPlannerQuestion() holds a kPlannerAnswer step for "yes", and "no"
// answers it with one too.
//
// Site skills (site_skills.h, TOUCHLESS_BROWSING.md §6.7): the parts a
// site's skill named on the page (PageMap::site) come before the map's own
// guesses: its search box and submit, its results as the main list, its
// player's skip-ad, captions and full-screen buttons, its next page.
//
// Reading aloud (page_reading.h, voice_reader.h): "read the page", "read
// from here", "read the selection", "read the section on history", "next
// heading" and "next paragraph" become a kRead step the reader carries out
// with the voice; "pause", "stop", "continue reading", "faster" and
// "slower" while it reads keep or resume its place (VoiceEnvironment::
// reading).
//
// Questions about the page (page_questions.h, voice_page_questions.h):
// "what is this page about?", "what does it say about the battery?" and
// "tell me more" become a kAskPage step; the browser asks the on-device
// model and reads its answer as page text. No step comes from the answer.
//
// The activation guard (molt_ai/security/activation_guard.h,
// TOUCHLESS_BROWSING.md §7.5) asks the same way when a page tries to use
// the activation voice mode's actions gave it (a new window, a download,
// another app): PlanPageRequestQuestion() holds a kPageRequestAnswer step.
// The presses voice mode makes for full screen and to play carry that
// intent (VoiceStep::intent), so the page may then go full screen.
//
// The browser's own prompts and a page's dialogs (voice_prompts.h,
// TOUCHLESS_BROWSING.md §7.3): PlanBrowserPrompt() reads one and holds it in
// the state (ConversationState::prompt) until PlanBrowserPromptGone(). While
// it waits, an utterance that is one of its answers answers it (before the
// grammar), with a kPromptAnswer step; anything else is a command as usual.
// The prompt's confirmation word (the voice gesture) is checked by the
// browser, which knows how it was heard: its kAllow and kWrongWord steps
// leave the prompt waiting until the browser says it is gone.

#ifndef CHROME_BROWSER_MOLT_AI_VOICE_VOICE_CONTROLLER_LOGIC_H_
#define CHROME_BROWSER_MOLT_AI_VOICE_VOICE_CONTROLLER_LOGIC_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "chrome/browser/molt_ai/security/activation_policy.h"
#include "chrome/browser/molt_ai/voice/page_map.h"
#include "chrome/browser/molt_ai/voice/spoken_choice.h"
#include "chrome/browser/molt_ai/voice/voice_browser_types.h"
#include "chrome/browser/molt_ai/voice/voice_candidates.h"
#include "chrome/browser/molt_ai/voice/voice_command.h"
#include "chrome/browser/molt_ai/voice/voice_hints.h"
#include "chrome/browser/molt_ai/voice/voice_prompts.h"
#include "chrome/browser/molt_ai/voice/voice_routines_logic.h"

namespace molt_ai {
namespace voice {

// The speech rate (1 is the voice's normal rate) and its bounds; "speak
// faster" multiplies it by kSpeechRateStep.
inline constexpr double kMinSpeechRate = 0.5;
inline constexpr double kMaxSpeechRate = 2.5;
inline constexpr double kSpeechRateStep = 1.25;
// How long the browser waits for the "yes" to a confirmation.
inline constexpr int64_t kConfirmationTimeoutMs = 30000;
// After "I've stopped. Now say that again.": how long what is heard over
// its voice is that sentence heard back (ConversationState::said_again_ms).
inline constexpr int64_t kSaidAgainEchoMs = 6000;
// After "<name> field. Say type, then your text.": for this long, words the
// grammar has nothing for (two or more) are typed into that field, as if
// "type" came first. The recognizer loses or mangles "type" ("I will try
// the rook", the spoken suite on build 52).
inline constexpr int64_t kFieldPromptTextMs = 30000;
// After "<name> list ... Its options: ... Say choose, then one.": for this
// long, an option's whole name said with no verb chooses it, as "choose"
// would. The recognizer loses or mangles "choose" ("Hey mold to Spain.",
// the spoken suite on build 57).
inline constexpr int64_t kSelectPromptMs = 30000;
// The player's default skip.
inline constexpr int kDefaultSkipSeconds = 10;
// Increments per "louder" or "quieter" on a page's volume slider.
inline constexpr int kVolumeSteps = 2;
// A select chosen says at most this many of its options.
inline constexpr size_t kMaxSaidOptions = 8;
// A name said alone ("Hey Molt, the cart") presses the one item named just
// that when it has at most this many words, "the" and the like aside;
// longer, it is a request for the planner.
inline constexpr size_t kMaxNameAloneWords = 3;
// "Much louder", "a lot quieter": this many times kVolumeSteps.
inline constexpr int kMuchVolumeFactor = 3;
// How well "open X" must name something on the page to open it rather
// than search the web for X (spoken_choice.h's scores).
inline constexpr double kOpenOnThePageMinScore = 0.8;
// How well a choice by name said over voice mode's own voice
// (VoiceEnvironment::list_choice_only) must name its item in a list read
// out: that voice heard back comes out as words near the ones it read
// ("living", over "Did you mean ... Live ...", was near enough "lofi", at
// 0.54). Not among the few it offered, where the usual bar holds.
inline constexpr double kOverOwnVoiceMinScore = 0.8;

// ---------------------------------------------------------------------------
// Steps
// ---------------------------------------------------------------------------

enum class VoiceStepKind : uint8_t {
  kSpeak,           // |text|
  kNavigate,        // |url|, |new_tab|
  kSearchWeb,       // |text| with the default search engine; |new_tab|
  kNewTab,          // an empty new tab
  kSetText,         // |target| := |text|
  kSubmit,          // |target|'s form
  kPress,           // |target|'s default action
  kPlayMedia,       // |target|, a <video> or <audio>
  kFocus,           // |target|
  kScrollIntoView,  // |target|
  kIncrement,       // |target| (a slider), |count| times
  kDecrement,       // |target| (a slider), |count| times
  kScrollPage,      // |scroll|, |count| pages (|half|: half a page)
  kBrowserCommand,  // |command|
  kMedia,           // |media| (|seconds| for kSeek)
  kMute,            // |flag|: mute or unmute the tab
  kSelectTab,       // |index|: 0-based
  kCloseTab,        // |index|: 0-based, -1 for the active tab
  kShowNumbers,     // |flag|: the numbers overlay on or off
  kSetCurrentItem,  // |index|: the item number the overlay rings (0: none)
  // Wait until the navigation the steps before it started has loaded and
  // the page's tree has settled (or nothing navigated), then plan
  // |follow_up| with PlanFollowUp().
  kWaitForPage,
  // Hand |text| (what was heard) to the on-device planner; without one,
  // say |preface|.
  kToPlanner,
  // |flag|: start (true) or stop (false) listening (voice_session.h).
  kSetVoiceMode,
  // The answer to the planner's question |index|: |flag| yes (true) or no.
  kPlannerAnswer,
  // The answer to the activation guard's question |index| (a page's new
  // window, download or app): |flag| yes (true) or no.
  kPageRequestAnswer,
  // Reading aloud (voice_reader.h): |read|, with |text| the section's name
  // for ReadOp::kSection.
  kRead,
  // Learning (§6.8): |index| is a LearningOp (voice_routines_logic.h),
  // |text| the routine's name or the word; the glue does it
  // (voice_learning_loop.h).
  kLearning,
  // The answer to the browser's prompt |index| (voice_prompts.h):
  // |prompt_answer|; |text| what was heard (kAllow, kWrongWord: the browser
  // checks the word again, with how it was heard) or the answer to send
  // (prompt()'s kAccept).
  kPromptAnswer,
  // A question about the page (page_questions.h): the browser asks the
  // on-device model and reads its answer (voice_page_questions.h). |text|
  // is the question as heard, or its topic; |index| its PageQuestionKind.
  // Nothing on the page is acted on.
  kAskPage,
  // The rest of the browser (voice_browser_types.h): |browser_action|.
  kBrowserAction,
  // |target|, a select: choose its option named |text| (one of
  // PageItem::options).
  kSelectOption,
};

// What a kRead step asks of the reader.
enum class ReadOp : uint8_t {
  kPage,      // the page's text from its start
  kFromHere,  // from the focused item, else where reading stopped
  kResume,    // where reading stopped
  kSelection,
  kSection,  // the section |text| names, to its end
  kNextHeading,
  kPreviousHeading,
  kNextParagraph,
  kPreviousParagraph,
};

enum class BrowserCommand : uint8_t {
  kBack,
  kForward,
  kReload,
  kStopLoading,
  kHome,
  kZoomIn,
  kZoomOut,
  kZoomReset,
  kToggleFullScreen,
};

enum class MediaCommand : uint8_t {
  kPause,
  kResume,
  kSeek,         // by |seconds| (negative: back)
  kSeekToStart,
  kNextTrack,
  kPreviousTrack,
};

enum class PageScroll : uint8_t {
  kDown,
  kUp,
  kLeft,
  kRight,
  kTop,
  kBottom,
};

// What to do once a page has loaded.
enum class FollowUpKind : uint8_t {
  kNone,
  kAnnounceOpened,  // "<subject> is open."
  kAnnouncePage,    // the title, and its list ("20 items. Say ...")
  kReadResults,     // a search for <subject>: read its results
  kPlayOpened,      // a video page opened for <subject>: play it
  kSummarizeVideo,  // the video's transcript opened: summarize it
};

struct VoiceStep {
  VoiceStep();
  ~VoiceStep();
  VoiceStep(const VoiceStep&);
  VoiceStep& operator=(const VoiceStep&);
  VoiceStep(VoiceStep&&);
  VoiceStep& operator=(VoiceStep&&);

  VoiceStepKind kind = VoiceStepKind::kSpeak;
  // kSpeak: the words. kSearchWeb: the query. kSetText: the text.
  // kToPlanner: what was heard. Actions on a node: its name, for the
  // caption.
  std::string text;
  // kNavigate.
  std::string url;
  bool new_tab = false;
  // Actions on a node of the map.
  PageNodeHandle target;
  // kPress: what the user asked for, when the browser knows (full screen,
  // playing a video): the page may go full screen then
  // (activation_policy.h).
  activation::Intent intent = activation::Intent::kNone;
  // kRead.
  ReadOp read = ReadOp::kPage;
  // kPromptAnswer.
  PromptAnswer prompt_answer = PromptAnswer::kNone;
  // kBrowserAction.
  BrowserAction browser_action = BrowserAction::kNone;
  int count = 1;
  int index = 0;
  int seconds = 0;
  bool flag = false;
  bool half = false;
  BrowserCommand command = BrowserCommand::kBack;
  MediaCommand media = MediaCommand::kPause;
  PageScroll scroll = PageScroll::kDown;
  // kWaitForPage.
  FollowUpKind follow_up = FollowUpKind::kNone;
  std::string subject;
  // kWaitForPage: said before the follow-up's own words. kToPlanner: said
  // when there is no planner.
  std::string preface;
};

// Why a step couldn't be carried out (the page controller's results and
// the browser's own checks). The steps after it are dropped.
enum class StepFailure : uint8_t {
  kNotActive,
  kStale,
  kNotAllowed,
  kDisabled,
  kNotEditable,
  kCredentialField,
  kTooLong,
  kNotMedia,
  kNoMediaSession,
  kFocusNotConfirmed,
  kCancelled,
  kBlockedURL,
  kNoTab,
  kUnavailable,
};

// What the browser says when a step failed; empty for kCancelled.
std::string_view FailureText(StepFailure failure);
// The same in |language| (spoken_answers.h).
std::string_view FailureText(StepFailure failure, Language language);

// ---------------------------------------------------------------------------
// Context
// ---------------------------------------------------------------------------

// What the browser knows about the window and its active tab when the user
// speaks. The glue fills it; page text in it (tab titles) is cleaned
// first.
struct VoiceEnvironment {
  VoiceEnvironment();
  ~VoiceEnvironment();
  VoiceEnvironment(const VoiceEnvironment&);
  VoiceEnvironment& operator=(const VoiceEnvironment&);
  VoiceEnvironment(VoiceEnvironment&&);
  VoiceEnvironment& operator=(VoiceEnvironment&&);

  // A MoltNet window: voice mode is off there (§7.4).
  bool moltnet = false;
  // The language voice mode understands and speaks in (voice_language.h):
  // the grammar's, and the browser's answers'.
  Language language = Language::kEnglish;
  // Changes with every new document in the active tab, and when another
  // tab becomes active. Lists, fields and confirmations hold only on the
  // page they were made on.
  int64_t page_id = 0;
  // The active tab's host, and whether it shows an http(s) page (actions
  // on other pages are refused).
  std::string host;
  bool web_page = true;
  bool can_go_back = false;
  bool can_go_forward = false;
  // Media in the tab: whether something has played (the media session can
  // pause, resume and seek it), and whether it plays now.
  bool media_session = false;
  bool media_playing = false;
  bool muted = false;
  // The window is in full screen.
  bool fullscreen = false;
  // The browser listens to the microphone (voice_session.h); false while
  // commands are only typed.
  bool listening = false;
  // The wake detector heard the wake phrase begin what is planned now
  // (HeardEvidence::woke): ParseContext::wake_heard.
  bool wake_heard = false;
  // What is planned now was said over voice mode's own voice and chooses
  // from a list (HeardEvidence::list_choice_only): it runs only as a choice
  // from the page's list the browser read or offered, and is asked for
  // again otherwise ("I've stopped. Now say that again."): not another
  // command, an item elsewhere on the page, a list of the browser's own, a
  // prompt's or a question's answer, or the planner.
  bool list_choice_only = false;
  // Reading aloud (voice_reader.h): it was reading when this was said (the
  // new command stopped it, keeping its place), or it stopped earlier on
  // this page and can go on.
  enum class Reading : uint8_t { kNone, kReading, kStopped };
  Reading reading = Reading::kNone;
  std::vector<TabInfo> tabs;
  int active_tab = 0;
  // A monotonic clock, in milliseconds.
  int64_t now_ms = 0;
  // Learning (§6.8): the routines, what "remember this" would save, the
  // learned words and the site's hint. Empty in MoltNet windows.
  LearningEnvironment learning;
  // The rest of the browser: bookmarks, windows, settings, an open menu
  // (voice_browser_types.h).
  BrowserEnvironment browser;
};

// What the user and the browser said so far that matters for what comes
// next.
enum class ListContext : uint8_t {
  kNone,
  kPageList,  // one of PageMap::lists (|list_container|, |list_label|)
  kItems,     // every item (close choices offered from them)
  kLinks,
  kHeadings,
  kTabs,
};

struct ConversationState {
  ConversationState();
  ~ConversationState();
  ConversationState(const ConversationState&);
  ConversationState& operator=(const ConversationState&);
  ConversationState(ConversationState&&);
  ConversationState& operator=(ConversationState&&);

  // The list the browser read last, on |list_page_id|.
  ListContext list = ListContext::kNone;
  PageNodeHandle list_container;
  std::string list_label;
  int64_t list_page_id = -1;
  // After an unclear choice: the close candidates read back (indices into
  // the list's candidates, in the order read), the nodes they named then
  // (an answer counts only while they still name them), and the verb to
  // apply.
  std::vector<size_t> offered;
  std::vector<PageNodeHandle> offered_handles;
  ChoiceVerb offered_verb = ChoiceVerb::kDefault;
  // The list's entry last chosen or read (1-based), for "the next one".
  int current_position = 0;
  // A bare number or description now picks from the list.
  bool expecting_choice = false;
  // The browser asked which site to open (the home page's microphone) on
  // |site_question_page_id|: a site's name alone opens it there, until a
  // command the grammar understands is planned or |site_question_expires_ms|
  // (SiteQuestionWaits()).
  bool expecting_site = false;
  int64_t site_question_page_id = -1;
  int64_t site_question_expires_ms = 0;

  // A confirmation the browser asked for: |confirm_steps| run on "yes".
  bool confirming = false;
  std::vector<VoiceStep> confirm_steps;
  std::string confirm_what;
  int64_t confirm_page_id = -1;
  int64_t confirm_expires_ms = 0;

  // The text field being typed into.
  PageNodeHandle field;
  int64_t field_page_id = -1;
  // When voice mode last said "<name> field. Say type, then your text."
  // (-1: not since): what follows soon is likely that text
  // (kFieldPromptTextMs).
  int64_t field_prompt_ms = -1;
  // The select last chosen ("click country"), whose options "choose
  // France" names first.
  PageNodeHandle select;
  int64_t select_page_id = -1;
  // When voice mode last read |select|'s options (-1: not since, or one
  // was chosen since): an option's name said soon after chooses it
  // (kSelectPromptMs).
  int64_t select_prompt_ms = -1;

  // "Next heading", "next link": 1-based positions on |cursor_page_id|.
  int heading_cursor = 0;
  int link_cursor = 0;
  int64_t cursor_page_id = -1;

  bool numbers_shown = false;
  // kBrief, kNormal or kFull.
  Verbosity verbosity = Verbosity::kNormal;
  double speech_rate = 1.0;
  // What the browser said last, for "repeat", as it was spoken.
  std::vector<std::string> last_spoken;
  // When it last asked for what was said over its voice again ("I've
  // stopped. Now say that again."), or -1: what is heard over its voice
  // soon after is that sentence heard back, not asked about again.
  int64_t said_again_ms = -1;

  // The browser's prompt or the page's dialog read out and waiting for its
  // answer (voice_prompts.h); id 0 for none. It belongs to the tab, not to
  // a page: the browser ends it (PlanBrowserPromptGone()).
  PendingPrompt prompt;

  // The rest of the browser: its list read last, the last find's matches,
  // undo, the sites opened by voice (voice_browser_types.h).
  BrowserConversation browser;
};

// One turn of the conversation.
struct VoiceTurn {
  VoiceTurn();
  ~VoiceTurn();
  VoiceTurn(const VoiceTurn&);
  VoiceTurn& operator=(const VoiceTurn&);
  VoiceTurn(VoiceTurn&&);
  VoiceTurn& operator=(VoiceTurn&&);

  // What was understood (the parsed command; kUnknown for a follow-up).
  VoiceCommandKind kind = VoiceCommandKind::kUnknown;
  // What was heard, cleaned and capped (the caption's "Heard: ...").
  std::string heard;
  // What the browser is doing, for the caption ("Opening YouTube").
  std::string status;
  std::vector<VoiceStep> steps;
  // The state after this turn.
  ConversationState state;
  // The site's parts the steps use (the search field, the list chosen
  // from, the player), for site hints (voice_hints.h).
  std::vector<SitePartUse> site_parts;
};

// The grammar's context for the next utterance: a yes/no question pending
// on this page, a list to choose from (or numbers shown), a text field
// being typed into.
ParseContext ContextFor(const ConversationState& state,
                        const PageMap& map,
                        const VoiceEnvironment& env);

// One utterance (text, as typed or recognized): parsed with ContextFor()
// and planned. What the grammar didn't understand goes, in order, to the
// browser's prompt, a routine's name, a site's name, a misheard command
// repaired (voice_repair.h) and the planner.
VoiceTurn PlanUtterance(std::string_view utterance,
                        const PageMap& map,
                        const VoiceEnvironment& env,
                        const ConversationState& state);

// A command the grammar already parsed.
VoiceTurn PlanCommand(const VoiceCommand& command,
                      const PageMap& map,
                      const VoiceEnvironment& env,
                      const ConversationState& state);

// After a kWaitForPage step: |map| is the page that loaded.
VoiceTurn PlanFollowUp(const VoiceStep& wait,
                       const PageMap& map,
                       const VoiceEnvironment& env,
                       const ConversationState& state);

// "Which site would you like me to open?", asked when the user starts voice
// mode from the home page's microphone: on this page, a site's name alone
// ("Facebook") then opens it (ParseContext::expecting_site), from the
// built-in table of verified sites (voice_sites.h) or by its address; any
// other name is searched for, never guessed as an address. |intro|, said
// first when not empty, is voice mode's greeting when this starts it.
// Nothing in a MoltNet window.
VoiceTurn PlanSiteQuestion(std::string_view intro,
                           const VoiceEnvironment& env,
                           const ConversationState& state);

// The planner (voice_planner.h) asks the user to confirm |what| (its words,
// built from model output and page text: cleaned here), as the loop asks
// before pressing Buy: "Say yes to <what>, or no to cancel.", on this page,
// within kConfirmationTimeoutMs. A "yes" then runs a kPlannerAnswer step
// (|index| |question|, |flag| true), a "no" one with |flag| false; any other
// command drops the question. Nothing in a MoltNet window.
VoiceTurn PlanPlannerQuestion(int question,
                              std::string_view what,
                              const VoiceEnvironment& env,
                              const ConversationState& state);

// The planner question |state| holds for its "yes", or 0 if none.
int PlannerQuestionHeld(const ConversationState& state);

// The activation guard asks about what the page tried with the activation
// voice mode's action gave it: |said| ("The page tried to open a new window
// to ads.example.", the browser's words with the site cleaned; cleaned again
// here), then "Say yes to |verb|, or no to cancel." ("open it"), on this
// page, within kConfirmationTimeoutMs. A "yes" runs a kPageRequestAnswer
// step (|index| |question|, |flag| true), a "no" one with |flag| false; any
// other command drops the question. Nothing in a MoltNet window.
VoiceTurn PlanPageRequestQuestion(int question,
                                  std::string_view said,
                                  std::string_view verb,
                                  const VoiceEnvironment& env,
                                  const ConversationState& state);

// The activation guard's question |state| holds for its "yes", or 0.
int PageRequestQuestionHeld(const ConversationState& state);

// The browser reads |prompt| (a permission prompt, a page's dialog, a
// dangerous download, saving a password; voice_prompts.h) and waits for its
// answer: PromptSpeech(|prompt|, |word|), with |word| the voice gesture's
// word when allowing needs one and the gesture is on. It takes the floor: a
// confirmation the loop was waiting for is dropped (its "no"). It waits
// PromptWindowMs() as prompt |id|. Nothing in a MoltNet window.
VoiceTurn PlanBrowserPrompt(int id,
                            const BrowserPrompt& prompt,
                            std::string_view word,
                            const VoiceEnvironment& env,
                            const ConversationState& state);

// The browser's prompt |id| is gone (answered, closed, timed out): |said|,
// the browser's words, is said if not empty, and the state forgets it.
VoiceTurn PlanBrowserPromptGone(int id,
                                std::string_view said,
                                const VoiceEnvironment& env,
                                const ConversationState& state);

// The browser's prompt |state| holds and that waits at |now_ms|, or 0.
int BrowserPromptHeld(const ConversationState& state, int64_t now_ms);

// Whether "Which site would you like me to open?" still waits for its
// answer at |now_ms|: for kConfirmationTimeoutMs after it was asked, so
// what is heard after can't keep voice mode listening without "Hey Molt".
inline bool SiteQuestionWaits(const ConversationState& state,
                              int64_t now_ms) {
  return state.expecting_site && now_ms < state.site_question_expires_ms;
}

// The browser's list the glue gathered for |asked|, the kBrowserAction step
// that asked for it: read aloud to choose from, or the entry it names
// opened, or the close ones offered (voice_browser_logic.h). Nothing in a
// MoltNet window.
VoiceTurn PlanBrowserItems(const VoiceStep& asked,
                           std::vector<BrowserItem> items,
                           const VoiceEnvironment& env,
                           const ConversationState& state);

// Whether an utterance understood as |kind| is set aside before anything
// stops: said over voice mode's own voice and taken only as a choice from
// a list read or offered (|list_choice_only|, VoiceEnvironment::
// list_choice_only), words the grammar has nothing for choose nothing, and
// while the browser works on something that reads no list (|working|: the
// planner, a question about the page, the AI) they are most likely its own
// words heard back. Its "Still working on it." heard as "still working
// with it" stopped the planner (the spoken suite on build 50); "stop", and
// a command said again once it is quiet, still end the run.
bool SetAsideOverOwnVoice(VoiceCommandKind kind,
                          bool list_choice_only,
                          bool working);

// Whether |command| is an answer to the browser's prompt |state| holds.
// While the loop waits for a "yes" to a question it asked after the
// prompt, a plain yes or no is that question's.
bool AnswersBrowserPrompt(const VoiceCommand& command,
                          const VoiceEnvironment& env,
                          const ConversationState& state);

// Whether pressing an item named |label| (linking to |url|, raw page data)
// on |map| needs a spoken "yes" first: its words buy, purchase, pay,
// order, checkout, delete, remove, erase, discard, trash, send, post,
// publish, reply, comment, tweet, submit, confirm, subscribe, unsubscribe,
// donate, transfer, sign out or log out (as whole words, any case); a link
// to a sign-out or log-out address; or anything pressed on a page with a
// payment-card field (agent_safety treats those as sensitive).
bool NeedsConfirmation(std::string_view label,
                       std::string_view url,
                       const PageMap& map);
// The same, and in Spanish also its words: comprar, pagar, pedido,
// eliminar, borrar, enviar, publicar, responder, comentar, confirmar,
// suscribirse, donar, transferir, cerrar sesión, ... (English's checks are
// unchanged in every language).
bool NeedsConfirmation(std::string_view label,
                       std::string_view url,
                       const PageMap& map,
                       Language language);

// The page's search field: the site skill's (PageMap::site), else a
// writable text field of the top-level document (never of a frame it
// embeds) the map marks as a search field, on screen first; null if there
// is none.
const PageItem* FindSearchField(const PageMap& map);

// The item a site part names (PageMap::site), if it is an item of the
// top-level document that can be pressed now (not disabled): null
// otherwise.
const PageItem* SiteItem(const PageMap& map, const PageNodeHandle& part);

// What voice mode is doing, as the caption bar and the listening session
// see it (VoiceController::activity()).
enum class LoopActivity : uint8_t {
  kOff,
  kListening,
  kThinking,
  kSpeaking,
};

// |speaking|: its voice plays, or a reading holds the floor (between its
// chunks too). |waiting|: steps wait for a page, a submission or more
// steps. |busy|: anything else runs (the planner, a question about the
// page). Speaking wins over the rest: what the browser says while it
// waits (the guard's question, a prompt, a routine's step) must reach the
// session as the browser's own voice, or the session would take the
// browser's words, a wake phrase included, for the user's.
LoopActivity DecideLoopActivity(bool active,
                                bool speaking,
                                bool waiting,
                                bool busy);

// Waiting for a page (a kWaitForPage step, VoiceController::OnQuiet()):
// what the browser knows each time the page's tree has been quiet for a
// moment, or has had a few seconds to rest.
struct PageWaitFacts {
  // The navigation the steps started hasn't committed, and is under way or
  // may still start (within the grace after the wait began).
  bool navigation_expected = false;
  // The tab is loading (WebContents::IsLoading()).
  bool loading = false;
  // The tab has voice mode's page controller: there is a tree to wait for.
  bool tree_expected = false;
  // The top-level document's tree is here.
  bool has_tree = false;
  // That tree says its document has finished loading (AXTreeData::loaded).
  bool tree_loaded = false;
  // The page committed long enough ago that a tree that never rests is
  // read (VoiceController::kMaxSettle).
  bool settle_passed = false;
  // The renderers were asked for their trees again in this wait (once).
  bool tree_asked = false;
};

enum class PageWaitDecision : uint8_t {
  kKeepWaiting,  // another quiet moment (the wait's deadline still holds)
  kAskForTrees,  // ask the renderers for their trees again, then wait
  kFinish,       // the page has settled: plan the follow-up
};

// The tab stopping loading doesn't mean the browser's tree holds the loaded
// page: the renderer sends its tree updates apart from its loading state,
// so the tab can stop loading while the tree is still the page part way
// through (three results of ten), and an update with the rest can come
// after the quiet moment. The tree's own "loaded" comes with the update
// that carries the loaded page, so the wait ends once the tab has stopped
// loading and the tree says it has loaded. A tree that still doesn't say so
// once the page has had kMaxSettle is asked for again, whole, once, and then
// read as it is, as a tree that never rests is: the wait holds for "loaded"
// no longer than kMaxSettle (and the re-sent tree's arrival).
PageWaitDecision DecidePageWait(const PageWaitFacts& facts);

// An utterance that came before the page's tree (VoiceController::
// HandleUtterance()), once its first wait (kMaxTreeWait) is over.
struct DeferredWaitFacts {
  // The top-level document's tree is here (its frames' may still not be).
  bool has_page_tree = false;
  // The renderers were asked for their trees again in this wait (once).
  bool tree_asked = false;
  // The longer wait for the page's own tree (kMaxPageTreeWait) has passed
  // since the utterance came.
  bool page_wait_passed = false;
};

enum class DeferredWaitDecision : uint8_t {
  kPlan,         // plan the utterance with the trees there are
  kAskForTrees,  // ask the renderers for their trees again, then wait
  kKeepWaiting,  // wait on, until kMaxPageTreeWait
};

// The first wait is short, so a frame that never sends its tree (an
// embedded player) can't hold a command long. Without the page's own tree,
// though, the map is empty and every command is answered as if the page
// were ("There's nothing here to choose from"): the first command typed
// with voice mode off turns the trees on, and on a slow machine, or a
// browser that has just started, the first tree can take longer than the
// first wait. The trees are asked for again, whole, once, and the wait
// goes on until the page's tree comes, kMaxPageTreeWait at most.
DeferredWaitDecision DecideDeferredWait(const DeferredWaitFacts& facts);

}  // namespace voice
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_VOICE_VOICE_CONTROLLER_LOGIC_H_
