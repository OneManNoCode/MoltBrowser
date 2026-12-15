#!/bin/bash
# MoltBrowser — publish an automatic Mac release on GitHub.
# Copyright 2026 GenEye AI Labs Inc. Licensed under GPLv3.
#
# Runs last in .github/workflows/mac-release-pipeline.yml, on Linux, with
# the notarized DMG from tools/ci/molt_mac_package.sh. It writes the release
# manifest, signs it with the update signing key (the UPDATE_SIGNING_KEY
# Actions secret: the raw Ed25519 seed, base64), checks the signature with
# the public keys this commit's browser trusts (update_signing_keys.cc),
# then creates the release v<VERSION> at COMMIT as a draft, attaches the
# DMG, the manifest and its signature, and only then publishes it as the
# latest release: browsers never see a release without its signature.
#
# Usage: tools/ci/molt_mac_publish.sh ASSETS_DIR VERSION COMMIT
# Environment: UPDATE_SIGNING_KEY, GH_TOKEN, GITHUB_REPOSITORY.

set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
DIR="${1:?assets dir}"
VERSION="${2:?version}"
COMMIT="${3:?commit}"
TAG="v$VERSION"
DMG_NAME="MoltBrowser-macOS-arm64.dmg"
SIGNER="$ROOT/tools/release_signing/molt_release_sign.py"

[[ "$VERSION" =~ ^[0-9]+(\.[0-9]+){3}$ ]] || { echo "bad version $VERSION"; exit 2; }
[[ "$COMMIT" =~ ^[0-9a-f]{40}$ ]] || { echo "bad commit"; exit 2; }
[ -f "$DIR/$DMG_NAME" ] || { echo "no $DMG_NAME in $DIR"; exit 1; }
[ -n "${UPDATE_SIGNING_KEY:-}" ] || { echo "UPDATE_SIGNING_KEY is not set"; exit 1; }

python3 -m venv "$RUNNER_TEMP/sign-venv"
"$RUNNER_TEMP/sign-venv/bin/pip" install -q 'cryptography>=42'
PY="$RUNNER_TEMP/sign-venv/bin/python"

cd "$DIR"
"$PY" -I "$SIGNER" manifest --tag "$TAG" "$DMG_NAME"
"$PY" -I "$SIGNER" sign --key env:UPDATE_SIGNING_KEY --no-provenance --yes
# With this commit's trusted keys, not the key just used.
"$PY" -I "$SIGNER" verify --require-all "$DMG_NAME"
cat molt-release-manifest.json

if gh release view "$TAG" --repo "$GITHUB_REPOSITORY" >/dev/null 2>&1; then
  echo "$TAG already exists"; exit 1
fi
NOTES="$RUNNER_TEMP/notes.md"
cat > "$NOTES" <<NOTES_EOF
MoltBrowser $VERSION for Apple Silicon Macs, built automatically from
commit $COMMIT, signed with the Developer ID of GenEye AI Labs Inc.,
notarized by Apple, and signed for the in-app updater.

Installed browsers update by themselves (Settings > About > Check for
updates installs it at once). New install: open the DMG and drag
MoltBrowser to Applications. Needs macOS 13 or later.
NOTES_EOF
gh release create "$TAG" --repo "$GITHUB_REPOSITORY" --target "$COMMIT" \
  --title "MoltBrowser $VERSION" --notes-file "$NOTES" --draft
gh release upload "$TAG" --repo "$GITHUB_REPOSITORY" \
  "$DMG_NAME" molt-release-manifest.json molt-release-manifest.json.sig
gh release edit "$TAG" --repo "$GITHUB_REPOSITORY" --draft=false --latest
echo "Published $TAG"
gh api "repos/$GITHUB_REPOSITORY/releases/latest" -q '.tag_name'
