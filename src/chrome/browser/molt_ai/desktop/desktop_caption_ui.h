// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// Voice mode's caption over other apps (docs/design/DESKTOP_CONTROL.md §8,
// Phase 2): while another app is in front, the browser window's caption
// bar (voice_caption_bar.h) is behind it, so the voice controller shows
// the same state, what was heard and what is happening in a bar of its
// own, floating at the bottom of the screen the app in front is on. It
// takes no click and no focus: the app keeps them. Drawn by the views code
// (ui/views/molt_ai/desktop/desktop_caption_views.h), installed with the
// first Voice button, like DesktopNumbersUi.
//
// It never shows the voice gesture's confirmation word: that belongs to
// the browser's own prompts, in the browser's window
// (docs/design/TOUCHLESS_BROWSING.md §7.3).
//
// UI thread only.

#ifndef CHROME_BROWSER_MOLT_AI_DESKTOP_DESKTOP_CAPTION_UI_H_
#define CHROME_BROWSER_MOLT_AI_DESKTOP_DESKTOP_CAPTION_UI_H_

#include <string_view>

#include "chrome/browser/ui/views/molt_ai/voice/voice_overlay_layout.h"

namespace molt_ai {
namespace desktop {

class DesktopCaptionUi {
 public:
  // The installed implementation, or null.
  static DesktopCaptionUi* Get();
  // |ui| lives for the rest of the process (not owned).
  static void Install(DesktopCaptionUi* ui);

  // Shows the caption with |state|, what was heard and what is happening,
  // as the browser window's caption bar shows them (both untrusted: they
  // are cleaned and capped as there, voice::MakeCaptionText()), replacing
  // what it showed.
  virtual void Show(voice::VoiceState state,
                    std::string_view heard,
                    std::string_view status) = 0;
  // Hides it until the next Show().
  virtual void Hide() = 0;
  virtual bool shown() const = 0;

 protected:
  virtual ~DesktopCaptionUi() = default;
};

}  // namespace desktop
}  // namespace molt_ai

#endif  // CHROME_BROWSER_MOLT_AI_DESKTOP_DESKTOP_CAPTION_UI_H_
