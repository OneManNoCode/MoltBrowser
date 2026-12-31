// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/ui/views/molt_ai/desktop/desktop_front_window.h"

#include "base/functional/callback.h"
#include "build/build_config.h"

namespace molt_ai {
namespace desktop {

// macOS's are in desktop_front_window_mac.mm.
#if !BUILDFLAG(IS_MAC)
int FrontAppPid() {
  return 0;
}

std::optional<gfx::Rect> FrontWindowBounds(int pid) {
  return std::nullopt;
}

void WatchFrontApp(base::RepeatingClosure callback) {}
#endif

}  // namespace desktop
}  // namespace molt_ai
