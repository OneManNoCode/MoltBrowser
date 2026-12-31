// Copyright 2026 GenEye AI Labs Inc.
// Licensed under GPLv3. See LICENSE file.

#include "chrome/browser/ui/views/molt_ai/desktop/desktop_front_window.h"

#include <AppKit/AppKit.h>
#include <CoreGraphics/CoreGraphics.h>

#include <cmath>
#include <utility>

#include "base/apple/bridging.h"
#include "base/apple/foundation_util.h"
#include "base/functional/callback.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/rect_f.h"

namespace molt_ai {
namespace desktop {

namespace {

// A window's bounds beyond this are not believed.
constexpr double kMaxCoordinate = 1000000;

bool Plausible(double value) {
  return std::isfinite(value) && std::abs(value) <= kMaxCoordinate;
}

}  // namespace

int FrontAppPid() {
  NSRunningApplication* front =
      NSWorkspace.sharedWorkspace.frontmostApplication;
  return front ? front.processIdentifier : 0;
}

std::optional<gfx::Rect> FrontWindowBounds(int pid) {
  if (pid <= 0) {
    return std::nullopt;
  }
  // The windows on screen, front to back. Their owner, level and bounds
  // need no permission; nothing else of them is read.
  NSArray* windows = base::apple::CFToNSOwnershipCast(
      CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly |
                                     kCGWindowListExcludeDesktopElements,
                                 kCGNullWindowID));
  for (id item in windows) {
    NSDictionary* window = base::apple::ObjCCast<NSDictionary>(item);
    if (!window) {
      continue;
    }
    NSNumber* owner = base::apple::ObjCCast<NSNumber>(
        window[base::apple::CFToNSPtrCast(kCGWindowOwnerPID)]);
    NSNumber* layer = base::apple::ObjCCast<NSNumber>(
        window[base::apple::CFToNSPtrCast(kCGWindowLayer)]);
    NSDictionary* bounds = base::apple::ObjCCast<NSDictionary>(
        window[base::apple::CFToNSPtrCast(kCGWindowBounds)]);
    // The app's own windows at the normal level: not its menus, panels or
    // status items.
    if (!owner || !layer || !bounds || owner.intValue != pid ||
        layer.intValue != 0) {
      continue;
    }
    CGRect rect;
    if (!CGRectMakeWithDictionaryRepresentation(
            base::apple::NSToCFPtrCast(bounds), &rect) ||
        !Plausible(rect.origin.x) || !Plausible(rect.origin.y) ||
        !Plausible(rect.size.width) || !Plausible(rect.size.height) ||
        !(rect.size.width > 0) || !(rect.size.height > 0)) {
      continue;
    }
    // The window server's coordinates are Chromium's screen coordinates on
    // macOS: points, from the top left of the main display, y downwards.
    return gfx::ToEnclosingRect(gfx::RectF(
        static_cast<float>(rect.origin.x), static_cast<float>(rect.origin.y),
        static_cast<float>(rect.size.width),
        static_cast<float>(rect.size.height)));
  }
  return std::nullopt;
}

void WatchFrontApp(base::RepeatingClosure callback) {
  // The observer stays for the rest of the process, as its caller does.
  [NSWorkspace.sharedWorkspace.notificationCenter
      addObserverForName:NSWorkspaceDidActivateApplicationNotification
                  object:nil
                   queue:NSOperationQueue.mainQueue
              usingBlock:^(NSNotification* notification) {
                callback.Run();
              }];
}

}  // namespace desktop
}  // namespace molt_ai
