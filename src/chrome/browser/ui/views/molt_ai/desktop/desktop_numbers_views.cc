// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/ui/views/molt_ai/desktop/desktop_numbers_views.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "base/no_destructor.h"
#include "base/strings/string_number_conversions.h"
#include "cc/paint/paint_flags.h"
#include "chrome/browser/molt_ai/desktop/desktop_grid.h"
#include "chrome/browser/ui/views/molt_ai/voice/voice_overlay_layout.h"
#include "chrome/browser/ui/views/molt_ai/voice/voice_overlay_style.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font.h"
#include "ui/gfx/font_list.h"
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
using voice::OverlaySize;
using voice::VoiceOverlayStyle;

// A grid square's number is drawn no smaller than this (DIPs): a square
// too small for it gets its lines only.
constexpr int kMinGridNumberFont = 8;
// The dark edges on either side of a grid line's bright band.
constexpr float kGridEdge = 1;

gfx::Rect ToScreenRect(const DesktopRect& rect) {
  return gfx::ToEnclosingRect(
      gfx::RectF(static_cast<float>(rect.x), static_cast<float>(rect.y),
                 static_cast<float>(rect.width),
                 static_cast<float>(rect.height)));
}

// A |width| by |height| box centred in |room|.
gfx::RectF CentredIn(const gfx::RectF& room, float width, float height) {
  return gfx::RectF(room.x() + (room.width() - width) / 2,
                    room.y() + (room.height() - height) / 2, width, height);
}

// Draws the badges placed in the window's own coordinates, or the mouse
// grid over the window.
class DesktopNumbersView : public views::View {
  METADATA_HEADER(DesktopNumbersView, views::View)

 public:
  DesktopNumbersView() = default;
  DesktopNumbersView(const DesktopNumbersView&) = delete;
  DesktopNumbersView& operator=(const DesktopNumbersView&) = delete;
  ~DesktopNumbersView() override = default;

  void SetBadges(const DesktopRect& window_bounds,
                 const std::vector<DesktopBadge>& badges) {
    TakeStyle();
    squares_.clear();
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
                               ring_width_);
    SchedulePaint();
  }

  // The grid over |bounds| (the window's, in screen DIPs): |cells| in
  // reading order, square n at index n - 1. Each square gets its lines and,
  // at its centre, the largest badge with its number that fits, as on
  // pages; a square too small for the smallest badge gets a smaller one
  // while its number can be read, and its lines alone after that.
  void SetGrid(const gfx::Rect& bounds, const std::vector<DesktopRect>& cells) {
    TakeStyle();
    plan_ = BadgePlan();
    squares_.clear();
    const float half = GridLineWidth() / 2;
    const float inset = half + style_.gap;
    const float area_width = static_cast<float>(bounds.width());
    const float area_height = static_cast<float>(bounds.height());
    const BadgeScales scales = voice::BadgeScalesFor(style_);
    const size_t count =
        std::min(cells.size(), static_cast<size_t>(kGridSide * kGridSide));
    for (size_t i = 0; i < count; ++i) {
      const DesktopRect& cell = cells[i];
      if (cell.empty() || !std::isfinite(cell.x) || !std::isfinite(cell.y) ||
          !std::isfinite(cell.width) || !std::isfinite(cell.height)) {
        continue;
      }
      const float left = static_cast<float>(cell.x - bounds.x());
      const float top = static_cast<float>(cell.y - bounds.y());
      const float right = left + static_cast<float>(cell.width);
      const float bottom = top + static_cast<float>(cell.height);
      // Lines on the window's edges are drawn inside it; two squares draw
      // the line they share in the same place.
      const float outline_left = std::max(left, half);
      const float outline_top = std::max(top, half);
      const float outline_right = std::min(right, area_width - half);
      const float outline_bottom = std::min(bottom, area_height - half);
      if (!(outline_right > outline_left) || !(outline_bottom > outline_top)) {
        continue;
      }
      GridSquare square;
      square.number = static_cast<int>(i) + 1;
      square.outline =
          gfx::RectF(outline_left, outline_top, outline_right - outline_left,
                     outline_bottom - outline_top);
      // The number's room: inside the lines, a gap away from them.
      const gfx::RectF room(left + inset, top + inset,
                            std::max(0.0f, right - left - 2 * inset),
                            std::max(0.0f, bottom - top - 2 * inset));
      for (size_t step = 0; step < scales.count; ++step) {
        const OverlaySize badge_size =
            voice::BadgeSize(square.number, style_, scales.scale[step]);
        if (badge_size.width <= room.width() &&
            badge_size.height <= room.height()) {
          square.badge = CentredIn(room, badge_size.width, badge_size.height);
          square.font = fonts_[step];
          square.border = std::max(1.5f, 2 * scales.scale[step]);
          break;
        }
      }
      if (square.badge.IsEmpty()) {
        const gfx::FontList& smallest = fonts_[scales.count - 1];
        const float side = std::min(room.width(), room.height());
        const int font_size =
            std::min(smallest.GetFontSize(),
                     static_cast<int>(std::floor((side - 2) / 1.25f)));
        if (font_size >= kMinGridNumberFont) {
          square.font =
              smallest.Derive(font_size - smallest.GetFontSize(),
                              gfx::Font::NORMAL, gfx::Font::Weight::BOLD);
          square.badge = CentredIn(room, side, side);
          square.border = 1;
        }
      }
      squares_.push_back(std::move(square));
    }
    SchedulePaint();
  }

  // views::View:
  void OnPaint(gfx::Canvas* canvas) override {
    if (!squares_.empty()) {
      PaintGrid(canvas);
      return;
    }
    const BadgeScales scales = voice::BadgeScalesFor(style_);
    for (const BadgePlacement& badge : plan_.badges) {
      size_t step = 0;
      for (size_t i = 0; i < scales.count; ++i) {
        if (std::abs(scales.scale[i] - badge.scale) < 0.001f) {
          step = i;
        }
      }
      PaintBadge(canvas,
                 gfx::RectF(badge.badge.x, badge.badge.y, badge.badge.width,
                            badge.badge.height),
                 badge.number, fonts_[step], std::max(1.5f, 2 * badge.scale));
    }
  }

 private:
  // A grid square as drawn: its lines, and its number's badge (empty when
  // the square is too small for one).
  struct GridSquare {
    int number = 0;
    gfx::RectF outline;
    gfx::RectF badge;
    gfx::FontList font;
    float border = 0;
  };

  void TakeStyle() {
    const VoiceOverlayStyle style = VoiceOverlayStyle::For(*this, nullptr);
    palette_ = style.palette;
    style_ = style.badge_style;
    ring_width_ = style.sizes.ring_width;
    for (size_t i = 0; i < voice::kBadgeScaleSteps; ++i) {
      fonts_[i] = style.badge_fonts[i];
    }
  }

  // A grid line is a bright band between two dark edges, as the focus
  // ring on pages, so it shows over anything; thinner than the ring, so
  // it hides little of what is under it.
  float GridBand() const {
    return std::max(2.0f, std::round(ring_width_ / 3));
  }
  float GridLineWidth() const { return GridBand() + 2 * kGridEdge; }

  void PaintGrid(gfx::Canvas* canvas) const {
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setStyle(cc::PaintFlags::kStroke_Style);
    // The dark edges, then the bright band over their middle.
    flags.setColor(palette_.ring_edge);
    flags.setStrokeWidth(GridLineWidth());
    for (const GridSquare& square : squares_) {
      canvas->DrawRect(square.outline, flags);
    }
    flags.setColor(palette_.ring_band);
    flags.setStrokeWidth(GridBand());
    for (const GridSquare& square : squares_) {
      canvas->DrawRect(square.outline, flags);
    }
    // The numbers over the lines.
    for (const GridSquare& square : squares_) {
      if (!square.badge.IsEmpty()) {
        PaintBadge(canvas, square.badge, square.number, square.font,
                   square.border);
      }
    }
  }

  void PaintBadge(gfx::Canvas* canvas,
                  const gfx::RectF& rect,
                  int number,
                  const gfx::FontList& font,
                  float border) const {
    const float radius = rect.height() / 4;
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
        base::NumberToString16(number), font, palette_.badge_text,
        gfx::ToEnclosingRect(rect), gfx::Canvas::TEXT_ALIGN_CENTER);
  }

  voice::OverlayPalette palette_;
  voice::BadgeStyle style_;
  float ring_width_ = 0;
  gfx::FontList fonts_[voice::kBadgeScaleSteps];
  // The numbers' badges, or (when not empty) the grid's squares.
  BadgePlan plan_;
  std::vector<GridSquare> squares_;
};

BEGIN_METADATA(DesktopNumbersView)
END_METADATA

// The numbers window over |bounds| (screen DIPs), made the first time.
DesktopNumbersView* NumbersViewOver(std::unique_ptr<views::Widget>& widget,
                                    const gfx::Rect& bounds) {
  if (!widget) {
    widget = std::make_unique<views::Widget>();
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
    widget->Init(std::move(params));
    widget->SetContentsView(std::make_unique<DesktopNumbersView>());
  }
  widget->SetBounds(bounds);
  return static_cast<DesktopNumbersView*>(widget->GetContentsView());
}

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
  NumbersViewOver(widget_, bounds)->SetBadges(window_bounds, badges);
  widget_->ShowInactive();
}

void DesktopNumbersViews::ShowGrid(const DesktopRect& area,
                                   const std::vector<DesktopRect>& cells) {
  const gfx::Rect bounds = ToScreenRect(area);
  if (bounds.IsEmpty() || cells.empty()) {
    Hide();
    return;
  }
  // In the same window as the numbers, which it replaces.
  NumbersViewOver(widget_, bounds)->SetGrid(bounds, cells);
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
