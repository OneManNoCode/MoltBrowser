#!/bin/bash
# MoltBrowser — package the automatic Mac release: helpers, signing,
# a launch check, the DMG and notarization.
# Copyright 2026 GenEye AI Labs Inc. Licensed under GPLv3.
#
# Runs in .github/workflows/mac-release.yml on a macos-26 runner, on the app
# the build stages saved (tools/ci/molt_mac_release.sh app). It follows
# scripts/release.sh, the hand-run release, step for step; what differs:
#
#   * Tor: its digest comes from Tor's own signed checksum list, checked
#     against the pinned Tor Browser key (tools/ci/molt_tor_signed_sha256.sh).
#   * Tesseract is Homebrew's on the runner, kept only if it runs on
#     macOS 13 (the oldest macOS Chromium 156 supports); otherwise OCR is
#     left out of this release rather than break on older Macs.
#   * The speech helper, voice mode's voice and whisper come prebuilt from
#     the pipeline's helpers job (MOLT_HELPERS_TAR), which builds them from
#     their pinned sources with scripts/bundle-speech.sh and
#     bundle-whisper.sh; a release without them is refused.
#   * Signing uses a throwaway keychain with the Developer ID certificate
#     from the MAC_SIGNING_P12 secret; notarization uses the App Store
#     Connect API key (APPLE_API_KEY_*), never an Apple ID password.
#
# Usage: tools/ci/molt_mac_package.sh APP_TAR VERSION BUILD OUT_DIR
#   APP_TAR  the tar from molt_mac_release.sh app
#   VERSION  e.g. 0.3.0.17   BUILD  e.g. 17
# Environment: MAC_SIGNING_P12 (base64), MAC_SIGNING_P12_PASSWORD,
#   APPLE_API_KEY_ID, APPLE_API_ISSUER_ID, APPLE_API_KEY_P8 (the .p8 text),
#   MOLT_TEAM_ID, MOLT_HELPERS_TAR (the helpers job's mac-helpers.tar:
#   Resources/{speech,voice,whisper}).
# Writes OUT_DIR/MoltBrowser-macOS-arm64.dmg, signed, notarized, stapled.

set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
APP_TAR="${1:?app tar}"
VERSION="${2:?version}"
BUILD="${3:?build number}"
OUT_DIR="${4:?out dir}"
TEAM_ID="${MOLT_TEAM_ID:?MOLT_TEAM_ID}"
# Tor: the current stable Tor Browser release (Tor's own update feed), so
# each release ships the newest tor; its digest is still checked against
# Tor's signed list. The version bundle-tor.sh pins is the fallback.
TOR_FALLBACK_VERSION="15.0.15"
MIN_MACOS_MAJOR=13

[[ "$BUILD" =~ ^[1-9][0-9]{0,8}$ ]] || { echo "bad build number"; exit 2; }
[[ "$VERSION" =~ ^[0-9]+(\.[0-9]+)*\.$BUILD$ ]] || { echo "version must end in .$BUILD"; exit 2; }

export MOLT_RELEASE_BUILD=1
say() { echo "==> $*"; }

WORK="${RUNNER_TEMP:-/tmp}/molt-package"
rm -rf "${WORK:?}"
mkdir -p "$WORK" "$OUT_DIR"
tar -xf "$APP_TAR" -C "$WORK"
APP="$WORK/MoltBrowser.app"
ENT_DIR="$WORK/entitlements"
[ -d "$APP" ] && [ -f "$ENT_DIR/app-entitlements.plist" ] || { echo "bad app tar"; exit 1; }
FRAMEWORK="$APP/Contents/Frameworks/MoltBrowser Framework.framework"
FRAMEWORK_RES="$FRAMEWORK/Versions/Current/Resources"
[ -d "$FRAMEWORK_RES" ] || { echo "no framework Resources at $FRAMEWORK_RES"; exit 1; }

# ---- Version ----
say "Version $VERSION (build $BUILD)"
PLIST="$APP/Contents/Info.plist"
pb() { /usr/libexec/PlistBuddy -c "$1" "$PLIST"; }
pb "Set :CFBundleShortVersionString $VERSION"
pb "Set :CFBundleVersion $BUILD" 2>/dev/null || pb "Add :CFBundleVersion string $BUILD"
# Read by the updater (release_manifest.h, ReleaseVersionWithBuild).
pb "Delete :MoltReleaseBuild" 2>/dev/null || true
pb "Add :MoltReleaseBuild string $BUILD"

# ---- Helpers and data ----
TOR_VERSION="$(curl -fsSL --retry 3 https://aus1.torproject.org/torbrowser/update_3/release/downloads.json \
  | python3 -I -c 'import json,sys; print(json.load(sys.stdin)["version"])' 2>/dev/null || true)"
[[ "$TOR_VERSION" =~ ^[0-9]+(\.[0-9]+){1,3}$ ]] || TOR_VERSION="$TOR_FALLBACK_VERSION"
say "Tor $TOR_VERSION"
MOLT_TOR_SIGNED_SHA256="$("$ROOT/tools/ci/molt_tor_signed_sha256.sh" "$TOR_VERSION" aarch64)"
export MOLT_TOR_SIGNED_SHA256
"$ROOT/scripts/bundle-tor.sh" --app "$APP" --tor-version "$TOR_VERSION" --arch aarch64

# The oldest macOS any Mach-O file under DIR asks for (LC_BUILD_VERSION
# minos, or LC_VERSION_MIN_MACOSX version), as its major number.
newest_minos_major() {
  local dir="$1" f v max=0
  while IFS= read -r -d '' f; do
    file -b "$f" | grep -q Mach-O || continue
    for v in $(otool -l "$f" | awk '
        /cmd LC_BUILD_VERSION/ {b=1} b && $1=="minos" {print $2; b=0}
        /cmd LC_VERSION_MIN_MACOSX/ {m=1} m && $1=="version" {print $2; m=0}'); do
      v="${v%%.*}"
      [ "$v" -gt "$max" ] && max="$v"
    done
  done < <(find "$dir" -type f -print0)
  echo "$max"
}

say "Tesseract (Homebrew's)"
brew install tesseract >/dev/null
"$ROOT/scripts/bundle-tesseract.sh" --app "$APP"
OCR="$APP/Contents/Resources/ocr"
if [ -x "$OCR/tesseract" ]; then
  need="$(newest_minos_major "$OCR")"
  if [ "$need" -gt "$MIN_MACOS_MAJOR" ]; then
    echo "::warning::Homebrew's tesseract here needs macOS $need; OCR left out of this release"
    rm -rf "${OCR:?}/tesseract" "${OCR:?}/lib" "${OCR:?}/.version" "${OCR:?}/.bundle-provenance.json"
  fi
fi

say "MoltNet's fonts"
"$ROOT/scripts/bundle-fonts.sh" --app "$APP"
"$ROOT/scripts/bundle-fonts.sh" --verify "$APP/Contents/Resources"

say "Speech helper, voice and whisper (the helpers job's)"
HELPERS_TAR="${MOLT_HELPERS_TAR:?MOLT_HELPERS_TAR is the helpers job mac-helpers.tar}"
RES="$APP/Contents/Resources"
rm -rf "${RES:?}/speech" "${RES:?}/voice" "${RES:?}/whisper"
tar -xf "$HELPERS_TAR" -C "$RES" speech voice whisper
"$ROOT/scripts/bundle-speech.sh" --verify "$RES" --parts speech,voice
for f in whisper/whisper-cli whisper/ggml-tiny.en.bin; do
  [ -s "$RES/$f" ] || { echo "no $f in the helpers"; exit 1; }
done
for d in speech voice whisper; do
  need="$(newest_minos_major "$RES/$d")"
  if [ "$need" -gt "$MIN_MACOS_MAJOR" ]; then
    echo "Resources/$d needs macOS $need (the oldest supported is $MIN_MACOS_MAJOR)"
    exit 1
  fi
done

say "Metal shader library"
if ! xcrun -f metal >/dev/null 2>&1; then
  xcodebuild -downloadComponent MetalToolchain
fi
"$ROOT/scripts/build-ggml-metallib.sh" "$FRAMEWORK_RES/default.metallib"

# ---- Signing keychain ----
say "Signing keychain"
KEYCHAIN="$WORK/signing.keychain-db"
KC_PASS="$(openssl rand -hex 24)"
security create-keychain -p "$KC_PASS" "$KEYCHAIN"
security set-keychain-settings -lut 21600 "$KEYCHAIN"
security unlock-keychain -p "$KC_PASS" "$KEYCHAIN"
P12="$WORK/signing.p12"
( umask 077; printf '%s' "$MAC_SIGNING_P12" | base64 -D > "$P12" )
security import "$P12" -k "$KEYCHAIN" -P "$MAC_SIGNING_P12_PASSWORD" \
  -T /usr/bin/codesign -T /usr/bin/security >/dev/null
rm -f "$P12"
# The intermediate the certificate chains to.
curl -fsSL --retry 4 -o "$WORK/DeveloperIDG2CA.cer" \
  https://www.apple.com/certificateauthority/DeveloperIDG2CA.cer
security import "$WORK/DeveloperIDG2CA.cer" -k "$KEYCHAIN" >/dev/null 2>&1 || true
security set-key-partition-list -S apple-tool:,apple:,codesign: -s \
  -k "$KC_PASS" "$KEYCHAIN" >/dev/null
# shellcheck disable=SC2046
security list-keychains -d user -s "$KEYCHAIN" $(security list-keychains -d user | tr -d '"')
IDENTITY="$(security find-identity -v -p codesigning "$KEYCHAIN" \
  | awk -v t="($TEAM_ID)" '/Developer ID Application/ && index($0, t) {print $2; exit}')"
[ -n "$IDENTITY" ] || { echo "no Developer ID Application identity for $TEAM_ID"; exit 1; }
echo "Identity $IDENTITY"
cleanup() {
  security delete-keychain "$KEYCHAIN" 2>/dev/null || true
  rm -f "$WORK/api_key.p8"
}
trap cleanup EXIT

# ---- Sign, inside out (scripts/release.sh, step 4) ----
say "Code signing"
sign() { codesign --force --sign "$IDENTITY" --keychain "$KEYCHAIN" --options runtime --timestamp "$@"; }
resource_helpers() {
  local d f
  for d in tor ocr whisper speech voice; do
    [ -d "$APP/Contents/Resources/$d" ] || continue
    while IFS= read -r -d '' f; do
      if file -b "$f" | grep -q "Mach-O"; then printf '%s\0' "$f"; fi
    done < <(find "$APP/Contents/Resources/$d" -type f -print0)
  done
}
# 1. Everything nested, including the bare helper executables.
sign --deep "$APP"
# 2. Mach-O files in Resources/, which --deep treats as data.
while IFS= read -r -d '' f; do sign "$f"; done < <(resource_helpers)
# 2b. The framework's Libraries/ dylibs (linker ad-hoc signed).
while IFS= read -r -d '' f; do sign "$f"; done \
  < <(find "$FRAMEWORK/Versions" -type f -name '*.dylib' -path '*/Libraries/*' -print0)
# 3. Helper apps with their process-type entitlements (Renderer and GPU
# need allow-jit, or every page fails to load).
REN_HELPER="$(find "$APP/Contents/Frameworks" -type d -name '*Helper (Renderer).app' | head -1)"
[ -n "$REN_HELPER" ] || { echo "no renderer helper"; exit 1; }
for helper in "$(dirname "$REN_HELPER")"/*.app; do
  case "$(basename "$helper")" in
    # "(Renderer)" and Chromium 156's "(Aperitif Renderer)": the browser
    # starts renderers from the Aperitif one, so both need allow-jit.
    *"Renderer).app") ent="$ENT_DIR/helper-renderer-entitlements.plist" ;;
    *"GPU).app")      ent="$ENT_DIR/helper-gpu-entitlements.plist" ;;
    *)                ent="$ENT_DIR/helper-plugin-entitlements.plist" ;;
  esac
  # Chromium 156 has no plugin-helper entitlements: the other helpers are
  # signed with the hardened runtime and no entitlements, as Chromium's own
  # signing does.
  if [ -f "$ent" ]; then
    sign --entitlements "$ent" "$helper"
  else
    sign "$helper"
  fi
done
# 4. The framework, 5. the app: no --deep, so the helpers keep theirs.
sign "$FRAMEWORK/Versions/Current"
sign --entitlements "$ENT_DIR/app-entitlements.plist" "$APP"
codesign --verify --deep --strict "$APP"
while IFS= read -r -d '' f; do
  codesign --verify --strict "$f"
  info="$(codesign -dv "$f" 2>&1)"
  grep -Eq '^CodeDirectory .*flags=0x[0-9a-f]+\([^)]*runtime' <<< "$info" ||
    { echo "$f is not signed with the hardened runtime"; exit 1; }
done < <(resource_helpers)
for h in "$(dirname "$REN_HELPER")"/*Renderer\).app; do
  codesign -d --entitlements - "$h" 2>&1 | grep -q allow-jit ||
    { echo "$h has no allow-jit"; exit 1; }
done

# ---- Launch check: the signed app renders a page ----
# launch_check APP LOG [extra switches...]: prints the page, or nothing.
# While it runs, the helper processes it started are listed into LOG.ps.
launch_check() {
  local app="$1" log="$2" profile out pid
  shift 2
  profile="$(mktemp -d)"
  out="$(mktemp)"
  gtimeout 180 "$app/Contents/MacOS/MoltBrowser" --headless=new \
    --no-first-run --no-default-browser-check --use-mock-keychain \
    --user-data-dir="$profile" "$@" \
    --dump-dom 'data:text/html,<p id=molt>molt-launch-ok</p>' >"$out" 2>"$log" &
  pid=$!
  sleep 4
  ps -axo pid,ppid,command | grep -F "$app" | grep -v grep > "$log.ps" || true
  wait "$pid" || true
  cat "$out"
  rm -rf "${profile:?}" "$out"
}
say "Launch check"
brew install coreutils >/dev/null
if ! launch_check "$APP" "$WORK/launch.log" | grep -q 'molt-launch-ok'; then
  echo "The signed app did not render a page:"
  tail -30 "$WORK/launch.log"
  echo "--- its processes:"
  cut -c1-300 "$WORK/launch.log.ps"
  echo "--- the helpers and their entitlements:"
  for h in "$(dirname "$REN_HELPER")"/*; do
    echo "== $h"
    codesign -d --entitlements - "$h" 2>&1 | grep -vE '^(Executable|Identifier)=' | head -20 || true
  done
  echo "--- the app's entitlements:"
  codesign -d --entitlements - "$APP" 2>&1 | head -20
  echo "--- with --js-flags=--jitless:"
  launch_check "$APP" "$WORK/jitless.log" --js-flags=--jitless | grep -c 'molt-launch-ok' || true
  tail -5 "$WORK/jitless.log"
  echo "--- the unsigned build (ad-hoc copy from the tar):"
  mkdir -p "$WORK/unsigned"
  tar -xf "$APP_TAR" -C "$WORK/unsigned" MoltBrowser.app
  launch_check "$WORK/unsigned/MoltBrowser.app" "$WORK/unsigned.log" | grep -c 'molt-launch-ok' || true
  tail -5 "$WORK/unsigned.log"
  exit 1
fi
echo "The signed app renders pages."

# ---- DMG ----
say "DMG"
DMG="$OUT_DIR/MoltBrowser-macOS-arm64.dmg"
rm -f "$DMG"
STAGING="$WORK/dmg"
mkdir -p "$STAGING"
ditto "$APP" "$STAGING/MoltBrowser.app"
ln -s /Applications "$STAGING/Applications"
hdiutil create -volname "MoltBrowser" -srcfolder "$STAGING" -ov -format UDZO "$DMG"
rm -rf "${STAGING:?}"
codesign --force --sign "$IDENTITY" --keychain "$KEYCHAIN" --timestamp "$DMG"

# ---- Notarize ----
say "Notarization"
( umask 077; printf '%s\n' "$APPLE_API_KEY_P8" > "$WORK/api_key.p8" )
xcrun notarytool submit "$DMG" --key "$WORK/api_key.p8" \
  --key-id "$APPLE_API_KEY_ID" --issuer "$APPLE_API_ISSUER_ID" \
  --wait --timeout 2h --output-format json | tee "$WORK/notary.json"
status="$(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1])).get("status",""))' "$WORK/notary.json")"
if [ "$status" != Accepted ]; then
  id="$(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1])).get("id",""))' "$WORK/notary.json")"
  [ -n "$id" ] && xcrun notarytool log "$id" --key "$WORK/api_key.p8" \
    --key-id "$APPLE_API_KEY_ID" --issuer "$APPLE_API_ISSUER_ID" || true
  echo "Notarization: $status"
  exit 1
fi
xcrun stapler staple "$DMG"
xcrun stapler validate "$DMG"
spctl -a -t open --context context:primary-signature -vv "$DMG"
ls -l "$DMG"
