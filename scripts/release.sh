#!/bin/bash
# MoltBrowser Full Release Pipeline
# Build → Patch → Sign → Package → Notarize → Upload
#
# Usage:
#   # Alpha (unsigned, no notarization)
#   ./scripts/release.sh --version 0.1.0-alpha --build 1
#
#   # Production (signed + notarized)
#   ./scripts/release.sh --version 0.1.0 --build 1 \
#     --identity "Developer ID Application: GenEye AI Labs Inc (TEAM_ID)" \
#     --team-id TEAM_ID \
#     --notarize
#
#   # Full release with GitHub upload
#   ./scripts/release.sh --version 0.1.0 --build 1 \
#     --identity "..." --team-id TEAM_ID --notarize --upload
#
#   # Universal binary (arm64 + x64)
#   ./scripts/release.sh --version 0.1.0 --build 1 --universal \
#     --identity "..." --team-id TEAM_ID --notarize --upload
#
# The app must have its helpers bundled (Tor, whisper, tesseract): the build
# step runs scripts/build.sh, which bundles them; with --skip-build, build
# with scripts/build.sh first. The DMG is dist/MoltBrowser-macOS-arm64.dmg
# (scripts/lib-release-names.sh), the name the in-app updater downloads.
#
# Copyright 2025 GenEye AI Labs Inc. Licensed under GPLv3.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(dirname "$SCRIPT_DIR")"
# Release builds: bundle downloads must match their pins (no dev override).
export MOLT_RELEASE_BUILD=1

# Defaults
VERSION=""
BUILD_NUM=""
SIGN_IDENTITY=""
TEAM_ID=""
DO_NOTARIZE=false
DO_UPLOAD=false
SKIP_BUILD=false
UNIVERSAL=false

while [[ $# -gt 0 ]]; do
  case $1 in
    --version) VERSION="$2"; shift 2 ;;
    --build) BUILD_NUM="$2"; shift 2 ;;
    --identity) SIGN_IDENTITY="$2"; shift 2 ;;
    --team-id) TEAM_ID="$2"; shift 2 ;;
    --notarize) DO_NOTARIZE=true; shift ;;
    --upload) DO_UPLOAD=true; shift ;;
    --skip-build) SKIP_BUILD=true; shift ;;
    --universal) UNIVERSAL=true; shift ;;
    --help|-h)
      echo "MoltBrowser Release Pipeline"
      echo ""
      echo "Usage: $0 --version VERSION --build BUILD_NUM [options]"
      echo ""
      echo "Options:"
      echo "  --version      Version string (e.g., 0.1.0)"
      echo "  --build        Build number (integer)"
      echo "  --identity     Code signing identity"
      echo "  --team-id      Apple Developer Team ID"
      echo "  --notarize     Submit for Apple notarization"
      echo "  --upload       Upload to GitHub Releases"
      echo "  --skip-build   Skip the Chromium build step"
      echo "  --universal    Build universal binary (arm64 + x64)"
      exit 0
      ;;
    *) echo "Unknown option: $1"; exit 1 ;;
  esac
done

if [ -z "$VERSION" ] || [ -z "$BUILD_NUM" ]; then
  echo "ERROR: --version and --build are required"
  echo "Run: $0 --help"
  exit 1
fi
# Notarization needs both; say so now rather than ship an un-notarized DMG.
if [ "$DO_NOTARIZE" = true ] && { [ -z "$SIGN_IDENTITY" ] || [ -z "$TEAM_ID" ]; }; then
  echo "ERROR: --notarize needs --identity and --team-id"
  exit 1
fi

# The DMG gets the fixed, versionless name the in-app updater downloads.
# shellcheck source=scripts/lib-release-names.sh disable=SC1091
source "$SCRIPT_DIR/lib-release-names.sh"
if [ "$UNIVERSAL" = true ]; then
  DMG_NAME="${MOLT_ASSET_MACOS_UNIVERSAL_DMG%.dmg}"
  BUILD_DIR="$REPO_DIR/chromium/src/out/MoltBrowser-universal"
else
  DMG_NAME="${MOLT_ASSET_MACOS_ARM64_DMG%.dmg}"
  BUILD_DIR="$REPO_DIR/chromium/src/out/MoltBrowser"
fi
DMG_PATH="$REPO_DIR/dist/${DMG_NAME}.dmg"
APP_PATH="$BUILD_DIR/MoltBrowser.app"
if [ "$UNIVERSAL" = true ]; then
  MAC_ARCH="universal"
  # The universal app is lipo'd from these two (scripts/build-universal.sh).
  GN_OUT_ARGS=(--gn-out-dir "$REPO_DIR/chromium/src/out/MoltBrowser-arm64"
               --gn-out-dir "$REPO_DIR/chromium/src/out/MoltBrowser-x64")
else
  MAC_ARCH="arm64"
  GN_OUT_ARGS=(--gn-out-dir "$BUILD_DIR")
fi

# A release is an official build: never an out dir that configure.sh --dev
# or --debug made (not official, so no ThinLTO; --debug unoptimized).
# Checked now for an out dir already configured, and again after the build.
GN_OUT_DIRS=()
for ((i = 1; i < ${#GN_OUT_ARGS[@]}; i += 2)); do
  GN_OUT_DIRS+=("${GN_OUT_ARGS[$i]}")
done
require_official_out_dir() {
  local args="$1/args.gn"
  if [ ! -f "$args" ]; then
    if [ "$2" = may_be_missing ]; then
      return 0
    fi
    echo "ERROR: $1 has no args.gn: configure it with ./scripts/configure.sh."
    exit 1
  fi
  if ! grep -Eq '^[[:space:]]*is_official_build[[:space:]]*=[[:space:]]*true' "$args" ||
     grep -Eq '^[[:space:]]*is_debug[[:space:]]*=[[:space:]]*true' "$args"; then
    echo "ERROR: $1 isn't an official release build (configure.sh --dev or"
    echo "  --debug made it). Reconfigure it with ./scripts/configure.sh, without"
    echo "  --dev or --debug, and build again."
    exit 1
  fi
}
for d in "${GN_OUT_DIRS[@]}"; do
  require_official_out_dir "$d" may_be_missing
done

# A release records its build provenance (scripts/release-provenance.sh).
# Check now, not after hours of building, that this Mac has a builder label
# (MOLT_BUILDER_ID) and the checkout is the clean, tagged source.
if [ "$DO_UPLOAD" = true ]; then
  MOLT_BUILD_STARTED_ON="$(bash "$SCRIPT_DIR/release-provenance.sh" --start --version "$VERSION")"
  export MOLT_BUILD_STARTED_ON
fi

echo "╔══════════════════════════════════════════╗"
echo "║    MoltBrowser Release Pipeline          ║"
echo "╠══════════════════════════════════════════╣"
echo "║  Version:    $VERSION"
echo "║  Build:      $BUILD_NUM"
echo "║  Universal:  $UNIVERSAL"
echo "║  Signed:     $([ -n "$SIGN_IDENTITY" ] && echo "Yes" || echo "No")"
echo "║  Notarize:   $DO_NOTARIZE"
echo "║  Upload:     $DO_UPLOAD"
echo "╚══════════════════════════════════════════╝"
echo ""

STEPS_TOTAL=8
STEP=0

# ---- Step 1: Build ----
STEP=$((STEP + 1))
if [ "$SKIP_BUILD" = false ]; then
  export PATH="$REPO_DIR/depot_tools:/usr/bin:/bin:/usr/sbin:/sbin:/usr/local/bin:$PATH"

  if [ "$UNIVERSAL" = true ]; then
    echo "[$STEP/$STEPS_TOTAL] Building Universal Binary (arm64 + x64)..."
    bash "$SCRIPT_DIR/build-universal.sh" --version "$VERSION" --skip-build false \
      ${SIGN_IDENTITY:+--sign "$SIGN_IDENTITY"}
  else
    echo "[$STEP/$STEPS_TOTAL] Building MoltBrowser (arm64)..."

    # Copy source files to Chromium tree
    if [ -d "$REPO_DIR/src/chrome/browser/ui/webui/molt_ai" ]; then
      cp "$REPO_DIR"/src/chrome/browser/ui/webui/molt_ai/*.cc \
         "$REPO_DIR/chromium/src/chrome/browser/ui/webui/molt_ai/" 2>/dev/null || true
      cp "$REPO_DIR"/src/chrome/browser/ui/webui/molt_ai/*.h \
         "$REPO_DIR/chromium/src/chrome/browser/ui/webui/molt_ai/" 2>/dev/null || true
    fi

    # Apply icon
    if [ -f "$REPO_DIR/branding/MoltBrowser.icns" ]; then
      cp "$REPO_DIR/branding/MoltBrowser.icns" \
         "$REPO_DIR/chromium/src/chrome/app/theme/chromium/mac/app.icns"
    fi

    # Compiles chrome and bundles Tor, whisper and tesseract into the app
    # (a bundling failure fails a release build).
    bash "$SCRIPT_DIR/build.sh" --platform macos
  fi
  echo "  Build complete"
else
  echo "[$STEP/$STEPS_TOTAL] Skipping build (--skip-build)"
fi
for d in "${GN_OUT_DIRS[@]}"; do
  require_official_out_dir "$d" must_exist
done

# ---- Step 2: Patch Info.plist ----
STEP=$((STEP + 1))
echo ""
echo "[$STEP/$STEPS_TOTAL] Patching Info.plist..."
bash "$SCRIPT_DIR/patch-info-plist.sh" "$VERSION" "$BUILD_NUM"

# ---- Step 3: Metal shader library (default.metallib) ----
# llama.cpp's Metal backend looks up default.metallib in the framework's
# Resources/ at runtime (ggml-metal-device.m pathForResource). No GN rule
# produces it — a fresh out dir ships without it and Metal falls back to
# JIT-compiling the kernel sources, which fails under the hardened runtime.
# v0.2.2 shipped with model loading broken on macOS because this file was
# missing. Compile it here, BEFORE code signing, so the framework seal
# covers it (dropping it in after signing invalidates the signature).
STEP=$((STEP + 1))
echo ""
FRAMEWORK="$APP_PATH/Contents/Frameworks/MoltBrowser Framework.framework"
# Resources/ is a symlink into the versioned dir — resolve it the same way
# the helper-signing step resolves paths inside the framework, so we write
# into Versions/<ver>/Resources and not through a possibly-dangling symlink.
FRAMEWORK_RES="$FRAMEWORK/Versions/Current/Resources"
if [ ! -d "$FRAMEWORK_RES" ]; then
  FRAMEWORK_RES=$(find "$FRAMEWORK/Versions" -mindepth 2 -maxdepth 2 -type d -name "Resources" 2>/dev/null | head -1 || true)
fi
if [ -f "$FRAMEWORK_RES/default.metallib" ]; then
  echo "[$STEP/$STEPS_TOTAL] Metal shader library already present, skipping compile"
else
  echo "[$STEP/$STEPS_TOTAL] Compiling Metal shader library (default.metallib)..."
  if [ -z "$FRAMEWORK_RES" ] || [ ! -d "$FRAMEWORK_RES" ]; then
    echo ""
    echo "  ❌ FATAL: cannot locate framework Resources dir under:"
    echo "     $FRAMEWORK/Versions"
    echo "     Cannot install default.metallib — DO NOT SHIP THIS BUILD."
    exit 1
  fi
  if "$SCRIPT_DIR/build-ggml-metallib.sh" "$FRAMEWORK_RES/default.metallib"; then
    echo "  default.metallib installed: $FRAMEWORK_RES/default.metallib"
  else
    echo ""
    echo "  ╔══════════════════════════════════════════════════════════════════╗"
    echo "  ║  ❌ FATAL: Metal shader compilation FAILED                        ║"
    echo "  ║                                                                  ║"
    echo "  ║  v0.2.2 shipped with model loading broken on macOS because this ║"
    echo "  ║  file was missing — do not ship without it.                     ║"
    echo "  ║                                                                  ║"
    echo "  ║  Ensure the Metal toolchain is installed:                        ║"
    echo "  ║    xcodebuild -downloadComponent MetalToolchain                  ║"
    echo "  ╚══════════════════════════════════════════════════════════════════╝"
    exit 1
  fi
fi

# The bundled helpers (scripts/build.sh bundles them after the compile).
# Without them MoltNet, voice input and OCR don't work: macOS has no system
# fallback for tor. Never ship an app that lacks one.
for h in tor/tor whisper/whisper-cli ocr/tesseract; do
  if [ ! -x "$APP_PATH/Contents/Resources/$h" ]; then
    echo ""
    echo "  ❌ FATAL: $APP_PATH/Contents/Resources/$h is missing."
    echo "     Build with ./scripts/build.sh, which bundles the helpers, or run"
    echo "     scripts/bundle-tor.sh, bundle-whisper.sh and bundle-tesseract.sh"
    echo "     with --app \"$APP_PATH\". DO NOT SHIP THIS BUILD."
    exit 1
  fi
done

# MoltNet's font set (scripts/build.sh bundles it): without it MoltNet
# windows would draw with macOS's own fonts. Every file must match its pin.
if ! "$SCRIPT_DIR/bundle-fonts.sh" --verify "$APP_PATH/Contents/Resources"; then
  echo ""
  echo "  ❌ FATAL: $APP_PATH/Contents/Resources/molt_fonts is missing or"
  echo "     doesn't match tools/fonts/moltnet_fonts.json. Run"
  echo "     scripts/bundle-fonts.sh --app \"$APP_PATH\". DO NOT SHIP THIS BUILD."
  exit 1
fi

# The speech helper and the voice, bundled by default (scripts/build.sh;
# MOLT_BUNDLE_SPEECH=0 or MOLT_BUNDLE_VOICE=0 leaves one out): present, and
# their models matching their pins.
speech_parts=""
[ "${MOLT_BUNDLE_SPEECH:-1}" = "1" ] && speech_parts="speech"
[ "${MOLT_BUNDLE_VOICE:-1}" = "1" ] && speech_parts="${speech_parts:+$speech_parts,}voice"
if [ -n "$speech_parts" ] &&
   ! "$SCRIPT_DIR/bundle-speech.sh" --verify "$APP_PATH/Contents/Resources" --parts "$speech_parts"; then
  echo ""
  echo "  ❌ FATAL: $APP_PATH/Contents/Resources/{$speech_parts} is missing or its"
  echo "     models don't match their pins. Run"
  echo "     scripts/bundle-speech.sh --app \"$APP_PATH\" --parts $speech_parts."
  echo "     DO NOT SHIP THIS BUILD."
  exit 1
fi

# The Mach-O files of the helpers bundled in Resources/ (tor, tesseract,
# whisper, the speech helper, the voice), NUL-separated.
resource_helpers() {
  local d f
  for d in tor ocr whisper speech voice; do
    [ -d "$APP_PATH/Contents/Resources/$d" ] || continue
    while IFS= read -r -d '' f; do
      if file -b "$f" | grep -q "Mach-O"; then printf '%s\0' "$f"; fi
    done < <(find "$APP_PATH/Contents/Resources/$d" -type f -print0)
  done
}

# ---- Step 4: Code Sign ----
STEP=$((STEP + 1))
echo ""
if [ -n "$SIGN_IDENTITY" ]; then
  echo "[$STEP/$STEPS_TOTAL] Code signing..."

  # --- Inside-out code signing with per-process-type entitlements ---
  # CRITICAL: the Renderer/GPU helpers MUST be signed with allow-jit
  # (helper-renderer/gpu-entitlements.plist) or V8 cannot reserve its JIT
  # CodeRange under the hardened runtime -> every renderer is KILLED on launch
  # ("V8 process OOM (Failed to reserve virtual memory for CodeRange)"),
  # surfacing as "Can't open this page / Error code 5" on every URL and a blank
  # AI-chat/WebUI. Two prior bugs caused this: (a) the helper glob below pointed
  # at Contents/Frameworks/ but the helpers live INSIDE the framework
  # (Framework.framework/Versions/X/Helpers/), so it matched nothing; (b) the
  # final `codesign --deep` on the app re-signed the nested helpers with the
  # OUTER (empty) entitlements, stripping allow-jit. Fix: locate the real
  # helpers, sign each with its entitlements, and NEVER --deep the outer app.
  ENT_DIR="$SCRIPT_DIR/../chromium/src/chrome/app"

  # 1. Base pass: --deep sign EVERYTHING (all nested Mach-O — dylibs AND the
  # BARE Helper executables that sit directly in Helpers/ and are NOT .app
  # bundles: chrome_crashpad_handler, app_mode_loader, web_app_shortcut_copier).
  # Signing only *.dylib here missed those bare executables -> notarization
  # Invalid ("not signed / no hardened runtime / no secure timestamp"). The
  # per-helper entitlement re-sign in step 3 overwrites the .app helpers
  # (restoring allow-jit), and the framework + app are resealed WITHOUT --deep in
  # steps 4-5 so those entitlements survive.
  codesign --force --deep --sign "$SIGN_IDENTITY" --options runtime --timestamp "$APP_PATH"

  # 2. Bundled third-party binaries in Resources/ (tor, tesseract/OCR, whisper,
  # molt-speech, molt-voice).
  # codesign --deep treats Resources/ as DATA and skips them; sign each Mach-O
  # explicitly (before the app seal), same Developer ID/team, hardened
  # runtime. Any failure stops the release: an unsigned helper fails
  # notarization, or ships and can't run (CLAUDE.md "Packaging gotchas").
  while IFS= read -r -d '' f; do
    codesign --force --sign "$SIGN_IDENTITY" --options runtime --timestamp "$f"
  done < <(resource_helpers)

  # 2b. GPU/GL dylibs inside the framework's Libraries/ (libEGL.dylib,
  # libGLESv2.dylib, libvk_swiftshader.dylib). The linker emits these ad-hoc
  # (adhoc, linker-signed, TeamIdentifier not set) and codesign --deep does
  # NOT descend into a framework version's Libraries/ dir, so they ship
  # ad-hoc -> notarization Invalid ("not signed with a valid Developer ID
  # certificate / signature does not include a secure timestamp"). Sign each
  # explicitly with Developer ID + hardened runtime + timestamp, BEFORE the
  # framework is resealed in step 4. (v0.2.3 hit this.)
  FRAMEWORK_DIR="$APP_PATH/Contents/Frameworks/MoltBrowser Framework.framework"
  if [ -d "$FRAMEWORK_DIR" ]; then
    find "$FRAMEWORK_DIR/Versions" -type f -name "*.dylib" -path "*/Libraries/*" \
      | while read -r f; do
      codesign --force --sign "$SIGN_IDENTITY" --options runtime --timestamp "$f"
    done
  fi

  # 3. Helper apps (nested in the framework) — each with its process-type
  # entitlements. Renderer/GPU -> allow-jit; Plugin/base/Alerts -> plugin
  # entitlements (allow-unsigned-executable-memory + disable-library-validation).
  REN_HELPER=$(find "$APP_PATH/Contents/Frameworks" -type d -name "*Helper (Renderer).app" 2>/dev/null | head -1)
  if [ -n "$REN_HELPER" ]; then
    HELPERS_DIR=$(dirname "$REN_HELPER")
    for helper in "$HELPERS_DIR/"*.app; do
      [ -d "$helper" ] || continue
      case "$(basename "$helper")" in
        *"Renderer).app") ENT="$ENT_DIR/helper-renderer-entitlements.plist" ;;
        *"GPU).app")      ENT="$ENT_DIR/helper-gpu-entitlements.plist" ;;
        *)              ENT="$ENT_DIR/helper-plugin-entitlements.plist" ;;
      esac
      # Chromium 156 has no plugin-helper entitlements: then hardened
      # runtime and no entitlements, as Chromium's own signing does.
      if [ -f "$ENT" ]; then
        codesign --force --sign "$SIGN_IDENTITY" --options runtime --timestamp \
          --entitlements "$ENT" "$helper"
      else
        codesign --force --sign "$SIGN_IDENTITY" --options runtime --timestamp "$helper"
      fi
    done
  fi

  # 4. Framework — re-seal (no --deep, so helper entitlements survive).
  FRAMEWORK="$APP_PATH/Contents/Frameworks/MoltBrowser Framework.framework"
  [ -d "$FRAMEWORK" ] && codesign --force --sign "$SIGN_IDENTITY" --options runtime --timestamp "$FRAMEWORK/Versions/Current"

  # 5. Outer app — app entitlements, NO --deep (must not re-sign the helpers).
  codesign --force --sign "$SIGN_IDENTITY" --options runtime --timestamp \
    --entitlements "$ENT_DIR/app-entitlements.plist" "$APP_PATH"
  codesign --verify --deep --strict "$APP_PATH"
  # --deep doesn't look into Resources/: check each helper there itself.
  while IFS= read -r -d '' f; do
    codesign --verify --strict "$f"
    # Read it whole first: with pipefail, grep -q exiting at its match can
    # leave codesign writing into a closed pipe and fail the check.
    cd_info="$(codesign -dv "$f" 2>&1)"
    if ! grep -Eq '^CodeDirectory .*flags=0x[0-9a-f]+\([^)]*runtime' <<< "$cd_info"; then
      echo "  ❌ FATAL: $f is not signed with the hardened runtime"
      exit 1
    fi
  done < <(resource_helpers)
  echo "  Code signing complete and verified"
else
  echo "[$STEP/$STEPS_TOTAL] Skipping code signing (no --identity)"
fi

# ---- Step 5: Package DMG ----
STEP=$((STEP + 1))
echo ""
echo "[$STEP/$STEPS_TOTAL] Creating DMG..."
mkdir -p "$REPO_DIR/dist"
rm -f "$DMG_PATH"

if command -v create-dmg &> /dev/null; then
  create-dmg \
    --volname "MoltBrowser" \
    --volicon "$APP_PATH/Contents/Resources/app.icns" \
    --window-pos 200 120 --window-size 600 400 \
    --icon-size 100 --icon "MoltBrowser.app" 175 190 \
    --app-drop-link 425 190 \
    --hide-extension "MoltBrowser.app" \
    --no-internet-enable \
    "$DMG_PATH" "$APP_PATH" || true
else
  STAGING=$(mktemp -d)
  cp -R "$APP_PATH" "$STAGING/"
  ln -s /Applications "$STAGING/Applications"
  hdiutil create -volname "MoltBrowser" -srcfolder "$STAGING" -ov -format UDZO "$DMG_PATH"
  rm -rf "$STAGING"
fi

# Sign DMG if identity provided
[ -n "$SIGN_IDENTITY" ] && codesign --force --sign "$SIGN_IDENTITY" --timestamp "$DMG_PATH"

DMG_SIZE=$(du -sh "$DMG_PATH" | cut -f1)
echo "  DMG created: $DMG_PATH ($DMG_SIZE)"

# ---- Step 6: Notarize ----
STEP=$((STEP + 1))
echo ""
if [ "$DO_NOTARIZE" = true ] && [ -n "$SIGN_IDENTITY" ]; then
  echo "[$STEP/$STEPS_TOTAL] Notarizing..."
  if [ -n "$TEAM_ID" ]; then
    xcrun notarytool submit "$DMG_PATH" --keychain-profile "AC_PASSWORD" --wait
    xcrun stapler staple "$DMG_PATH"
    echo "  Notarized and stapled"
  else
    echo "  WARNING: --team-id required for notarization, skipping"
  fi
else
  echo "[$STEP/$STEPS_TOTAL] Skipping notarization"
fi

# ---- Step 7: Upload to GitHub Releases ----
STEP=$((STEP + 1))
echo ""
if [ "$DO_UPLOAD" = true ]; then
  echo "[$STEP/$STEPS_TOTAL] Uploading to GitHub Releases..."
  if command -v gh &> /dev/null; then
    cd "$REPO_DIR"

    # The SBOM (after signing and stapling: it hashes what ships) and the
    # checksums for what we publish (one file per platform; see
    # scripts/release-sbom.sh, scripts/release-checksums.sh).
    SBOM_PATH="$(bash "$SCRIPT_DIR/release-sbom.sh" --platform macos \
      --arch "$MAC_ARCH" --version "$VERSION" --payload "$APP_PATH" "$DMG_PATH")"
    SUMS_PATH="$REPO_DIR/dist/SHA256SUMS-macos-$MAC_ARCH"
    bash "$SCRIPT_DIR/release-checksums.sh" "$SUMS_PATH" "$DMG_PATH" "$SBOM_PATH"
    # What this build produced, from what, on which machine; signed offline
    # with the manifest (docs/SIGNED_UPDATES.md, "Build provenance").
    PROV_PATH="$(bash "$SCRIPT_DIR/release-provenance.sh" --platform macos \
      --arch "$MAC_ARCH" --version "$VERSION" --payload "$APP_PATH" \
      "${GN_OUT_ARGS[@]}" --out-dir "$REPO_DIR/dist" \
      "$DMG_PATH" "$SBOM_PATH" "$SUMS_PATH")"

    # The release is created as a DRAFT (scripts/release-draft.sh) from the
    # already-pushed tag v${VERSION} and stays a draft until the signed
    # manifest is attached. An existing release just gets the new assets.
    NOTES_FILE="$(mktemp)"
    cat > "$NOTES_FILE" <<RELEASE_EOF
# MoltBrowser v${VERSION}

AI-native privacy browser with on-device LLM inference.

## Highlights
- 🤖 Local AI chat powered by llama.cpp + Metal GPU acceleration
- 🔒 MoltShield ad/tracker blocking built-in
- 📄 Page-aware context (summarize, explain, extract, translate)
- 📦 Multi-model support with one-click download (Llama, Mistral, Phi, Qwen)
- ⌨️ Keyboard shortcuts for all AI actions
- 💬 Chat history, export/import, conversation search
- 🧩 Chrome extension compatibility

## System Requirements
- macOS 13 (Ventura) or later (Chromium 156 no longer runs on macOS 12)
- $([ "$UNIVERSAL" = true ] && echo "Apple Silicon or Intel Mac (universal binary)" || echo "Apple Silicon Mac (arm64)")
- 8 GB RAM minimum (16 GB recommended for larger models)
- 4-8 GB free disk space for model files

## Install
1. Download the DMG below
2. Open it and drag MoltBrowser to Applications
3. Launch MoltBrowser — the first-run wizard will guide you through model setup

## Downloads
- **macOS**: \`${DMG_NAME}.dmg\` ($(du -sh "$DMG_PATH" 2>/dev/null | cut -f1 || echo "N/A"))
- Checksums: \`$(basename "$SUMS_PATH")\`
- SBOM (SPDX 2.3): \`$(basename "$SBOM_PATH")\`
- Build provenance (signed): \`molt-build-provenance.intoto.jsonl\`
RELEASE_EOF
    bash "$SCRIPT_DIR/release-draft.sh" "v${VERSION}" --notes-file "$NOTES_FILE"
    rm -f "$NOTES_FILE"
    gh release upload "v${VERSION}" "$DMG_PATH" "$SBOM_PATH" "$SUMS_PATH" "$PROV_PATH" --clobber

    echo "  DRAFT release: https://github.com/OneManNoCode/MoltBrowser/releases/tag/v${VERSION}"
    echo "  It stays a draft until molt-release-manifest.json + .sig and"
    echo "  molt-build-provenance.intoto.jsonl, signed OFFLINE with"
    echo "  tools/release_signing/molt_release_sign.py over ALL platform assets,"
    echo "  are attached. Then: gh release edit v${VERSION} --draft=false"
  else
    echo "  ERROR: gh CLI not found. Install with: brew install gh"
  fi
else
  echo "[$STEP/$STEPS_TOTAL] Skipping upload"
fi

# ---- Step 8: Generate landing page assets ----
STEP=$((STEP + 1))
echo ""
echo "[$STEP/$STEPS_TOTAL] Generating landing page download metadata..."
DOWNLOADS_JSON="$REPO_DIR/website/downloads.json"
mkdir -p "$(dirname "$DOWNLOADS_JSON")"
DMG_SIZE_BYTES=$(stat -f%z "$DMG_PATH" 2>/dev/null || echo "0")
cat > "$DOWNLOADS_JSON" << DLJSON
{
  "version": "$VERSION",
  "build": "$BUILD_NUM",
  "date": "$(date -u +%Y-%m-%dT%H:%M:%SZ)",
  "platforms": {
    "macos": {
      "universal": $UNIVERSAL,
      "dmg": {
        "filename": "${DMG_NAME}.dmg",
        "url": "https://github.com/OneManNoCode/MoltBrowser/releases/download/v${VERSION}/${DMG_NAME}.dmg",
        "size_bytes": $DMG_SIZE_BYTES
      },
      "min_os": "13.0",
      "architectures": $([ "$UNIVERSAL" = true ] && echo '["arm64", "x86_64"]' || echo '["arm64"]')
    }
  }
}
DLJSON
echo "  Download metadata: $DOWNLOADS_JSON"

# ---- Summary ----
echo ""
echo "╔══════════════════════════════════════════════╗"
echo "║    Release Complete!                         ║"
echo "╠══════════════════════════════════════════════╣"
echo "║  Version:    $VERSION (build $BUILD_NUM)"
echo "║  DMG:        $DMG_PATH"
echo "║  Size:       $DMG_SIZE"
echo "║  Universal:  $UNIVERSAL"
echo "║  Signed:     $([ -n "$SIGN_IDENTITY" ] && echo "Yes" || echo "No")"
echo "║  Notarized:  $([ "$DO_NOTARIZE" = true ] && echo "Yes" || echo "No")"
echo "║  Uploaded:   $([ "$DO_UPLOAD" = true ] && echo "Yes" || echo "No")"
echo "╚══════════════════════════════════════════════╝"
echo ""
if [ -z "$SIGN_IDENTITY" ]; then
  echo "⚠️  This release is UNSIGNED. For public GA release, run:"
  echo ""
  echo "  $0 --version $VERSION --build $BUILD_NUM \\"
  echo "    --identity \"Developer ID Application: GenEye AI Labs Inc (TEAM_ID)\" \\"
  echo "    --team-id TEAM_ID --notarize --upload --universal"
  echo ""
fi
