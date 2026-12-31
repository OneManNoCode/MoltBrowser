// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// The numbers over another app's window (docs/design/DESKTOP_CONTROL.md
// §4.5): a frameless, transparent window above every other, that takes no
// clicks and no focus, drawing voice mode's badges (voice_overlay_layout.h,
// the same placement and colours as on pages) at the elements desktop
// control numbered, or the mouse grid (desktop_grid.h): its squares' lines
// and a badge with each square's number at its centre. Installed as
// DesktopNumbersUi with the first Voice button.

#ifndef CHROME_BROWSER_UI_VIEWS_MOLT_AI_DESKTOP_DESKTOP_NUMBERS_VIEWS_H_
#define CHROME_BROWSER_UI_VIEWS_MOLT_AI_DESKTOP_DESKTOP_NUMBERS_VIEWS_H_

#include <memory>
#include <vector>

#include "chrome/browser/molt_ai/desktop/desktop_backend.h"

namespace views {
class Widget;
}  // namespace views

namespace molt_ai {
namespace desktop {

class DesktopNumbersViews : public DesktopNumbersUi {
 public:
  // Installs the process's one instance (DesktopNumbersUi::Install()),
  // once.
  static void EnsureInstalled();

  DesktopNumbersViews();
  DesktopNumbersViews(const DesktopNumbersViews&) = delete;
  DesktopNumbersViews& operator=(const DesktopNumbersViews&) = delete;
  ~DesktopNumbersViews() override;

  // DesktopNumbersUi:
  void Show(const DesktopRect& window_bounds,
            const std::vector<DesktopBadge>& badges) override;
  void ShowGrid(const DesktopRect& area,
                const std::vector<DesktopRect>& cells) override;
  void Hide() override;
  bool shown() const override;

 private:
  std::unique_ptr<views::Widget> widget_;
};

}  // namespace desktop
}  // namespace molt_ai

#endif  // CHROME_BROWSER_UI_VIEWS_MOLT_AI_DESKTOP_DESKTOP_NUMBERS_VIEWS_H_
