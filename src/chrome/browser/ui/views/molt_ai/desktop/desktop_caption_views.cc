// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/ui/views/molt_ai/desktop/desktop_caption_views.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/process/process_handle.h"
#include "chrome/browser/ui/views/molt_ai/desktop/desktop_front_window.h"
#include "chrome/browser/ui/views/molt_ai/voice/voice_caption_bar.h"
#include "chrome/browser/ui/views/molt_ai/voice/voice_overlay_layout.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/views/widget/widget.h"

namespace molt_ai {
namespace desktop {

namespace {

// Room kept between the bar and the edges of the screen's work area (the
// Dock and the menu bar are outside it).
constexpr int kScreenMargin = 24;
// The bar is at most this many times as wide as it is high: wide enough for
// what was heard, narrower than most screens.
constexpr int kWidthPerHeight = 10;
// Its corners, at most: it floats free of any window.
constexpr float kCornerRadius = 12;

voice::VoiceCaptionBar* BarOf(views::Widget& widget) {
  return static_cast<voice::VoiceCaptionBar*>(widget.GetContentsView());
}

}  // namespace

// static
void DesktopCaptionViews::EnsureInstalled() {
  static base::NoDestructor<DesktopCaptionViews> instance;
  if (!DesktopCaptionUi::Get()) {
    DesktopCaptionUi::Install(instance.get());
  }
}

DesktopCaptionViews::DesktopCaptionViews() {
  WatchFrontApp(base::BindRepeating(&DesktopCaptionViews::OnFrontAppChanged,
                                    weak_factory_.GetWeakPtr()));
}

DesktopCaptionViews::~DesktopCaptionViews() = default;

void DesktopCaptionViews::Show(voice::VoiceState state,
                               std::string_view heard,
                               std::string_view status) {
  wanted_ = true;
  if (!widget_) {
    widget_ = std::make_unique<views::Widget>();
    views::Widget::InitParams params(
        views::Widget::InitParams::CLIENT_OWNS_WIDGET,
        views::Widget::InitParams::TYPE_WINDOW_FRAMELESS);
    params.opacity = views::Widget::InitParams::WindowOpacity::kTranslucent;
    // Above the other app's windows, never taking a click or the focus:
    // the app keeps them.
    params.z_order = ui::ZOrderLevel::kFloatingUIElement;
    params.accept_events = false;
    params.activatable = views::Widget::InitParams::Activatable::kNo;
    params.shadow_type = views::Widget::InitParams::ShadowType::kNone;
    params.visible_on_all_workspaces = true;
    params.name = "MoltDesktopCaption";
    widget_->Init(std::move(params));
    // The window's caption bar, as a bar of no window: up whenever it has
    // a caption.
    widget_->SetContentsView(std::make_unique<voice::VoiceCaptionBar>(
        /*window=*/nullptr, /*contents_view=*/nullptr));
  }
  // The same text as the window's bar (cleaned and capped there too), and
  // never the voice gesture's word.
  const voice::CaptionText caption =
      voice::MakeCaptionText(state, heard, status);
  voice::VoiceCaptionBar* bar = BarOf(*widget_);
  if (bar->caption() != caption) {
    bar->OnCaptionChanged(caption);
  }
  if (!widget_->IsVisible()) {
    Place(FrontAppPid());
    widget_->ShowInactive();
  }
}

void DesktopCaptionViews::Hide() {
  wanted_ = false;
  if (!widget_) {
    return;
  }
  widget_->Hide();
  // The next Show() takes the user's text settings and theme again, as
  // the window's bar does each time it comes up.
  BarOf(*widget_)->OnCaptionChanged(std::nullopt);
}

bool DesktopCaptionViews::shown() const {
  return widget_ && widget_->IsVisible();
}

void DesktopCaptionViews::OnFrontAppChanged() {
  if (!wanted_ || !widget_) {
    return;
  }
  const int pid = FrontAppPid();
  if (pid == 0 || pid == static_cast<int>(base::GetCurrentProcId())) {
    // The browser in front shows the caption in its window's own bar.
    widget_->Hide();
    return;
  }
  // Still the latest caption: the voice controller would have hidden it
  // had it sent one since. On the screen of the app now in front.
  Place(pid);
  if (!widget_->IsVisible()) {
    widget_->ShowInactive();
  }
}

void DesktopCaptionViews::Place(int pid) {
  display::Screen* const screen = display::Screen::Get();
  if (!screen) {
    return;
  }
  const std::optional<gfx::Rect> front = FrontWindowBounds(pid);
  const display::Display display = front
                                       ? screen->GetDisplayMatching(*front)
                                       : screen->GetPrimaryDisplay();
  const gfx::Rect area = display.work_area();
  voice::VoiceCaptionBar* bar = BarOf(*widget_);
  // The window's bar's height for a page area as tall as the screen (its
  // text at the user's size, unless the screen is very short).
  const int height =
      std::min(bar->HeightForArea(area.height()),
               std::max(0, area.height() - 2 * kScreenMargin));
  const int width = std::min(std::max(0, area.width() - 2 * kScreenMargin),
                             kWidthPerHeight * height);
  widget_->SetBounds(gfx::Rect(area.x() + (area.width() - width) / 2,
                               area.bottom() - kScreenMargin - height, width,
                               height));
  // Rounded all round (the window's bar takes only the page area's lower
  // corners).
  const float radius = std::min(kCornerRadius, height / 4.0f);
  bar->SetLowerCorners(gfx::RoundedCornersF(radius, radius, radius, radius));
}

}  // namespace desktop
}  // namespace molt_ai
