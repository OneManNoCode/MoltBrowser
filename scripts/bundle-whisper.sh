#!/bin/bash
# MoltBrowser Whisper Bundler
# Copyright 2026 GenEye AI Labs Inc.
#
# Builds (or downloads, depending on path availability) whisper.cpp
# and places the `whisper-cli` binary + ggml-tiny.en.bin model file
# inside MoltBrowser.app/Contents/Resources/whisper/. After this
# runs, /tor and /transcribeAudio both work fully offline.
#
# Strategy:
#   1. Check if a system whisper.cpp is already installed and just
#      copy its binary + a tiny model from a cache.
#   2. Otherwise clone whisper.cpp at a pinned tag, build, copy.
#
# Cache: <repo>/.molt-whisper-cache/ (gitignored)
# Bundle layout:
#   MoltBrowser.app/Contents/Resources/whisper/whisper-cli
#   MoltBrowser.app/Contents/Resources/whisper/ggml-tiny.en.bin
#   MoltBrowser.app/Contents/Resources/whisper/lib/*.dylib (only if the build
#     picked up a non-system library; normally absent)
#
# Usage:
#   ./scripts/bundle-whisper.sh
#   ./scripts/bundle-whisper.sh --app /path/to/MoltBrowser.app
#   ./scripts/bundle-whisper.sh --whisper-tag v1.7.5

set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(dirname "$SCRIPT_DIR")"
CHROMIUM_SRC="$ROOT_DIR/chromium/src"
CACHE_DIR="$ROOT_DIR/.molt-whisper-cache"
WHISPER_TAG="v1.7.5"
APP_PATH=""

# shellcheck disable=SC1091
source "$SCRIPT_DIR/lib-bundle-verify.sh"

# Pinned commit SHA that the whisper.cpp tag should resolve to. Git
# tags are mutable on the server side — a compromised github.com could
# repoint v1.7.5 to a malicious commit. The commit SHA is content-
# addressed (changing any byte changes the SHA), so verifying we got
# the expected commit forecloses that attack. A mismatch is fatal; so is
# a tag with no pinned commit (see lib-bundle-verify.sh for the dev-only
# override).
#
# v1.7.5 resolves to this commit (git ls-remote of the tag, 2026-10-14).
EXPECTED_COMMIT_WHISPER_V1_7_5="51c6961c7b64b406833f4b6a4a20e67142f69225"

# Pinned SHA256 of ggml-tiny.en.bin from the official HuggingFace repo.
# PLACEHOLDER: huggingface.co was unreachable when the pins were set, so
# this is empty and bundling FAILS CLOSED until it is filled in. To fill:
# download MODEL_URL (below) on a trusted machine, check its SHA-1 equals
# c78c86eb1a8faa21b369bcd33207cc90d64ae9df (the value whisper.cpp
# publishes in models/README.md) and that its SHA-256 matches the LFS
# "SHA256" shown on the file's huggingface.co page, then paste the SHA-256.
EXPECTED_SHA256_WHISPER_TINY_EN=""
# whisper.cpp's own SHA-1 for ggml-tiny.en.bin (models/README.md at the
# pinned commit). Checked as well as the SHA-256 pin; while that pin is
# empty, the script prints the SHA-256 of a download that matches this,
# so it can be pinned, and still stops.
EXPECTED_SHA1_WHISPER_TINY_EN="c78c86eb1a8faa21b369bcd33207cc90d64ae9df"

while [[ $# -gt 0 ]]; do
  case $1 in
    --app) APP_PATH="$2"; shift 2 ;;
    --whisper-tag) WHISPER_TAG="$2"; shift 2 ;;
    --help|-h)
      echo "Usage: $0 [OPTIONS]"
      echo ""
      echo "Options:"
      echo "  --app PATH            Path to MoltBrowser.app bundle"
      echo "  --whisper-tag TAG     whisper.cpp git tag (default: $WHISPER_TAG)"
      exit 0
      ;;
    *) echo "Unknown arg: $1"; exit 1 ;;
  esac
done

# Resolve .app path.
if [[ -z "$APP_PATH" ]]; then
  for cand in \
    "$CHROMIUM_SRC/out/MoltBrowser/MoltBrowser.app" \
    "$CHROMIUM_SRC/out/Release/MoltBrowser.app" \
    "$ROOT_DIR/dist/MoltBrowser.app"; do
    if [[ -d "$cand" ]]; then APP_PATH="$cand"; break; fi
  done
fi
if [[ -z "$APP_PATH" || ! -d "$APP_PATH" ]]; then
  echo "[bundle-whisper] No MoltBrowser.app found. Build first or pass --app."
  exit 1
fi

DEST="$APP_PATH/Contents/Resources/whisper"
mkdir -p "$DEST"
mkdir -p "$CACHE_DIR"

# Pre-flight: we need git + cmake + curl (+ python3) on PATH. build.sh calls into
# this script silently from the macOS post-build step; a missing dep
# used to show up as a confusing cmake-not-found halfway through the
# clone. Catch it up-front with a clear message. Code-review LOW #17.
_missing=""
for tool in git cmake curl python3; do
  command -v "$tool" >/dev/null 2>&1 || _missing="$_missing $tool"
done
if [[ -n "$_missing" ]]; then
  echo "[bundle-whisper] FATAL: missing required tools:$_missing"
  echo "[bundle-whisper] On macOS:  brew install$_missing"
  echo "[bundle-whisper] On Linux:  apt-get install$_missing"
  echo "[bundle-whisper] (Build will continue without bundled whisper;"
  echo "[bundle-whisper] /transcribeAudio will fall back to system whisper-cli"
  echo "[bundle-whisper] if any. Re-run scripts/bundle-whisper.sh after install.)"
  exit 1
fi

# Build whisper.cpp at a pinned tag (idempotent — skips if already done).
SRC_DIR="$CACHE_DIR/whisper.cpp-$WHISPER_TAG"
if [[ ! -d "$SRC_DIR" ]]; then
  echo "[bundle-whisper] Cloning whisper.cpp $WHISPER_TAG"
  git clone --depth 1 --branch "$WHISPER_TAG" \
    https://github.com/ggerganov/whisper.cpp "$SRC_DIR"
fi
# Verify the cloned commit matches the pinned SHA. Git tags are
# mutable; commit SHAs are not.
ACTUAL_COMMIT="$(git -C "$SRC_DIR" rev-parse HEAD 2>/dev/null || echo unknown)"
EXPECTED_COMMIT=""
if [[ "$WHISPER_TAG" == "v1.7.5" ]]; then
  EXPECTED_COMMIT="$EXPECTED_COMMIT_WHISPER_V1_7_5"
fi
if [[ -n "$EXPECTED_COMMIT" ]]; then
  if [[ "$ACTUAL_COMMIT" != "$EXPECTED_COMMIT" ]]; then
    echo "[bundle-whisper] FATAL: whisper.cpp commit mismatch"
    echo "[bundle-whisper]   expected $EXPECTED_COMMIT"
    echo "[bundle-whisper]   actual   $ACTUAL_COMMIT"
    echo "[bundle-whisper] either the upstream tag was repointed or the"
    echo "[bundle-whisper] pinned SHA needs updating (verify in a trusted"
    echo "[bundle-whisper] checkout, then paste the new value at the top"
    echo "[bundle-whisper] of $0)."
    exit 1
  fi
  echo "[bundle-whisper] OK: whisper.cpp commit $ACTUAL_COMMIT"
else
  echo "[bundle-whisper] no pinned commit SHA for $WHISPER_TAG (actual = $ACTUAL_COMMIT)"
  if unpinned_allowed; then
    echo "[bundle-whisper] WARNING: building it UNVERIFIED because"
    echo "[bundle-whisper]          MOLT_ALLOW_UNPINNED_DOWNLOADS=1. Dev builds only."
  else
    echo "[bundle-whisper] FATAL: refusing an unpinned whisper.cpp tag. Verify the"
    echo "[bundle-whisper]        commit in a trusted checkout and pin it at the top"
    echo "[bundle-whisper]        of $0 (dev-only override: MOLT_ALLOW_UNPINNED_DOWNLOADS=1)."
    exit 1
  fi
fi

# Use whisper.cpp's CMake build. -DGGML_METAL=1 lets it use Apple
# Silicon's GPU; falls back to CPU on Intel macs.
BUILD_DIR="$SRC_DIR/build"
BIN="$BUILD_DIR/bin/whisper-cli"
if [[ ! -x "$BIN" ]]; then
  echo "[bundle-whisper] Building whisper.cpp (this takes ~2 min)"
  mac_flags=()
  # The oldest macOS the speech helpers and Chromium run on (without it the
  # binary asks for the build machine's macOS), and every Apple silicon
  # CPU: GGML_NATIVE tunes for the build machine's chip, whose features
  # (int8 matrix multiply on M2 and later) an M1 lacks.
  [[ "$(uname)" == "Darwin" ]] &&
    mac_flags=(-DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0
               -DGGML_NATIVE=OFF)
  cmake -B "$BUILD_DIR" -S "$SRC_DIR" -DBUILD_SHARED_LIBS=OFF \
        -DGGML_METAL=1 -DCMAKE_BUILD_TYPE=Release ${mac_flags[@]+"${mac_flags[@]}"} >/dev/null
  cmake --build "$BUILD_DIR" --target whisper-cli -j 8 >/dev/null
fi
if [[ ! -x "$BIN" ]]; then
  echo "[bundle-whisper] Build did not produce whisper-cli at $BIN"
  exit 1
fi

# Download the tiny.en model (~40 MB) — best size/quality tradeoff
# for "press mic, speak a sentence" UX. Cached, verified, idempotent.
MODEL_CACHE="$CACHE_DIR/ggml-tiny.en.bin"
MODEL_URL="https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-tiny.en.bin"
sha1_of() {
  if command -v shasum >/dev/null 2>&1; then shasum -a 1 "$1" | awk '{print $1}'
  else sha1sum "$1" | awk '{print $1}'; fi
}
if [[ -z "$EXPECTED_SHA256_WHISPER_TINY_EN" ]]; then
  # Help pin it: fetch, check whisper.cpp's SHA-1, print the SHA-256.
  tmp_model="$CACHE_DIR/ggml-tiny.en.bin.unpinned"
  if curl -fL --retry 2 -o "$tmp_model" "$MODEL_URL" &&
     [[ "$(sha1_of "$tmp_model")" == "$EXPECTED_SHA1_WHISPER_TINY_EN" ]]; then
    echo "[bundle-whisper] the download matches whisper.cpp's SHA-1; its SHA-256 to pin:"
    echo "[bundle-whisper]   $(sha256_of "$tmp_model")"
  else
    echo "[bundle-whisper] the download does NOT match whisper.cpp's SHA-1"
  fi
  rm -f "$tmp_model"
fi
if ! verify_or_redownload "$MODEL_CACHE" \
        "$EXPECTED_SHA256_WHISPER_TINY_EN" "$MODEL_URL"; then
  echo "[bundle-whisper] FATAL: model verification failed"
  exit 1
fi

if [[ "$(sha1_of "$MODEL_CACHE")" != "$EXPECTED_SHA1_WHISPER_TINY_EN" ]]; then
  echo "[bundle-whisper] FATAL: the model does not match whisper.cpp's SHA-1"
  exit 1
fi

# Install. Strip extended attrs so the bundled binary launches
# without the macOS "downloaded from internet" prompt the first time.
rm -rf "${DEST:?}/lib" "${DEST:?}/.bundle-provenance.json"
install -m 755 "$BIN" "$DEST/whisper-cli"
# whisper-cli is linked statically against the OS's Metal and Accelerate,
# so it should load only OS libraries. Make sure: the helper sandbox maps
# code only from Resources/whisper/ and the OS. This bundles anything else
# the build picked up (say a Homebrew libomp) into lib/, rewritten to load
# from there, drops the build tree's LC_RPATHs, and fails if anything still
# loads from outside the bundle.
if [[ "$(uname)" == "Darwin" ]] &&
   ! python3 "$SCRIPT_DIR/macho_bundle_deps.py" "$DEST/whisper-cli" \
        --lib-dir "$DEST/lib" --origin "$BIN" \
        --provenance "$DEST/.bundle-provenance.json"; then
  rm -rf "${DEST:?}/whisper-cli" "${DEST:?}/lib" "${DEST:?}/.bundle-provenance.json"
  echo "[bundle-whisper] FATAL: could not make the bundled whisper-cli"
  echo "[bundle-whisper] self-contained (see above); not bundling it."
  exit 1
fi
install -m 644 "$MODEL_CACHE" "$DEST/ggml-tiny.en.bin"
xattr -dr com.apple.quarantine "$DEST" 2>/dev/null || true

# Record the version we bundled.
echo "$WHISPER_TAG" > "$DEST/.version"

echo "[bundle-whisper] Bundled whisper.cpp $WHISPER_TAG into $DEST"
echo "[bundle-whisper]   binary: $(file "$DEST/whisper-cli" | head -1)"
echo "[bundle-whisper]   model:  $(du -h "$DEST/ggml-tiny.en.bin" | cut -f1)"
