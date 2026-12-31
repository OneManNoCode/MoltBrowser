// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// Voice commands in the app in front (docs/design/DESKTOP_CONTROL.md §4.1):
// with "Control other apps" on and another app in front, a window's voice
// controller hands each parsed command here first. Choosing, numbers,
// typing, scrolling and reading act in that app's window through the
// platform's DesktopBackend; switching and opening apps work from anywhere;
// a search or a site brings the browser back first; voice mode's own
// commands stay with the controller.
//
// It acts only on a command just said (never on text read from an app),
// only in apps AccessFor() allows, never types in a sensitive field, and
// presses what NeedsConfirmation() names only after a spoken "yes".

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
#include "chrome/browser/molt_ai/desktop/desktop_logic.h"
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

  // A "yes" for a risky press is heard within this.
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

  // A risky press waits for "yes" or "no".
  bool expecting_yes_no() const;
  // A reading or an action is under way.
  bool busy() const { return busy_; }
  // The numbers are shown over an app's window.
  bool numbers_shown() const { return !shown_.empty(); }
  // Hides the numbers if their app is no longer in front (the user
  // switched apps, or came back to the browser). Before each utterance.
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
  // kOpenApp heard while enabled().
  Outcome Handle(const voice::VoiceCommand& command);

  // Drops a waiting confirmation and hides the numbers.
  void Cancel();

  DesktopBackend* backend_for_testing() { return backend_.get(); }

 private:
  struct PendingPress {
    uint64_t snapshot_id = 0;
    int element = -1;
    std::string name;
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
  void Type(const std::string& text,
            const DesktopWindow& window,
            AppAccess access);
  void Key(DesktopKey key, const DesktopWindow& window, AppAccess access);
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
  void HideNumbers();

  raw_ptr<Delegate> delegate_;
  std::unique_ptr<DesktopBackend> backend_;
  bool enabled_ = false;
  bool busy_ = false;
  // The numbers shown: the app's pid, and number n's element's bounds and
  // name at index n - 1. Empty when none are shown. A number said is
  // pressed only if the element under it is still the one shown.
  int numbers_pid_ = 0;
  std::vector<std::pair<DesktopRect, std::string>> shown_;
  std::optional<PendingPress> pending_press_;
  base::WeakPtrFactory<DesktopVoice> weak_factory_{this};
};

}  // namespace desktop
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_DESKTOP_DESKTOP_VOICE_H_
