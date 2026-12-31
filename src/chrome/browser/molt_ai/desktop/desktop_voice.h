// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// Voice commands in the app in front (docs/design/DESKTOP_CONTROL.md §4.1):
// with "Control other apps" on and another app in front, a window's voice
// controller hands each parsed command here first. Choosing, numbers,
// typing, keys, the edit commands, the mouse grid, scrolling and reading
// act in that app's window through the platform's DesktopBackend;
// switching and opening apps work from anywhere; a search or a site brings
// the browser back first; voice mode's own commands stay with the
// controller.
//
// It acts only on a command just said (never on text read from an app),
// only in apps AccessFor() allows, never types in a sensitive field, and
// presses what NeedsConfirmation() names, keys RuleForKeys() marks and
// clicks RuleForPoint() marks only after a spoken "yes".

#ifndef CHROME_BROWSER_MOLT_AI_DESKTOP_DESKTOP_VOICE_H_
#define CHROME_BROWSER_MOLT_AI_DESKTOP_DESKTOP_VOICE_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/molt_ai/desktop/desktop_backend.h"
#include "chrome/browser/molt_ai/desktop/desktop_grid.h"
#include "chrome/browser/molt_ai/desktop/desktop_logic.h"
#include "chrome/browser/molt_ai/voice/spoken_keys.h"
#include "chrome/browser/molt_ai/voice/voice_command.h"

namespace molt_ai {
namespace desktop {

class DesktopVoice {
 public:
  class Delegate {
   public:
    // Says the browser's own words (already in the user's language).
    virtual void DesktopSay(const std::string& text) = 0;
    // Reads another app's text aloud, as page text: untrusted, never a
    // command.
    virtual void DesktopRead(const std::string& text) = 0;
    // Brings the browser's window to the front.
    virtual void DesktopShowBrowser() = 0;
    // Brings the browser's window to the front and runs |command| there,
    // as if said with it in front.
    virtual void DesktopRunInBrowser(const voice::VoiceCommand& command) = 0;
    virtual voice::Language DesktopLanguage() const = 0;

   protected:
    virtual ~Delegate() = default;
  };

  // A "yes" for a risky press, key or click is heard within this.
  static constexpr base::TimeDelta kConfirmationTimeout = base::Seconds(30);
  // What "read this" reads at most.
  static constexpr size_t kMaxReadBytes = 8000;

  // |backend| may be null (no backend on this platform): then nothing is
  // handled here.
  DesktopVoice(Delegate* delegate, std::unique_ptr<DesktopBackend> backend);
  DesktopVoice(const DesktopVoice&) = delete;
  DesktopVoice& operator=(const DesktopVoice&) = delete;
  ~DesktopVoice();

  // "Control other apps" (voice_session_settings.h). Turning it on asks
  // for the accessibility permission when it isn't given.
  void SetEnabled(bool enabled);
  bool enabled() const { return enabled_ && backend_; }

  // On, and an app other than the browser is in front.
  bool OtherAppInFront();
  // What the controller parses the words said for the app in front with
  // (ParseContext::text_field_focused): its focused element is a field the
  // user types in, as the last reading of that app found it (or a field
  // chosen since), and neither the numbers nor the grid show (a word is
  // then a thing to press). Only then are "send", "done", "clear" or a
  // misheard "type" its dictation commands; each is checked again against
  // the window read when it runs.
  bool TextFieldFocusedInFront();

  // A risky press, key or click waits for "yes" or "no".
  bool expecting_yes_no() const;
  // A reading or an action is under way.
  bool busy() const { return busy_; }
  // The numbers are shown over an app's window.
  bool numbers_shown() const { return !shown_.empty(); }
  // The mouse grid is shown over an app's window: a number narrows it,
  // "go back" widens it (and from the whole window hides it), "click",
  // "double click" or "right click" clicks at its centre once the element
  // there is checked, and hides it. Never with the numbers.
  bool grid_shown() const { return grid_.has_value(); }
  // Hides the numbers or the grid if their app is no longer in front (the
  // user switched apps, or came back to the browser). Before each
  // utterance.
  void HideStaleNumbers();

  // What became of a command given to Handle().
  enum class Outcome : uint8_t {
    // Done (or answered) here.
    kHandled,
    // The controller plans it as usual (voice mode's own commands, or a web
    // command now that the browser came to the front).
    kNotHandled,
  };
  // |command| was heard while OtherAppInFront(), or is kSwitchApp /
  // kOpenApp heard while enabled(), or answers expecting_yes_no(). Once a
  // waiting question is answered (or dropped), anything but kSwitchApp
  // and kOpenApp heard with the browser in front is kNotHandled.
  Outcome Handle(const voice::VoiceCommand& command);

  // Drops a waiting confirmation and hides the numbers or the grid.
  void Cancel();

  DesktopBackend* backend_for_testing() { return backend_.get(); }

 private:
  // What waits for a spoken "yes": a press of an element, keys, or a
  // click at a point, all in the snapshot read when it was asked.
  struct Pending {
    Pending();
    Pending(const Pending&);
    Pending& operator=(const Pending&);
    Pending(Pending&&);
    Pending& operator=(Pending&&);
    ~Pending();

    enum class Kind : uint8_t { kPress, kKeys, kClick };
    Kind kind = Kind::kPress;
    uint64_t snapshot_id = 0;
    // The app whose window it was asked in.
    int pid = 0;
    // kPress: the element, and its role (a menu or pop-up button opens a
    // menu the window read doesn't show).
    int element = -1;
    ElementRole role = ElementRole::kOther;
    // kKeys: pressed in order, one "yes" for all of them. After the "yes",
    // pressed only if a new reading finds the window of app |pid| with
    // |window_bounds| in front and, when |check_focus| (what a key does
    // depends on what has the focus: a field, a button, a list), the
    // element |focused| then (nullopt: none found, as the read may have
    // stopped before it) still focused.
    std::vector<voice::KeyPress> keys;
    bool check_focus = false;
    std::optional<DesktopElement> focused;
    // kClick: at |point|, in the window of app |pid| with |window_bounds|,
    // over |under| (what ElementAt() found there when it was asked). After
    // the "yes", clicked only if a new reading still finds all of it.
    DesktopPoint point;
    ClickKind click = ClickKind::kClick;
    DesktopRect window_bounds;
    std::optional<DesktopElement> under;
    // Said once it is done (already in the user's language).
    std::string done;
    base::TimeTicks asked;
  };

  using WindowTask =
      base::OnceCallback<void(const DesktopWindow& window, AppAccess access)>;

  // Reads the front window, checks it, then runs |task| with it; says why
  // not when it can't.
  void WithWindow(WindowTask task);
  void OnWindow(WindowTask task, std::optional<DesktopWindow> window);

  void Choose(const voice::VoiceCommand& command,
              const DesktopWindow& window,
              AppAccess access);
  void PressElement(const DesktopWindow& window, int element);
  void ShowNumbers(const DesktopWindow& window, AppAccess access);
  // "Type hello"; |command| is kType. Words that are "type" only as heard
  // with a field focused ("take the next one") type nothing unless the
  // window read now has one.
  void Type(const voice::VoiceCommand& command,
            const DesktopWindow& window,
            AppAccess access);
  // A field chosen by name or number got the focus.
  void OnFieldFocused(int pid, std::string done, ActionResult result);

  // Keys (desktop_keys.h): "press command S" (|words| as ParseKeyPress()
  // reads them), and the edit commands' keys.
  void PressSpokenKeys(const std::string& words,
                       const DesktopWindow& window,
                       AppAccess access);
  void EditCommand(voice::VoiceCommandKind kind,
                   const DesktopWindow& window,
                   AppAccess access);
  // Checks |keys| with RuleForKeys(), the focused element and an open
  // menu, then presses them in order, or asks first (return in a field,
  // however it was said, asks as "submit" does, and so does return where
  // the read stopped before it found the focus); |description| names them
  // in the question, |done| is said once they are pressed. |edit| when
  // they are an edit command's (said why not as such). |question|, when
  // not empty, is asked first whatever the checks find.
  void PressKeysChecked(std::vector<voice::KeyPress> keys,
                        const std::string& description,
                        std::string done,
                        bool edit,
                        std::string question,
                        const DesktopWindow& window,
                        AppAccess access);
  // After the "yes" to keys: the window read again, and the keys pressed
  // in its snapshot only if what the question was about still holds.
  void OnWindowForConfirmedKeys(Pending pending,
                                const DesktopWindow& window,
                                AppAccess access);
  // Presses |keys| from |index| on, one after another while each is done.
  void SendKeys(uint64_t snapshot_id,
                std::vector<voice::KeyPress> keys,
                size_t index,
                std::string done);
  void OnKeysSent(uint64_t snapshot_id,
                  std::vector<voice::KeyPress> keys,
                  size_t index,
                  std::string done,
                  ActionResult result);

  // The mouse grid (desktop_grid.h).
  void ShowGrid(const DesktopWindow& window, AppAccess access);
  void DrawGrid();
  void ZoomGrid(int number);
  void WidenGrid();
  void ClickGrid(ClickKind kind, const DesktopWindow& window, AppAccess access);
  void OnElementAtGrid(DesktopWindow window,
                       AppAccess access,
                       ClickKind kind,
                       DesktopPoint target,
                       std::optional<DesktopElement> under);
  // After the "yes" to a click: the window read again, and the element
  // under the point found again, before anything is clicked.
  void OnWindowForConfirmedClick(Pending pending,
                                 const DesktopWindow& window,
                                 AppAccess access);
  void OnElementForConfirmedClick(Pending pending,
                                  DesktopWindow window,
                                  AppAccess access,
                                  std::optional<DesktopElement> under);
  // Clicks in the window of app |pid| read in |snapshot_id|, over |under|
  // (what ElementAt() found at |point|).
  void Click(uint64_t snapshot_id,
             int pid,
             const DesktopPoint& point,
             ClickKind kind,
             const std::optional<DesktopElement>& under,
             std::string done);
  // |opens_menu|: a right click, or a click on a menu or pop-up button or
  // on what the app couldn't say (UnknownElement()).
  void OnClicked(int pid,
                 bool opens_menu,
                 std::string done,
                 ActionResult result);
  void ScrollWindow(ScrollDirection direction,
                    const DesktopWindow& window,
                    AppAccess access);
  void SwitchOrOpenApp(const std::string& name,
                       bool open,
                       std::optional<voice::VoiceCommand> otherwise);
  void OnApps(std::string name,
              bool open,
              std::optional<voice::VoiceCommand> otherwise,
              std::vector<DesktopAppEntry> apps);

  // Says |english| (with |args|) in the user's language.
  void Say(std::string_view english,
           std::initializer_list<std::string_view> args = {});
  // |done| is said when |result| is kDone (nothing when empty).
  void OnAction(std::string done, ActionResult result);
  // Hides the numbers or the grid, whichever is shown.
  void HideNumbers();
  // Forgets the grid, leaving the screen as it is (the numbers replace it).
  void ForgetGrid();
  // Asks |question| and keeps |pending| for the answer.
  void Ask(Pending pending, const std::string& question);

  raw_ptr<Delegate> delegate_;
  std::unique_ptr<DesktopBackend> backend_;
  bool enabled_ = false;
  bool busy_ = false;
  // The numbers shown: the app's pid, and number n's element's bounds and
  // name at index n - 1. Empty when none are shown. A number said is
  // pressed only if the element under it is still the one shown.
  int numbers_pid_ = 0;
  std::vector<std::pair<DesktopRect, std::string>> shown_;
  // The grid shown, over the window with these bounds of the app with this
  // pid; nullopt when none is. A click is made only while that window is
  // still where it was.
  std::optional<DesktopGrid> grid_;
  int grid_pid_ = 0;
  DesktopRect grid_window_;
  // The app whose menu may be open, or 0: a right click opens one, and so
  // does a menu or pop-up button pressed or clicked (or what the app
  // couldn't say, clicked: it may be one), or focused and sent the space
  // bar or an up or down arrow. A menu isn't part of the window read, so
  // return or space there, which choose its highlighted item unseen, wait
  // for a "yes". Until return, space or escape is sent (but for the space
  // bar that opens a focused button's menu), another app comes to the
  // front, or Cancel(); pressing or clicking something else may leave it
  // open, so it stays.
  int menu_pid_ = 0;
  // The app in front's focus as last read (TextFieldFocusedInFront()).
  int focus_pid_ = 0;
  bool text_entry_focused_ = false;
  std::optional<Pending> pending_;
  base::WeakPtrFactory<DesktopVoice> weak_factory_{this};
};

}  // namespace desktop
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_DESKTOP_DESKTOP_VOICE_H_
