// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.
//
// Where the app in front is, for placing what desktop control shows over
// it (the floating caption, desktop_caption_views.h): its process, the
// bounds of its front window, and a call when an app comes to the front.
// macOS asks NSWorkspace (as DesktopBackend::FrontmostApp() does) and the
// window server, for the windows' owner, level and bounds only: never
// their titles or content (which would need the screen recording
// permission). The other platforms have no app in front to find yet.
//
// UI thread only. Nothing here acts on another app.

#ifndef CHROME_BROWSER_UI_VIEWS_MOLT_AI_DESKTOP_DESKTOP_FRONT_WINDOW_H_
#define CHROME_BROWSER_UI_VIEWS_MOLT_AI_DESKTOP_DESKTOP_FRONT_WINDOW_H_

#include <optional>

#include "base/functional/callback_forward.h"
#include "ui/gfx/geometry/rect.h"

namespace molt_ai {
namespace desktop {

// The process id of the app in front; 0 when there is none, or no way to
// tell.
int FrontAppPid();

// The bounds, in screen DIPs, of app |pid|'s frontmost window on screen at
// the normal window level; nullopt when it has none. Untrusted (any app
// sizes its own windows): only used to pick a screen.
std::optional<gfx::Rect> FrontWindowBounds(int pid);

// Runs |callback| each time an app (the browser included) comes to the
// front, for the rest of the process. Never where FrontAppPid() is always
// 0.
void WatchFrontApp(base::RepeatingClosure callback);

}  // namespace desktop
}  // namespace molt_ai

#endif  // CHROME_BROWSER_UI_VIEWS_MOLT_AI_DESKTOP_DESKTOP_FRONT_WINDOW_H_
