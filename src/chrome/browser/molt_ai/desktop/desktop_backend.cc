// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/molt_ai/desktop/desktop_backend.h"

namespace molt_ai {
namespace desktop {

namespace {
DesktopNumbersUi* g_numbers_ui = nullptr;
}  // namespace

#if !BUILDFLAG(IS_MAC)
// static
std::unique_ptr<DesktopBackend> DesktopBackend::Create() {
  return nullptr;
}
#endif

// static
DesktopNumbersUi* DesktopNumbersUi::Get() {
  return g_numbers_ui;
}

// static
void DesktopNumbersUi::Install(DesktopNumbersUi* ui) {
  g_numbers_ui = ui;
}

}  // namespace desktop
}  // namespace molt_ai
