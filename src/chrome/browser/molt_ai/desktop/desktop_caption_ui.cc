// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/desktop/desktop_caption_ui.h"

namespace molt_ai {
namespace desktop {

namespace {
DesktopCaptionUi* g_caption_ui = nullptr;
}  // namespace

// static
DesktopCaptionUi* DesktopCaptionUi::Get() {
  return g_caption_ui;
}

// static
void DesktopCaptionUi::Install(DesktopCaptionUi* ui) {
  g_caption_ui = ui;
}

}  // namespace desktop
}  // namespace molt_ai
