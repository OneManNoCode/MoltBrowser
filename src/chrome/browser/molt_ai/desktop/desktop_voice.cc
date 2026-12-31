// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/desktop/desktop_voice.h"

#include <utility>

#include "base/functional/bind.h"
#include "chrome/browser/molt_ai/desktop/desktop_keys.h"
#include "chrome/browser/molt_ai/desktop/desktop_logic.h"
#include "chrome/browser/molt_ai/voice/page_map_text.h"
#include "chrome/browser/molt_ai/voice/spoken_answers.h"
#include "chrome/browser/molt_ai/voice/spoken_choice.h"
#include "chrome/browser/molt_ai/voice/spoken_keys.h"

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

// A key that puts the field's text somewhere or takes it: one that types a
// character (KeyChord::types_character()), or command C, X or V. Never
// pressed in a sensitive field, as nothing is typed there.
bool TouchesFieldText(const voice::KeyPress& press) {
  const voice::KeyChord& chord = press.chord;
  if (chord.types_character()) {
    return true;
  }
  return chord.command && !chord.control &&
         chord.key == voice::KeyName::kLetter &&
         (chord.character == 'c' || chord.character == 'x' ||
          chord.character == 'v');
}

// A key that presses a button: return presses a dialog's default button,
// the space bar the focused one; either chooses an open menu's highlighted
// item.
bool PressesAButton(const voice::KeyPress& press) {
  const voice::KeyChord& chord = press.chord;
  return chord.key == voice::KeyName::kReturn ||
         (chord.key == voice::KeyName::kSpace && !chord.command &&
          !chord.control);
}

// A delete key: in a field it deletes text; elsewhere what is selected (a
// message, a note, a photo).
bool IsDeleteKey(const voice::KeyPress& press) {
  return press.chord.key == voice::KeyName::kDelete ||
         press.chord.key == voice::KeyName::kForwardDelete;
}

// Return that sends from a field: a chat's message, a form (with shift or
// control too; command return asks by RuleForKeys()). Option return is
// the line break "new line" presses.
bool SendsFromAField(const voice::KeyPress& press) {
  return press.chord.key == voice::KeyName::kReturn && !press.chord.option;
}

// What the key does depends on what has the focus: in a field return,
// the space bar, a delete key or a character edits the text; on a button,
// a list or a menu they press it, choose, delete what is selected or are
// shortcuts.
bool DependsOnTheFocus(const voice::KeyPress& press) {
  return PressesAButton(press) || IsDeleteKey(press) ||
         press.chord.types_character();
}

// Return or space chooses an open menu's highlighted item; escape closes
// it.
bool ClosesAMenu(const std::vector<voice::KeyPress>& keys) {
  for (const voice::KeyPress& press : keys) {
    if (PressesAButton(press) || press.chord.key == voice::KeyName::kEscape) {
      return true;
    }
  }
  return false;
}

// Pressing it opens a menu, which the window read doesn't show.
bool OpensAMenu(ElementRole role) {
  return role == ElementRole::kMenuButton || role == ElementRole::kPopUpButton;
}

// A key that opens the menu of a focused menu or pop-up button (with Full
// Keyboard Access on, or a web page's list box reached with tab): the
// space bar, as it presses a button, or the up or down arrow.
bool OpensTheFocusedMenu(const voice::KeyPress& press) {
  const voice::KeyChord& chord = press.chord;
  if (chord.key == voice::KeyName::kSpace) {
    return !chord.command && !chord.control;
  }
  return (chord.key == voice::KeyName::kUp ||
          chord.key == voice::KeyName::kDown) &&
         !chord.has_modifier();
}

// The focused element, or null.
const DesktopElement* FocusedElement(const DesktopWindow& window) {
  if (window.focused < 0 ||
      static_cast<size_t>(window.focused) >= window.elements.size()) {
    return nullptr;
  }
  return &window.elements[static_cast<size_t>(window.focused)];
}

// The focused element, if it is a field the user types in.
const DesktopElement* FocusedTextEntry(const DesktopWindow& window) {
  const DesktopElement* focused = FocusedElement(window);
  return focused && IsTextEntry(focused->role) ? focused : nullptr;
}

// The focused element of |window| is a menu or pop-up button: the space
// bar or an arrow opens its menu.
bool FocusOpensAMenu(const DesktopWindow& window) {
  const DesktopElement* focused = FocusedElement(window);
  return focused && OpensAMenu(focused->role);
}

// The app whose menu may be open (DesktopVoice::menu_pid_) once |keys| are
// sent in |window|, |menu_pid| before: return, space or escape closed the
// one open; the space bar or an arrow on a focused menu or pop-up button
// opened its menu ("press space" twice opens it and chooses, but noting it
// open only asks once more).
int MenuAfterKeys(int menu_pid,
                  const std::vector<voice::KeyPress>& keys,
                  const DesktopWindow& window) {
  if (ClosesAMenu(keys)) {
    menu_pid = 0;
  }
  if (FocusOpensAMenu(window)) {
    for (const voice::KeyPress& press : keys) {
      if (OpensTheFocusedMenu(press)) {
        return window.app.pid;
      }
    }
  }
  return menu_pid;
}

// The read stopped (DesktopWindow::truncated: too many elements, too deep,
// or out of time) before it found the focus: it may be in a field the read
// didn't reach, such as a chat's message field after a long list of
// messages.
bool FocusUnknown(const DesktopWindow& window) {
  return window.truncated && !FocusedElement(window);
}

// |keys| would type into the password or code field focused in |window|,
// or copy out of it.
bool TouchesASensitiveField(const std::vector<voice::KeyPress>& keys,
                            const DesktopWindow& window) {
  const DesktopElement* focused = FocusedElement(window);
  if (!focused || !IsSensitiveField(*focused)) {
    return false;
  }
  for (const voice::KeyPress& press : keys) {
    if (TouchesFieldText(press)) {
      return true;
    }
  }
  return false;
}

// A sheet or a dialog in |window| (or the window itself, an alert) holds
// an enabled button NeedsConfirmation() names by its name. Return presses
// such a dialog's default button, which the reading doesn't mark, so any
// of them counts.
bool RiskyButtonInADialog(const DesktopWindow& window) {
  // Names only: the window's own text is checked once, by the caller. A
  // local, not a static: a static window would need an exit-time
  // destructor.
  const DesktopWindow no_window;
  std::vector<bool> in_dialog(window.elements.size(), false);
  for (size_t i = 0; i < window.elements.size(); ++i) {
    const DesktopElement& element = window.elements[i];
    const bool parent_in_dialog = element.parent >= 0 &&
                                  static_cast<size_t>(element.parent) < i &&
                                  in_dialog[static_cast<size_t>(element.parent)];
    in_dialog[i] = parent_in_dialog || element.role == ElementRole::kSheet ||
                   element.role == ElementRole::kDialog;
    if (parent_in_dialog && element.role == ElementRole::kButton &&
        element.enabled && NeedsConfirmation(element, no_window)) {
      return true;
    }
  }
  return false;
}

// What pressing a button by key in |window| may press needs a "yes", as
// the press would by name (§6): the window says it can't be undone, a
// sheet or dialog in it has a button NeedsConfirmation() names (return
// may press it as the default), or the focused element (not a field) is
// one it names.
bool ButtonKeyNeedsConfirmation(const DesktopWindow& window) {
  if (NeedsConfirmation(DesktopElement(), window) ||
      RiskyButtonInADialog(window)) {
    return true;
  }
  const DesktopElement* focused = FocusedElement(window);
  return focused && !IsTextEntry(focused->role) &&
         NeedsConfirmation(*focused, window);
}

// The same element read twice (at a point, or focused): both times none,
// or the same role, name and bounds.
bool SameElement(const std::optional<DesktopElement>& a,
                 const std::optional<DesktopElement>& b) {
  if (!a || !b) {
    return !a && !b;
  }
  return a->role == b->role && a->name == b->name && a->bounds == b->bounds;
}

// What a click was asked about, read again at the point: SameElement(),
// and the same value unless it is a field (its value is what was typed).
// A label's text is its value: what the question named and RuleForPoint()
// judged ("Send" that became "Delete" in the same place isn't it).
bool SameElementToClick(const std::optional<DesktopElement>& a,
                        const std::optional<DesktopElement>& b) {
  if (!SameElement(a, b)) {
    return false;
  }
  return !a || IsTextEntry(a->role) || a->value == b->value;
}

// The focused element of |window| as Pending::focused keeps it.
std::optional<DesktopElement> FocusedCopy(const DesktopWindow& window) {
  const DesktopElement* focused = FocusedElement(window);
  return focused ? std::optional<DesktopElement>(*focused) : std::nullopt;
}

}  // namespace

DesktopVoice::Pending::Pending() = default;
DesktopVoice::Pending::Pending(const Pending&) = default;
DesktopVoice::Pending& DesktopVoice::Pending::operator=(const Pending&) =
    default;
DesktopVoice::Pending::Pending(Pending&&) = default;
DesktopVoice::Pending& DesktopVoice::Pending::operator=(Pending&&) = default;
DesktopVoice::Pending::~Pending() = default;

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

bool DesktopVoice::TextFieldFocusedInFront() {
  if (!enabled() || !text_entry_focused_ || numbers_shown() || grid_shown()) {
    return false;
  }
  const std::optional<DesktopApp> front = backend_->FrontmostApp();
  return front && !front->is_browser && front->pid == focus_pid_;
}

bool DesktopVoice::expecting_yes_no() const {
  return pending_ &&
         base::TimeTicks::Now() - pending_->asked < kConfirmationTimeout;
}

void DesktopVoice::Cancel() {
  pending_.reset();
  menu_pid_ = 0;
  HideNumbers();
}

void DesktopVoice::HideStaleNumbers() {
  if (shown_.empty() && !grid_ && !menu_pid_) {
    return;
  }
  const std::optional<DesktopApp> front =
      backend_ ? backend_->FrontmostApp() : std::nullopt;
  if (menu_pid_ && (!front || front->pid != menu_pid_)) {
    menu_pid_ = 0;
  }
  if (shown_.empty() && !grid_) {
    return;
  }
  const int pid = grid_ ? grid_pid_ : numbers_pid_;
  if (!front || front->pid != pid) {
    HideNumbers();
  }
}

void DesktopVoice::ForgetGrid() {
  grid_.reset();
  grid_pid_ = 0;
  grid_window_ = DesktopRect();
}

void DesktopVoice::HideNumbers() {
  shown_.clear();
  numbers_pid_ = 0;
  ForgetGrid();
  if (DesktopNumbersUi* ui = DesktopNumbersUi::Get(); ui && ui->shown()) {
    ui->Hide();
  }
}

void DesktopVoice::Ask(Pending pending, const std::string& question) {
  pending.asked = base::TimeTicks::Now();
  pending_ = std::move(pending);
  delegate_->DesktopSay(question);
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
  // The answer to "Should I press Send?" (or a key, or a click).
  if (pending_) {
    const bool live = expecting_yes_no();
    Pending pending = std::move(*pending_);
    pending_.reset();
    if (live && command.kind == K::kYes) {
      switch (pending.kind) {
        case Pending::Kind::kPress:
          busy_ = true;
          HideNumbers();
          // As PressElement() notes it.
          if (OpensAMenu(pending.role)) {
            menu_pid_ = pending.pid;
          }
          backend_->Press(pending.snapshot_id, pending.element,
                          base::BindOnce(&DesktopVoice::OnAction,
                                         weak_factory_.GetWeakPtr(),
                                         std::move(pending.done)));
          break;
        case Pending::Kind::kKeys:
          // The user may have clicked elsewhere since the question (the
          // message list, not the field "clear" was asked about): read
          // again first.
          WithWindow(base::BindOnce(&DesktopVoice::OnWindowForConfirmedKeys,
                                    weak_factory_.GetWeakPtr(),
                                    std::move(pending)));
          break;
        case Pending::Kind::kClick:
          // The app may have moved its window, or put another of its
          // windows, a sheet or an alert at that point, since the question:
          // read again first.
          WithWindow(base::BindOnce(&DesktopVoice::OnWindowForConfirmedClick,
                                    weak_factory_.GetWeakPtr(),
                                    std::move(pending)));
          break;
      }
      return Outcome::kHandled;
    }
    if (live && (command.kind == K::kNo || command.kind == K::kCancel)) {
      // "No" keeps the grid, to choose another square; "cancel" ends it.
      if (command.kind == K::kCancel) {
        HideNumbers();
      }
      if (pending.kind == Pending::Kind::kClick) {
        Say("Okay, I didn't click.");
      } else {
        Say("Okay, I didn't press it.");
      }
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
  // Only a question was waiting here: with the browser in front, the rest
  // is the browser's ("undo" undoes there, not command Z in an app).
  if (!OtherAppInFront()) {
    return Outcome::kNotHandled;
  }

  // Stopping stops here too: no question waits, no numbers or grid stay.
  if (command.kind == K::kCancel || command.kind == K::kStop) {
    HideNumbers();
  }

  // The grid takes a number, "go back" and the clicks while it shows.
  if (grid_) {
    if (command.kind == K::kBack) {
      WidenGrid();
      return Outcome::kHandled;
    }
    if (command.kind == K::kChoose &&
        command.choice.kind == ChoiceRef::Kind::kNumber) {
      ZoomGrid(command.choice.number);
      return Outcome::kHandled;
    }
    // A thing named: chosen by its name, as without the grid.
    if (command.kind == K::kChoose) {
      HideNumbers();
    }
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

  voice::VoiceCommand to_run = command;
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
    case K::kClickHere:
    case K::kRightClickHere:
      if (grid_) {
        break;
      }
      // "Click it" with the numbers shown, no grid: what it names, as on a
      // page.
      if (command.kind == K::kClickHere && command.count == 1 &&
          command.choice.kind != ChoiceRef::Kind::kNone) {
        to_run.kind = K::kChoose;
        break;
      }
      Say("Say show the grid, then a number, then click.");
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
            self->Type(command, window, access);
            return;
          case K::kPressKeys:
            self->PressSpokenKeys(command.text, window, access);
            return;
          case K::kSelectAll:
          case K::kCopy:
          case K::kCut:
          case K::kPaste:
          case K::kUndo:
          case K::kDeleteLastWord:
          case K::kClearField:
          case K::kNewLine:
          case K::kSubmit:
            self->EditCommand(command.kind, window, access);
            return;
          case K::kShowGrid:
            self->ShowGrid(window, access);
            return;
          case K::kClickHere:
            self->ClickGrid(command.count == 2 ? ClickKind::kDoubleClick
                                               : ClickKind::kClick,
                            window, access);
            return;
          case K::kRightClickHere:
            self->ClickGrid(ClickKind::kRightClick, window, access);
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
      weak_factory_.GetWeakPtr(), std::move(to_run)));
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
  focus_pid_ = window->app.pid;
  text_entry_focused_ = FocusedTextEntry(*window) != nullptr;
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
                    base::BindOnce(&DesktopVoice::OnFieldFocused,
                                   weak_factory_.GetWeakPtr(), window.app.pid,
                                   voice::Said(delegate_->DesktopLanguage(),
                                               "In {0}. Say type, then the "
                                               "words.",
                                               {name})));
    return;
  }
  if (NeedsConfirmation(element, window)) {
    Pending press;
    press.kind = Pending::Kind::kPress;
    press.snapshot_id = window.snapshot_id;
    press.pid = window.app.pid;
    press.element = id;
    press.role = element.role;
    press.done =
        voice::Said(delegate_->DesktopLanguage(), "Pressed {0}.", {name});
    Ask(std::move(press),
        voice::Said(delegate_->DesktopLanguage(),
                    "Should I press {0} in {1}? Say yes or no.", {name, app}));
    return;
  }
  PressElement(window, id);
}

void DesktopVoice::OnFieldFocused(int pid,
                                  std::string done,
                                  ActionResult result) {
  if (result == ActionResult::kDone) {
    focus_pid_ = pid;
    text_entry_focused_ = true;
  }
  OnAction(std::move(done), result);
}

void DesktopVoice::PressElement(const DesktopWindow& window, int element) {
  busy_ = true;
  // The window changes under the numbers: they go.
  HideNumbers();
  const DesktopElement& pressed = window.elements[static_cast<size_t>(element)];
  // A menu or pop-up button opens a menu (noted before the press, which
  // may open it and still report a failure). A menu open before stays
  // noted: pressing something by name needn't close it.
  if (OpensAMenu(pressed.role)) {
    menu_pid_ = window.app.pid;
  }
  backend_->Press(
      window.snapshot_id, element,
      base::BindOnce(&DesktopVoice::OnAction, weak_factory_.GetWeakPtr(),
                     voice::Said(delegate_->DesktopLanguage(), "Pressed {0}.",
                                 {SpokenName(pressed)})));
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
  // The numbers replace the grid (Show() replaces it on screen too).
  shown_.clear();
  ForgetGrid();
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

// ---- Typing --------------------------------------------------------------------

void DesktopVoice::Type(const voice::VoiceCommand& command,
                        const DesktopWindow& window,
                        AppAccess access) {
  const std::string& text = command.text;
  // "Take the next one", "touch the save button": "type" only as heard
  // with a field focused (the controller's last reading had one). With
  // none focused now, they are no typing: keys sent to a list or a canvas
  // would be its shortcuts.
  if (!FocusedTextEntry(window) && !command.heard.empty()) {
    voice::ParseContext without_field;
    without_field.language = delegate_->DesktopLanguage();
    if (voice::ParseVoiceCommand(command.heard, without_field).kind !=
        K::kType) {
      Say("Say type, then the words.");
      return;
    }
  }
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

// ---- Keys ---------------------------------------------------------------------

void DesktopVoice::PressSpokenKeys(const std::string& words,
                                   const DesktopWindow& window,
                                   AppAccess access) {
  const Language language = delegate_->DesktopLanguage();
  const std::optional<voice::KeyPress> press =
      voice::ParseKeyPress(words, language);
  if (!press) {
    Say("I don't know that key.");
    return;
  }
  const std::string described = voice::DescribeKeyPress(*press, language);
  PressKeysChecked({*press}, described,
                   voice::Said(language, "Pressed {0}.", {described}),
                   /*edit=*/false, std::string(), window, access);
}

void DesktopVoice::EditCommand(voice::VoiceCommandKind kind,
                               const DesktopWindow& window,
                               AppAccess access) {
  const Language language = delegate_->DesktopLanguage();
  std::vector<voice::KeyPress> keys = KeysForEditCommand(kind);
  if (keys.empty()) {
    return;
  }
  const std::string app =
      voice::SpeechSafeText(window.app.name, kMaxSpokenNameChars);
  const DesktopElement* field = FocusedTextEntry(window);
  // These delete: only in the field the user types in, never in a list of
  // messages or files that command A then delete would empty. A new line
  // is a field's too (return elsewhere presses a button).
  if ((kind == K::kDeleteLastWord || kind == K::kClearField ||
       kind == K::kNewLine) &&
      access == AppAccess::kFull && !field) {
    Say("That works in a text field. Click one first.");
    return;
  }
  std::string question;
  if (access == AppAccess::kFull && field) {
    if (kind == K::kSubmit) {
      // Return in a field sends the message or the form (a chat, a web
      // form in another browser): asked first, as the page asks before a
      // form that isn't a search.
      question = voice::Said(language,
                             "Should I press {0} in {1}? Say yes or no.",
                             {voice::DescribeKeyPress(keys.back(), language),
                              app});
    } else if (kind == K::kClearField &&
               field->role == ElementRole::kTextArea) {
      // Command A then delete in a document or a message body takes all
      // of it, not only what was selected ("delete that").
      question = voice::Said(language,
                             "Should I clear all the text in {0}? Say yes or "
                             "no.",
                             {app});
    }
  }
  std::string done;
  switch (kind) {
    case K::kSelectAll:
      done = voice::Said(language, "Selected all.", {});
      break;
    case K::kCopy:
      done = voice::Said(language, "Copied.", {});
      break;
    case K::kCut:
      done = voice::Said(language, "Cut.", {});
      break;
    case K::kPaste:
      done = voice::Said(language, "Pasted.", {});
      break;
    case K::kUndo:
      done = voice::Said(language, "Undone.", {});
      break;
    case K::kDeleteLastWord:
      done = voice::Said(language, "Deleted the last word.", {});
      break;
    case K::kClearField:
      done = voice::Said(language, "Cleared.", {});
      break;
    case K::kNewLine:
      done = voice::Said(language, "New line.", {});
      break;
    default:
      // Submit: what it pressed.
      done = voice::Said(language, "Pressed {0}.",
                         {voice::DescribeKeyPress(keys.back(), language)});
      break;
  }
  std::string described;
  for (const voice::KeyPress& press : keys) {
    if (!described.empty()) {
      described += ", ";
    }
    described += voice::DescribeKeyPress(press, language);
  }
  PressKeysChecked(std::move(keys), described, std::move(done),
                   /*edit=*/true, std::move(question), window, access);
}

void DesktopVoice::PressKeysChecked(std::vector<voice::KeyPress> keys,
                                    const std::string& description,
                                    std::string done,
                                    bool edit,
                                    std::string question,
                                    const DesktopWindow& window,
                                    AppAccess access) {
  const std::string app =
      voice::SpeechSafeText(window.app.name, kMaxSpokenNameChars);
  bool confirm = !question.empty();
  for (const voice::KeyPress& press : keys) {
    switch (RuleForKeys(press, access)) {
      case KeyRule::kAllowed:
        break;
      case KeyRule::kConfirm:
        confirm = true;
        break;
      case KeyRule::kRefused:
        if (access == AppAccess::kReadOnly) {
          if (edit) {
            Say("I only read {0}; I don't press or type there.", {app});
          } else {
            Say("In {0} I only press the arrows, Page Up and Page Down, "
                "Home and End.",
                {app});
          }
        } else {
          Say("I don't press {0}: it's the system's own shortcut.",
              {voice::DescribeKeyPress(press, delegate_->DesktopLanguage())});
        }
        return;
    }
  }
  // Nothing typed into a password or code field, nor copied out of it.
  if (TouchesASensitiveField(keys, window)) {
    Say("That's a password or code field. I don't type there; use the "
        "keyboard.");
    return;
  }
  // Return or space presses a button, or chooses the item of a menu a
  // right click, a menu button or the keyboard opened: as risky as
  // pressing it by name. The space bar said more than once on a focused
  // menu or pop-up button opens its menu, then chooses in it. Return in a
  // field sends the message or the form, however it was said ("tap
  // enter", "press return twice", "pulsa intro dos veces"): asked as
  // "submit" asks; so is return where the read stopped before the focus,
  // which may be such a field. A delete key outside a field deletes what
  // is selected (command A, then delete, in a list of mail): as the Delete
  // button would.
  const bool menu_open = menu_pid_ != 0 && menu_pid_ == window.app.pid;
  const bool in_field = FocusedTextEntry(window) != nullptr;
  const bool focus_unknown = FocusUnknown(window);
  const bool focus_opens_menu = FocusOpensAMenu(window);
  bool check_focus = false;
  for (const voice::KeyPress& press : keys) {
    if (DependsOnTheFocus(press)) {
      check_focus = true;
    }
    if (confirm) {
      continue;
    }
    if (PressesAButton(press) &&
        (menu_open || ButtonKeyNeedsConfirmation(window))) {
      confirm = true;
    }
    if (focus_opens_menu && press.chord.key == voice::KeyName::kSpace &&
        OpensTheFocusedMenu(press) && press.count > 1) {
      confirm = true;
    }
    if (SendsFromAField(press) && (in_field || focus_unknown) &&
        access == AppAccess::kFull) {
      confirm = true;
    }
    if (IsDeleteKey(press) && !in_field && access == AppAccess::kFull) {
      confirm = true;
    }
  }
  if (confirm) {
    Pending pending;
    pending.kind = Pending::Kind::kKeys;
    pending.snapshot_id = window.snapshot_id;
    pending.pid = window.app.pid;
    pending.window_bounds = window.bounds;
    // The question was about what has the focus now (the field "clear" or
    // "submit" needs, the button return or space presses): the "yes" is
    // for it only.
    pending.check_focus = check_focus;
    pending.focused = FocusedCopy(window);
    pending.keys = std::move(keys);
    pending.done = std::move(done);
    if (question.empty()) {
      question = voice::Said(delegate_->DesktopLanguage(),
                             "Should I press {0} in {1}? Say yes or no.",
                             {description, app});
    }
    Ask(std::move(pending), question);
    return;
  }
  // The window may change under the numbers or the grid: they go.
  HideNumbers();
  menu_pid_ = MenuAfterKeys(menu_pid_, keys, window);
  SendKeys(window.snapshot_id, std::move(keys), 0, std::move(done));
}

void DesktopVoice::OnWindowForConfirmedKeys(Pending pending,
                                            const DesktopWindow& window,
                                            AppAccess /*access*/) {
  if (window.app.pid != pending.pid) {
    HideNumbers();
    Say("Another app came to the front, so I stopped.");
    return;
  }
  if (!(window.bounds == pending.window_bounds)) {
    HideNumbers();
    Say("The window changed. Say it again.");
    return;
  }
  // No focus found, at the question and now, counts as the same, even when
  // the read stopped before the focus (FocusUnknown()): refusing that would
  // leave no way to send a chat's message in a window too big to read
  // whole. A focus found then but not now, or now but not then, moved.
  if (pending.check_focus &&
      !SameElement(FocusedCopy(window), pending.focused)) {
    Say("The focus moved. Say it again.");
    return;
  }
  // A field that became a password field (its "show password" turned off).
  if (TouchesASensitiveField(pending.keys, window)) {
    Say("That's a password or code field. I don't type there; use the "
        "keyboard.");
    return;
  }
  HideNumbers();
  menu_pid_ = MenuAfterKeys(menu_pid_, pending.keys, window);
  SendKeys(window.snapshot_id, std::move(pending.keys), 0,
           std::move(pending.done));
}

void DesktopVoice::SendKeys(uint64_t snapshot_id,
                            std::vector<voice::KeyPress> keys,
                            size_t index,
                            std::string done) {
  if (index >= keys.size()) {
    return;
  }
  busy_ = true;
  const voice::KeyPress press = keys[index];
  backend_->PressKeys(
      snapshot_id, press,
      base::BindOnce(&DesktopVoice::OnKeysSent, weak_factory_.GetWeakPtr(),
                     snapshot_id, std::move(keys), index, std::move(done)));
}

void DesktopVoice::OnKeysSent(uint64_t snapshot_id,
                              std::vector<voice::KeyPress> keys,
                              size_t index,
                              std::string done,
                              ActionResult result) {
  if (result == ActionResult::kDone && index + 1 < keys.size()) {
    SendKeys(snapshot_id, std::move(keys), index + 1, std::move(done));
    return;
  }
  OnAction(std::move(done), result);
}

// ---- The mouse grid -----------------------------------------------------------

void DesktopVoice::ShowGrid(const DesktopWindow& window, AppAccess access) {
  if (access == AppAccess::kReadOnly) {
    Say("I only read {0}; I don't press or type there.",
        {voice::SpeechSafeText(window.app.name, kMaxSpokenNameChars)});
    return;
  }
  DesktopGrid grid(window.bounds);
  if (grid.Cells().empty()) {
    HideNumbers();
    Say("I can't show the grid over this window.");
    return;
  }
  // The grid replaces the numbers (ShowGrid() replaces them on screen too).
  shown_.clear();
  numbers_pid_ = 0;
  grid_ = std::move(grid);
  grid_pid_ = window.app.pid;
  grid_window_ = window.bounds;
  DrawGrid();
  Say("Say a number to zoom in, or say click.");
}

void DesktopVoice::DrawGrid() {
  if (!grid_) {
    return;
  }
  if (DesktopNumbersUi* ui = DesktopNumbersUi::Get()) {
    ui->ShowGrid(grid_->area(), grid_->Cells());
  }
}

void DesktopVoice::ZoomGrid(int number) {
  if (number < 1 || number > kGridSide * kGridSide) {
    Say("Say a number from 1 to 9.");
    return;
  }
  if (!grid_->CanZoom()) {
    Say("It can't get smaller. Say click, double click or right click.");
    return;
  }
  grid_->Zoom(number);
  DrawGrid();
  if (grid_->CanZoom()) {
    Say("Say a number, or say click.");
  } else {
    Say("Say click, double click or right click.");
  }
}

void DesktopVoice::WidenGrid() {
  if (!grid_->Back()) {
    // Back from the whole window: the grid goes.
    HideNumbers();
    Say("I hid the grid.");
    return;
  }
  DrawGrid();
  Say("Say a number, or say click.");
}

void DesktopVoice::ClickGrid(ClickKind kind,
                             const DesktopWindow& window,
                             AppAccess access) {
  if (!grid_) {
    Say("Say show the grid, then a number, then click.");
    return;
  }
  // The grid's squares are where the window was: a window moved or resized
  // since would put the click somewhere else.
  if (window.app.pid != grid_pid_ || !(window.bounds == grid_window_)) {
    HideNumbers();
    Say("The window moved, so I hid the grid. Say show the grid again.");
    return;
  }
  const DesktopPoint target = grid_->Target();
  busy_ = true;
  backend_->ElementAt(
      window.snapshot_id, target,
      base::BindOnce(&DesktopVoice::OnElementAtGrid, weak_factory_.GetWeakPtr(),
                     window, access, kind, target));
}

void DesktopVoice::OnElementAtGrid(DesktopWindow window,
                                   AppAccess access,
                                   ClickKind kind,
                                   DesktopPoint target,
                                   std::optional<DesktopElement> under) {
  busy_ = false;
  // Hidden meanwhile ("cancel", or the app changed): nothing is clicked.
  if (!grid_) {
    return;
  }
  const Language language = delegate_->DesktopLanguage();
  std::string done;
  switch (kind) {
    case ClickKind::kClick:
      done = voice::Said(language, "Clicked.", {});
      break;
    case ClickKind::kDoubleClick:
      done = voice::Said(language, "Double clicked.", {});
      break;
    case ClickKind::kRightClick:
      done = voice::Said(language, "Right clicked.", {});
      break;
  }
  switch (RuleForPoint(target, under, window, access, kind)) {
    case PointRule::kRefused:
      HideNumbers();
      Say("I can't click there.");
      return;
    case PointRule::kAllowed:
      Click(window.snapshot_id, window.app.pid, target, kind, under,
            std::move(done));
      return;
    case PointRule::kConfirm:
      break;
  }
  const std::string app =
      voice::SpeechSafeText(window.app.name, kMaxSpokenNameChars);
  const bool twice = kind == ClickKind::kDoubleClick;
  // What the app couldn't say (UnknownElement()), or an element with no
  // name, text or role word, is "there".
  const std::string name = under ? SpokenName(*under) : std::string();
  std::string question;
  if (!name.empty()) {
    question =
        twice
            ? voice::Said(language,
                          "Should I double click {0} in {1}? Say yes or no.",
                          {name, app})
            : voice::Said(language, "Should I click {0} in {1}? Say yes or no.",
                          {name, app});
  } else {
    question =
        twice
            ? voice::Said(language,
                          "Should I double click there in {0}? Say yes or "
                          "no.",
                          {app})
            : voice::Said(language,
                          "Should I click there in {0}? Say yes or no.", {app});
  }
  Pending pending;
  pending.kind = Pending::Kind::kClick;
  pending.snapshot_id = window.snapshot_id;
  pending.point = target;
  pending.click = kind;
  pending.pid = window.app.pid;
  pending.window_bounds = window.bounds;
  pending.under = std::move(under);
  pending.done = std::move(done);
  // The grid stays, to show where the click would go.
  Ask(std::move(pending), question);
}

void DesktopVoice::OnWindowForConfirmedClick(Pending pending,
                                             const DesktopWindow& window,
                                             AppAccess access) {
  if (window.app.pid != pending.pid) {
    HideNumbers();
    Say("Another app came to the front, so I stopped.");
    return;
  }
  if (!(window.bounds == pending.window_bounds)) {
    HideNumbers();
    Say("The window changed. Say it again.");
    return;
  }
  busy_ = true;
  const DesktopPoint point = pending.point;
  backend_->ElementAt(
      window.snapshot_id, point,
      base::BindOnce(&DesktopVoice::OnElementForConfirmedClick,
                     weak_factory_.GetWeakPtr(), std::move(pending), window,
                     access));
}

void DesktopVoice::OnElementForConfirmedClick(
    Pending pending,
    DesktopWindow window,
    AppAccess access,
    std::optional<DesktopElement> under) {
  busy_ = false;
  // The "yes" was for what was under the point then: anything else there
  // now (another window of the app, an alert, a moved item) isn't clicked.
  if (!SameElementToClick(under, pending.under)) {
    HideNumbers();
    Say("The window changed. Say it again.");
    return;
  }
  if (RuleForPoint(pending.point, under, window, access, pending.click) ==
      PointRule::kRefused) {
    HideNumbers();
    Say("I can't click there.");
    return;
  }
  Click(window.snapshot_id, window.app.pid, pending.point, pending.click, under,
        std::move(pending.done));
}

void DesktopVoice::Click(uint64_t snapshot_id,
                         int pid,
                         const DesktopPoint& point,
                         ClickKind kind,
                         const std::optional<DesktopElement>& under,
                         std::string done) {
  // The grid goes first: the window changes under it, and the click is
  // for the app, not the grid's window. A menu open before stays noted:
  // a click on one of its items may open a submenu. What the app couldn't
  // say (clicked after a "yes") may be a pop-up button too, such as a web
  // page's list box in Safari: its menu is noted as well.
  HideNumbers();
  busy_ = true;
  const bool opens_menu =
      kind == ClickKind::kRightClick ||
      (under && (OpensAMenu(under->role) || IsUnknownElement(*under)));
  backend_->ClickAt(
      snapshot_id, point, kind,
      base::BindOnce(&DesktopVoice::OnClicked, weak_factory_.GetWeakPtr(), pid,
                     opens_menu, std::move(done)));
}

void DesktopVoice::OnClicked(int pid,
                             bool opens_menu,
                             std::string done,
                             ActionResult result) {
  if (result == ActionResult::kDone && opens_menu) {
    menu_pid_ = pid;
  }
  OnAction(std::move(done), result);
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
