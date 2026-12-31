// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/ui/views/molt_ai/desktop/desktop_numbers_views.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "base/no_destructor.h"
#include "base/strings/string_number_conversions.h"
#include "cc/paint/paint_flags.h"
#include "chrome/browser/ui/views/molt_ai/voice/voice_overlay_layout.h"
#include "chrome/browser/ui/views/molt_ai/voice/voice_overlay_style.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace molt_ai {
namespace desktop {

namespace {

using voice::BadgePlacement;
using voice::BadgePlan;
using voice::BadgeRequest;
using voice::BadgeScales;
using voice::OverlayRect;
using voice::VoiceOverlayStyle;

gfx::Rect ToScreenRect(const DesktopRect& rect) {
  return gfx::ToEnclosingRect(
      gfx::RectF(static_cast<float>(rect.x), static_cast<float>(rect.y),
                 static_cast<float>(rect.width),
                 static_cast<float>(rect.height)));
}

// Draws the badges placed in the window's own coordinates.
class DesktopNumbersView : public views::View {
  METADATA_HEADER(DesktopNumbersView, views::View)

 public:
  DesktopNumbersView() = default;
  DesktopNumbersView(const DesktopNumbersView&) = delete;
  DesktopNumbersView& operator=(const DesktopNumbersView&) = delete;
  ~DesktopNumbersView() override = default;

  void SetBadges(const DesktopRect& window_bounds,
                 const std::vector<DesktopBadge>& badges) {
    const VoiceOverlayStyle style = VoiceOverlayStyle::For(*this, nullptr);
    palette_ = style.palette;
    style_ = style.badge_style;
    for (size_t i = 0; i < voice::kBadgeScaleSteps; ++i) {
      fonts_[i] = style.badge_fonts[i];
    }
    std::vector<BadgeRequest> requests;
    requests.reserve(std::min(badges.size(), voice::kMaxBadges));
    for (const DesktopBadge& badge : badges) {
      if (requests.size() >= voice::kMaxBadges) {
        break;
      }
      BadgeRequest request;
      request.number = badge.number;
      request.item = OverlayRect{
          static_cast<float>(badge.bounds.x - window_bounds.x),
          static_cast<float>(badge.bounds.y - window_bounds.y),
          static_cast<float>(badge.bounds.width),
          static_cast<float>(badge.bounds.height)};
      requests.push_back(request);
    }
    const OverlayRect viewport{0, 0, static_cast<float>(window_bounds.width),
                               static_cast<float>(window_bounds.height)};
    plan_ = voice::PlaceBadges(requests, /*current=*/0, viewport, style_,
                               style.sizes.ring_width);
    SchedulePaint();
  }

  // views::View:
  void OnPaint(gfx::Canvas* canvas) override {
    const BadgeScales scales = voice::BadgeScalesFor(style_);
    for (const BadgePlacement& badge : plan_.badges) {
      size_t step = 0;
      for (size_t i = 0; i < scales.count; ++i) {
        if (std::abs(scales.scale[i] - badge.scale) < 0.001f) {
          step = i;
        }
      }
      const gfx::RectF rect(badge.badge.x, badge.badge.y, badge.badge.width,
                            badge.badge.height);
      const float radius = rect.height() / 4;
      const float border = std::max(1.5f, 2 * badge.scale);
      cc::PaintFlags flags;
      flags.setAntiAlias(true);
      flags.setStyle(cc::PaintFlags::kFill_Style);
      flags.setColor(palette_.badge_fill);
      canvas->DrawRoundRect(rect, radius, flags);
      flags.setStyle(cc::PaintFlags::kStroke_Style);
      flags.setStrokeWidth(border);
      flags.setColor(palette_.badge_border);
      gfx::RectF stroke = rect;
      stroke.Inset(border / 2);
      canvas->DrawRoundRect(stroke, radius, flags);
      canvas->DrawStringRectWithFlags(
          base::NumberToString16(badge.number), fonts_[step],
          palette_.badge_text, gfx::ToEnclosingRect(rect),
          gfx::Canvas::TEXT_ALIGN_CENTER);
    }
  }

 private:
  voice::OverlayPalette palette_;
  voice::BadgeStyle style_;
  gfx::FontList fonts_[voice::kBadgeScaleSteps];
  BadgePlan plan_;
};

BEGIN_METADATA(DesktopNumbersView)
END_METADATA

}  // namespace

// static
void DesktopNumbersViews::EnsureInstalled() {
  static base::NoDestructor<DesktopNumbersViews> instance;
  if (!DesktopNumbersUi::Get()) {
    DesktopNumbersUi::Install(instance.get());
  }
}

DesktopNumbersViews::DesktopNumbersViews() = default;
DesktopNumbersViews::~DesktopNumbersViews() = default;

void DesktopNumbersViews::Show(const DesktopRect& window_bounds,
                               const std::vector<DesktopBadge>& badges) {
  const gfx::Rect bounds = ToScreenRect(window_bounds);
  if (bounds.IsEmpty() || badges.empty()) {
    Hide();
    return;
  }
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
    params.name = "MoltDesktopNumbers";
    params.bounds = bounds;
    widget_->Init(std::move(params));
    widget_->SetContentsView(std::make_unique<DesktopNumbersView>());
  }
  widget_->SetBounds(bounds);
  static_cast<DesktopNumbersView*>(widget_->GetContentsView())
      ->SetBadges(window_bounds, badges);
  widget_->ShowInactive();
}

void DesktopNumbersViews::Hide() {
  if (widget_) {
    widget_->Hide();
  }
}

bool DesktopNumbersViews::shown() const {
  return widget_ && widget_->IsVisible();
}

}  // namespace desktop
}  // namespace molt_ai
