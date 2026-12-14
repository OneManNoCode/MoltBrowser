#!/bin/bash
# MoltBrowser — the automatic Mac release build, in stages
# Copyright 2026 GenEye AI Labs Inc. Licensed under GPLv3.
#
# .github/workflows/mac-release.yml builds MoltBrowser for Apple Silicon on
# GitHub's macos-26 runners (docs/design/AUTO_RELEASE.md). A build from
# scratch is longer than one 6-hour job, so it runs as a chain of stages,
# like the Linux test build (tools/ci/molt_test_build.sh, whose out-dir
# handoff and file-time scheme this follows): each stage syncs the pinned
# Chromium, applies the overlay, restores the out dir the previous stage
# (or the previous release) saved, builds until its time budget ends and
# saves the out dir again. The stage that completes the build saves the app.
#
# Usage: tools/ci/molt_mac_release.sh <command> [args]
#   deps                 Homebrew tools, depot_tools, disk space
#   sync                 Chromium at the pin (shallow), with its hooks
#   overlay              src/ and the app icon over chromium/src
#   restore DIR          unpack the out dir parts in DIR, if there are any
#   times                file times for ninja (tools/ci/molt_ci_times.py)
#   gen                  args.gn and gn gen, unless an out dir was restored
#   build MINUTES        ninja -k 0 chrome until done or MINUTES pass
#   save DIR             the out dir as parts in DIR, with the manifest
#   app FILE             the built app and its entitlements, as FILE (.tar)
#   failures             the failed build steps and what they printed
#
# The out dir is chromium/src/out/MoltRelease: optimized, DCHECKs off, not
# is_official_build (ThinLTO does not fit the runner's 7 GB; see the design).
# Written for macOS's bash 3.2 too.

set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
CR="$ROOT/chromium"
SRC="$CR/src"
OUT_REL="out/MoltRelease"
OUT="$SRC/$OUT_REL"
STATE="$CR/.molt-ci"
DEPOT="${DEPOT_TOOLS:-$HOME/depot_tools}"
export DEPOT_TOOLS_UPDATE=0
export PATH="$DEPOT:$PATH"
mkdir -p "$STATE"

say() { echo "==> $*"; }
output() { [ -n "${GITHUB_OUTPUT:-}" ] && echo "$1=$2" >> "$GITHUB_OUTPUT"; return 0; }
summary() { [ -n "${GITHUB_STEP_SUMMARY:-}" ] && cat >> "$GITHUB_STEP_SUMMARY"; return 0; }

pin_revision() { "$ROOT/tools/chromium/pin.sh" revision; }

ninja_bin() {
  local c
  for c in "$SRC/third_party/ninja/ninja" "$DEPOT/ninja"; do
    [ -x "$c" ] && { echo "$c"; return; }
  done
  command -v ninja
}

cmd_deps() {
  say "Machine"
  sw_vers
  echo "cpus: $(sysctl -n hw.ncpu), memory GB: $(( $(sysctl -n hw.memsize) / 1073741824 ))"
  xcodebuild -version
  say "Disk: removing preinstalled SDKs the build doesn't use"
  local xc d
  xc="$(xcode-select -p | sed 's#/Contents/Developer##')"
  for d in /Applications/Xcode_*.app; do
    [ -e "$d" ] || continue
    # Keep the selected Xcode (it may be a symlink's target).
    [ "$(cd "$d" && pwd -P)" = "$(cd "$xc" && pwd -P)" ] || sudo rm -rf "$d"
  done
  sudo rm -rf ~/Library/Android /usr/local/share/dotnet ~/.dotnet \
    /Users/runner/hostedtoolcache /Library/Developer/CoreSimulator \
    ~/Library/Developer/CoreSimulator 2>/dev/null || true
  df -h / | tail -1
  say "Tools"
  brew install coreutils zstd >/dev/null
  if [ ! -d "$DEPOT" ]; then
    say "depot_tools"
    git clone -q --depth 1 \
      https://chromium.googlesource.com/chromium/tools/depot_tools.git "$DEPOT"
  fi
  ( cd "$DEPOT" && ./gclient --version >/dev/null 2>&1 ) || true
  [ -n "${GITHUB_PATH:-}" ] && echo "$DEPOT" >> "$GITHUB_PATH"
  return 0
}

cmd_sync() {
  local rev
  rev="$(pin_revision)"
  say "Chromium at $rev"
  mkdir -p "$CR"
  cd "$CR"
  cat > .gclient <<'EOF'
solutions = [
  {
    "name": "src",
    "url": "https://chromium.googlesource.com/chromium/src.git",
    "managed": False,
    "custom_deps": {},
    "custom_vars": {},
  },
]
target_os = ['mac']
EOF
  if [ ! -d src/.git ]; then
    mkdir -p src
    git -C src init -q
    git -C src remote add origin https://chromium.googlesource.com/chromium/src.git
    git -C src fetch -q --depth=1 --no-tags origin "$rev"
    git -C src checkout -q --detach FETCH_HEAD
  fi
  [ "$(git -C src rev-parse HEAD)" = "$rev" ] || { echo "not at the pin"; exit 1; }
  gclient sync --revision "src@$rev" --no-history --shallow
  df -h / | tail -1
}

cmd_overlay() {
  say "Overlay"
  # The vendored Rust crates are committed in src/third_party/rust (the
  # Linux test build checks them against gnrt), so a Mac build needs no gnrt.
  cp -R "$ROOT/src/." "$SRC/"
  [ -d "$SRC/chrome/browser/molt_ai" ] || { echo "overlay copy failed"; exit 1; }
  if [ -f "$ROOT/branding/MoltBrowser.icns" ]; then
    cp "$ROOT/branding/MoltBrowser.icns" "$SRC/chrome/app/theme/chromium/mac/app.icns"
  fi
}

cmd_restore() {
  local dir="$1" n
  n="$(find "$dir" -maxdepth 1 -name 'molt-out.tar.zst.*' 2>/dev/null | wc -l | tr -d ' ')"
  if [ "$n" = 0 ]; then
    say "No out dir to restore: a build from scratch"
    rm -f "$STATE/previous-manifest.txt"
    return 0
  fi
  say "Restoring the out dir from $n parts"
  mkdir -p "$SRC/out"
  find "$dir" -maxdepth 1 -name 'molt-out.tar.zst.*' | sort | xargs cat \
    | zstd -d -q -T0 | tar -x -C "$SRC"
  find "$dir" -maxdepth 1 -name 'molt-out.tar.zst.*' -delete
  if [ -f "$dir/manifest.txt.zst" ]; then
    zstd -d -q -f "$dir/manifest.txt.zst" -o "$STATE/previous-manifest.txt"
  fi
  df -h / | tail -1
}

cmd_times() {
  if [ -f "$STATE/previous-manifest.txt" ] && [ -d "$OUT" ]; then
    python3 "$ROOT/tools/ci/molt_ci_times.py" --tree "$SRC" \
      --write "$STATE/manifest.txt" --previous "$STATE/previous-manifest.txt"
  else
    python3 "$ROOT/tools/ci/molt_ci_times.py" --tree "$SRC" \
      --write "$STATE/manifest.txt"
  fi
}

cmd_gen() {
  if [ -f "$OUT/build.ninja" ]; then
    say "Out dir restored; ninja regenerates it if a BUILD.gn changed"
    return 0
  fi
  say "gn gen $OUT_REL"
  mkdir -p "$OUT"
  # configs/macos-arm64.gn, but not an official build: no ThinLTO, which
  # does not fit a 7 GB runner (docs/design/AUTO_RELEASE.md, "Profile").
  cat > "$OUT/args.gn" <<'EOF'
# MoltBrowser automatic Mac release (tools/ci/molt_mac_release.sh):
# optimized, DCHECKs off, not is_official_build.
target_os = "mac"
target_cpu = "arm64"
is_debug = false
is_official_build = false
is_component_build = false
dcheck_always_on = false
use_thin_lto = false
use_siso = false
use_remoteexec = false
symbol_level = 0
blink_symbol_level = 0
v8_symbol_level = 0
enable_nacl = false
use_system_xcode = true
google_api_key = ""
google_default_client_id = ""
google_default_client_secret = ""
safe_browsing_mode = 1
enable_reporting = false
enable_supervised_users = true
is_chrome_branded = false
enable_extensions = true
chrome_pgo_phase = 0
treat_warnings_as_errors = false
EOF
  cd "$SRC"
  buildtools/mac/gn gen "$OUT_REL" 2>&1 | tee "$STATE/gn-gen.log"
}

cmd_build() {
  local minutes="$1" ninja rc status log="$STATE/ninja.log"
  ninja="$(ninja_bin)"
  cd "$SRC"
  if [ "$minutes" -lt 10 ]; then
    say "No time left to build in this stage"
    status=partial
  else
    # Two jobs per core leave the link short of memory; three cores, three jobs.
    say "ninja -k 0 chrome for at most $minutes minutes"
    set +e
    gtimeout --signal=INT --kill-after=180 "${minutes}m" \
      "$ninja" -C "$OUT_REL" -j "$(sysctl -n hw.ncpu)" -k 0 chrome > "$log" 2>&1
    rc=$?
    set -e
    tail -5 "$log"
    if [ "$rc" -eq 0 ]; then
      status=complete
    elif [ "$rc" -eq 124 ] || [ "$rc" -eq 137 ] || grep -q "interrupted by user" "$log"; then
      status=partial
    else
      status=errors
    fi
  fi
  echo "$status" > "$STATE/status"
  grep -E '^FAILED: ' "$log" 2>/dev/null | sort -u > "$STATE/failed-steps.txt" || true
  grep -E 'error:|undefined symbol|duplicate symbol' "$log" 2>/dev/null \
    | sort | uniq -c | sort -rn | head -400 > "$STATE/errors.txt" || true
  awk '/^FAILED: /{p=1; n=0} p&&/^\[[0-9]+\/[0-9]+\] /{p=0}
       p{print; if (++n > 60) {print "  ..."; p=0}}' "$log" 2>/dev/null \
    | head -1500 > "$STATE/failures.txt" || true
  local progress
  progress="$(grep -oE '^\[[0-9]+/[0-9]+\]' "$log" 2>/dev/null | tail -1 || true)"
  say "Build status: $status ${progress} ($(wc -l < "$STATE/failed-steps.txt" | tr -d ' ') failed steps)"
  output status "$status"
  output progress "$progress"
  {
    echo "### Mac release build: $status ${progress}"
    echo
    if [ -s "$STATE/failed-steps.txt" ]; then
      echo '```'
      head -60 "$STATE/failed-steps.txt"
      echo '```'
      echo
      echo '```'
      head -80 "$STATE/errors.txt"
      echo '```'
    fi
  } | summary
}

cmd_save() {
  local dir="$1"
  mkdir -p "$dir"
  say "Saving the out dir"
  tar -C "$SRC" -cf - "$OUT_REL" | zstd -q -T0 -3 \
    | gsplit -b 3800M -d -a 2 - "$dir/molt-out.tar.zst."
  # A complete build has rebuilt everything the changed files feed.
  if [ "$(cat "$STATE/status" 2>/dev/null)" = complete ]; then
    grep -v '^@' "$STATE/manifest.txt" > "$STATE/manifest.txt.new" || true
    mv "$STATE/manifest.txt.new" "$STATE/manifest.txt"
  fi
  zstd -q -f "$STATE/manifest.txt" -o "$dir/manifest.txt.zst"
  cp "$STATE/status" "$dir/status" 2>/dev/null || true
  for f in failed-steps.txt errors.txt failures.txt; do
    cp "$STATE/$f" "$dir/$f" 2>/dev/null || true
  done
  ls -l "$dir"
  df -h / | tail -1
}

# The app as the build made it, with the entitlements its helpers are
# signed with (Chromium's chrome/app/*-entitlements.plist), for the package
# job: tools/ci/molt_mac_package.sh.
cmd_app() {
  local file="$1" stage
  [ -d "$OUT/MoltBrowser.app" ] || { echo "no MoltBrowser.app in $OUT_REL"; exit 1; }
  stage="$(mktemp -d)"
  mkdir -p "$stage/entitlements"
  cp "$SRC"/chrome/app/app-entitlements.plist \
     "$SRC"/chrome/app/helper-*-entitlements.plist "$stage/entitlements/"
  ls "$stage/entitlements"
  tar -cf "$file" -C "$OUT" MoltBrowser.app -C "$stage" entitlements
  rm -rf "${stage:?}"
  ls -l "$file"
}

cmd_failures() {
  if [ -s "$STATE/failures.txt" ]; then
    echo "==> $(wc -l < "$STATE/failed-steps.txt" | tr -d ' ') failed steps:"
    cat "$STATE/failed-steps.txt"
    echo "==> What they printed:"
    cat "$STATE/failures.txt"
  else
    echo "==> No failed build steps."
  fi
}

main() {
  local c="${1:-}"
  [ -n "$c" ] || { sed -n "14,25p" "$0"; exit 2; }
  shift
  case "$c" in
    deps) cmd_deps ;;
    sync) cmd_sync ;;
    overlay) cmd_overlay ;;
    restore) cmd_restore "$@" ;;
    times) cmd_times ;;
    gen) cmd_gen ;;
    build) cmd_build "$@" ;;
    save) cmd_save "$@" ;;
    app) cmd_app "$@" ;;
    failures) cmd_failures ;;
    *) echo "unknown command: $c"; exit 2 ;;
  esac
}

main "$@"
