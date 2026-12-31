// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/voice/voice_controller_logic.h"

#include <algorithm>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <utility>

#include "chrome/browser/molt_ai/voice/page_map_text.h"
#include "chrome/browser/molt_ai/voice/phonetic_key.h"
#include "chrome/browser/molt_ai/voice/phonetic_key_es.h"
#include "chrome/browser/molt_ai/voice/spoken_answers.h"
#include "chrome/browser/molt_ai/voice/spoken_keys.h"
#include "chrome/browser/molt_ai/voice/spoken_text.h"
#include "chrome/browser/molt_ai/voice/voice_browser_logic.h"
#include "chrome/browser/molt_ai/voice/voice_command_phrases.h"
#include "chrome/browser/molt_ai/voice/voice_dictation.h"
#include "chrome/browser/molt_ai/voice/voice_gesture_channel.h"
#include "chrome/browser/molt_ai/voice/voice_repair.h"
#include "chrome/browser/molt_ai/voice/voice_rewrite_style.h"
#include "chrome/browser/molt_ai/voice/voice_sites.h"
#include "chrome/browser/molt_ai/voice/voice_speech_text.h"
#include "chrome/services/molt_ai/inference/engine/raw_ptr_exclusion.h"

namespace molt_ai {
namespace voice {

namespace {

// "Repeat" says at most this much of what was said last, in bytes.
constexpr size_t kMaxRememberedSpeechBytes = 16384;
// How many examples "what can I say?" reads.
constexpr size_t kMaxHelpExamples = 9;
// A link's address is scanned this far for a sign-out path.
constexpr size_t kMaxUrlScan = 2048;
// One spoken text and the caption's status, in code points.
constexpr size_t kMaxSpokenTextChars = 2 * kMaxSpeechChunkChars;
constexpr size_t kMaxStatusChars = 300;

using K = VoiceCommandKind;

// Words that make pressing something irreversible enough to ask first.
constexpr std::string_view kConfirmWords[] = {
    "buy",     "purchase", "pay",       "order",       "checkout",
    "delete",  "remove",   "erase",     "discard",     "trash",
    "send",    "post",     "publish",   "reply",       "comment",
    "tweet",   "submit",   "confirm",   "subscribe",   "unsubscribe",
    "donate",  "transfer", "logout",    "signout",
};
// ... and pairs of words.
constexpr std::string_view kConfirmPairs[][2] = {
    {"sign", "out"},
    {"log", "out"},
    {"check", "out"},
    {"sign", "off"},
};
// Addresses that sign the user out.
constexpr std::string_view kSignOutPaths[] = {
    "logout", "signout", "log-out", "sign-out", "log_out", "sign_out",
};

std::string Lower(std::string_view s) {
  std::string out(s);
  for (char& c : out) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return out;
}

std::vector<std::string> SplitWords(const std::string& folded) {
  std::vector<std::string> words;
  size_t start = 0;
  while (start < folded.size()) {
    size_t space = folded.find(' ', start);
    if (space == std::string::npos) {
      space = folded.size();
    }
    if (space > start) {
      words.push_back(folded.substr(start, space - start));
    }
    start = space + 1;
  }
  return words;
}

// |key| (phonetic_key.h) without its vowels: "TaMaTaPL" is "TMTPL".
std::string WithoutVowelSounds(std::string_view key) {
  std::string sounds;
  for (char c : key) {
    if (c != 'a') {
      sounds.push_back(c);
    }
  }
  return sounds;
}

// The sounds of |words| joined (JoinPhoneticKeys()), without their vowels:
// "time to bull" and "timetable" are both "TMTPL". "" when a word has no
// key.
std::string ConsonantSounds(Language language,
                            const std::vector<std::string>& words) {
  std::string joined;
  for (const std::string& word : words) {
    const std::string key = PhoneticKeyFor(language, word);
    if (key.empty()) {
      return std::string();
    }
    joined = joined.empty() ? key : JoinPhoneticKeys(joined, key);
  }
  return WithoutVowelSounds(joined);
}

// |a| and |b| are the same word, or one is the other's plural ("s",
// "es").
bool SameWordOrPlural(std::string_view a, std::string_view b) {
  if (a == b) {
    return true;
  }
  const auto plural = [](std::string_view longer, std::string_view word) {
    if (word.size() < 3 || longer.size() <= word.size() ||
        longer.substr(0, word.size()) != word) {
      return false;
    }
    const std::string_view tail = longer.substr(word.size());
    return tail == "s" || tail == "es";
  };
  return plural(a, b) || plural(b, a);
}

bool HasWord(const std::vector<std::string>& words, std::string_view word) {
  return std::find(words.begin(), words.end(), word) != words.end();
}

bool ListValid(const ConversationState& state, const VoiceEnvironment& env) {
  return state.list != ListContext::kNone &&
         (state.list == ListContext::kTabs ||
          state.list_page_id == env.page_id);
}

bool ConfirmationValid(const ConversationState& state,
                       const VoiceEnvironment& env) {
  return state.confirming && state.confirm_page_id == env.page_id &&
         env.now_ms < state.confirm_expires_ms;
}

// A short reply that means nothing while a confirmation waits: what the
// grammar didn't understand, in at most three words, or "this" or "it"
// alone ("yes" as the recognizer heard it, "This.", in the spoken suite's
// Phase 2 runs). Any other command still drops the question.
bool MisheardAnswer(const VoiceCommand& command) {
  if (command.kind == VoiceCommandKind::kUnknown) {
    size_t words = 0;
    bool in_word = false;
    for (const char c : command.heard) {
      if (c == ' ') {
        in_word = false;
      } else if (!in_word) {
        in_word = true;
        ++words;
      }
    }
    return words > 0 && words <= 3;
  }
  return command.kind == VoiceCommandKind::kChoose &&
         command.choice.kind == ChoiceRef::Kind::kRelative &&
         command.choice.relative == ChoiceRef::Relative::kCurrent;
}

// |command|'s answer to the browser's prompt |state| holds (kNone when it
// isn't one). A question the loop asked since the prompt was read (the
// prompt dropped any before it) is newer: a plain yes or no is its.
PromptReply PromptReplyFor(const VoiceCommand& command,
                           const VoiceEnvironment& env,
                           const ConversationState& state) {
  if (ConfirmationValid(state, env)) {
    ParseContext answering;
    answering.language = env.language;
    answering.expecting_yes_no = true;
    const VoiceCommandKind kind =
        ParseVoiceCommand(command.heard, answering).kind;
    if (kind == VoiceCommandKind::kYes || kind == VoiceCommandKind::kNo) {
      return PromptReply();
    }
  }
  return ParsePromptReply(state.prompt, command.heard);
}

const PageItem* FieldInFocus(const ConversationState& state,
                             const PageMap& map,
                             const VoiceEnvironment& env) {
  if (state.field.valid() && state.field_page_id == env.page_id) {
    const PageItem* item = map.ItemForHandle(state.field);
    if (item && item->kind == ItemKind::kTextField) {
      return item;
    }
  }
  if (map.focused_item > 0) {
    const PageItem* item = map.ItemByNumber(map.focused_item);
    if (item && item->kind == ItemKind::kTextField) {
      return item;
    }
  }
  return nullptr;
}

// The page's own list of results: the most prominent list that isn't
// navigation, if it has entries.
const PageList* MainList(const PageMap& map) {
  for (const PageList& list : map.lists) {
    if (!list.in_navigation && !list.entries.empty()) {
      return &list;
    }
  }
  return nullptr;
}

const PageList* FindList(const PageMap& map,
                         const PageNodeHandle& container,
                         const std::string& label) {
  for (const PageList& list : map.lists) {
    if (container.valid() && list.container == container) {
      return &list;
    }
  }
  for (const PageList& list : map.lists) {
    if (!label.empty() && list.label == label) {
      return &list;
    }
  }
  return MainList(map);
}

// The item whose label (folded) has one of |phrases| as words: the
// top-level document's first, then a frame's (an embedded player's), so a
// frame the page embeds (an ad) can't answer for the page.
const PageItem* ItemSaying(const PageMap& map,
                           ItemKind kind,
                           std::initializer_list<std::string_view> phrases) {
  for (const bool in_page : {true, false}) {
    for (const PageItem& item : map.items) {
      if (item.kind != kind || map.InPage(item.handle) != in_page) {
        continue;
      }
      const std::string folded = " " + FoldForComparison(item.label) + " ";
      for (std::string_view phrase : phrases) {
        if (folded.find(" " + std::string(phrase) + " ") != std::string::npos) {
          return &item;
        }
      }
    }
  }
  return nullptr;
}

// What a Spanish page's controls say, for the buttons and links the loop
// looks for by their words (English's are at the calls): read only in
// Spanish, so English finds what it always did.
enum class SpanishControl {
  kNextPage,
  kVolume,
  kFullScreen,
  kSkipAd,
  kCaptions
};

const PageItem* SpanishItemSaying(const PageMap& map,
                                  ItemKind kind,
                                  SpanishControl control) {
  switch (control) {
    case SpanishControl::kNextPage:
      return ItemSaying(map, kind,
                        {"siguiente", "pagina siguiente", "mas resultados",
                         "mostrar mas", "ver mas", "cargar mas"});
    case SpanishControl::kVolume:
      return ItemSaying(map, kind, {"volumen"});
    case SpanishControl::kFullScreen:
      return ItemSaying(map, kind, {"pantalla completa"});
    case SpanishControl::kSkipAd:
      return ItemSaying(
          map, kind,
          {"saltar anuncio", "omitir anuncio", "saltar anuncios",
           "omitir anuncios", "saltar publicidad", "omitir publicidad"});
    case SpanishControl::kCaptions:
      return ItemSaying(map, kind, {"subtitulos", "subtitulado"});
  }
  return nullptr;
}

std::string Quoted(std::string_view text) {
  return "\"" + std::string(text) + "\"";
}

VoiceStep Step(VoiceStepKind kind) {
  VoiceStep step;
  step.kind = kind;
  return step;
}

VoiceStep NodeStep(VoiceStepKind kind,
                   const PageNodeHandle& target,
                   std::string name) {
  VoiceStep step = Step(kind);
  step.target = target;
  step.text = std::move(name);
  return step;
}

VoiceStep WaitStep(FollowUpKind follow_up,
                   std::string subject,
                   std::string preface = std::string()) {
  VoiceStep step = Step(VoiceStepKind::kWaitForPage);
  step.follow_up = follow_up;
  step.subject = std::move(subject);
  step.preface = std::move(preface);
  return step;
}

VoiceStep CommandStep(BrowserCommand command) {
  VoiceStep step = Step(VoiceStepKind::kBrowserCommand);
  step.command = command;
  return step;
}

VoiceStep MediaStep(MediaCommand media, int seconds = 0) {
  VoiceStep step = Step(VoiceStepKind::kMedia);
  step.media = media;
  step.seconds = seconds;
  return step;
}

// One turn being planned.
class Planner : public TurnPlanner {
 public:
  Planner(const PageMap& map,
          const VoiceEnvironment& env,
          const ConversationState& state)
      : map_(map), env_(env) {
    turn_.state = state;
    ForgetOtherPages();
    // A navigation asked for earlier holds once its page is seen (undo).
    SettleUndo(turn_.state.browser.undo, env_.page_id, env_.active_tab,
               /*page_loaded=*/false);
  }

  VoiceTurn Finish() {
    // What "undo" goes back from (voice_browser_logic.h).
    NoteNavigationForUndo(turn_.kind, turn_.steps, env_, turn_.state);
    if (!spoken_.empty() && !said_again_) {
      std::vector<std::string>& last = turn_.state.last_spoken;
      last.clear();
      size_t bytes = 0;
      for (std::string& text : spoken_) {
        bytes += text.size();
        if (bytes > kMaxRememberedSpeechBytes) {
          break;
        }
        last.push_back(std::move(text));
      }
    }
    return std::move(turn_);
  }

  ConversationState& state() { return turn_.state; }
  VoiceTurn& turn() { return turn_; }

  // TurnPlanner (voice_browser_logic.h):
  const PageMap& Map() const override { return map_; }
  const VoiceEnvironment& Env() const override { return env_; }
  ConversationState& State() override { return turn_.state; }

  void Say(std::string text) override {
    // In the window's language (a constant sentence; the others come
    // through Tr()), then built from cleaned pieces, cleaned once more as
    // it leaves.
    text = Localized(env_.language, text);
    text = SpeechSafeText(text, kMaxSpokenTextChars);
    if (text.empty()) {
      return;
    }
    VoiceStep step = Step(VoiceStepKind::kSpeak);
    step.text = text;
    turn_.steps.push_back(std::move(step));
    spoken_.push_back(std::move(text));
  }

  void Say(std::string_view text) { Say(std::string(text)); }
  void Say(const char* text) { Say(std::string(text)); }

  void Say(const std::vector<std::string>& chunks) {
    for (const std::string& chunk : chunks) {
      Say(chunk);
    }
  }

  void Add(VoiceStep step) override { turn_.steps.push_back(std::move(step)); }

  void Status(std::string status) override {
    turn_.status =
        SpeechSafeText(Localized(env_.language, status), kMaxStatusChars);
  }

  // |english| in the window's language with |args| in its {0}, {1}...
  // (spoken_answers.h); exactly the English sentence in English.
  std::string Tr(std::string_view english,
                 std::initializer_list<std::string_view> args = {}) const {
    return Said(env_.language, english, args);
  }

  // What was said over voice mode's own voice, set aside: to be said again
  // once it is quiet. "Repeat" still says what came before (the prompt and
  // its word, the choices offered), not this.
  void SayAgainOnceQuiet(bool understood = true) {
    // Words the grammar has nothing for, heard over that very sentence
    // (its echo: "Stay that they give you" for "Now say that again", the
    // spoken suite on build 49): set aside, not asked about once more.
    const int64_t since = env_.now_ms - state().said_again_ms;
    if (!understood && state().said_again_ms >= 0 && since >= 0 &&
        since < kSaidAgainEchoMs) {
      said_again_ = true;
      return;
    }
    Say(Tr("I've stopped. Now say that again."));
    said_again_ = true;
    state().said_again_ms = env_.now_ms;
  }

  // ---- Commands ----------------------------------------------------------

  void Plan(const VoiceCommand& command, int depth) {
    // "Click it", "click here" are kClickHere where the grid may show
    // (desktop control takes them there); on the page, where no grid shows,
    // they are the click they always were (voice_command.h).
    if (command.kind == K::kClickHere &&
        command.choice.kind != ChoiceRef::Kind::kNone) {
      VoiceCommand click = command;
      click.kind = K::kChoose;
      click.count = 1;
      Plan(click, depth);
      return;
    }
    // "Press return", "press the enter key" on the page: Enter is
    // kSubmit's, which asks first on a form that isn't a search. "Tap
    // enter" where one thing on the page is named Enter is that thing
    // (KeyNameMayNameAThing(), below).
    if (command.kind == K::kPressKeys) {
      const std::optional<KeyPress> keys =
          ParseKeyPress(command.text, env_.language);
      if (keys && keys->count == 1 && keys->chord.key == KeyName::kReturn &&
          !keys->chord.has_modifier() &&
          !(KeyNameMayNameAThing(command, depth,
                                 ConfirmationValid(state(), env_)) &&
            NameAlone(command.text))) {
        VoiceCommand submit = command;
        submit.kind = K::kSubmit;
        submit.text.clear();
        Plan(submit, depth);
        return;
      }
    }
    turn_.kind = command.kind;
    turn_.heard = SpeechSafeText(command.heard, kMaxStatusChars);
    if (env_.moltnet) {
      Status("Voice mode is off in MoltNet windows");
      Say("Voice mode is off in MoltNet windows.");
      return;
    }
    // Said over voice mode's own voice: only a choice from the page's list
    // read or offered runs now (VoiceEnvironment::list_choice_only).
    if (depth == 0 && env_.list_choice_only && !ChoosesFromListRead(command)) {
      SayAgainOnceQuiet(/*understood=*/command.kind != K::kUnknown);
      return;
    }
    // Asked before the prompt is dropped below: "select all" may answer
    // it (EditWordNamesAThing()).
    const bool select_prompt_waits = SelectPromptWaits();
    // "Which site?" stays asked until something the grammar understands
    // (a misheard answer can be said again).
    if (depth == 0 && command.kind != K::kUnknown &&
        command.kind != K::kRepeat) {
      state().expecting_site = false;
      // Only the utterance right after the field's prompt is taken as its
      // text (TypeAfterTheFieldPrompt()), and after a list's options as
      // one of them (ChooseOptionNamedAfterItsList()).
      state().field_prompt_ms = -1;
      state().select_prompt_ms = -1;
    }
    // The browser's prompt hears its answers first.
    if (depth == 0 && AnswerBrowserPrompt(command)) {
      return;
    }
    const bool confirming = ConfirmationValid(state(), env_);
    // A reply that means nothing here gets the question again, and the
    // confirmation waits on (until it expires): only a "yes" acts.
    if (depth == 0 && confirming && MisheardAnswer(command)) {
      Status(Tr("Say yes to {0}", {state().confirm_what}));
      Say(Tr("Say yes to {0}, or no to cancel.", {state().confirm_what}));
      return;
    }
    if (command.kind != K::kYes && command.kind != K::kNo) {
      ClearConfirmation();
    }
    if (command.kind != K::kChoose && command.kind != K::kRepeat &&
        command.kind != K::kStopSpeaking && command.kind != K::kHelp &&
        command.kind != K::kSpeakFaster && command.kind != K::kSpeakSlower &&
        command.kind != K::kVerbosity) {
      state().offered.clear();
      DropOfferContext();
    }
    // The browser's list read last, or its menu that shows, hears a choice
    // first (voice_browser_logic.h).
    if (PlanBrowserFirst(command, *this)) {
      return;
    }

    switch (command.kind) {
      case K::kUnknown:
        Unknown(command, depth, confirming);
        break;
      case K::kRefused:
        Say(command.refusal == RefusalReason::kTooLong
                ? "That was too long for me. Say it in fewer words."
                : "I couldn't read that. Say it again.");
        break;

      // Navigation.
      case K::kOpenSite:
        OpenSite(command);
        break;
      case K::kSearch:
        Search(command);
        break;
      case K::kFindInPage:
        FindInPage(command.text, command.on_glued);
        break;
      case K::kBack:
        if (!env_.can_go_back) {
          Say("There's no page to go back to.");
          break;
        }
        Status("Going back");
        Add(CommandStep(BrowserCommand::kBack));
        Add(WaitStep(FollowUpKind::kAnnouncePage, std::string()));
        break;
      case K::kForward:
        if (!env_.can_go_forward) {
          Say("There's no page to go forward to.");
          break;
        }
        Status("Going forward");
        Add(CommandStep(BrowserCommand::kForward));
        Add(WaitStep(FollowUpKind::kAnnouncePage, std::string()));
        break;
      case K::kReload:
        Status("Reloading");
        Add(CommandStep(BrowserCommand::kReload));
        Add(WaitStep(FollowUpKind::kAnnouncePage, std::string()));
        break;
      case K::kStopLoading:
        Add(CommandStep(BrowserCommand::kStopLoading));
        Say("Stopped loading.");
        break;
      case K::kHome:
        Status("Going home");
        Add(CommandStep(BrowserCommand::kHome));
        Add(WaitStep(FollowUpKind::kAnnouncePage, std::string()));
        break;
      case K::kNextPage:
        NextPage();
        break;
      case K::kNewTab:
        Add(Step(VoiceStepKind::kNewTab));
        Say("New tab.");
        break;
      case K::kCloseTab:
        CloseTab(command);
        break;
      case K::kSwitchTab:
        SwitchTab(command);
        break;

      // Viewing.
      case K::kScrollDown:
        Scroll(PageScroll::kDown, command, "Down.");
        break;
      case K::kScrollUp:
        Scroll(PageScroll::kUp, command, "Up.");
        break;
      case K::kScrollLeft:
        Scroll(PageScroll::kLeft, command, "Left.");
        break;
      case K::kScrollRight:
        Scroll(PageScroll::kRight, command, "Right.");
        break;
      case K::kScrollToTop:
        Scroll(PageScroll::kTop, command, "Top of the page.");
        break;
      case K::kScrollToBottom:
        Scroll(PageScroll::kBottom, command, "Bottom of the page.");
        break;
      case K::kZoomIn:
        Add(CommandStep(BrowserCommand::kZoomIn));
        Say("Zoomed in.");
        break;
      case K::kZoomOut:
        Add(CommandStep(BrowserCommand::kZoomOut));
        Say("Zoomed out.");
        break;
      case K::kZoomReset:
        Add(CommandStep(BrowserCommand::kZoomReset));
        Say("Normal size.");
        break;

      // Media.
      case K::kPlay:
      case K::kResume:
        if (command.kind == K::kResume && ResumesReading()) {
          Read(ReadOp::kResume);
          break;
        }
        Play();
        break;
      case K::kPause:
        if (env_.reading == VoiceEnvironment::Reading::kReading) {
          // The new command stopped the reading; its place is kept.
          Status("Paused reading");
          Say("Paused. Say continue reading to go on.");
          break;
        }
        if (!env_.media_playing) {
          Say("Nothing is playing.");
          break;
        }
        Add(MediaStep(MediaCommand::kPause));
        Say("Paused.");
        break;
      case K::kVolumeUp:
      case K::kVolumeDown:
        Volume(command.kind == K::kVolumeUp);
        break;
      case K::kSetVolume:
        PlanVolumeLevel(command.level, *this);
        break;
      case K::kMute:
      case K::kUnmute:
        Mute(command.kind == K::kMute);
        break;
      case K::kSkipForward:
      case K::kSkipBack: {
        if (!env_.media_session) {
          Say("Nothing is playing.");
          break;
        }
        const int seconds =
            command.seconds > 0 ? command.seconds : kDefaultSkipSeconds;
        const bool forward = command.kind == K::kSkipForward;
        Add(MediaStep(MediaCommand::kSeek, forward ? seconds : -seconds));
        Say(Tr(forward ? "Skipped ahead {0}." : "Went back {0}.",
               {SpokenLength(seconds, env_.language)}));
        break;
      }
      case K::kRestart:
        if (!env_.media_session) {
          Say("Nothing is playing.");
          break;
        }
        Add(MediaStep(MediaCommand::kSeekToStart));
        Say("From the start.");
        break;
      case K::kNextTrack:
      case K::kPreviousTrack:
        if (PlayerNext(command.kind == K::kNextTrack)) {
          break;
        }
        if (!env_.media_session) {
          Say("Nothing is playing.");
          break;
        }
        Add(MediaStep(command.kind == K::kNextTrack
                          ? MediaCommand::kNextTrack
                          : MediaCommand::kPreviousTrack));
        Say(command.kind == K::kNextTrack ? "Next." : "Previous.");
        break;
      case K::kFullScreen:
        FullScreen();
        break;
      case K::kExitFullScreen:
        if (!env_.fullscreen) {
          Say("It isn't full screen.");
          break;
        }
        Add(CommandStep(BrowserCommand::kToggleFullScreen));
        Say("Left full screen.");
        break;
      case K::kCaptionsOn:
      case K::kCaptionsOff:
        Captions(command.kind == K::kCaptionsOn);
        break;
      case K::kSpeedUp:
      case K::kSlowDown:
        // While the browser reads, "faster" is its reading speed.
        if (env_.reading != VoiceEnvironment::Reading::kNone) {
          SpeechRate(command.kind == K::kSpeedUp);
          break;
        }
        PlanPlaybackRate(command.kind, 0, *this);
        break;
      case K::kNormalSpeed:
        PlanPlaybackRate(command.kind, 0, *this);
        break;
      case K::kSkipAd:
        SkipAd();
        break;

      // Reading.
      case K::kReadPage:
        Read(ReadOp::kPage);
        break;
      case K::kReadFromHere:
        Read(ReadOp::kFromHere);
        break;
      case K::kReadHeadings:
        ReadHeadings();
        break;
      case K::kReadLinks:
        ReadLinks();
        break;
      case K::kReadResults:
        if (!ReadResults(std::string())) {
          Say("There's no list of results on this page.");
        }
        break;
      case K::kReadTitle:
        Say(map_.title.empty()
                ? std::string("This page has no title.")
                : Tr("The title is: {0}.", {PageText(map_.title)}));
        break;
      case K::kReadSelection:
        Read(ReadOp::kSelection);
        break;
      case K::kReadSection:
        Read(ReadOp::kSection, PageText(command.text));
        break;
      case K::kAskPage:
        AskPage(command);
        break;
      case K::kDescribeScreen:
        Describe();
        break;
      case K::kNextHeading:
        Read(ReadOp::kNextHeading);
        break;
      case K::kPreviousHeading:
        Read(ReadOp::kPreviousHeading);
        break;
      case K::kNextParagraph:
        Read(ReadOp::kNextParagraph);
        break;
      case K::kPreviousParagraph:
        Read(ReadOp::kPreviousParagraph);
        break;
      case K::kNextLink:
      case K::kPreviousLink:
        MoveLink(command.kind == K::kNextLink);
        break;
      case K::kNextItem:
      case K::kPreviousItem:
        MoveItem(command.kind == K::kNextItem);
        break;

      // Choosing.
      case K::kChoose:
        Choose(command.choice, command.verb,
               command.or_type ? &command : nullptr);
        break;
      case K::kShowNumbers:
      case K::kHideNumbers: {
        const bool show = command.kind == K::kShowNumbers;
        state().numbers_shown = show;
        VoiceStep step = Step(VoiceStepKind::kShowNumbers);
        step.flag = show;
        Add(std::move(step));
        Say(show ? "Numbers on." : "Numbers off.");
        break;
      }

      // Dictation.
      case K::kType:
      case K::kNewLine:
      case K::kDeleteLastWord:
      case K::kClearField:
      case K::kReadBack:
      case K::kSubmit:
      case K::kRewriteField:
        Dictation(command);
        break;

      // Conversation.
      case K::kYes:
        if (!confirming) {
          ClearConfirmation();
          Say("There's nothing to confirm.");
          break;
        }
        Status(Tr("Going ahead: {0}", {state().confirm_what}));
        for (VoiceStep& step : state().confirm_steps) {
          if (step.kind == VoiceStepKind::kSpeak) {
            Say(step.text);
          } else {
            Add(std::move(step));
          }
        }
        ClearConfirmation();
        break;
      case K::kNo:
        // The planner's question (PlanPlannerQuestion()) and the
        // activation guard's (PlanPageRequestQuestion()) hear their "no".
        if (confirming) {
          for (const VoiceStep& held : state().confirm_steps) {
            if (held.kind == VoiceStepKind::kPlannerAnswer ||
                held.kind == VoiceStepKind::kPageRequestAnswer) {
              VoiceStep no = held;
              no.flag = false;
              Add(std::move(no));
              break;
            }
          }
        }
        {
          const std::string declined = Declined(confirming);
          ClearConfirmation();
          Say(declined);
        }
        break;
      case K::kCancel:
        Status("Cancelled");
        Say("Cancelled.");
        break;
      case K::kStop:
      case K::kStopSpeaking:
        // The glue already stopped speech and whatever was running.
        Status("Stopped");
        break;
      case K::kUndo:
        PlanUndo(*this);
        break;
      case K::kRepeat:
        if (state().last_spoken.empty()) {
          Say("I haven't said anything yet.");
        } else {
          const std::vector<std::string> last = state().last_spoken;
          Say(last);
        }
        break;
      case K::kHelp:
        Help();
        break;
      case K::kWhereAmI:
        WhereAmI();
        break;
      case K::kSpeakFaster:
      case K::kSpeakSlower:
        SpeechRate(command.kind == K::kSpeakFaster);
        break;
      case K::kVerbosity:
        SetVerbosity(command.verbosity);
        break;
      case K::kCorrection: {
        if (depth > 0) {
          Say("I couldn't read that. Say it again.");
          break;
        }
        // What the user meant, parsed again in the same context.
        const VoiceCommand corrected = ParseVoiceCommand(
            command.text, ContextFor(state(), map_, env_));
        Plan(corrected, depth + 1);
        break;
      }

      // Learning (§6.8).
      case K::kRememberRoutine:
        RememberRoutine(command.text);
        break;
      case K::kRunRoutine:
        RunRoutine(command.text);
        break;
      case K::kForgetRoutine:
        ForgetRoutine(command.text);
        break;
      case K::kListRoutines:
        ListRoutines();
        break;
      case K::kForgetWord:
        ForgetWord(command.text);
        break;
      case K::kForgetLearning:
        ForgetLearning();
        break;
      case K::kRememberPreference:
        RememberPreference(command.text);
        break;
      case K::kForgetPreference:
        ForgetPreference(command.text);
        break;
      case K::kForgetPreferences:
        ForgetPreference(std::string());
        break;
      case K::kListPreferences:
        ListPreferences();
        break;

      // Voice mode itself.
      case K::kVoiceModeOn: {
        if (env_.listening) {
          Say("I'm already listening.");
          break;
        }
        Status("Turning on voice mode");
        VoiceStep on = Step(VoiceStepKind::kSetVoiceMode);
        on.flag = true;
        Add(std::move(on));
        break;
      }
      case K::kVoiceModeOff: {
        if (!env_.listening) {
          Say("I'm not listening now.");
          break;
        }
        // A user who has only their voice can't turn it back on by voice:
        // ask first.
        VoiceStep said = Step(VoiceStepKind::kSpeak);
        said.text = "Voice mode is off.";
        VoiceStep off = Step(VoiceStepKind::kSetVoiceMode);
        off.flag = false;
        std::vector<VoiceStep> steps;
        steps.push_back(std::move(said));
        steps.push_back(std::move(off));
        Say("After this I won't hear you until voice mode is turned on "
            "again with the Voice button in the toolbar, or in settings.");
        AskToConfirm(std::move(steps), "turn off voice mode");
        break;
      }

      // The rest of the browser (voice_browser_logic.h).
      case K::kSetSpeed:
      case K::kStartOver:
      case K::kNextMatch:
      case K::kPreviousMatch:
      case K::kBookmarkPage:
      case K::kRemoveBookmark:
      case K::kListBookmarks:
      case K::kOpenBookmark:
      case K::kListHistory:
      case K::kReopenTab:
      case K::kOpenFromHistory:
      case K::kListDownloads:
      case K::kOpenDownload:
      case K::kOpenSettings:
      case K::kAlwaysListening:
      case K::kProtectedSetting:
      case K::kNewWindow:
      case K::kCloseWindow:
      case K::kSwitchWindow:
      case K::kAskAI:
      case K::kOpenAIChat:
      case K::kShowBrowserButtons:
      case K::kOpenMenu:
      case K::kCloseMenu:
      case K::kTranslatePage:
      case K::kShowOriginal:
      case K::kFindInMemory:
      case K::kTidyTabs:
      case K::kUngroupTabs:
      case K::kCompareTabs:
      case K::kBackgroundTask:
      case K::kStopBackgroundTask:
      case K::kShowBackgroundTask:
      case K::kCheckMail:
      case K::kOpenMail:
      case K::kCheckCalendar:
      case K::kOpenCalendar:
      case K::kWebAnswer:
      case K::kSwitchApp:
      case K::kOpenApp:
      // Keys, the clipboard and the grid, on the page (desktop control
      // takes them when another app is in front).
      case K::kClickHere:
      case K::kRightClickHere:
        PlanBrowserCommand(command, *this);
        break;
      case K::kPressKeys:
        // "Press up" with vote buttons "Up" and "Down": the button.
        if (KeyNameMayNameAThing(command, depth, confirming) &&
            PressNameAlone(command.text)) {
          break;
        }
        PlanBrowserCommand(command, *this);
        break;
      case K::kSelectAll:
      case K::kCopy:
      case K::kCut:
      case K::kPaste:
      case K::kShowGrid:
        if (depth == 0 && !confirming &&
            EditWordNamesAThing(command, select_prompt_waits)) {
          break;
        }
        PlanBrowserCommand(command, *this);
        break;
    }
  }

  // The list's options were just read ("<name> list ... Say choose, then
  // one."), on this page, within kSelectPromptMs.
  bool SelectPromptWaits() {
    const ConversationState& s = state();
    const int64_t since = env_.now_ms - s.select_prompt_ms;
    return s.select_prompt_ms >= 0 && since >= 0 && since <= kSelectPromptMs &&
           s.select_page_id == env_.page_id && s.select.valid();
  }

  // Before they were commands, "copy", "cut", "paste" and "show grid" said
  // alone were a name, and "select all" a choice: the one thing on the
  // page named so is pressed as before (a code block's "Copy", a "Grid
  // view" toggle, a mail list's "Select all" check box, a search's "All"
  // tab), while no list waits for an answer (NoListAnswerWaits(); the
  // page's numbers may show). The edit words name a thing only while no
  // text field has the focus: there they are the edit commands. "Select
  // all" (or "todo") answering a list read or a list's options chooses its
  // "All". Whole names only (MatchOptions::whole_name_only), but for the
  // grid: a thing named with the word ("Grid view"). Anything else is the
  // edit command or the grid's answer.
  bool EditWordNamesAThing(const VoiceCommand& command,
                           bool select_prompt_waits) {
    const ParseContext context = ContextFor(state(), map_, env_);
    const std::string words = CommandWords(command.heard, context);
    std::vector<std::string_view> said;
    for (size_t at = 0; at < words.size();) {
      size_t space = words.find(' ', at);
      if (space == std::string::npos) {
        space = words.size();
      }
      said.push_back(std::string_view(words).substr(at, space - at));
      at = space + 1;
    }
    const bool may_name = NoListAnswerWaits();
    switch (command.kind) {
      case K::kCopy:
      case K::kCut:
      case K::kPaste:
        return said.size() == 1 && may_name && !context.text_field_focused &&
               PressNameAlone(words);
      case K::kShowGrid: {
        // "Show grid", "show me the grid": "grid". The mouse grid named so
        // is the grid.
        if (said.size() < 2 || !may_name ||
            std::find_if(said.begin(), said.end(), [](std::string_view w) {
              return w == "mouse" || w == "raton";
            }) != said.end()) {
          return false;
        }
        const std::string grid(said.back());
        return PressNameAlone(grid) || PressNamedWith(grid);
      }
      case K::kSelectAll:
        break;
      default:
        return false;
    }
    // "Select all", "selecciona todo" answering a list's options or a list
    // read: the word after the verb, its "All".
    if (said.size() == 2 && (select_prompt_waits || context.expecting_choice)) {
      const std::optional<ChoiceRef> ref = ParseChoiceRef(
          std::string(said[1]), env_.language, /*bare_numbers=*/false);
      if (ref && ref->kind == ChoiceRef::Kind::kDescription) {
        if (select_prompt_waits && ChooseOption(*ref, /*any_select=*/false,
                                                /*whole_name_only=*/true)) {
          return true;
        }
        if (context.expecting_choice && ChooseFromListRead(*ref)) {
          return true;
        }
      }
    }
    if (!may_name || context.text_field_focused) {
      return false;
    }
    // The page's own select-all control, named as said ("Select all"); in
    // Spanish named with the infinitive, however the verb was said
    // ("Seleccionar todo" for "selecciona todo"). Then its "All" ("Todo").
    if (said.size() >= 2) {
      if (PressNameAlone(words)) {
        return true;
      }
      if (env_.language == Language::kSpanish && said[0] != "seleccionar" &&
          said[0].starts_with("seleccion") &&
          PressNameAlone("seleccionar" + words.substr(said[0].size()))) {
        return true;
      }
    }
    return said.size() == 2 && PressNameAlone(std::string(said[1]));
  }

  // "Select all" answering the page's list read (not the tabs'): its item
  // named |ref| wholly, chosen.
  bool ChooseFromListRead(const ChoiceRef& ref) {
    const ConversationState& s = state();
    if (!ListValid(s, env_) || s.list == ListContext::kTabs) {
      return false;
    }
    Attempt attempt;
    attempt.set = ContextSet();
    attempt.context = s.list;
    if (s.list == ListContext::kPageList) {
      attempt.list = FindList(map_, s.list_container, s.list_label);
    }
    if (attempt.set.empty()) {
      return false;
    }
    MatchOptions options;
    options.language = env_.language;
    options.whole_name_only = true;
    const ChoiceMatch match =
        MatchSpokenChoice(ref, attempt.set.candidates, options);
    if (match.outcome != ChoiceOutcome::kUnique) {
      return false;
    }
    Chosen(attempt, match.index, ChoiceVerb::kSelect);
    return true;
  }

  // Whether no list waits for an answer: neither one read from the page
  // ("3 items. Say a number or a name.") nor the browser's own list or
  // menu. The page's numbers may show: they number the same things a name
  // names.
  bool NoListAnswerWaits() {
    const ConversationState& s = state();
    return !(s.expecting_choice && ListValid(s, env_)) &&
           !BrowserListValid(s, env_) && !env_.browser.menu_open;
  }

  // "Press up", "tap enter", "pulsa arriba": a key's bare name said with
  // the verb alone (KeyNameAlone(); VoiceCommand::verb kClick) may be the
  // name of a thing on the page, as it was before keys were commands: vote
  // buttons "Up" and "Down", a link "Arriba", an age gate's "Enter"
  // (PressNameAlone() decides). Not while a text field has the focus (the
  // key is meant there) or a list waits for an answer, nor said to a
  // question or inside another command.
  bool KeyNameMayNameAThing(const VoiceCommand& command,
                            int depth,
                            bool confirming) {
    return command.kind == K::kPressKeys && depth == 0 && !confirming &&
           command.verb == ChoiceVerb::kClick &&
           KeyNameAlone(command.text, env_.language) &&
           !FieldInFocus(state(), map_, env_) && NoListAnswerWaits();
  }

  // ---- The browser's lists ----------------------------------------------

  void BrowserItems(const VoiceStep& asked, std::vector<BrowserItem> items) {
    turn_.kind = K::kUnknown;
    if (env_.moltnet) {
      return;
    }
    PlanBrowserItemsRead(asked, std::move(items), *this);
  }

  // ---- The planner's questions ------------------------------------------

  void SiteQuestion(std::string_view intro) {
    turn_.kind = K::kUnknown;
    if (env_.moltnet) {
      return;
    }
    state().expecting_site = true;
    state().site_question_page_id = env_.page_id;
    state().site_question_expires_ms = env_.now_ms + kConfirmationTimeoutMs;
    Status("Which site would you like me to open?");
    if (!intro.empty()) {
      Say(intro);
    }
    Say("Which site would you like me to open?");
  }

  void PlannerQuestion(int question, std::string_view what) {
    turn_.kind = K::kUnknown;
    if (env_.moltnet || question <= 0) {
      return;
    }
    // The planner's words: model output and page text among them.
    const std::string text = PageText(what);
    VoiceStep yes = Step(VoiceStepKind::kPlannerAnswer);
    yes.index = question;
    yes.flag = true;
    std::vector<VoiceStep> steps;
    steps.push_back(std::move(yes));
    AskToConfirm(std::move(steps), text.empty() ? std::string("go on") : text);
  }

  void PageRequestQuestion(int question,
                           std::string_view said,
                           std::string_view verb) {
    turn_.kind = K::kUnknown;
    if (env_.moltnet || question <= 0) {
      return;
    }
    // The browser's words, with the page's site in them: cleaned again.
    Say(PageText(said));
    const std::string what = PageText(verb);
    VoiceStep yes = Step(VoiceStepKind::kPageRequestAnswer);
    yes.index = question;
    yes.flag = true;
    std::vector<VoiceStep> steps;
    steps.push_back(std::move(yes));
    AskToConfirm(std::move(steps),
                 what.empty() ? std::string("allow it") : what);
  }

  // ---- The browser's prompts --------------------------------------------

  void ReadPrompt(int id,
                  const voice::BrowserPrompt& prompt,
                  std::string_view word) {
    turn_.kind = K::kUnknown;
    if (env_.moltnet || id <= 0) {
      return;
    }
    // It takes the floor: what the loop asked is dropped.
    ClearConfirmation();
    const bool gesture = NeedsGesture(prompt.kind) && !prompt.malicious;
    DropPrompt();
    PendingPrompt& pending = state().prompt;
    pending.id = id;
    pending.kind = prompt.kind;
    pending.language = prompt.language;
    pending.word = gesture ? std::string(word) : std::string();
    pending.malicious = prompt.malicious;
    pending.screen_shared = gesture && prompt.screen_shared;
    pending.expires_ms = env_.now_ms + PromptWindowMs(prompt.kind);
    Status(prompt.kind == PromptKind::kPermission ? "Permission request"
                                                  : "Waiting for your answer");
    SayWithWord(PromptSpeech(prompt, pending.word),
                PromptSpeech(prompt, pending.word.empty()
                                         ? std::string_view()
                                         : WordOnScreen(prompt.language)));
  }

  // Says |said|, which holds the waiting prompt's word, and keeps it with
  // |without|, its twin without the word (voice_gesture_channel.h): the
  // glue says the twin wherever the word can't be said, and observers only
  // get the twin. Kept as it will be said (cleaned until cleaning changes
  // nothing), so "repeat" finds it too; otherwise only the twin is said.
  void SayWithWord(std::string said, std::string without) {
    PendingPrompt& pending = state().prompt;
    without = SpeechSafeText(without, kMaxSpokenTextChars);
    if (pending.word.empty() || said == without) {
      Say(std::move(said));
      return;
    }
    bool settled = false;
    for (int i = 0; i < 3 && !settled; ++i) {
      std::string again = SpeechSafeText(said, kMaxSpokenTextChars);
      settled = again == said;
      said = std::move(again);
    }
    if (!settled || said.empty()) {
      Say(std::move(without));
      return;
    }
    NoteWordText(pending, WordText{said, without});
    Say(std::move(said));
  }

  void PromptGone(int id, std::string_view said) {
    turn_.kind = K::kUnknown;
    if (state().prompt.id != 0 && state().prompt.id == id) {
      DropPrompt();
    }
    if (!said.empty()) {
      Say(said);
    }
  }

  // Whether |command| answered the browser's waiting prompt.
  bool AnswerBrowserPrompt(const VoiceCommand& command) {
    PendingPrompt& prompt = state().prompt;
    if (!PromptWaits(prompt, env_.now_ms)) {
      if (prompt.id != 0) {
        DropPrompt();
      }
      return false;
    }
    const PromptReply reply = PromptReplyFor(command, env_, state());
    if (reply.answer == PromptAnswer::kNone) {
      return false;
    }
    VoiceStep step = Step(VoiceStepKind::kPromptAnswer);
    step.index = prompt.id;
    step.prompt_answer = reply.answer;
    // Page text came after the prompt, or was being read as this was said:
    // what allows or accepts may be meant for page text that imitated a
    // prompt. The browser reads its own question again first
    // (voice_prompts.h).
    if (AllowsOrAccepts(reply.answer) &&
        (prompt.after_page_text ||
         env_.reading == VoiceEnvironment::Reading::kReading)) {
      step.text = command.heard;
      step.flag = true;
      Status("Waiting for your answer");
      Add(std::move(step));
      return true;
    }
    switch (reply.answer) {
      case PromptAnswer::kNone:
        return false;
      case PromptAnswer::kDictate:
        prompt.answer_text = reply.text;
        Say(ReplySpeech(prompt, reply));
        return true;
      case PromptAnswer::kSayAgain:
        // The browser gives the prompt and its word a little more time,
        // for what the microphone heard cleanly
        // (VoiceBrowserPrompts::GiveMoreTime()).
        if (NeedsGesture(prompt.kind)) {
          Add(std::move(step));
        }
        SayWithWord(ReplySpeech(prompt, reply),
                    ReplySpeechWithoutWord(prompt, reply));
        return true;
      case PromptAnswer::kNeedWord:
      case PromptAnswer::kCantAllow:
        SayWithWord(ReplySpeech(prompt, reply),
                    ReplySpeechWithoutWord(prompt, reply));
        return true;
      case PromptAnswer::kAllow:
      case PromptAnswer::kWrongWord:
        // The browser checks the word, with how it was heard, and says
        // what came of it.
        step.text = command.heard;
        Status("Checking the word");
        Add(std::move(step));
        return true;
      case PromptAnswer::kRefuse:
      case PromptAnswer::kAccept:
      case PromptAnswer::kDecline:
        step.text = prompt.kind == PromptKind::kTextPrompt ? prompt.answer_text
                                                           : std::string();
        Status(ReplySpeech(prompt, reply));
        Add(std::move(step));
        Say(ReplySpeech(prompt, reply));
        DropPrompt();
        return true;
    }
    return false;
  }

  // The waiting prompt goes: what it said with its word stays for "repeat"
  // only as its twin (ForgetWordTexts()).
  void DropPrompt() {
    ForgetWordTexts(state().prompt, state().last_spoken);
    state().prompt = PendingPrompt();
  }

  // ---- Follow-ups --------------------------------------------------------

  void FollowUp(const VoiceStep& wait) {
    turn_.kind = K::kUnknown;
    if (env_.moltnet) {
      return;
    }
    // The wait ended: a navigation asked for on this very page opened
    // nothing (undo).
    SettleUndo(state().browser.undo, env_.page_id, env_.active_tab,
               /*page_loaded=*/true);
    if (!wait.preface.empty()) {
      Say(wait.preface);
    }
    const std::string title = PageText(map_.title);
    switch (wait.follow_up) {
      case FollowUpKind::kNone:
        break;
      case FollowUpKind::kAnnounceOpened:
        Status(Tr("Opened {0}", {wait.subject}));
        Say(Tr("{0} is open.", {wait.subject}));
        break;
      case FollowUpKind::kAnnouncePage: {
        Say(title.empty() ? std::string("The page is open.") : title + ".");
        if (const PageList* list = MainList(map_)) {
          SetListContext(ListContext::kPageList, list);
          state().expecting_choice = true;
          Say(CountOf(list->entries.size(), Tr("item"), Tr("items")) + ". " +
              std::string(ChooseHint(env_.language)));
        }
        break;
      }
      case FollowUpKind::kReadResults:
        if (!ReadResults(wait.subject)) {
          Say(title.empty()
                  ? Tr("The page is open, but I can't find a list of results "
                       "there.")
                  : Tr("{0} is open, but I can't find a list of results "
                       "there.",
                       {title}));
        }
        break;
      case FollowUpKind::kPlayOpened:
        if (env_.media_playing) {
          Status(Tr("Playing: {0}", {wait.subject}));
          Say(Tr("Playing {0}.", {wait.subject}));
        } else if (const PageMedia* player = Locate(SitePart::kPlayer).media) {
          const PageMedia& media = *player;
          Add(NodeStep(VoiceStepKind::kPlayMedia, media.handle, wait.subject));
          Status(Tr("Playing: {0}", {wait.subject}));
          Say(Tr("Playing {0}.", {wait.subject}));
        } else {
          Say(title.empty() ? std::string("The page is open.")
                            : Tr("{0} is open.", {title}));
        }
        break;
      case FollowUpKind::kSummarizeVideo:
        if (env_.web_page) {
          AskVideo();
        }
        break;
    }
  }

 private:
  // Lists, fields, cursors and confirmations of another page are gone.
  void ForgetOtherPages() {
    ConversationState& s = state();
    if (!ListValid(s, env_)) {
      s.list = ListContext::kNone;
      s.list_container = PageNodeHandle();
      s.list_label.clear();
      s.offered.clear();
      s.current_position = 0;
      s.expecting_choice = false;
    }
    if (s.field_page_id != env_.page_id) {
      s.field = PageNodeHandle();
      s.field_page_id = -1;
    }
    if (s.cursor_page_id != env_.page_id) {
      s.heading_cursor = 0;
      s.link_cursor = 0;
      s.cursor_page_id = env_.page_id;
    }
  }

  // Every item, or the tabs, are a list to choose from only while close
  // ones are offered from them; after that, choosing goes back to the
  // page's lists.
  void DropOfferContext() {
    ConversationState& s = state();
    if ((s.list == ListContext::kItems || s.list == ListContext::kTabs) &&
        s.offered.empty()) {
      s.list = ListContext::kNone;
      s.current_position = 0;
      s.expecting_choice = false;
    }
  }

  void ClearConfirmation() {
    ConversationState& s = state();
    s.confirming = false;
    s.confirm_steps.clear();
    s.confirm_what.clear();
    s.confirm_page_id = -1;
    s.confirm_expires_ms = 0;
  }

  void SetListContext(ListContext context, const PageList* list) {
    ConversationState& s = state();
    if (s.list != context || s.list_page_id != env_.page_id ||
        (list && !(s.list_container == list->container))) {
      s.current_position = 0;
    }
    s.list = context;
    s.list_page_id = env_.page_id;
    s.list_container = list ? list->container : PageNodeHandle();
    s.list_label = list ? list->label : std::string();
    s.offered.clear();
    // The page's list is the one to choose from now, not the browser's.
    s.browser.list = BrowserListKind::kNone;
    s.browser.items.clear();
    s.browser.offered.clear();
  }

  // The candidates of the state's list, on this page.
  CandidateSet ContextSet() {
    const ConversationState& s = state();
    switch (s.list) {
      case ListContext::kNone:
        return CandidateSet();
      case ListContext::kPageList:
        if (const PageList* list =
                FindList(map_, s.list_container, s.list_label)) {
          return CandidatesFromList(map_, *list, s.numbers_shown);
        }
        return CandidateSet();
      case ListContext::kItems:
        return CandidatesFromItems(map_);
      case ListContext::kLinks:
        return CandidatesFromLinks(map_, s.numbers_shown);
      case ListContext::kHeadings:
        return CandidatesFromHeadings(map_);
      case ListContext::kTabs:
        return CandidatesFromTabs(env_.tabs);
    }
    return CandidateSet();
  }

  // ---- Choosing ----------------------------------------------------------

  struct Attempt {
    CandidateSet set;
    ListContext context = ListContext::kNone;
    // Into |map_|, which outlives the planner.
    MOLT_RAW_PTR_EXCLUSION const PageList* list = nullptr;
    // For a subset: the index in the context's set of each candidate.
    std::vector<size_t> base;
    bool uses_current = false;
  };

  // Whether |command|, said over voice mode's own voice, may run now: a
  // choice from the page's list the browser read or offered (an item of it,
  // or of the close ones offered from every item), with no prompt,
  // confirmation, question or list of the browser's own waiting for an
  // answer (VoiceEnvironment::list_choice_only).
  bool ChoosesFromListRead(const VoiceCommand& command) {
    const ConversationState& s = state();
    return command.kind == K::kChoose && ListValid(s, env_) &&
           s.list != ListContext::kTabs &&
           !PromptWaits(s.prompt, env_.now_ms) && !ConfirmationValid(s, env_) &&
           !SiteQuestionWaits(s, env_.now_ms) && !env_.browser.menu_open &&
           !BrowserListValid(s, env_);
  }

  // |or_type|: "pick John Brown" said into a focused text field
  // (VoiceCommand::or_type), typed there when nothing is so named.
  void Choose(const ChoiceRef& spoken_ref,
              ChoiceVerb verb,
              const VoiceCommand* or_type = nullptr) {
    ConversationState& s = state();
    // Said over voice mode's own voice: the list read or offered only.
    const bool list_only = env_.list_choice_only;
    // "Play number seven" with no numbers on screen: the user can't see
    // the items' numbers, so the seventh of the page's results (as "the
    // seventh one"), when the page has them.
    ChoiceRef ref = spoken_ref;
    if (ref.kind == ChoiceRef::Kind::kNumber && !s.numbers_shown &&
        s.list == ListContext::kNone && ref.number > 0 &&
        Locate(SitePart::kResultList, /*record=*/false).list) {
      ref.kind = ChoiceRef::Kind::kPosition;
      ref.ordinal = ref.number;
      ref.from_end = false;
    }
    if (verb == ChoiceVerb::kDefault && !s.offered.empty()) {
      verb = s.offered_verb;
    }
    std::vector<Attempt> attempts;
    if (s.list != ListContext::kNone) {
      CandidateSet base = ContextSet();
      if (!s.offered.empty() && !OfferStillHolds(base)) {
        // What was read out names other things now (the page, or a frame
        // in it, changed since): an answer to it would choose one the
        // user didn't hear.
        s.offered.clear();
        s.offered_handles.clear();
        s.expecting_choice = false;
        Say("The page changed since I asked. Say it again.");
        return;
      }
      if (!s.offered.empty()) {
        Attempt subset;
        subset.set = SubsetOf(base, s.offered);
        subset.context = s.list;
        subset.base = s.offered;
        attempts.push_back(std::move(subset));
      }
      // Said over voice mode's own voice, an answer to what it offered is
      // one of those: the rest of the list wasn't read out (the reading
      // heard back as "living" chose a video it never named).
      if (!list_only || s.offered.empty()) {
        Attempt full;
        full.set = std::move(base);
        full.context = s.list;
        full.uses_current = true;
        if (s.list == ListContext::kPageList) {
          full.list = FindList(map_, s.list_container, s.list_label);
        }
        attempts.push_back(std::move(full));
      }
    } else if (ref.kind != ChoiceRef::Kind::kNumber) {
      if (const PageList* list =
              Locate(SitePart::kResultList, /*record=*/false).list) {
        Attempt main;
        main.set = CandidatesFromList(map_, *list, s.numbers_shown);
        main.context = ListContext::kPageList;
        main.list = list;
        attempts.push_back(std::move(main));
      }
    }
    // Every item, after the list: for a description ("the search box"), for
    // a number shown on screen, or when no list was read. A position or a
    // number the browser read out stays within its list.
    const bool items_too =
        s.list == ListContext::kNone ||
        ref.kind == ChoiceRef::Kind::kDescription ||
        (ref.kind == ChoiceRef::Kind::kNumber && s.numbers_shown);
    if (items_too && !list_only && s.list != ListContext::kItems &&
        s.list != ListContext::kTabs) {
      Attempt items;
      items.set = CandidatesFromItems(map_);
      items.context = ListContext::kItems;
      attempts.push_back(std::move(items));
    }

    // "Choose France" after "click country": that list's options first.
    if (!list_only && ChooseOption(ref, /*any_select=*/false)) {
      return;
    }
    NoMatchReason reason = NoMatchReason::kNoCandidates;
    bool first = true;
    for (Attempt& attempt : attempts) {
      if (attempt.set.empty()) {
        continue;
      }
      MatchOptions options;
      options.language = env_.language;
      options.current_position = attempt.uses_current ? s.current_position : 0;
      // Over voice mode's own voice, a name must name its item well in a
      // list read out; among the few just offered, the usual bar does: a
      // weak name ("living") names none of them, and "The Live AWAN" (the
      // recognizer's "the Live Aid one") names one at 0.68.
      if (list_only && attempt.base.empty()) {
        options.min_score = kOverOwnVoiceMinScore;
      }
      const ChoiceMatch match =
          MatchSpokenChoice(ref, attempt.set.candidates, options);
      if (match.outcome == ChoiceOutcome::kUnique) {
        Chosen(attempt, match.index, verb);
        return;
      }
      if (match.outcome == ChoiceOutcome::kAmbiguous) {
        Offer(attempt, match.close, verb);
        return;
      }
      if (first) {
        reason = match.reason;
        first = false;
      }
      if (match.reason == NoMatchReason::kNoCurrentItem ||
          match.reason == NoMatchReason::kEmptyReference) {
        break;
      }
    }
    // Not in the list read: asked for again once the browser is quiet,
    // when everything else can have it.
    if (list_only) {
      SayAgainOnceQuiet();
      return;
    }
    // Nothing on the page is called that: an option of one of its lists.
    if (ChooseOption(ref, /*any_select=*/true)) {
      return;
    }
    // Nor that: "pick John Brown" in a focused text field was "type John
    // Brown" (the recognizer's hearing of it in the spoken suite's Phase 2
    // runs). Typing is undone with "undo"; a choice it might have been is
    // never pressed on a guess.
    if (or_type && ref.kind == ChoiceRef::Kind::kDescription &&
        (reason == NoMatchReason::kNothingMatched ||
         reason == NoMatchReason::kNoCandidates) &&
        !s.expecting_choice && FieldInFocus(s, map_, env_)) {
      VoiceCommand type = *or_type;
      type.kind = K::kType;
      Dictation(type);
      return;
    }
    // "Play the live aid version of Bohemian Rhapsody" where nothing is so
    // named: a task for the planner, which can search and then choose (it
    // says what NoMatch would where there is none). Not an answer to a
    // list the browser offered.
    if (verb == ChoiceVerb::kPlay && ref.kind == ChoiceRef::Kind::kDescription &&
        (reason == NoMatchReason::kNothingMatched ||
         reason == NoMatchReason::kNoCandidates) &&
        !s.expecting_choice && PlannerMayTakeIt()) {
      VoiceStep planner = Step(VoiceStepKind::kToPlanner);
      planner.text = turn_.heard;
      planner.preface = NoMatchText(ref, reason);
      Add(std::move(planner));
      return;
    }
    NoMatch(ref, reason);
  }

  // What a select chosen says: "Country list, set to Choose a country. Its
  // options: France, Spain, Italy, Germany. Say choose, then one."
  std::string SelectSpeech(const std::string& name, const PageItem& select) {
    std::string options;
    const size_t said = std::min(select.options.size(), kMaxSaidOptions);
    for (size_t i = 0; i < said; ++i) {
      options += (i ? ", " : "") + PageText(select.options[i]);
    }
    if (select.options.size() > said) {
      options = Tr("{0}, and {1} more",
                   {options, std::to_string(select.options.size() - said)});
    }
    const std::string value = PageText(select.value);
    return value.empty()
               ? Tr("{0} list. Its options: {1}. Say choose, then one.",
                    {name, options})
               : Tr("{0} list, set to {1}. Its options: {2}. Say choose, "
                    "then one.",
                    {name, value, options});
  }

  // Chooses the option |ref| names: of the select last chosen on this page,
  // or (|any_select|) of the one list on the page that has an option so
  // named. False when none does, clearly.
  bool ChooseOption(const ChoiceRef& ref,
                    bool any_select,
                    bool whole_name_only = false) {
    if (ref.kind != ChoiceRef::Kind::kDescription) {
      return false;
    }
    ConversationState& s = state();
    std::vector<const PageItem*> selects;
    if (!any_select) {
      if (!s.select.valid() || s.select_page_id != env_.page_id) {
        return false;
      }
      const PageItem* current = map_.ItemForHandle(s.select);
      if (current && current->kind == ItemKind::kSelect) {
        selects.push_back(current);
      }
    } else {
      for (const PageItem& item : map_.items) {
        if (item.kind == ItemKind::kSelect && !item.options.empty() &&
            !item.disabled) {
          selects.push_back(&item);
        }
      }
    }
    const PageItem* chosen_select = nullptr;
    std::string chosen;
    for (const PageItem* select : selects) {
      std::vector<ChoiceCandidate> candidates;
      for (size_t i = 0; i < select->options.size(); ++i) {
        ChoiceCandidate c;
        c.position = static_cast<int>(i + 1);
        c.role = ChoiceRole::kOption;
        c.title = select->options[i];
        candidates.push_back(std::move(c));
      }
      MatchOptions options;
      options.language = env_.language;
      options.min_score = any_select ? kOpenOnThePageMinScore : kMinChoiceScore;
      options.whole_name_only = whole_name_only;
      const ChoiceMatch match = MatchSpokenChoice(ref, candidates, options);
      if (match.outcome != ChoiceOutcome::kUnique) {
        continue;
      }
      if (chosen_select) {
        return false;  // two lists have it: "choose" one of them first
      }
      chosen_select = select;
      chosen = select->options[match.index];
    }
    if (!chosen_select) {
      return false;
    }
    VoiceStep step = NodeStep(VoiceStepKind::kSelectOption,
                              chosen_select->handle, PageText(chosen));
    step.text = chosen;
    Add(std::move(step));
    s.select = chosen_select->handle;
    s.select_page_id = env_.page_id;
    s.select_prompt_ms = -1;
    s.offered.clear();
    s.expecting_choice = false;
    Status(Tr("Chose {0}", {PageText(chosen)}));
    Say(Tr("Chose {0}.", {PageText(chosen)}));
    return true;
  }

  void Chosen(const Attempt& attempt, size_t index, ChoiceVerb verb) {
    ConversationState& s = state();
    const size_t base_index =
        attempt.base.empty() ? index : attempt.base[index];
    s.offered.clear();
    s.expecting_choice = false;
    if (attempt.context == ListContext::kItems ||
        attempt.context == ListContext::kTabs) {
      // An item or tab chosen by its name or number: the list read last
      // stays the one "the next one" moves through.
      DropOfferContext();
    } else {
      if (s.list != attempt.context ||
          (attempt.list && !(attempt.list->container == s.list_container))) {
        SetListContext(attempt.context, attempt.list);
      }
      // The chosen entry's position in the whole list, for "the next one".
      s.current_position = attempt.base.empty()
                               ? attempt.set.candidates[index].position
                               : static_cast<int>(base_index) + 1;
      if (attempt.context == ListContext::kPageList && attempt.list) {
        UsedList(*attempt.list);
      }
    }
    Act(attempt.set.targets[index], attempt.set.candidates[index], verb);
  }

  // Whether each choice offered is still at its place in |set|.
  bool OfferStillHolds(const CandidateSet& set) {
    const ConversationState& s = state();
    if (s.offered_handles.size() != s.offered.size()) {
      return false;
    }
    for (size_t i = 0; i < s.offered.size(); ++i) {
      if (s.offered[i] >= set.size() ||
          !(set.targets[s.offered[i]].handle == s.offered_handles[i])) {
        return false;
      }
    }
    return true;
  }

  // The nodes |indices| of |set| name, to tell later whether they moved.
  static std::vector<PageNodeHandle> HandlesOf(
      const CandidateSet& set,
      const std::vector<size_t>& indices) {
    std::vector<PageNodeHandle> handles;
    for (size_t i : indices) {
      handles.push_back(i < set.size() ? set.targets[i].handle
                                       : PageNodeHandle());
    }
    return handles;
  }

  void Offer(const Attempt& attempt,
             const std::vector<size_t>& close,
             ChoiceVerb verb) {
    ConversationState& s = state();
    std::vector<size_t> base;
    for (size_t i : close) {
      base.push_back(attempt.base.empty() ? i : attempt.base[i]);
    }
    if (s.list != attempt.context ||
        (attempt.list && !(attempt.list->container == s.list_container))) {
      SetListContext(attempt.context, attempt.list);
    }
    const CandidateSet context_set =
        attempt.base.empty() ? attempt.set : ContextSet();
    CandidateSet subset = SubsetOf(context_set, base);
    s.offered_handles = HandlesOf(context_set, base);
    s.offered = std::move(base);
    s.offered_verb = verb;
    s.expecting_choice = true;
    Status("Which one?");
    Say(OfferSpeech(subset, env_.language));
  }

  void NoMatch(const ChoiceRef& ref, NoMatchReason reason) {
    Say(NoMatchText(ref, reason));
  }

  std::string NoMatchText(const ChoiceRef& ref, NoMatchReason reason) const {
    switch (reason) {
      case NoMatchReason::kNoCandidates:
        return Tr("There's nothing here to choose from.");
      case NoMatchReason::kOutOfRange: {
        const int n = ref.kind == ChoiceRef::Kind::kNumber ? ref.number
                                                           : ref.ordinal;
        return Tr("There's no number {0} here. {1}",
                  {std::to_string(n), ChooseHint(env_.language)});
      }
      case NoMatchReason::kNoCurrentItem:
        return Tr("Choose one first: say a number or a name.");
      case NoMatchReason::kEmptyReference:
      case NoMatchReason::kNothingMatched:
      case NoMatchReason::kNone:
        break;
    }
    return Tr("Nothing here matches {0}. {1}",
              {Quoted(turn_.heard), ChooseHint(env_.language)});
  }

  // Whether what the loop doesn't do itself may go to the planner: not
  // while the browser's prompt waits for its word (a sentence holding the
  // word would hand it to the model, and the planner's words after the
  // prompt would make the word said next only read the question again:
  // prompt.after_page_text).
  bool PlannerMayTakeIt() const {
    const PendingPrompt& prompt = turn_.state.prompt;
    return !(PromptWaits(prompt, env_.now_ms) && NeedsGesture(prompt.kind) &&
             !prompt.word.empty());
  }

  // Asks before |steps| run when pressing |name| can't be undone; returns
  // whether it asked.
  bool Confirm(std::vector<VoiceStep> steps,
               const std::string& name,
               std::string_view label,
               std::string_view url) {
    if (!NeedsConfirmation(label, url, map_, env_.language) &&
        !NeedsConfirmation(name, std::string_view(), map_, env_.language)) {
      return false;
    }
    AskToConfirm(std::move(steps), Tr("press {0}", {name}));
    return true;
  }

  void AskToConfirm(std::vector<VoiceStep> steps,
                    const std::string& what) override {
    ConversationState& s = state();
    s.confirming = true;
    s.confirm_steps = std::move(steps);
    // "turn off voice mode", "go on": in the window's language too.
    s.confirm_what = Localized(env_.language, what);
    s.confirm_page_id = env_.page_id;
    s.confirm_expires_ms = env_.now_ms + kConfirmationTimeoutMs;
    Status(Tr("Say yes to {0}", {s.confirm_what}));
    Say(Tr("Say yes to {0}, or no to cancel.", {s.confirm_what}));
  }

  void SetCurrentItem(int number) override {
    VoiceStep step = Step(VoiceStepKind::kSetCurrentItem);
    step.index = number;
    Add(std::move(step));
  }

  void Act(const CandidateTarget& target,
           const ChoiceCandidate& candidate,
           ChoiceVerb verb) {
    const std::string name = PageText(candidate.title);
    if (target.source == CandidateSource::kTab) {
      SelectTab(target.index);
      return;
    }
    if (verb == ChoiceVerb::kRead || verb == ChoiceVerb::kDescribe) {
      if (target.handle.valid()) {
        Add(NodeStep(VoiceStepKind::kScrollIntoView, target.handle, name));
        SetCurrentItem(target.item_number);
      }
      Say(SpokenCandidate(candidate, Verbosity::kFull, env_.language) + ".");
      return;
    }
    if (target.source == CandidateSource::kHeading) {
      Add(NodeStep(VoiceStepKind::kScrollIntoView, target.handle, name));
      Say(Tr("Heading: {0}.", {name}));
      return;
    }
    if (!target.handle.valid()) {
      Say(Tr("{0}. There's nothing to open there.", {name}));
      return;
    }
    const PageItem* item = map_.ItemByNumber(target.item_number);
    const std::string label = item ? item->label : name;
    SetCurrentItem(target.item_number);
    switch (target.kind) {
      case ItemKind::kTextField: {
        Add(NodeStep(VoiceStepKind::kFocus, target.handle, name));
        if (item && item->credential != CredentialKind::kNone) {
          Say(
              Tr("{0}, {1} field. Voice mode never types or reads passwords, "
                 "card numbers or codes.",
                 {name, Tr(CredentialKindName(item->credential))}));
          return;
        }
        state().field = target.handle;
        state().field_page_id = env_.page_id;
        std::string said =
            name.empty() ? Tr("Text field.") : Tr("{0} field.", {name});
        if (item && !item->value.empty()) {
          said += Tr(" It says: {0}.", {PageText(item->value)});
        }
        Say(said + Tr(" Say type, then your text."));
        state().field_prompt_ms = env_.now_ms;
        return;
      }
      case ItemKind::kMedia:
        Add(NodeStep(VoiceStepKind::kPlayMedia, target.handle, name));
        Status(Tr("Playing: {0}", {name}));
        Say(Tr("Playing {0}.", {name}));
        return;
      case ItemKind::kSlider: {
        Add(NodeStep(VoiceStepKind::kFocus, target.handle, name));
        std::string said = Tr("{0} slider", {name});
        if (item && !item->value.empty()) {
          said += ", " + PageText(item->value);
        }
        Say(said + ".");
        return;
      }
      case ItemKind::kLink: {
        const bool play =
            verb == ChoiceVerb::kPlay || candidate.role == ChoiceRole::kVideo;
        std::vector<VoiceStep> steps;
        steps.push_back(NodeStep(VoiceStepKind::kPress, target.handle, name));
        if (play) {
          // To play: its player may go full screen (activation_policy.h).
          steps.back().intent = activation::Intent::kPlayMedia;
        }
        steps.push_back(WaitStep(play ? FollowUpKind::kPlayOpened
                                      : FollowUpKind::kAnnouncePage,
                                 name));
        if (Confirm(steps, name, label, target.url)) {
          return;
        }
        Status(Tr(play ? "Opening to play: {0}" : "Opening: {0}", {name}));
        for (VoiceStep& step : steps) {
          Add(std::move(step));
        }
        return;
      }
      case ItemKind::kSelect:
        if (item && !item->options.empty()) {
          // Focused (a press would open its pop-up, which voice mode
          // can't read), its options said; "choose France" then names one.
          Add(NodeStep(VoiceStepKind::kFocus, target.handle, name));
          state().select = target.handle;
          state().select_page_id = env_.page_id;
          state().select_prompt_ms = env_.now_ms;
          Status(Tr("List: {0}", {name}));
          Say(SelectSpeech(name, *item));
          return;
        }
        [[fallthrough]];
      case ItemKind::kButton:
      case ItemKind::kCheckBox:
      case ItemKind::kRadio:
      case ItemKind::kSwitch:
      case ItemKind::kOption:
      case ItemKind::kMenuItem:
      case ItemKind::kTab:
      case ItemKind::kTreeItem:
      case ItemKind::kClickable: {
        std::vector<VoiceStep> steps;
        steps.push_back(NodeStep(VoiceStepKind::kPress, target.handle, name));
        VoiceStep said = Step(VoiceStepKind::kSpeak);
        said.text = Tr("Pressed {0}.", {name});
        steps.push_back(said);
        // A box ticked, an option or a tab chosen changes what the form
        // or the page shows, nothing more ("Send me the newsletter"): only
        // what can act (a button, a menu item, anything else clickable)
        // is asked about first.
        const bool only_state =
            target.kind == ItemKind::kCheckBox ||
            target.kind == ItemKind::kRadio ||
            target.kind == ItemKind::kSwitch ||
            target.kind == ItemKind::kSelect ||
            target.kind == ItemKind::kOption || target.kind == ItemKind::kTab ||
            target.kind == ItemKind::kTreeItem;
        if (!only_state && Confirm(steps, name, label, target.url)) {
          return;
        }
        Status(Tr("Pressing: {0}", {name}));
        for (VoiceStep& step : steps) {
          if (step.kind == VoiceStepKind::kSpeak) {
            Say(step.text);
          } else {
            Add(std::move(step));
          }
        }
        return;
      }
    }
  }

  // ---- Navigation --------------------------------------------------------

  void OpenSite(const VoiceCommand& command) {
    const SiteTarget target = ResolveSpokenSite(
        command.site, command.site_is_address, command.site_words);
    if (target.kind == SiteTarget::Kind::kUnknown && !command.new_tab &&
        !command.site_is_address && OpenOnThePage(command.site_words)) {
      return;
    }
    if (target.kind == SiteTarget::Kind::kUnknown) {
      const std::string name = PageText(target.name);
      if (name.empty()) {
        Say("Which site? Say open, then its name or address.");
        return;
      }
      VoiceStep search = Step(VoiceStepKind::kSearchWeb);
      search.text = name;
      search.new_tab = command.new_tab;
      Add(std::move(search));
      Status(Tr("Searching for {0}", {name}));
      Add(WaitStep(
          FollowUpKind::kReadResults, name,
          Tr("I don't know a site called {0}, so I searched for it.", {name})));
      return;
    }
    VoiceStep open = Step(VoiceStepKind::kNavigate);
    open.url = target.url;
    open.new_tab = command.new_tab;
    Add(std::move(open));
    Status(Tr("Opening {0}", {target.name}));
    Add(WaitStep(FollowUpKind::kAnnounceOpened, target.name));
    // Its name alone opens it again (voice_browser_logic.h).
    NoteOpenedSite(state(), command.site_words, target.name, target.url);
  }

  // "Open lunch on Friday" on a page with a link of that name: no site is
  // called that, so the link (or button) the words name clearly, as "click
  // lunch on Friday" would choose it, rather than a web search for them.
  // Known sites come first: a page can't take "open YouTube".
  bool OpenOnThePage(std::string_view spoken) {
    if (!env_.web_page || map_.items.empty()) {
      return false;
    }
    const std::optional<ChoiceRef> ref =
        ParseChoiceRef(spoken, env_.language, /*bare_numbers=*/false);
    if (!ref || ref->kind != ChoiceRef::Kind::kDescription) {
      return false;
    }
    Attempt items;
    items.set = CandidatesFromItems(map_);
    items.context = ListContext::kItems;
    if (items.set.empty()) {
      return false;
    }
    MatchOptions options;
    options.language = env_.language;
    options.min_score = kOpenOnThePageMinScore;
    const ChoiceMatch match =
        MatchSpokenChoice(*ref, items.set.candidates, options);
    if (match.outcome != ChoiceOutcome::kUnique) {
      return false;
    }
    Chosen(items, match.index, ChoiceVerb::kOpen);
    return true;
  }

  void SearchTheWeb(const std::string& query, std::string preface) {
    VoiceStep search = Step(VoiceStepKind::kSearchWeb);
    search.text = query;
    Add(std::move(search));
    Status(Tr("Searching for {0}", {query}));
    Add(WaitStep(FollowUpKind::kReadResults, query, std::move(preface)));
  }

  void Search(const VoiceCommand& command) {
    std::string query = command.text;
    SearchScope scope = command.scope;
    if (scope == SearchScope::kNamedSite) {
      const KnownSite* site =
          command.site_is_address ? nullptr : FindKnownSite(command.site);
      // On that site already, with its search box: the box, as the user
      // would (below).
      if (site && env_.web_page && KnownSiteForHost(env_.host) == site &&
          FindSearchField(map_)) {
        scope = SearchScope::kCurrentSite;
      }
    }
    if (scope == SearchScope::kNamedSite) {
      const KnownSite* site =
          command.site_is_address ? nullptr : FindKnownSite(command.site);
      if (site && !site->search_url.empty()) {
        VoiceStep open = Step(VoiceStepKind::kNavigate);
        open.url = SiteSearchURL(*site, query);
        Add(std::move(open));
        Status(Tr("Searching {0} for {1}", {site->name, query}));
        Add(WaitStep(FollowUpKind::kReadResults, query));
        return;
      }
      if (site) {
        // A site with no search page of its own: the web, for it.
        const std::string whole = std::string(site->name) + " " + query;
        SearchTheWeb(whole, Tr("{0} has no search I can use, so I searched "
                               "the web for {1}.",
                               {site->name, whole}));
        return;
      }
      if (!command.whole_query.empty()) {
        // "search for things to do on Sunday": not a site.
        query = command.whole_query;
        scope = SearchScope::kAuto;
      } else {
        const std::string name = PageText(command.site_words.empty()
                                              ? command.site
                                              : command.site_words);
        const std::string whole = name + " " + query;
        SearchTheWeb(whole, Tr("I don't know a site called {0}, so I "
                               "searched the web for {1}.",
                               {name, whole}));
        return;
      }
    }
    if (scope == SearchScope::kDefaultEngine) {
      SearchTheWeb(query, std::string());
      return;
    }
    // On this site: its own search box, else its search page, else the
    // web.
    if (env_.web_page) {
      const LocatedPart box = Locate(SitePart::kSearchField);
      if (const PageItem* field = box.field) {
        Add(NodeStep(VoiceStepKind::kSetText, field->handle, query));
        // The site's own search button with its own box (its skill names
        // both), else the form's submit or Enter.
        const PageItem* submit = box.source == PartSource::kSkill
                                     ? SiteItem(map_, map_.site.search_submit)
                                     : nullptr;
        if (submit) {
          Add(NodeStep(VoiceStepKind::kPress, submit->handle,
                       PageText(submit->label)));
        } else {
          Add(NodeStep(VoiceStepKind::kSubmit, field->handle, field->label));
        }
        Status(Tr("Searching for {0}", {query}));
        Add(WaitStep(FollowUpKind::kReadResults, query));
        return;
      }
      if (const KnownSite* site = KnownSiteForHost(env_.host);
          site && !site->search_url.empty()) {
        VoiceStep open = Step(VoiceStepKind::kNavigate);
        open.url = SiteSearchURL(*site, query);
        Add(std::move(open));
        Status(Tr("Searching {0} for {1}", {site->name, query}));
        Add(WaitStep(FollowUpKind::kReadResults, query));
        return;
      }
    }
    SearchTheWeb(query, scope == SearchScope::kCurrentSite
                            ? Tr("This page has no search box I can use, so I "
                                 "searched the web.")
                            : std::string());
  }

  void NextPage() {
    // The site's own (its skill names it): a link, a button, or more
    // results as the page scrolls.
    const PageItem* next = SiteItem(map_, map_.site.next_page);
    if (!next && map_.site.next_page_scrolls) {
      VoiceStep scroll = Step(VoiceStepKind::kScrollPage);
      scroll.scroll = PageScroll::kDown;
      scroll.count = 2;
      Add(std::move(scroll));
      Say("This site shows more results as you scroll, so I scrolled down. "
          "Say read the results to hear them.");
      return;
    }
    if (!next) {
      next = ItemSaying(map_, ItemKind::kLink,
                        {"next", "next page", "more results"});
    }
    if (!next) {
      next = ItemSaying(map_, ItemKind::kButton,
                        {"next", "next page", "more results", "show more",
                         "load more"});
    }
    if (!next && env_.language == Language::kSpanish) {
      next =
          SpanishItemSaying(map_, ItemKind::kLink, SpanishControl::kNextPage);
    }
    if (!next && env_.language == Language::kSpanish) {
      next =
          SpanishItemSaying(map_, ItemKind::kButton, SpanishControl::kNextPage);
    }
    if (next) {
      const std::string name = PageText(next->label);
      Add(NodeStep(VoiceStepKind::kPress, next->handle, name));
      if (next->kind == ItemKind::kLink) {
        Add(WaitStep(FollowUpKind::kReadResults, std::string()));
      } else {
        Say(Tr("Pressed {0}.", {name}));
      }
      return;
    }
    VoiceStep scroll = Step(VoiceStepKind::kScrollPage);
    scroll.scroll = PageScroll::kDown;
    Add(std::move(scroll));
    Say("There's no next page button, so I scrolled down.");
  }

  void SelectTab(int index) {
    if (index < 0 || static_cast<size_t>(index) >= env_.tabs.size()) {
      Say("There's no such tab.");
      return;
    }
    VoiceStep select = Step(VoiceStepKind::kSelectTab);
    select.index = index;
    Add(std::move(select));
    std::string said = Tr("Tab {0} of {1}", {std::to_string(index + 1),
                                             std::to_string(env_.tabs.size())});
    const std::string title = PageText(env_.tabs[index].title);
    if (!title.empty()) {
      said += ": " + title;
    }
    Say(said + ".");
  }

  // A tab |ref| names; nullopt (after saying why) when none does. When
  // several match, a switch offers them to choose from; a close asks for
  // the number instead, so that a later choice never closes a tab.
  std::optional<int> ChooseTab(const ChoiceRef& ref, bool closing) {
    const CandidateSet tabs = CandidatesFromTabs(env_.tabs);
    MatchOptions options;
    options.language = env_.language;
    options.current_position = env_.active_tab + 1;
    const ChoiceMatch match = MatchSpokenChoice(ref, tabs.candidates, options);
    if (match.outcome == ChoiceOutcome::kUnique) {
      return tabs.targets[match.index].index;
    }
    if (match.outcome == ChoiceOutcome::kAmbiguous && closing) {
      Say("More than one tab matches. Say close tab, then its number.");
      return std::nullopt;
    }
    if (match.outcome == ChoiceOutcome::kAmbiguous) {
      state().list = ListContext::kTabs;
      state().list_page_id = env_.page_id;
      state().offered = match.close;
      state().offered_handles = HandlesOf(tabs, match.close);
      state().offered_verb = ChoiceVerb::kSelect;
      state().expecting_choice = true;
      Say(OfferSpeech(SubsetOf(tabs, match.close)));
      return std::nullopt;
    }
    NoMatch(ref, match.reason);
    return std::nullopt;
  }

  void SwitchTab(const VoiceCommand& command) {
    const int n = static_cast<int>(env_.tabs.size());
    if (n == 0) {
      Say("There's no tab to switch to.");
      return;
    }
    const ChoiceRef& ref = command.choice;
    if (ref.kind == ChoiceRef::Kind::kRelative &&
        ref.relative != ChoiceRef::Relative::kCurrent) {
      const int step = ref.relative == ChoiceRef::Relative::kNext ? 1 : -1;
      SelectTab(((env_.active_tab + step) % n + n) % n);
      return;
    }
    if (std::optional<int> index = ChooseTab(ref, /*closing=*/false)) {
      SelectTab(*index);
    }
  }

  // "Undo" reopens the tab voice mode closed (voice_undo.h).
  void NoteClosedTab(int index) {
    UndoEntry undo;
    undo.kind = UndoKind::kReopenTab;
    if (index >= 0 && static_cast<size_t>(index) < env_.tabs.size()) {
      undo.name = PageText(env_.tabs[index].title);
    }
    NoteUndo(state().browser.undo, std::move(undo));
  }

  void CloseTab(const VoiceCommand& command) {
    if (command.choice.kind == ChoiceRef::Kind::kNone) {
      VoiceStep close = Step(VoiceStepKind::kCloseTab);
      close.index = -1;
      Add(std::move(close));
      NoteClosedTab(env_.active_tab);
      Say("Closed the tab.");
      return;
    }
    if (std::optional<int> index =
            ChooseTab(command.choice, /*closing=*/true)) {
      VoiceStep close = Step(VoiceStepKind::kCloseTab);
      close.index = *index;
      Add(std::move(close));
      NoteClosedTab(*index);
      std::string said = Tr("Closed tab {0}", {std::to_string(*index + 1)});
      const std::string title = PageText(env_.tabs[*index].title);
      if (!title.empty()) {
        said += ": " + title;
      }
      Say(said + ".");
    }
  }

  void Scroll(PageScroll direction,
              const VoiceCommand& command,
              std::string_view said) {
    VoiceStep scroll = Step(VoiceStepKind::kScrollPage);
    scroll.scroll = direction;
    scroll.count = std::clamp(command.count, 1, 20);
    scroll.half = command.scroll == ScrollAmount::kHalfPage;
    Add(std::move(scroll));
    Say(said);
  }

  // ---- Media -------------------------------------------------------------

  void Play() {
    if (env_.media_playing) {
      Say("It's already playing.");
      return;
    }
    if (env_.media_session) {
      Add(MediaStep(MediaCommand::kResume));
      Status("Playing");
      Say("Playing.");
      return;
    }
    // The site's player (its skill names it), else the hinted one, else
    // the page's first.
    if (const PageMedia* player = Locate(SitePart::kPlayer).media) {
      const PageMedia& media = *player;
      const std::string name = PageText(media.label);
      Add(NodeStep(VoiceStepKind::kPlayMedia, media.handle, name));
      SetCurrentItem(media.number);
      Status("Playing");
      Say("Playing.");
      return;
    }
    Say("There's nothing to play on this page.");
  }

  // A player's own control, a button or link whose label starts with
  // |word| ("Mute (m)", "Next (SHIFT+n)"), on a page with a player: the
  // page's state then says what was done (a tab muted doesn't mute the
  // player it shows).
  const PageItem* PlayerControl(std::string_view word) const {
    if (map_.media.empty()) {
      return nullptr;
    }
    for (const PageItem& item : map_.items) {
      if ((item.kind != ItemKind::kButton && item.kind != ItemKind::kLink) ||
          item.disabled) {
        continue;
      }
      const std::vector<std::string> words =
          SplitWords(FoldForComparison(item.label));
      if (!words.empty() && words[0] == word && !HasWord(words, "page")) {
        return &item;
      }
    }
    return nullptr;
  }

  void Mute(bool mute) {
    // The player shows "Mute" while it plays with sound, "Unmute" once
    // muted.
    const PageItem* player_mute = PlayerControl("mute");
    const PageItem* player_unmute = PlayerControl("unmute");
    if (mute) {
      if (player_mute) {
        Add(NodeStep(VoiceStepKind::kPress, player_mute->handle,
                     PageText(player_mute->label)));
        Say("Muted.");
        return;
      }
      if (player_unmute || env_.muted) {
        Say("It's already muted.");
        return;
      }
    } else {
      bool done = false;
      if (player_unmute) {
        Add(NodeStep(VoiceStepKind::kPress, player_unmute->handle,
                     PageText(player_unmute->label)));
        done = true;
      }
      if (!env_.muted) {
        Say(done ? "Sound on." : "It isn't muted.");
        return;
      }
    }
    VoiceStep step = Step(VoiceStepKind::kMute);
    step.flag = mute;
    Add(std::move(step));
    Say(mute ? "Muted." : "Sound on.");
  }

  // "Next video": the player's own Next, which opens it.
  bool PlayerNext(bool next) {
    const PageItem* control = PlayerControl(next ? "next" : "previous");
    if (!control) {
      return false;
    }
    const std::string name = PageText(control->label);
    Add(NodeStep(VoiceStepKind::kPress, control->handle, name));
    if (control->kind == ItemKind::kLink) {
      Add(WaitStep(FollowUpKind::kAnnouncePage, name));
    }
    Say(next ? "Next." : "Previous.");
    return true;
  }

  void Volume(bool up) {
    const PageItem* slider = ItemSaying(map_, ItemKind::kSlider, {"volume"});
    if (!slider && env_.language == Language::kSpanish) {
      slider =
          SpanishItemSaying(map_, ItemKind::kSlider, SpanishControl::kVolume);
    }
    if (!slider || slider->disabled) {
      Say("I can't find a volume control on this page. Say mute or unmute.");
      return;
    }
    VoiceStep step = NodeStep(
        up ? VoiceStepKind::kIncrement : VoiceStepKind::kDecrement,
        slider->handle, PageText(slider->label));
    const std::vector<std::string> heard =
        SplitWords(FoldForComparison(turn_.heard));
    const bool much = HasWord(heard, "much") || HasWord(heard, "lot") ||
                      HasWord(heard, "way") || HasWord(heard, "mucho");
    step.count = much ? kVolumeSteps * kMuchVolumeFactor : kVolumeSteps;
    Add(std::move(step));
    Say(up ? "Louder." : "Quieter.");
  }

  void FullScreen() {
    if (env_.fullscreen) {
      Say("It's already full screen.");
      return;
    }
    // The player's own button first: it makes the video fill the screen.
    // The page may go full screen from this press (activation_policy.h).
    const PageItem* button = SiteItem(map_, map_.site.fullscreen);
    if (!button) {
      button =
          ItemSaying(map_, ItemKind::kButton, {"full screen", "fullscreen"});
    }
    if (!button && env_.language == Language::kSpanish) {
      button = SpanishItemSaying(map_, ItemKind::kButton,
                                 SpanishControl::kFullScreen);
    }
    if (button) {
      VoiceStep press = NodeStep(VoiceStepKind::kPress, button->handle,
                                 PageText(button->label));
      press.intent = activation::Intent::kFullScreen;
      Add(std::move(press));
      Say("Full screen.");
      return;
    }
    Add(CommandStep(BrowserCommand::kToggleFullScreen));
    Say("Full screen.");
  }

  // "Skip the ad": the site skill's skip button, else a button of the page
  // or of a frame its player is in that says "skip ad".
  void SkipAd() {
    const PageItem* button = SiteItem(map_, map_.site.skip_ad);
    if (!button) {
      button = ItemSaying(map_, ItemKind::kButton,
                          {"skip ad", "skip ads", "skip advertisement"});
    }
    if (!button && env_.language == Language::kSpanish) {
      button =
          SpanishItemSaying(map_, ItemKind::kButton, SpanishControl::kSkipAd);
    }
    if (!button) {
      Say("There's no skip button now. An ad can often be skipped after a "
          "few seconds: say skip the ad again then.");
      return;
    }
    if (button->disabled) {
      Say("The ad can't be skipped yet.");
      return;
    }
    Add(NodeStep(VoiceStepKind::kPress, button->handle,
                 PageText(button->label)));
    Status("Skipping the ad");
    Say("Skipped the ad.");
  }

  void Captions(bool on) {
    const PageItem* button = SiteItem(map_, map_.site.captions);
    if (!button) {
      button = ItemSaying(map_, ItemKind::kButton,
                          {"subtitles", "captions", "closed captions", "cc"});
    }
    if (!button && env_.language == Language::kSpanish) {
      button =
          SpanishItemSaying(map_, ItemKind::kButton, SpanishControl::kCaptions);
    }
    if (!button) {
      // The media element's own captions (voice_browser_logic.h).
      if (PlanMediaCaptions(on, *this)) {
        return;
      }
      Say("I can't find a captions button on this page.");
      return;
    }
    if (button->checked == on) {
      Say(on ? "Captions are already on." : "Captions are already off.");
      return;
    }
    Add(NodeStep(VoiceStepKind::kPress, button->handle,
                 PageText(button->label)));
    Say(on ? "Captions on." : "Captions off.");
  }

  // ---- Reading aloud -----------------------------------------------------

  // A reading the user stopped, which "continue" or "resume" goes on with
  // (rather than media): it was reading when they spoke, or it stopped
  // earlier and nothing has played since.
  bool ResumesReading() const {
    using R = VoiceEnvironment::Reading;
    return !env_.media_playing &&
           (env_.reading == R::kReading ||
            (env_.reading == R::kStopped && !env_.media_session));
  }

  // The reader (voice_reader.h) reads or moves; it says what it does.
  void Read(ReadOp op, std::string section = std::string()) {
    if (op == ReadOp::kSection && section.empty()) {
      Say("Which section? Say read the section on, then its name.");
      return;
    }
    VoiceStep read = Step(VoiceStepKind::kRead);
    read.read = op;
    read.text = std::move(section);
    switch (op) {
      case ReadOp::kPage:
        Status("Reading the page");
        break;
      case ReadOp::kSection:
        Status(Tr("Reading the section on {0}", {read.text}));
        break;
      case ReadOp::kSelection:
        Status("Reading the selection");
        break;
      default:
        break;
    }
    Add(std::move(read));
  }

  // A question about the page ("what is this page about?"): a kAskPage
  // step, which the browser answers with the on-device model from the
  // page's text (voice_page_questions.h). The answer is only said: no step
  // here acts on the page.
  void AskPage(const VoiceCommand& command) {
    if (!env_.web_page) {
      Say("I can only answer questions about web pages.");
      return;
    }
    if (command.page_question == PageQuestionKind::kVideo) {
      SummarizeVideo();
      return;
    }
    VoiceStep ask = Step(VoiceStepKind::kAskPage);
    ask.text = SpeechSafeText(command.text, kMaxCommandTextBytes);
    ask.index = static_cast<int>(command.page_question);
    Status(command.page_question == PageQuestionKind::kMore
               ? "Looking for more on the page"
               : "Looking at the page");
    Add(std::move(ask));
  }

  // "Summarize this video": from its transcript (video_transcript.h). A
  // page whose transcript is behind a button (YouTube's "Show transcript")
  // gets it pressed first, and the question is asked once the panel has
  // come; a page without one is summarized from its own text, which the
  // browser says.
  void SummarizeVideo() {
    const PageItem* button = ItemSaying(
        map_, ItemKind::kButton,
        {"show transcript", "open transcript", "mostrar transcripcion",
         "ver transcripcion", "abrir transcripcion"});
    if (button && !button->disabled) {
      Add(NodeStep(VoiceStepKind::kPress, button->handle,
                   PageText(button->label)));
      Status("Opening the transcript");
      Add(WaitStep(FollowUpKind::kSummarizeVideo, std::string()));
      return;
    }
    AskVideo();
  }

  void AskVideo() {
    VoiceStep ask = Step(VoiceStepKind::kAskPage);
    ask.index = static_cast<int>(PageQuestionKind::kVideo);
    Status("Looking at the video");
    Add(std::move(ask));
  }

  // "Speak faster" and "slower", and "faster" and "slower" while reading:
  // the voice's rate, kept for the window; a reading the command stopped
  // goes on at the new rate.
  void SpeechRate(bool faster) {
    double rate =
        state().speech_rate * (faster ? kSpeechRateStep : 1 / kSpeechRateStep);
    rate = std::clamp(rate, kMinSpeechRate, kMaxSpeechRate);
    const bool reading = env_.reading == VoiceEnvironment::Reading::kReading;
    if (rate == state().speech_rate) {
      Say(faster ? "That's as fast as I go." : "That's as slow as I go.");
    } else {
      state().speech_rate = rate;
      Say(reading ? (faster ? "Faster." : "Slower.")
                  : (faster ? "Speaking faster." : "Speaking slower."));
    }
    if (reading) {
      Read(ReadOp::kResume);
    }
  }

  // ---- Reading -----------------------------------------------------------

  // Reads the page's main list and makes it the one to choose from;
  // false (and nothing said) when there is none.
  bool ReadResults(const std::string& query) {
    const PageList* list =
        Locate(SitePart::kResultList, /*record=*/false).list;
    if (!list) {
      return false;
    }
    SetListContext(ListContext::kPageList, list);
    state().expecting_choice = true;
    const CandidateSet set =
        CandidatesFromList(map_, *list, state().numbers_shown);
    Status(query.empty() ? std::string("Reading the results")
                         : Tr("Results for {0}", {query}));
    Say(ListSpeech(set, Tr("result"), Tr("results"), state().verbosity,
                   kNormalResultsRead, env_.language));
    return true;
  }

  void ReadHeadings() {
    if (map_.headings.empty()) {
      Say("This page has no headings.");
      return;
    }
    SetListContext(ListContext::kHeadings, nullptr);
    state().expecting_choice = true;
    Say(ListSpeech(CandidatesFromHeadings(map_), Tr("heading"), Tr("headings"),
                   state().verbosity, kNormalOutlineRead, env_.language));
  }

  void ReadLinks() {
    const CandidateSet links = CandidatesFromLinks(map_, state().numbers_shown);
    if (links.empty()) {
      Say("This page has no links.");
      return;
    }
    SetListContext(ListContext::kLinks, nullptr);
    state().expecting_choice = true;
    Say(ListSpeech(links, Tr("link"), Tr("links"), state().verbosity,
                   kNormalOutlineRead, env_.language));
  }

  void Describe() {
    std::vector<std::string> parts;
    if (!map_.media.empty()) {
      parts.push_back(Tr(map_.media[0].video ? "a video" : "an audio player"));
    }
    if (const PageList* list = MainList(map_)) {
      parts.push_back(Tr("a list of {0}", {CountOf(list->entries.size(),
                                                   Tr("item"), Tr("items"))}));
    }
    if (FindSearchField(map_)) {
      parts.push_back(Tr("a search box"));
    }
    size_t links = 0;
    size_t fields = 0;
    for (const PageItem& item : map_.items) {
      links += item.kind == ItemKind::kLink;
      fields += item.kind == ItemKind::kTextField;
    }
    if (links) {
      parts.push_back(CountOf(links, Tr("link"), Tr("links")));
    }
    if (fields) {
      parts.push_back(CountOf(fields, Tr("text field"), Tr("text fields")));
    }
    if (!map_.headings.empty()) {
      parts.push_back(
          CountOf(map_.headings.size(), Tr("heading"), Tr("headings")));
    }
    const std::string title = PageText(map_.title);
    std::string said = title.empty() ? Tr("This page") : title;
    if (parts.empty()) {
      Say(Tr("{0}. I can't find anything to read or choose on it.", {said}));
      return;
    }
    said += Tr(". On it: ");
    for (size_t i = 0; i < parts.size(); ++i) {
      if (i > 0) {
        said += i + 1 == parts.size() ? Tr(" and ") : ", ";
      }
      said += parts[i];
    }
    Say(said + ".");
  }

  void WhereAmI() {
    std::string said;
    const std::string title = PageText(map_.title);
    const std::string host = PageText(env_.host);
    if (!host.empty() && env_.web_page) {
      said = Tr("You're on {0}", {host});
      said += title.empty() ? std::string(".") : ": " + title + ".";
    } else {
      said = title.empty() ? Tr("You're on a browser page.")
                           : Tr("You're on {0}.", {title});
    }
    if (env_.tabs.size() > 1) {
      said += Tr(" Tab {0} of {1}.", {std::to_string(env_.active_tab + 1),
                                      std::to_string(env_.tabs.size())});
    }
    Say(said);
    // The list, field, player, menu or question the user is in.
    for (std::string& context : WhereAmIContext(state(), map_, env_)) {
      Say(std::move(context));
    }
  }

  void FindInPage(const std::string& query, bool on_glued) {
    const std::string needle = FoldForComparison(query);
    if (needle.empty()) {
      Say("Find what? Say find, then the words.");
      return;
    }
    size_t found = 0;
    std::string where;
    PageNodeHandle target;
    int number = 0;
    // Every place, for "next match" (voice_browser_logic.h).
    std::vector<FindMatch> matches;
    const auto note = [&](std::string place, const PageNodeHandle& handle,
                          int item_number) {
      if (matches.size() < kMaxFindMatches) {
        FindMatch match;
        match.where = std::move(place);
        match.handle = handle;
        match.item_number = item_number;
        matches.push_back(std::move(match));
      }
    };
    const auto search = [&](const auto& matches_text) {
      for (const PageHeading& heading : map_.headings) {
        if (!matches_text(heading.text)) {
          continue;
        }
        note(Tr("the heading {0}", {PageText(heading.text)}), heading.handle,
             0);
        if (found++ == 0) {
          where = Tr("the heading {0}", {PageText(heading.text)});
          target = heading.handle;
        }
      }
      for (const PageItem& item : map_.items) {
        if (!matches_text(item.label)) {
          continue;
        }
        // "the link", "the button": in the window's language.
        const std::string place =
            Localized(env_.language,
                      "the " + std::string(ItemKindName(item.kind))) +
            " " + PageText(item.label);
        note(place, item.handle, item.number);
        if (found++ == 0) {
          where = place;
          target = item.handle;
          number = item.number;
        }
      }
    };
    const auto look_for = [&](const std::vector<std::string>& wanted) {
      // The words in a row, each as said or as its plural or singular
      // ("tram" finds "Trams return to Lyon"); or the same letters split
      // into other words, as a recognizer splits or joins a compound ("time
      // table" finds "Timetable", "timetable" finds "Time table"), from one
      // word's start to another's end and five letters or more.
      std::string joined;
      for (const std::string& word : wanted) {
        joined += word;
      }
      constexpr size_t kMinJoinedLetters = 5;
      auto has = [&](const std::string& text) {
        const std::vector<std::string> words =
            SplitWords(FoldForComparison(text));
        for (size_t i = 0; i + wanted.size() <= words.size(); ++i) {
          bool all = !wanted.empty();
          for (size_t k = 0; all && k < wanted.size(); ++k) {
            all = SameWordOrPlural(words[i + k], wanted[k]);
          }
          if (all) {
            return true;
          }
        }
        if (joined.size() < kMinJoinedLetters) {
          return false;
        }
        for (size_t i = 0; i < words.size(); ++i) {
          std::string run;
          for (size_t k = i; k < words.size() && run.size() <= joined.size();
               ++k) {
            run += words[k];
            // Split as said is the loop above.
            if ((k > i || wanted.size() > 1) && SameWordOrPlural(run, joined)) {
              return true;
            }
          }
        }
        return false;
      };
      search(has);
      if (!found) {
        // Nothing as said: the words as they sound, in a row ("find trim"
        // for the page's "Trams": the recognizer got a vowel wrong), each of
        // three letters or more with the same sound-alike key
        // (phonetic_key.h) as said or as its singular.
        std::vector<std::string> keys;
        for (const std::string& word : wanted) {
          std::string key = word.size() >= 3
                                ? PhoneticKeyFor(env_.language, word)
                                : std::string();
          if (key.size() < 3) {
            keys.clear();
            break;
          }
          keys.push_back(std::move(key));
        }
        const auto sounds = [&](const std::string& text) {
          const std::vector<std::string> words =
              SplitWords(FoldForComparison(text));
          for (size_t i = 0; i + keys.size() <= words.size(); ++i) {
            bool all = !keys.empty();
            for (size_t k = 0; all && k < keys.size(); ++k) {
              const std::string& word = words[i + k];
              all = PhoneticKeyFor(env_.language, word) == keys[k] ||
                    (word.size() > 3 && word.back() == 's' &&
                     PhoneticKeyFor(env_.language,
                                    std::string_view(word).substr(
                                        0, word.size() - 1)) == keys[k]);
            }
            if (all) {
              return true;
            }
          }
          return false;
        };
        if (!keys.empty()) {
          search(sounds);
        }
      }
      if (!found) {
        // Nor word for word as it sounds: the same consonants, in order,
        // split into another number of words ("time to bull" for the page's
        // "Timetable": the recognizer heard a compound as three words), from
        // a word's start to another's end and four sounds or more. The
        // vowels between the words fall where the recognizer put them; the
        // number of words differs, so a word heard with another vowel
        // ("plant", "planet") is never one. The text's last consonant may
        // be missing from what was heard ("time to be": the recognizer
        // lost the end of "-table" in the spoken suite's speakers run).
        const std::string said = ConsonantSounds(env_.language, wanted);
        constexpr size_t kMinConsonantSounds = 4;
        const auto split = [&](const std::string& text) {
          const std::vector<std::string> words =
              SplitWords(FoldForComparison(text));
          for (size_t i = 0; i < words.size(); ++i) {
            std::string run;
            for (size_t k = i; k < words.size(); ++k) {
              const std::string key = PhoneticKeyFor(env_.language, words[k]);
              if (key.empty()) {
                break;
              }
              run = run.empty() ? key : JoinPhoneticKeys(run, key);
              const std::string sounds = WithoutVowelSounds(run);
              if (sounds.size() > said.size() + 1) {
                break;
              }
              if (k - i + 1 != wanted.size() &&
                  sounds.compare(0, said.size(), said) == 0 &&
                  sounds.size() <= said.size() + 1) {
                return true;
              }
            }
          }
          return false;
        };
        if (said.size() >= kMinConsonantSounds) {
          search(split);
        }
      }
    };
    std::vector<std::string> wanted = SplitWords(needle);
    look_for(wanted);
    if (!found && on_glued && !wanted.empty()) {
      // Said without the "on" before "this page": it may be the last
      // word's end ("time to belong" for "time to bull on"). Once more
      // without it, keeping two letters or more.
      std::string& last = wanted.back();
      for (const std::string_view glued : {"ong", "on", "in"}) {
        if (last.size() >= glued.size() + 2 && last.ends_with(glued)) {
          last.resize(last.size() - glued.size());
          look_for(wanted);
          break;
        }
      }
    }
    NoteFindMatches(state(), query, std::move(matches), env_.page_id);
    if (!found) {
      Say(Tr("I can't find {0} in this page's headings, links or buttons.",
             {Quoted(PageText(query))}));
      return;
    }
    Add(NodeStep(VoiceStepKind::kScrollIntoView, target, where));
    if (number) {
      SetCurrentItem(number);
    }
    std::string said = Tr("Found it in {0}.", {where});
    if (found > 1) {
      said += Tr(" It's in {0} places.", {std::to_string(found)});
      said += Tr(" Say next match to go on.");
    }
    Say(said);
  }

  void MoveLink(bool next) {
    ConversationState& s = state();
    std::vector<const PageItem*> links;
    for (const PageItem& item : map_.items) {
      if (item.kind == ItemKind::kLink) {
        links.push_back(&item);
      }
    }
    const int n = static_cast<int>(links.size());
    if (n == 0) {
      Say("This page has no links.");
      return;
    }
    const int at = s.link_cursor + (next ? 1 : -1);
    if (at < 1 || at > n) {
      Say(next ? "That's the last link." : "That's the first link.");
      return;
    }
    s.link_cursor = at;
    const PageItem& link = *links[at - 1];
    Add(NodeStep(VoiceStepKind::kFocus, link.handle, PageText(link.label)));
    SetCurrentItem(link.number);
    Say(Tr("Link {0}: {1}.",
           {std::to_string(link.number), PageText(link.label)}));
  }

  void MoveItem(bool next) {
    ConversationState& s = state();
    const CandidateSet set = ContextSet();
    if (s.list == ListContext::kNone || set.empty()) {
      if (next && env_.media_playing) {
        Add(MediaStep(MediaCommand::kNextTrack));
        Say("Next.");
        return;
      }
      Say("There's no list to move through. Say read the results.");
      return;
    }
    const int n = static_cast<int>(set.size());
    const int at = s.current_position + (next ? 1 : -1);
    if (at < 1 || at > n) {
      Say(next ? "That's the last one." : "That's the first one.");
      return;
    }
    s.current_position = at;
    const ChoiceCandidate& candidate = set.candidates[at - 1];
    const CandidateTarget& target = set.targets[at - 1];
    if (target.source == CandidateSource::kTab) {
      Say(std::to_string(at) + ": " +
          SpokenCandidate(candidate, state().verbosity, env_.language) + ".");
      return;
    }
    if (target.handle.valid()) {
      Add(NodeStep(VoiceStepKind::kScrollIntoView, target.handle,
                   PageText(candidate.title)));
      if (target.item_number) {
        SetCurrentItem(target.item_number);
      }
    }
    Say(std::to_string(SpokenNumber(candidate)) + ": " +
        SpokenCandidate(candidate, state().verbosity, env_.language) + ".");
  }

  // ---- Dictation ---------------------------------------------------------

  void Dictation(const VoiceCommand& command) {
    const PageItem* field = FieldInFocus(state(), map_, env_);
    if (!field) {
      // A page with one field to type in: that one.
      const PageItem* only = nullptr;
      size_t writable = 0;
      for (const PageItem& item : map_.items) {
        if (item.kind == ItemKind::kTextField && item.writable) {
          only = &item;
          ++writable;
        }
      }
      if (writable == 1) {
        field = only;
      }
    }
    if (!field) {
      Say("Choose a field first: say its name or its number.");
      return;
    }
    const std::string name =
        field->label.empty() ? Tr("The field") : PageText(field->label);
    if (field->credential != CredentialKind::kNone) {
      Say(
          Tr("{0} is a {1} field. Voice mode never types or reads passwords, "
             "card numbers or codes.",
             {name, Tr(CredentialKindName(field->credential))}));
      return;
    }
    state().field = field->handle;
    state().field_page_id = env_.page_id;
    const std::string& value = field->value;
    // The map's copy of a value is capped: one that long may be cut, so it
    // isn't written back.
    const bool complete = CountCodePoints(value) < kMaxItemValueChars;
    switch (command.kind) {
      case K::kReadBack:
        Say(value.empty() ? Tr("{0} is empty.", {name})
                          : Tr("{0} says: {1}.", {name, PageText(value)}));
        return;
      case K::kSubmit:
        Submit(*field, name);
        return;
      default:
        break;
    }
    if (!field->writable) {
      Say(Tr("I can't type in {0}.", {name}));
      return;
    }
    if (command.kind == K::kRewriteField) {
      Rewrite(*field, name, complete, command);
      return;
    }
    std::string text;
    std::string said;
    switch (command.kind) {
      case K::kType:
        // Spoken punctuation ("comma", "new line"; voice_dictation.h).
        text = JoinDictation(
            value, ApplySpokenPunctuation(command.text, env_.language));
        said = "Typed.";
        break;
      case K::kNewLine:
        text = value + "\n";
        said = "New line.";
        break;
      case K::kDeleteLastWord: {
        std::string rest = value;
        while (!rest.empty() && rest.back() == ' ') {
          rest.pop_back();
        }
        const size_t space = rest.rfind(' ');
        if (rest.empty()) {
          Say(Tr("{0} is empty.", {name}));
          return;
        }
        text = space == std::string::npos ? std::string()
                                          : rest.substr(0, space);
        said = Tr("Deleted {0}.",
                  {std::string_view(rest).substr(
                      space == std::string::npos ? 0 : space + 1)});
        break;
      }
      case K::kClearField:
        text.clear();
        said = "Cleared.";
        break;
      default:
        return;
    }
    if (!complete && command.kind != K::kClearField) {
      Say(
          Tr("{0} already holds long text. Say clear the field, then type "
             "it again.",
             {name}));
      return;
    }
    if (complete) {
      // "Undo" puts back what the field held (voice_undo.h).
      UndoEntry undo;
      undo.kind = UndoKind::kRestoreText;
      undo.page_id = env_.page_id;
      undo.tab = env_.active_tab;
      undo.field = field->handle;
      undo.text = value;
      undo.name = name;
      NoteUndo(state().browser.undo, std::move(undo));
    }
    Add(NodeStep(VoiceStepKind::kSetText, field->handle, text));
    Say(said);
  }

  // The field's text rewritten by the on-device model (voice_rewrite.h):
  // read aloud, then put in the field after a "yes"
  // (PlanBrowserItems()).
  void Rewrite(const PageItem& field,
               const std::string& name,
               bool complete,
               const VoiceCommand& command) {
    const std::string& value = field.value;
    if (value.find_first_not_of(" \n\t") == std::string::npos) {
      Say(Tr("{0} is empty. Type something first, then ask me to rewrite it.",
             {name}));
      return;
    }
    if (!complete || CountCodePoints(value) > kMaxRewriteInputChars) {
      Say(Tr("{0} holds too much text for me to rewrite.", {name}));
      return;
    }
    // "Undo" puts back what the field holds now (voice_undo.h), once the
    // rewrite is in (until then it puts back the same text).
    UndoEntry undo;
    undo.kind = UndoKind::kRestoreText;
    undo.page_id = env_.page_id;
    undo.tab = env_.active_tab;
    undo.field = field.handle;
    undo.text = value;
    undo.name = name;
    NoteUndo(state().browser.undo, std::move(undo));
    VoiceStep rewrite = Step(VoiceStepKind::kBrowserAction);
    rewrite.browser_action = BrowserAction::kRewriteText;
    rewrite.target = field.handle;
    rewrite.text = value;
    rewrite.index = static_cast<int>(RewriteStyleFor(command.heard));
    Add(std::move(rewrite));
    Status(Tr("Rewriting"));
  }

  void Submit(const PageItem& field, const std::string& name) {
    std::vector<VoiceStep> steps;
    steps.push_back(NodeStep(VoiceStepKind::kSubmit, field.handle, name));
    if (field.search_field) {
      for (VoiceStep& step : steps) {
        Add(std::move(step));
      }
      Status(Tr("Searching for {0}", {PageText(field.value)}));
      Add(WaitStep(FollowUpKind::kReadResults, PageText(field.value)));
      return;
    }
    // A form that isn't a search may send something: ask first, as the
    // web agent does before submitting a form.
    steps.push_back(WaitStep(FollowUpKind::kAnnouncePage, std::string()));
    AskToConfirm(std::move(steps), Tr("send what is in {0}", {name}));
  }

  // ---- Learning (§6.8) ----------------------------------------------------

  // The learned hint for the page's site, while learning is on.
  const SiteHint* Hint() const {
    return env_.learning.enabled && !env_.learning.hint.host.empty()
               ? &env_.learning.hint
               : nullptr;
  }

  // |part| of the site, found as LocateSitePart() orders it, and noted for
  // its hint unless |record| is false (a list is noted once chosen from).
  LocatedPart Locate(SitePart part, bool record = true) {
    // The site's built-in skill (§6.7) is the first source: what it named
    // when the map was built (PageMap::site).
    const LocatedPart skill = SkillPart(part);
    const LocatedPart found =
        LocateSitePart(part, map_, skill.found() ? &skill : nullptr, Hint());
    if (record && found.found()) {
      NoteSitePart(part, found);
    }
    return found;
  }

  // |part| as the site's skill named it on this map, or nothing found.
  LocatedPart SkillPart(SitePart part) const {
    LocatedPart found;
    switch (part) {
      case SitePart::kSearchField:
        if (map_.site.search_field.valid() &&
            map_.InPage(map_.site.search_field)) {
          const PageItem* field = map_.ItemForHandle(map_.site.search_field);
          if (field && field->kind == ItemKind::kTextField && field->writable &&
              field->credential == CredentialKind::kNone) {
            found.field = field;
          }
        }
        break;
      case SitePart::kResultList:
        if (map_.site.results && !map_.lists.empty() &&
            map_.lists[0].from_site) {
          found.list = &map_.lists[0];
        }
        break;
      case SitePart::kPlayer:
        if (map_.site.media.valid()) {
          for (const PageMedia& media : map_.media) {
            if (media.handle == map_.site.media) {
              found.media = &media;
              break;
            }
          }
        }
        break;
    }
    return found;
  }

  void NoteSitePart(SitePart part, const LocatedPart& found) {
    if (found.source == PartSource::kSkill || !env_.web_page) {
      return;
    }
    const SiteHint* hint = Hint();
    SitePartUse use;
    use.part = part;
    use.source = found.source;
    use.host = env_.host;
    use.name = HintName(part, found);
    use.hint_missed = hint && !hint->name(part).empty() &&
                      found.source == PartSource::kGeneric;
    turn_.site_parts.push_back(std::move(use));
  }

  void UsedList(const PageList& list) {
    const SiteHint* hint = Hint();
    LocatedPart found;
    found.list = &list;
    // The site skill's results aren't learned (the skill knows them).
    found.source = list.from_site ? PartSource::kSkill
                   : hint && !hint->result_list.empty() &&
                           FoldForComparison(hint->result_list) ==
                               FoldForComparison(list.label)
                       ? PartSource::kHint
                       : PartSource::kGeneric;
    NoteSitePart(SitePart::kResultList, found);
  }

  static VoiceStep LearningStep(LearningOp op, std::string text) {
    VoiceStep step = Step(VoiceStepKind::kLearning);
    step.index = static_cast<int>(op);
    step.text = std::move(text);
    return step;
  }

  void RememberRoutine(const std::string& said) {
    const LearningEnvironment& learning = env_.learning;
    if (!learning.routines_available) {
      Say("I can't keep routines here.");
      return;
    }
    const std::string name = RoutineDisplayName(said);
    if (name.empty()) {
      Say("Say remember this as, then a short name for it.");
      return;
    }
    const std::string spoken = PageText(name);
    // A name in use: replaced on a "yes" (profile-routines).
    const RoutineNameMatch in_use =
        MatchRoutineName(learning.routines, name, env_.language);
    if (in_use.count > 1) {
      Say(
          Tr("You have {0} routines called {1}. Choose another name, or "
             "rename them in Agent mode.",
             {std::to_string(in_use.count), spoken}));
      return;
    }
    if (learning.this_steps.empty()) {
      Say(
          Tr("There's nothing to remember yet. Do it once, then say remember "
             "this as {0}.",
             {spoken}));
      return;
    }
    // A step of the AI's that a routine can't repeat (planner-routines);
    // the environment has it in the window's language.
    if (!learning.this_refusal.empty()) {
      Say(Tr("I can't remember this: {0}", {learning.this_refusal}));
      return;
    }
    Status(Tr("Remembering {0}", {spoken}));
    if (in_use.name) {
      Say(Tr("You already have a routine called {0}.", {spoken}));
    }
    Say(Tr("I'll remember: {0}.",
           {JoinSpokenList(learning.this_steps, env_.language)}));
    if (learning.this_planned) {
      Say("Some of these steps are the AI's, so you'll confirm the sites they "
          "use before it runs.");
    }
    VoiceStep save = LearningStep(
        in_use.name ? LearningOp::kReplaceRoutine : LearningOp::kSaveRoutine,
        name);
    save.count = learning.this_version;
    std::vector<VoiceStep> steps;
    steps.push_back(std::move(save));
    AskToConfirm(std::move(steps), in_use.name
                                       ? std::string("replace it")
                                       : Tr("save it as {0}", {spoken}));
  }

  void RunRoutine(const std::string& said) {
    const LearningEnvironment& learning = env_.learning;
    if (!learning.routines_available) {
      Say("I can't run routines here.");
      return;
    }
    const RoutineNameMatch match =
        MatchRoutineName(learning.routines, said, env_.language);
    const std::string* name = match.name;
    if (match.count > 1) {
      Say(
          Tr("You have {0} routines called {1}. Rename one in Agent mode to "
             "run it by voice.",
             {std::to_string(match.count), PageText(said)}));
      return;
    }
    if (!name && FindRoutineName(learning.unclaimed, said, env_.language)) {
      Say(Tr("{0} was made before routines belonged to a profile.",
             {PageText(said)}));
      OfferUnclaimed();
      return;
    }
    if (!name) {
      Say(learning.routines.empty()
              ? std::string("You don't have any routines yet. Do something, "
                            "then say remember this as, and a name.")
              : Tr("I don't have a routine called {0}. Say what are my "
                   "routines.",
                   {PageText(said)}));
      return;
    }
    Status(Tr("Running {0}", {PageText(*name)}));
    Add(LearningStep(LearningOp::kRunRoutine, *name));
  }

  void ForgetRoutine(const std::string& said) {
    const LearningEnvironment& learning = env_.learning;
    const RoutineNameMatch match =
        learning.routines_available
            ? MatchRoutineName(learning.routines, said, env_.language)
            : RoutineNameMatch();
    const std::string* name = match.name;
    if (match.count > 1) {
      Say(
          Tr("You have {0} routines called {1}. Forget the one you mean in "
             "Agent mode.",
             {std::to_string(match.count), PageText(said)}));
      return;
    }
    if (!name) {
      Say(Tr("I don't have a routine called {0}.", {PageText(said)}));
      return;
    }
    std::vector<VoiceStep> steps;
    steps.push_back(LearningStep(LearningOp::kForgetRoutine, *name));
    AskToConfirm(std::move(steps),
                 Tr("forget the routine {0}", {PageText(*name)}));
  }

  void ListRoutines() {
    const std::vector<std::string>& names = env_.learning.routines;
    if (!env_.learning.routines_available ||
        (names.empty() && env_.learning.unclaimed.empty())) {
      Say("You don't have any routines yet. Do something, then say remember "
          "this as, and a name.");
      return;
    }
    if (names.empty()) {
      OfferUnclaimed();
      return;
    }
    std::vector<std::string> read;
    for (size_t i = 0; i < names.size() && i < kMaxRoutinesRead; ++i) {
      read.push_back(PageText(names[i]));
    }
    const std::string list = JoinSpokenList(read, env_.language);
    const bool more = names.size() > read.size();
    if (names.size() == 1) {
      Say(Tr("You have one routine: {0}. Say run, then its name.", {list}));
    } else if (more) {
      Say(
          Tr("You have {0} routines: {1}, and more in Agent mode. Say run, "
             "then its name.",
             {std::to_string(names.size()), list}));
    } else {
      Say(Tr("You have {0} routines: {1}. Say run, then its name.",
             {std::to_string(names.size()), list}));
    }
    OfferUnclaimed();
  }

  // Routines made before routines belonged to a profile (profile-routines):
  // a "yes" keeps them in this profile, when the user heard every name; a
  // "no" leaves them for another (Declined()).
  void OfferUnclaimed() {
    const std::vector<std::string>& names = env_.learning.unclaimed;
    if (!env_.learning.routines_available || names.empty()) {
      return;
    }
    const bool one = names.size() == 1;
    const std::string count = std::to_string(names.size());
    if (names.size() > kMaxRoutinesRead) {
      Say(
          Tr("{0} routines were made before routines belonged to a profile. "
             "Choose the ones to keep here in Agent mode.",
             {count}));
      return;
    }
    std::vector<std::string> read;
    for (const std::string& name : names) {
      read.push_back(PageText(name));
    }
    const std::string list = JoinSpokenList(read, env_.language);
    Say(one ? Tr("One routine was made before routines belonged to a "
                 "profile: {0}.",
                 {list})
            : Tr("{0} routines were made before routines belonged to a "
                 "profile: {1}.",
                 {count, list}));
    VoiceStep claim = LearningStep(LearningOp::kClaimRoutines, std::string());
    claim.count = env_.learning.unclaimed_version;
    std::vector<VoiceStep> steps;
    steps.push_back(std::move(claim));
    AskToConfirm(std::move(steps), one ? "keep it here" : "keep them here");
  }

  // What "no" says to the question that waits, with the learning step it
  // takes (profile-routines): a name in use kept asks for another; the
  // routines from before profiles are left for another profile.
  std::string Declined(bool confirming) {
    if (!confirming) {
      return "Okay.";
    }
    for (const VoiceStep& held : state().confirm_steps) {
      if (held.kind != VoiceStepKind::kLearning) {
        continue;
      }
      if (held.index == static_cast<int>(LearningOp::kReplaceRoutine)) {
        return "Okay, I won't replace it. Say remember this as, and another "
               "name.";
      }
      if (held.index == static_cast<int>(LearningOp::kClaimRoutines)) {
        VoiceStep decline =
            LearningStep(LearningOp::kDeclineRoutines, std::string());
        decline.count = held.count;
        Add(std::move(decline));
        return "Okay, I'll leave them for another profile. You can still "
               "keep them here in Agent mode.";
      }
    }
    return "Okay, I won't.";
  }

  void ForgetWord(const std::string& said) {
    const std::string key = FoldForComparison(said);
    const std::vector<std::string>& words = env_.learning.words;
    if (key.empty() ||
        std::find(words.begin(), words.end(), key) == words.end()) {
      Say(Tr("I haven't learned the word {0}.", {PageText(said)}));
      return;
    }
    std::vector<VoiceStep> steps;
    steps.push_back(LearningStep(LearningOp::kForgetWord, said));
    AskToConfirm(std::move(steps), Tr("forget the word {0}", {PageText(said)}));
  }

  void ForgetLearning() {
    std::vector<VoiceStep> steps;
    steps.push_back(LearningStep(LearningOp::kForgetEverything, std::string()));
    Say("That's your routines, the words and corrections I learned, the site "
        "hints and your saved preferences.");
    AskToConfirm(std::move(steps), "forget everything I learned from you");
  }

  // ---- Saved preferences (voice_preferences.h) ---------------------------

  void RememberPreference(const std::string& said) {
    if (!env_.learning.routines_available) {
      Say("I can't keep preferences here.");
      return;
    }
    std::string text = PreferenceText(said);
    if (text.empty()) {
      Say("Say remember that, then what you prefer. For example: remember "
          "that I prefer aisle seats.");
      return;
    }
    if (LooksSecret(text)) {
      Say("I don't keep passwords, codes or numbers like that as a "
          "preference. Keep them in the vault.");
      return;
    }
    Status("Saving your preference");
    Add(LearningStep(LearningOp::kRememberPreference, std::move(text)));
  }

  // |about|: what the preferences to forget are about; "" every one.
  void ForgetPreference(const std::string& about) {
    const std::vector<SavedPreference>& kept = env_.learning.preferences;
    if (!env_.learning.routines_available || kept.empty()) {
      Say("You haven't saved any preferences.");
      return;
    }
    std::vector<VoiceStep> steps;
    steps.push_back(LearningStep(LearningOp::kForgetPreferences, about));
    if (about.empty()) {
      AskToConfirm(std::move(steps),
                   kept.size() == 1
                       ? std::string("forget your saved preference")
                       : Tr("forget your {0} saved preferences",
                            {std::to_string(kept.size())}));
      return;
    }
    const std::vector<size_t> matches = MatchPreferences(kept, about);
    if (matches.empty()) {
      Say(Tr("I don't have a saved preference about {0}.", {PageText(about)}));
      return;
    }
    if (matches.size() == 1) {
      AskToConfirm(std::move(steps),
                   Tr("forget this preference: {0}",
                      {PageText(kept[matches.front()].text)}));
      return;
    }
    std::vector<std::string> read;
    for (size_t i = 0; i < matches.size() && i < kMaxPreferencesRead; ++i) {
      read.push_back(PageText(kept[matches[i]].text));
    }
    Say(Tr("{0} preferences are about {1}: {2}.",
           {std::to_string(matches.size()), PageText(about),
            JoinSpokenList(read, env_.language)}));
    AskToConfirm(std::move(steps), "forget them");
  }

  void ListPreferences() {
    const std::vector<SavedPreference>& kept = env_.learning.preferences;
    if (!env_.learning.routines_available || kept.empty()) {
      Say("You haven't saved any preferences. Say remember that, then what "
          "you prefer.");
      return;
    }
    // The newest first.
    std::vector<std::string> read;
    for (auto it = kept.rbegin();
         it != kept.rend() && read.size() < kMaxPreferencesRead; ++it) {
      read.push_back(PageText(it->text));
    }
    const std::string list = JoinSpokenList(read, env_.language);
    if (kept.size() == 1) {
      Say(Tr("I remember one preference: {0}.", {list}));
    } else if (kept.size() > read.size()) {
      Say(Tr("I remember {0} preferences. The newest: {1}.",
             {std::to_string(kept.size()), list}));
    } else {
      Say(Tr("I remember {0} preferences: {1}.",
             {std::to_string(kept.size()), list}));
    }
  }

  // ---- Conversation ------------------------------------------------------

  // |confirming|: a confirmation was pending when it was heard.
  void Unknown(const VoiceCommand& command, int depth, bool confirming) {
    // What was heard is said back cleaned and capped, as page text is: an
    // utterance can hold characters no voice should be given.
    const std::string echo = PageText(command.heard);
    if (echo.empty()) {
      Say("I didn't catch that.");
      return;
    }
    // While the browser's prompt waits for its word, what isn't a command
    // goes to no planner (PlannerMayTakeIt()): it is asked again.
    if (!PlannerMayTakeIt()) {
      PromptReply again;
      again.answer = PromptAnswer::kSayAgain;
      SayWithWord(ReplySpeech(state().prompt, again),
                  ReplySpeechWithoutWord(state().prompt, again));
      return;
    }
    // A "yes" or "no" with no question pending (it expired, or another
    // command dropped it) is no task for the planner.
    ParseContext answering = ContextFor(state(), map_, env_);
    answering.expecting_yes_no = true;
    const VoiceCommandKind answer =
        ParseVoiceCommand(command.heard, answering).kind;
    if (answer == K::kYes || answer == K::kNo) {
      Say("There's nothing to confirm.");
      return;
    }
    // A routine's name on its own runs it (before the planner is asked).
    if (MatchRoutineName(env_.learning.routines, command.heard, env_.language)
            .count) {
      RunRoutine(command.heard);
      return;
    }
    // A site's name on its own: a site the browser knows by name, or one
    // opened by voice here (voice_browser_logic.h).
    if (PlanSiteNameAlone(command, *this)) {
      return;
    }
    // A misheard command ("close this tip" for "close this tab", a scrap of
    // "Hey Molt" in front of one), repaired before the planner is asked
    // (voice_repair.h); not when it may have been a confirmation's answer.
    if (depth == 0 && !confirming) {
      ParseContext context = ContextFor(state(), map_, env_);
      context.wake_said = command.wake_said;
      if (std::optional<RepairedCommand> repaired =
              RepairMisheardCommand(command.heard, context)) {
        Plan(repaired->command, depth + 1);
        return;
      }
    }
    // The name of one thing on the page and nothing more ("Hey Molt, the
    // cart", the verb lost or never said): pressed, as "click" would.
    if (depth == 0 && !confirming && PressNameSaidAlone(command)) {
      return;
    }
    if (depth == 0 && !confirming && PressNameAfterMisheardClick(command)) {
      return;
    }
    if (depth == 0 && !confirming && ChooseOptionNamedAfterItsList(command)) {
      return;
    }
    if (depth == 0 && !confirming && TypeAfterTheFieldPrompt(command)) {
      return;
    }
    VoiceStep planner = Step(VoiceStepKind::kToPlanner);
    planner.text = command.heard;
    planner.preface = Tr(
        "I can't do that yet: {0}. Say what can I say to hear what I can do.",
        {Quoted(echo)});
    Add(std::move(planner));
  }

  // Right after "<name> field. Say type, then your text." (within
  // kFieldPromptTextMs, on that page, the field still the one in focus),
  // two words or more the grammar has nothing for are that text: typed as
  // "type" and they would be, and said back ("Typed: ..."), "undo" taking
  // them out. Never a credential field (Dictation() refuses it).
  bool TypeAfterTheFieldPrompt(const VoiceCommand& command) {
    ConversationState& s = state();
    const int64_t since = env_.now_ms - s.field_prompt_ms;
    if (s.field_prompt_ms < 0 || since < 0 || since > kFieldPromptTextMs ||
        s.field_page_id != env_.page_id || !s.field.valid()) {
      return false;
    }
    const PageItem* field = map_.ItemForHandle(s.field);
    if (!field || field->kind != ItemKind::kTextField || !field->writable ||
        field->credential != CredentialKind::kNone) {
      return false;
    }
    const NormalizedText words = NormalizeSpokenText(command.heard, {});
    if (words.words.size() < 2) {
      return false;
    }
    // The text as "type <it>" gives it: spoken punctuation, the sentence's
    // last stop.
    const VoiceCommand typed = ParseVoiceCommand(
        "type " + command.heard, ContextFor(state(), map_, env_));
    if (typed.kind != K::kType || typed.text.empty()) {
      return false;
    }
    s.field_prompt_ms = -1;
    Dictation(typed);
    return true;
  }

  // A name said alone presses the one item on the page named just that
  // (MatchOptions::whole_name_only): a short name (kMaxNameAloneWords
  // words once "the" and the like are gone), with no role, position or
  // "by" in it, and not while the browser waits for an answer to a list it
  // read (Choose() takes those). A list read before and no longer waiting
  // (answered, or read on another page) doesn't hold it back: build 57's
  // "Himalt the cart." on the shop it had read ("3 items. Say a number or
  // a name."), a mug added since, went to the planner. Anything else goes
  // on to the planner.
  bool PressNameSaidAlone(const VoiceCommand& command) {
    const ParseContext context = ContextFor(state(), map_, env_);
    if (context.expecting_choice) {
      return false;
    }
    return PressNameAlone(CommandWords(command.heard, context));
  }

  // "Good country", "thick reply", "clicked message" (the spoken suite's
  // Phase 2 runs, build 45): "click" as the recognizer heard it, then the
  // whole name of one thing on the page, pressed as "click" would (asking
  // first where it asks), as a name said alone is; "fix send me the
  // newsletter": "check", for a check box only ("fix" is a request of its
  // own too). Only after the wake phrase, and only in English; "good
  // morning" with nothing named just "Morning" is still the planner's.
  // Also after a list was read (build 48: "Good checkout" on the cart it
  // had read): the misheard "click" is no answer to the list, and a name
  // of its items said so is pressed as "click" would press it.
  bool PressNameAfterMisheardClick(const VoiceCommand& command) {
    if (env_.language != Language::kEnglish ||
        !(command.wake_said || env_.wake_heard)) {
      return false;
    }
    struct MisheardClick {
      std::string_view word;
      std::optional<ChoiceRole> only;
    };
    static constexpr MisheardClick kMisheardClick[] = {
        {"good", std::nullopt},
        {"thick", std::nullopt},
        {"clicked", std::nullopt},
        {"fix", ChoiceRole::kCheckBox},
    };
    const std::string words =
        CommandWords(command.heard, ContextFor(state(), map_, env_));
    const size_t space = words.find(' ');
    if (space == std::string::npos) {
      return false;
    }
    const std::string_view first = std::string_view(words).substr(0, space);
    const auto it = std::find_if(
        std::begin(kMisheardClick), std::end(kMisheardClick),
        [first](const MisheardClick& m) { return m.word == first; });
    if (it == std::end(kMisheardClick)) {
      return false;
    }
    return PressNameAlone(words.substr(space + 1), it->only);
  }

  // Right after "<name> list ... Its options: ... Say choose, then one."
  // (within kSelectPromptMs, on that page, that list still there): the
  // whole name of one of its options and nothing more chooses it, as
  // "choose" would; so does one after "to", "choose" as the recognizer
  // heard it (build 57's "Hey mold to Spain." after the country list's
  // options went to the planner). Only that list's options, named wholly.
  bool ChooseOptionNamedAfterItsList(const VoiceCommand& command) {
    const ConversationState& s = state();
    const int64_t since = env_.now_ms - s.select_prompt_ms;
    if (s.select_prompt_ms < 0 || since < 0 || since > kSelectPromptMs ||
        s.select_page_id != env_.page_id || !s.select.valid()) {
      return false;
    }
    std::string words =
        CommandWords(command.heard, ContextFor(state(), map_, env_));
    if (env_.language == Language::kEnglish &&
        std::string_view(words).starts_with("to ")) {
      words.erase(0, 3);
    }
    if (words.empty()) {
      return false;
    }
    const std::optional<ChoiceRef> ref =
        ParseChoiceRef(words, env_.language, /*bare_numbers=*/false);
    if (!ref || ref->kind != ChoiceRef::Kind::kDescription || ref->roles ||
        ref->ordinal != 0 || ref->words.empty() ||
        ref->words.size() > kMaxNameAloneWords || !ref->by_words.empty() ||
        !ref->from_words.empty()) {
      return false;
    }
    return ChooseOption(*ref, /*any_select=*/false, /*whole_name_only=*/true);
  }

  // The one item on the page whose whole name is |words| (of role |only|,
  // when given): its index in |items|, which it fills with the page's
  // items.
  std::optional<size_t> ItemNamedAlone(const std::string& words,
                                       Attempt& items,
                                       std::optional<ChoiceRole> only) {
    if (words.empty()) {
      return std::nullopt;
    }
    const std::optional<ChoiceRef> ref =
        ParseChoiceRef(words, env_.language, /*bare_numbers=*/false);
    if (!ref || ref->kind != ChoiceRef::Kind::kDescription || ref->roles ||
        ref->ordinal != 0 || ref->words.empty() ||
        ref->words.size() > kMaxNameAloneWords || !ref->by_words.empty() ||
        !ref->from_words.empty()) {
      return std::nullopt;
    }
    items.set = CandidatesFromItems(map_);
    items.context = ListContext::kItems;
    if (items.set.empty()) {
      return std::nullopt;
    }
    MatchOptions options;
    options.language = env_.language;
    options.whole_name_only = true;
    const ChoiceMatch match =
        MatchSpokenChoice(*ref, items.set.candidates, options);
    if (match.outcome != ChoiceOutcome::kUnique ||
        (only && items.set.candidates[match.index].role != *only)) {
      return std::nullopt;
    }
    return match.index;
  }

  // The one item on the page whose whole name is |words| (of role |only|,
  // when given), pressed.
  bool PressNameAlone(const std::string& words,
                      std::optional<ChoiceRole> only = std::nullopt) {
    Attempt items;
    const std::optional<size_t> index = ItemNamedAlone(words, items, only);
    if (!index) {
      return false;
    }
    Chosen(items, *index, ChoiceVerb::kDefault);
    return true;
  }

  // Whether one item on the page is named |words| wholly (PressNameAlone()
  // would press it).
  bool NameAlone(const std::string& words) {
    Attempt items;
    return ItemNamedAlone(words, items, std::nullopt).has_value();
  }

  // The one control on the page named with |word| ("Grid view" for
  // "grid"), pressed: the matcher's unique match, when it is a button, a
  // tab, a radio button, a check box or a menu item (not a link, which
  // may be a headline about a power grid) and its name holds the word
  // itself or its plural (not only a word that sounds like it).
  bool PressNamedWith(const std::string& word) {
    const std::optional<ChoiceRef> ref =
        ParseChoiceRef(word, env_.language, /*bare_numbers=*/false);
    if (!ref || ref->kind != ChoiceRef::Kind::kDescription || ref->roles ||
        ref->ordinal != 0 || ref->words.empty() || !ref->by_words.empty() ||
        !ref->from_words.empty()) {
      return false;
    }
    Attempt items;
    items.set = CandidatesFromItems(map_);
    items.context = ListContext::kItems;
    if (items.set.empty()) {
      return false;
    }
    MatchOptions options;
    options.language = env_.language;
    const ChoiceMatch match =
        MatchSpokenChoice(*ref, items.set.candidates, options);
    if (match.outcome != ChoiceOutcome::kUnique) {
      return false;
    }
    const ChoiceCandidate& candidate = items.set.candidates[match.index];
    switch (candidate.role) {
      case ChoiceRole::kButton:
      case ChoiceRole::kTab:
      case ChoiceRole::kRadioButton:
      case ChoiceRole::kCheckBox:
      case ChoiceRole::kOption:
        break;
      default:
        return false;
    }
    const NormalizedText name = NormalizeSpokenText(candidate.title, {});
    bool holds = false;
    for (size_t i = 0; i < name.words.size() && !holds; ++i) {
      holds = SameWordOrPlural(name.Word(i), word);
    }
    if (!holds) {
      return false;
    }
    Chosen(items, match.index, ChoiceVerb::kDefault);
    return true;
  }

  void SetVerbosity(Verbosity requested) {
    Verbosity& v = state().verbosity;
    switch (requested) {
      case Verbosity::kBrief:
      case Verbosity::kNormal:
      case Verbosity::kFull:
        v = requested;
        break;
      case Verbosity::kMore:
        v = v == Verbosity::kBrief ? Verbosity::kNormal : Verbosity::kFull;
        break;
      case Verbosity::kLess:
        v = v == Verbosity::kFull ? Verbosity::kNormal : Verbosity::kBrief;
        break;
    }
    Say(v == Verbosity::kBrief    ? "Brief answers."
        : v == Verbosity::kNormal ? "Normal detail."
                                  : "Full detail.");
  }

  void Help() {
    std::vector<VoiceCommandKind> kinds;
    if (ConfirmationValid(state(), env_)) {
      kinds = {K::kYes, K::kNo};
    }
    if (FieldInFocus(state(), map_, env_)) {
      kinds.insert(kinds.end(), {K::kType, K::kReadBack, K::kSubmit});
    }
    if (MainList(map_) || ListValid(state(), env_)) {
      kinds.insert(kinds.end(), {K::kChoose, K::kReadResults});
    }
    if (env_.media_session || !map_.media.empty()) {
      kinds.insert(kinds.end(),
                   {K::kPause, K::kVolumeUp, K::kSkipForward, K::kFullScreen});
    }
    kinds.insert(kinds.end(), {K::kOpenSite, K::kSearch, K::kBack,
                               K::kReadHeadings, K::kWhereAmI, K::kStop});
    // A menu, the browser's list, a reading, a player first.
    AddBrowserHelpKinds(state(), env_, kinds);
    std::vector<std::string> examples;
    for (VoiceCommandKind kind : kinds) {
      if (examples.size() >= kMaxHelpExamples) {
        break;
      }
      for (const CommandInfo& info : CommandInfos(env_.language)) {
        if (info.kind == kind && !info.example.empty()) {
          examples.push_back(std::string(info.example));
          break;
        }
      }
    }
    std::string said = Tr("You can say: ");
    for (size_t i = 0; i < examples.size(); ++i) {
      if (i > 0) {
        said += i + 1 == examples.size() ? Tr("; or ") : "; ";
      }
      said += examples[i];
    }
    std::vector<std::string> sentences = {said + "."};
    // A question from the browser waiting, typing's punctuation.
    const std::string context = BrowserHelpContext(
        state(), map_, env_, FieldInFocus(state(), map_, env_) != nullptr);
    if (!context.empty()) {
      sentences.push_back(context);
    }
    sentences.push_back(Tr("The full list is in Voice commands, in the help."));
    Say(ChunkSentences(sentences));
  }

  // A planner lives on its Plan*() function's stack, inside its inputs' lives.
  MOLT_RAW_PTR_EXCLUSION const PageMap& map_;
  MOLT_RAW_PTR_EXCLUSION const VoiceEnvironment& env_;
  VoiceTurn turn_;
  std::vector<std::string> spoken_;
  // The turn only asked for what was said over voice mode's voice again
  // (SayAgainOnceQuiet()).
  bool said_again_ = false;
};

}  // namespace

VoiceStep::VoiceStep() = default;
VoiceStep::~VoiceStep() = default;
VoiceStep::VoiceStep(const VoiceStep&) = default;
VoiceStep& VoiceStep::operator=(const VoiceStep&) = default;
VoiceStep::VoiceStep(VoiceStep&&) = default;
VoiceStep& VoiceStep::operator=(VoiceStep&&) = default;

VoiceEnvironment::VoiceEnvironment() = default;
VoiceEnvironment::~VoiceEnvironment() = default;
VoiceEnvironment::VoiceEnvironment(const VoiceEnvironment&) = default;
VoiceEnvironment& VoiceEnvironment::operator=(const VoiceEnvironment&) =
    default;
VoiceEnvironment::VoiceEnvironment(VoiceEnvironment&&) = default;
VoiceEnvironment& VoiceEnvironment::operator=(VoiceEnvironment&&) = default;

ConversationState::ConversationState() = default;
ConversationState::~ConversationState() = default;
ConversationState::ConversationState(const ConversationState&) = default;
ConversationState& ConversationState::operator=(const ConversationState&) =
    default;
ConversationState::ConversationState(ConversationState&&) = default;
ConversationState& ConversationState::operator=(ConversationState&&) =
    default;

VoiceTurn::VoiceTurn() = default;
VoiceTurn::~VoiceTurn() = default;
VoiceTurn::VoiceTurn(const VoiceTurn&) = default;
VoiceTurn& VoiceTurn::operator=(const VoiceTurn&) = default;
VoiceTurn::VoiceTurn(VoiceTurn&&) = default;
VoiceTurn& VoiceTurn::operator=(VoiceTurn&&) = default;

std::string_view FailureText(StepFailure failure) {
  switch (failure) {
    case StepFailure::kNotActive:
      return "Voice mode is off in this tab.";
    case StepFailure::kStale:
      return "The page changed before I could do that. Say it again.";
    case StepFailure::kNotAllowed:
      return "I can't do that on this page.";
    case StepFailure::kDisabled:
      return "That's turned off on the page.";
    case StepFailure::kNotEditable:
      return "I can't type there.";
    case StepFailure::kCredentialField:
      return "That's a password, card or code field. Voice mode never types "
             "or reads those.";
    case StepFailure::kTooLong:
      return "That's too much text to type.";
    case StepFailure::kNotMedia:
      return "That isn't something I can play.";
    case StepFailure::kNoMediaSession:
      return "Nothing has played in this tab yet.";
    case StepFailure::kFocusNotConfirmed:
      return "The page didn't let me send that.";
    case StepFailure::kCancelled:
      return "";
    case StepFailure::kBlockedURL:
      return "I can only open web pages.";
    case StepFailure::kNoTab:
      return "There's no tab to do that in.";
    case StepFailure::kUnavailable:
      return "I can't do that here.";
  }
  return "";
}

std::string_view FailureText(StepFailure failure, Language language) {
  return Translated(language, FailureText(failure));
}

ParseContext ContextFor(const ConversationState& state,
                        const PageMap& map,
                        const VoiceEnvironment& env) {
  ParseContext context;
  context.language = env.language;
  context.expecting_yes_no = ConfirmationValid(state, env);
  context.expecting_choice =
      (state.expecting_choice && ListValid(state, env)) ||
      state.numbers_shown ||
      // The browser's list read last, or its menu (voice_browser_logic.h).
      BrowserListValid(state, env) || env.browser.menu_open;
  context.text_field_focused = FieldInFocus(state, map, env) != nullptr;
  context.expecting_site = SiteQuestionWaits(state, env.now_ms) &&
                           state.site_question_page_id == env.page_id;
  context.wake_heard = env.wake_heard;
  return context;
}

VoiceTurn PlanUtterance(std::string_view utterance,
                        const PageMap& map,
                        const VoiceEnvironment& env,
                        const ConversationState& state) {
  return PlanCommand(
      ParseVoiceCommand(utterance, ContextFor(state, map, env)), map, env,
      state);
}

VoiceTurn PlanCommand(const VoiceCommand& command,
                      const PageMap& map,
                      const VoiceEnvironment& env,
                      const ConversationState& state) {
  Planner planner(map, env, state);
  planner.Plan(command, /*depth=*/0);
  return planner.Finish();
}

VoiceTurn PlanFollowUp(const VoiceStep& wait,
                       const PageMap& map,
                       const VoiceEnvironment& env,
                       const ConversationState& state) {
  Planner planner(map, env, state);
  planner.FollowUp(wait);
  return planner.Finish();
}

VoiceTurn PlanSiteQuestion(std::string_view intro,
                           const VoiceEnvironment& env,
                           const ConversationState& state) {
  const PageMap no_map;
  Planner planner(no_map, env, state);
  planner.SiteQuestion(intro);
  return planner.Finish();
}

VoiceTurn PlanPlannerQuestion(int question,
                              std::string_view what,
                              const VoiceEnvironment& env,
                              const ConversationState& state) {
  const PageMap no_map;
  Planner planner(no_map, env, state);
  planner.PlannerQuestion(question, what);
  return planner.Finish();
}

int PlannerQuestionHeld(const ConversationState& state) {
  if (!state.confirming) {
    return 0;
  }
  for (const VoiceStep& held : state.confirm_steps) {
    if (held.kind == VoiceStepKind::kPlannerAnswer && held.flag) {
      return held.index;
    }
  }
  return 0;
}

VoiceTurn PlanPageRequestQuestion(int question,
                                  std::string_view said,
                                  std::string_view verb,
                                  const VoiceEnvironment& env,
                                  const ConversationState& state) {
  const PageMap no_map;
  Planner planner(no_map, env, state);
  planner.PageRequestQuestion(question, said, verb);
  return planner.Finish();
}

VoiceTurn PlanBrowserPrompt(int id,
                            const BrowserPrompt& prompt,
                            std::string_view word,
                            const VoiceEnvironment& env,
                            const ConversationState& state) {
  const PageMap no_map;
  Planner planner(no_map, env, state);
  planner.ReadPrompt(id, prompt, word);
  return planner.Finish();
}

VoiceTurn PlanBrowserPromptGone(int id,
                                std::string_view said,
                                const VoiceEnvironment& env,
                                const ConversationState& state) {
  const PageMap no_map;
  Planner planner(no_map, env, state);
  planner.PromptGone(id, said);
  return planner.Finish();
}

int BrowserPromptHeld(const ConversationState& state, int64_t now_ms) {
  return PromptWaits(state.prompt, now_ms) ? state.prompt.id : 0;
}

VoiceTurn PlanBrowserItems(const VoiceStep& asked,
                           std::vector<BrowserItem> items,
                           const VoiceEnvironment& env,
                           const ConversationState& state) {
  const PageMap no_map;
  Planner planner(no_map, env, state);
  planner.BrowserItems(asked, std::move(items));
  return planner.Finish();
}

bool SetAsideOverOwnVoice(VoiceCommandKind kind,
                          bool list_choice_only,
                          bool working) {
  return list_choice_only && working && kind == VoiceCommandKind::kUnknown;
}

bool AnswersBrowserPrompt(const VoiceCommand& command,
                          const VoiceEnvironment& env,
                          const ConversationState& state) {
  return !env.moltnet && PromptWaits(state.prompt, env.now_ms) &&
         PromptReplyFor(command, env, state).answer != PromptAnswer::kNone;
}

int PageRequestQuestionHeld(const ConversationState& state) {
  if (!state.confirming) {
    return 0;
  }
  for (const VoiceStep& held : state.confirm_steps) {
    if (held.kind == VoiceStepKind::kPageRequestAnswer && held.flag) {
      return held.index;
    }
  }
  return 0;
}

bool NeedsConfirmation(std::string_view label,
                       std::string_view url,
                       const PageMap& map) {
  const std::vector<std::string> words =
      SplitWords(FoldForComparison(label));
  for (std::string_view word : kConfirmWords) {
    if (HasWord(words, word)) {
      return true;
    }
  }
  for (size_t i = 0; i + 1 < words.size(); ++i) {
    for (const auto& pair : kConfirmPairs) {
      if (words[i] == pair[0] && words[i + 1] == pair[1]) {
        return true;
      }
    }
  }
  const std::string lower_url = Lower(url.substr(0, kMaxUrlScan));
  for (std::string_view path : kSignOutPaths) {
    if (lower_url.find(path) != std::string::npos) {
      return true;
    }
  }
  for (const PageItem& item : map.items) {
    if (item.credential == CredentialKind::kPaymentCard) {
      return true;
    }
  }
  return false;
}

LoopActivity DecideLoopActivity(bool active,
                                bool speaking,
                                bool waiting,
                                bool busy) {
  if (speaking) {
    return LoopActivity::kSpeaking;
  }
  if (waiting || busy) {
    return LoopActivity::kThinking;
  }
  return active ? LoopActivity::kListening : LoopActivity::kOff;
}

PageWaitDecision DecidePageWait(const PageWaitFacts& facts) {
  if (facts.navigation_expected) {
    return PageWaitDecision::kKeepWaiting;
  }
  if (!facts.tree_expected) {
    return facts.loading ? PageWaitDecision::kKeepWaiting
                         : PageWaitDecision::kFinish;
  }
  if (facts.loading) {
    return PageWaitDecision::kKeepWaiting;
  }
  // Loaded, but no tree came (a page back from the back-forward cache may
  // not send it by itself): the renderers send their trees again, whole.
  if (!facts.has_tree) {
    return facts.tree_asked ? PageWaitDecision::kKeepWaiting
                            : PageWaitDecision::kAskForTrees;
  }
  if (!facts.tree_loaded) {
    // The tree is the page part way through: its update with the rest is
    // still to come.
    if (!facts.settle_passed) {
      return PageWaitDecision::kKeepWaiting;
    }
    // A few seconds on, it still doesn't say the page loaded: asked for
    // again, whole, as the page is now, once. Asked and still not, what it
    // holds is read, as a tree that never rests is: the hold is no longer
    // than kMaxSettle's.
    if (!facts.tree_asked) {
      return PageWaitDecision::kAskForTrees;
    }
  }
  return PageWaitDecision::kFinish;
}

DeferredWaitDecision DecideDeferredWait(const DeferredWaitFacts& facts) {
  if (facts.has_page_tree || facts.page_wait_passed) {
    return DeferredWaitDecision::kPlan;
  }
  return facts.tree_asked ? DeferredWaitDecision::kKeepWaiting
                          : DeferredWaitDecision::kAskForTrees;
}

// What a Spanish page's buttons say for the same actions (folded).
constexpr std::string_view kSpanishConfirmWords[] = {
    "comprar",     "compra",    "pagar",       "pago",          "pedido",
    "pedir",       "tramitar",  "eliminar",    "borrar",        "suprimir",
    "descartar",   "papelera",  "enviar",      "publicar",      "responder",
    "comentar",    "confirmar", "suscribirse", "suscribir",     "suscribete",
    "desuscribir", "donar",     "transferir",  "transferencia",
};
constexpr std::string_view kSpanishConfirmPairs[][2] = {
    {"cerrar", "sesion"},
    {"finalizar", "compra"},
    {"realizar", "pedido"},
};

bool NeedsConfirmation(std::string_view label,
                       std::string_view url,
                       const PageMap& map,
                       Language language) {
  if (NeedsConfirmation(label, url, map)) {
    return true;
  }
  if (language != Language::kSpanish) {
    return false;
  }
  const std::vector<std::string> words = SplitWords(FoldForComparison(label));
  for (std::string_view word : kSpanishConfirmWords) {
    if (HasWord(words, word)) {
      return true;
    }
  }
  for (size_t i = 0; i + 1 < words.size(); ++i) {
    for (const auto& pair : kSpanishConfirmPairs) {
      if (words[i] == pair[0] && words[i + 1] == pair[1]) {
        return true;
      }
    }
  }
  return false;
}

const PageItem* SiteItem(const PageMap& map, const PageNodeHandle& part) {
  if (!part.valid() || !map.InPage(part)) {
    return nullptr;
  }
  const PageItem* item = map.ItemForHandle(part);
  return item && !item->disabled ? item : nullptr;
}

const PageItem* FindSearchField(const PageMap& map) {
  // The site's (its skill names it).
  if (map.site.search_field.valid() && map.InPage(map.site.search_field)) {
    const PageItem* field = map.ItemForHandle(map.site.search_field);
    if (field && field->kind == ItemKind::kTextField && field->writable &&
        field->credential == CredentialKind::kNone) {
      return field;
    }
  }
  const PageItem* found = nullptr;
  for (const PageItem& item : map.items) {
    // Never a frame's: what the user searches for isn't typed into a box
    // another site (an ad, a widget) put on the page.
    if (item.kind != ItemKind::kTextField || !item.writable ||
        !item.search_field || !map.InPage(item.handle)) {
      continue;
    }
    if (item.on_screen) {
      return &item;
    }
    if (!found) {
      found = &item;
    }
  }
  return found;
}

}  // namespace voice
}  // namespace molt_ai
