// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// Voice mode's caption over other apps (desktop_caption_ui.h): a
// frameless, transparent window above every other, that takes no clicks
// and no focus, at the bottom centre of the screen the app in front is on.
// It holds voice mode's caption bar (voice_caption_bar.h) as a bar of no
// browser window, so it looks and reads as the window's own: the same
// sizes, colours and text, the same live region for screen readers.
//
// While it is wanted (Show() came last, not Hide()), an app that comes to
// the front takes it to its screen, and the browser coming to the front
// hides it (the window's own bar shows the caption there) until another
// app does. Installed as DesktopCaptionUi with the first Voice button.

#ifndef CHROME_BROWSER_UI_VIEWS_MOLT_AI_DESKTOP_DESKTOP_CAPTION_VIEWS_H_
#define CHROME_BROWSER_UI_VIEWS_MOLT_AI_DESKTOP_DESKTOP_CAPTION_VIEWS_H_

#include <memory>
#include <string_view>

#include "base/memory/weak_ptr.h"
#include "chrome/browser/molt_ai/desktop/desktop_caption_ui.h"

namespace views {
class Widget;
}  // namespace views

namespace molt_ai {
namespace desktop {

class DesktopCaptionViews : public DesktopCaptionUi {
 public:
  // Installs the process's one instance (DesktopCaptionUi::Install()),
  // once.
  static void EnsureInstalled();

  DesktopCaptionViews();
  DesktopCaptionViews(const DesktopCaptionViews&) = delete;
  DesktopCaptionViews& operator=(const DesktopCaptionViews&) = delete;
  ~DesktopCaptionViews() override;

  // DesktopCaptionUi:
  void Show(voice::VoiceState state,
            std::string_view heard,
            std::string_view status) override;
  void Hide() override;
  bool shown() const override;

 private:
  // An app came to the front (the browser, or another).
  void OnFrontAppChanged();
  // Puts the window at the bottom centre of the work area of the screen
  // app |pid|'s front window is on (the primary screen when it has none).
  void Place(int pid);

  std::unique_ptr<views::Widget> widget_;
  // Show() came last, not Hide().
  bool wanted_ = false;
  base::WeakPtrFactory<DesktopCaptionViews> weak_factory_{this};
};

}  // namespace desktop
}  // namespace molt_ai

#endif  // CHROME_BROWSER_UI_VIEWS_MOLT_AI_DESKTOP_DESKTOP_CAPTION_VIEWS_H_
