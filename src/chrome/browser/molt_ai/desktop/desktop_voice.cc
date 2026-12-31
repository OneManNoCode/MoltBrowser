// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/desktop/desktop_voice.h"

#include <utility>

#include "base/functional/bind.h"
#include "chrome/browser/molt_ai/desktop/desktop_logic.h"
#include "chrome/browser/molt_ai/voice/page_map_text.h"
#include "chrome/browser/molt_ai/voice/spoken_answers.h"
#include "chrome/browser/molt_ai/voice/spoken_choice.h"

namespace molt_ai {
namespace desktop {

namespace {

using K = voice::VoiceCommandKind;
using voice::ChoiceOutcome;
using voice::ChoiceRef;
using voice::ChoiceVerb;

// The words a ChoiceRef describes, as said ("switch to Notes").
std::string DescribedWords(const ChoiceRef& choice) {
  if (choice.kind != ChoiceRef::Kind::kDescription) {
    return std::string();
  }
  std::string out;
  for (const std::string& word : choice.words) {
    if (!out.empty()) {
      out += ' ';
    }
    out += word;
  }
  return out;
}

bool SameShown(const std::pair<DesktopRect, std::string>& shown,
               const DesktopElement& element) {
  return shown.first == element.bounds && shown.second == element.name;
}

}  // namespace

DesktopVoice::DesktopVoice(Delegate* delegate,
                           std::unique_ptr<DesktopBackend> backend)
    : delegate_(delegate), backend_(std::move(backend)) {}

DesktopVoice::~DesktopVoice() {
  HideNumbers();
}

void DesktopVoice::SetEnabled(bool enabled) {
  if (enabled == enabled_) {
    return;
  }
  enabled_ = enabled;
  if (!enabled_) {
    Cancel();
    return;
  }
  if (backend_) {
    // The system's own dialog, once: the user allows it in System Settings.
    backend_->HasPermission(/*prompt=*/true);
  }
}

bool DesktopVoice::OtherAppInFront() {
  if (!enabled()) {
    return false;
  }
  const std::optional<DesktopApp> front = backend_->FrontmostApp();
  return front && !front->is_browser;
}

bool DesktopVoice::expecting_yes_no() const {
  return pending_press_ && base::TimeTicks::Now() - pending_press_->asked <
                               kConfirmationTimeout;
}

void DesktopVoice::Cancel() {
  pending_press_.reset();
  HideNumbers();
}

void DesktopVoice::HideStaleNumbers() {
  if (shown_.empty()) {
    return;
  }
  const std::optional<DesktopApp> front =
      backend_ ? backend_->FrontmostApp() : std::nullopt;
  if (!front || front->pid != numbers_pid_) {
    HideNumbers();
  }
}

void DesktopVoice::HideNumbers() {
  shown_.clear();
  numbers_pid_ = 0;
  if (DesktopNumbersUi* ui = DesktopNumbersUi::Get(); ui && ui->shown()) {
    ui->Hide();
  }
}

void DesktopVoice::Say(std::string_view english,
                       std::initializer_list<std::string_view> args) {
  delegate_->DesktopSay(
      voice::Said(delegate_->DesktopLanguage(), english, args));
}

DesktopVoice::Outcome DesktopVoice::Handle(const voice::VoiceCommand& command) {
  if (!enabled()) {
    return Outcome::kNotHandled;
  }
  // The answer to "Should I press Send?".
  if (pending_press_) {
    const bool live = expecting_yes_no();
    PendingPress press = std::move(*pending_press_);
    pending_press_.reset();
    if (live && command.kind == K::kYes) {
      busy_ = true;
      backend_->Press(press.snapshot_id, press.element,
                      base::BindOnce(&DesktopVoice::OnAction,
                                     weak_factory_.GetWeakPtr(),
                                     voice::Said(delegate_->DesktopLanguage(),
                                                 "Pressed {0}.",
                                                 {press.name})));
      return Outcome::kHandled;
    }
    if (live && (command.kind == K::kNo || command.kind == K::kCancel)) {
      Say("Okay, I didn't press it.");
      return Outcome::kHandled;
    }
  }

  // From anywhere: apps, and the way back.
  if (command.kind == K::kSwitchApp) {
    if (command.text.empty()) {
      HideNumbers();
      delegate_->DesktopShowBrowser();
      Say("Back in the browser.");
      return Outcome::kHandled;
    }
    SwitchOrOpenApp(command.text, /*open=*/false, std::nullopt);
    return Outcome::kHandled;
  }
  if (command.kind == K::kOpenApp) {
    SwitchOrOpenApp(command.text, /*open=*/true, std::nullopt);
    return Outcome::kHandled;
  }

  switch (RouteDesktopCommand(command)) {
    case DesktopRoute::kBrowser:
      return Outcome::kNotHandled;
    case DesktopRoute::kBrowserInFront:
      HideNumbers();
      delegate_->DesktopShowBrowser();
      return Outcome::kNotHandled;
    case DesktopRoute::kBrowserOnly:
      Say("That works in the browser. Say go back to the browser first.");
      return Outcome::kHandled;
    case DesktopRoute::kDesktop:
      break;
  }

  switch (command.kind) {
    case K::kOpenSite:
      // "Open Notes": an app when one is so named, else the site.
      SwitchOrOpenApp(command.site_words.empty() ? command.site
                                                 : command.site_words,
                      /*open=*/true, command);
      return Outcome::kHandled;
    case K::kSwitchTab: {
      // "Switch to Notes" in another app: an app.
      const std::string name = DescribedWords(command.choice);
      if (name.empty()) {
        Say("That works in the browser. Say go back to the browser first.");
      } else {
        SwitchOrOpenApp(name, /*open=*/false, std::nullopt);
      }
      return Outcome::kHandled;
    }
    case K::kHideNumbers:
      HideNumbers();
      return Outcome::kHandled;
    default:
      break;
  }

  WithWindow(base::BindOnce(
      [](base::WeakPtr<DesktopVoice> self, voice::VoiceCommand command,
         const DesktopWindow& window, AppAccess access) {
        if (!self) {
          return;
        }
        switch (command.kind) {
          case K::kChoose:
            self->Choose(command, window, access);
            return;
          case K::kShowNumbers:
            self->ShowNumbers(window, access);
            return;
          case K::kType:
            self->Type(command.text, window, access);
            return;
          case K::kNewLine:
            self->Key(DesktopKey::kReturn, window, access);
            return;
          case K::kScrollDown:
          case K::kNextPage:
            self->ScrollWindow(ScrollDirection::kDown, window, access);
            return;
          case K::kScrollUp:
            self->ScrollWindow(ScrollDirection::kUp, window, access);
            return;
          case K::kScrollToTop:
            self->ScrollWindow(ScrollDirection::kToTop, window, access);
            return;
          case K::kScrollToBottom:
            self->ScrollWindow(ScrollDirection::kToBottom, window, access);
            return;
          case K::kReadPage: {
            const std::string text = WindowText(window, kMaxReadBytes);
            if (text.empty()) {
              self->Say("I can't find any text in this window.");
            } else {
              self->delegate_->DesktopRead(text);
            }
            return;
          }
          case K::kReadTitle:
          case K::kWhereAmI:
          case K::kDescribeScreen:
            self->delegate_->DesktopSay(
                DescribeWindow(window, self->delegate_->DesktopLanguage()));
            return;
          default:
            self->Say(
                "That works in the browser. Say go back to the browser "
                "first.");
            return;
        }
      },
      weak_factory_.GetWeakPtr(), command));
  return Outcome::kHandled;
}

// ---- The window --------------------------------------------------------------

void DesktopVoice::WithWindow(WindowTask task) {
  if (!backend_->HasPermission(/*prompt=*/false)) {
    Say(
        "To control other apps, allow MoltBrowser in System Settings, "
        "Privacy and Security, Accessibility. Then say it again.");
    backend_->HasPermission(/*prompt=*/true);
    return;
  }
  busy_ = true;
  backend_->ReadFrontWindow(base::BindOnce(
      &DesktopVoice::OnWindow, weak_factory_.GetWeakPtr(), std::move(task)));
}

void DesktopVoice::OnWindow(WindowTask task,
                            std::optional<DesktopWindow> window) {
  busy_ = false;
  if (!window || !IsWellFormed(*window)) {
    Say("I can't read this app's window. Some apps don't share it.");
    return;
  }
  const AppAccess access = AccessFor(window->app);
  if (access == AppAccess::kBlocked) {
    HideNumbers();
    Say(
        "I don't act in {0}: it holds passwords or system settings. Use the "
        "keyboard there, or say go back to the browser.",
        {voice::SpeechSafeText(window->app.name, kMaxSpokenNameChars)});
    return;
  }
  std::move(task).Run(*window, access);
}

// ---- Choosing ---------------------------------------------------------------

void DesktopVoice::Choose(const voice::VoiceCommand& command,
                          const DesktopWindow& window,
                          AppAccess access) {
  const std::vector<int> numbered = NumberedElements(window);
  const bool numbers_here =
      !shown_.empty() && numbers_pid_ == window.app.pid;
  const std::vector<voice::ChoiceCandidate> candidates =
      DesktopCandidates(window, numbered, numbers_here);
  voice::MatchOptions options;
  options.language = delegate_->DesktopLanguage();
  const voice::ChoiceMatch match =
      voice::MatchSpokenChoice(command.choice, candidates, options);
  const std::string app =
      voice::SpeechSafeText(window.app.name, kMaxSpokenNameChars);
  if (match.outcome == ChoiceOutcome::kAmbiguous) {
    std::string names;
    for (size_t i = 0; i < match.close.size() && i < 3; ++i) {
      if (!names.empty()) {
        names += ", ";
      }
      names += SpokenName(
          window.elements[static_cast<size_t>(numbered[match.close[i]])]);
    }
    Say("I found more than one: {0}. Say show numbers, then the number.",
        {names});
    return;
  }
  if (match.outcome != ChoiceOutcome::kUnique) {
    if (command.choice.kind == ChoiceRef::Kind::kNumber) {
      Say("There's no number {0} here. Say show numbers to see them.",
          {std::to_string(command.choice.number)});
    } else {
      Say("I can't find that in {0}. Say show numbers to see what I can "
          "press.",
          {app});
    }
    return;
  }
  const int id = numbered[match.index];
  const DesktopElement& element = window.elements[static_cast<size_t>(id)];
  // A number said for numbers that moved: shown again, nothing pressed.
  if (command.choice.kind == ChoiceRef::Kind::kNumber && numbers_here &&
      (match.index >= shown_.size() ||
       !SameShown(shown_[match.index], element))) {
    ShowNumbers(window, access);
    Say("The numbers changed. Say the number again.");
    return;
  }
  const std::string name = SpokenName(element);
  if (command.verb == ChoiceVerb::kRead ||
      command.verb == ChoiceVerb::kDescribe) {
    std::string text = name;
    if (!IsSensitiveField(element) && !element.value.empty()) {
      const std::string value =
          voice::SpeechSafeText(element.value, kMaxElementTextBytes);
      if (!value.empty() && value != name) {
        text += ". " + value;
      }
    }
    delegate_->DesktopRead(text);
    return;
  }
  if (access == AppAccess::kReadOnly) {
    Say("I only read {0}; I don't press or type there.", {app});
    return;
  }
  if (IsTextEntry(element.role)) {
    if (IsSensitiveField(element)) {
      Say("That's a password or code field. I don't type there; use the "
          "keyboard.");
      return;
    }
    busy_ = true;
    backend_->Focus(window.snapshot_id, id,
                    base::BindOnce(&DesktopVoice::OnAction,
                                   weak_factory_.GetWeakPtr(),
                                   voice::Said(delegate_->DesktopLanguage(),
                                               "In {0}. Say type, then the "
                                               "words.",
                                               {name})));
    return;
  }
  if (NeedsConfirmation(element, window)) {
    PendingPress press;
    press.snapshot_id = window.snapshot_id;
    press.element = id;
    press.name = name;
    press.asked = base::TimeTicks::Now();
    pending_press_ = std::move(press);
    Say("Should I press {0} in {1}? Say yes or no.", {name, app});
    return;
  }
  PressElement(window, id);
}

void DesktopVoice::PressElement(const DesktopWindow& window, int element) {
  busy_ = true;
  // The window changes under the numbers: they go.
  HideNumbers();
  backend_->Press(
      window.snapshot_id, element,
      base::BindOnce(
          &DesktopVoice::OnAction, weak_factory_.GetWeakPtr(),
          voice::Said(
              delegate_->DesktopLanguage(), "Pressed {0}.",
              {SpokenName(window.elements[static_cast<size_t>(element)])})));
}

void DesktopVoice::OnAction(std::string done, ActionResult result) {
  busy_ = false;
  switch (result) {
    case ActionResult::kDone:
      if (!done.empty()) {
        delegate_->DesktopSay(done);
      }
      return;
    case ActionResult::kStale:
      Say("The window changed. Say it again.");
      return;
    case ActionResult::kAppChanged:
      Say("Another app came to the front, so I stopped.");
      return;
    case ActionResult::kSecure:
      Say("That's a password or code field. I don't type there; use the "
          "keyboard.");
      return;
    case ActionResult::kFailed:
      Say("That didn't work in this app.");
      return;
  }
}

// ---- Numbers ----------------------------------------------------------------

void DesktopVoice::ShowNumbers(const DesktopWindow& window, AppAccess access) {
  const std::vector<int> numbered = NumberedElements(window);
  if (numbered.empty()) {
    HideNumbers();
    Say("I can't find anything to press in {0}.",
        {voice::SpeechSafeText(window.app.name, kMaxSpokenNameChars)});
    return;
  }
  shown_.clear();
  std::vector<DesktopBadge> badges;
  for (size_t i = 0; i < numbered.size(); ++i) {
    const DesktopElement& element =
        window.elements[static_cast<size_t>(numbered[i])];
    shown_.emplace_back(element.bounds, element.name);
    DesktopBadge badge;
    badge.number = static_cast<int>(i) + 1;
    badge.bounds = element.bounds;
    badges.push_back(badge);
  }
  numbers_pid_ = window.app.pid;
  if (DesktopNumbersUi* ui = DesktopNumbersUi::Get()) {
    ui->Show(window.bounds, badges);
  }
  if (access == AppAccess::kReadOnly) {
    Say("Say read, then a number.");
  } else {
    Say("Say a number.");
  }
}

// ---- Typing and keys ----------------------------------------------------------

void DesktopVoice::Type(const std::string& text,
                        const DesktopWindow& window,
                        AppAccess access) {
  if (access == AppAccess::kReadOnly) {
    Say("I only read {0}; I don't press or type there.",
        {voice::SpeechSafeText(window.app.name, kMaxSpokenNameChars)});
    return;
  }
  if (window.focused >= 0 &&
      IsSensitiveField(window.elements[static_cast<size_t>(window.focused)])) {
    Say("That's a password or code field. I don't type there; use the "
        "keyboard.");
    return;
  }
  if (text.empty() || text.size() > DesktopBackend::kMaxTypedBytes) {
    Say("Say type, then the words.");
    return;
  }
  busy_ = true;
  backend_->TypeText(window.snapshot_id, text,
                     base::BindOnce(
                         &DesktopVoice::OnAction, weak_factory_.GetWeakPtr(),
                         voice::Said(delegate_->DesktopLanguage(), "Typed.",
                                     {})));
}

void DesktopVoice::Key(DesktopKey key,
                       const DesktopWindow& window,
                       AppAccess access) {
  if (access == AppAccess::kReadOnly) {
    Say("I only read {0}; I don't press or type there.",
        {voice::SpeechSafeText(window.app.name, kMaxSpokenNameChars)});
    return;
  }
  busy_ = true;
  backend_->PressKey(window.snapshot_id, key,
                     base::BindOnce(
                         &DesktopVoice::OnAction, weak_factory_.GetWeakPtr(),
                         voice::Said(delegate_->DesktopLanguage(), "Done.",
                                     {})));
}

void DesktopVoice::ScrollWindow(ScrollDirection direction,
                                const DesktopWindow& window,
                                AppAccess access) {
  HideNumbers();
  const int target = ScrollTarget(window).value_or(-1);
  busy_ = true;
  backend_->Scroll(window.snapshot_id, target, direction,
                   base::BindOnce(
                       [](base::WeakPtr<DesktopVoice> self,
                          ActionResult result) {
                         if (!self) {
                           return;
                         }
                         self->busy_ = false;
                         if (result != ActionResult::kDone) {
                           self->OnAction(std::string(), result);
                         }
                       },
                       weak_factory_.GetWeakPtr()));
}

// ---- Apps ---------------------------------------------------------------------

void DesktopVoice::SwitchOrOpenApp(
    const std::string& name,
    bool open,
    std::optional<voice::VoiceCommand> otherwise) {
  if (voice::FoldForComparison(name).empty()) {
    Say("Say switch to, then the app's name.");
    return;
  }
  if (NamesTheBrowser(name, delegate_->DesktopLanguage())) {
    HideNumbers();
    delegate_->DesktopShowBrowser();
    Say("Back in the browser.");
    return;
  }
  busy_ = true;
  backend_->ListApps(base::BindOnce(&DesktopVoice::OnApps,
                                    weak_factory_.GetWeakPtr(), name, open,
                                    std::move(otherwise)));
}

void DesktopVoice::OnApps(std::string name,
                          bool open,
                          std::optional<voice::VoiceCommand> otherwise,
                          std::vector<DesktopAppEntry> apps) {
  busy_ = false;
  std::vector<std::string> names;
  names.reserve(apps.size());
  for (const DesktopAppEntry& app : apps) {
    names.push_back(app.name);
  }
  const std::optional<size_t> index =
      MatchAppName(name, names, delegate_->DesktopLanguage());
  if (!index) {
    if (otherwise) {
      // "Open YouTube": no such app, so the site.
      delegate_->DesktopRunInBrowser(*otherwise);
      return;
    }
    Say("I can't find an app called {0}.",
        {voice::SpeechSafeText(name, kMaxSpokenNameChars)});
    return;
  }
  HideNumbers();
  const DesktopAppEntry& app = apps[*index];
  const std::string spoken =
      voice::SpeechSafeText(app.name, kMaxSpokenNameChars);
  busy_ = true;
  DesktopBackend::ActionCallback done = base::BindOnce(
      &DesktopVoice::OnAction, weak_factory_.GetWeakPtr(),
      app.running
          ? voice::Said(delegate_->DesktopLanguage(), "Here's {0}.", {spoken})
          : voice::Said(delegate_->DesktopLanguage(), "Opening {0}.",
                        {spoken}));
  if (app.running) {
    backend_->ActivateApp(*index, std::move(done));
  } else {
    backend_->OpenApp(*index, std::move(done));
  }
}

}  // namespace desktop
}  // namespace molt_ai
