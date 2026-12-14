#!/bin/bash
# MoltBrowser: the SHA-256 of a Tor Expert Bundle, from Tor's signed list.
# Copyright 2026 GenEye AI Labs Inc. Licensed under GPLv3.
#
# Each Tor Browser release publishes sha256sums-signed-build.txt and an
# OpenPGP signature over it, made by the Tor Browser Developers' signing
# key. This script fetches both, fetches that key, checks that the key is
# the one pinned below (by its primary fingerprint) and that the signature
# is good, then prints the digest the list gives for the expert bundle.
# The automatic release workflow passes it to scripts/bundle-tor.sh
# (MOLT_TOR_SIGNED_SHA256), which then checks the download against it.
#
# Usage: tools/ci/molt_tor_signed_sha256.sh VERSION ARCH   (ARCH: aarch64)
# Prints the digest on stdout; everything else goes to stderr.

set -euo pipefail

# Tor Browser Developers (signing key) <torbrowser@torproject.org>
# https://support.torproject.org/tbb/how-to-verify-signature/
TOR_BROWSER_KEY_FPR="EF6E286DDA85EA2A4BA7DE684E2C6E8793298290"

VERSION="${1:?version}"
ARCH="${2:?arch}"
[[ "$VERSION" =~ ^[0-9]+(\.[0-9]+)+$ ]] || { echo "bad version" >&2; exit 2; }
[[ "$ARCH" =~ ^(aarch64|x86_64)$ ]] || { echo "bad arch" >&2; exit 2; }

WORK="$(mktemp -d)"
trap 'rm -rf "${WORK:?}"' EXIT
export GNUPGHOME="$WORK/gnupg"
mkdir -m 700 "$GNUPGHOME"

BASE="https://archive.torproject.org/tor-package-archive/torbrowser/$VERSION"
curl -fsSL --retry 4 -o "$WORK/sums.txt" "$BASE/sha256sums-signed-build.txt"
curl -fsSL --retry 4 -o "$WORK/sums.txt.asc" "$BASE/sha256sums-signed-build.txt.asc"

# The key, by Web Key Directory or from keys.openpgp.org; which source
# served it doesn't matter, its fingerprint is checked.
gpg --batch --quiet --auto-key-locate clear,nodefault,wkd \
    --locate-keys torbrowser@torproject.org >&2 2>/dev/null ||
  gpg --batch --quiet --keyserver hkps://keys.openpgp.org \
    --recv-keys "$TOR_BROWSER_KEY_FPR" >&2

# VALIDSIG <signing subkey fpr> ... <primary key fpr>
status="$(gpg --batch --status-fd 1 --verify "$WORK/sums.txt.asc" "$WORK/sums.txt" 2>/dev/null || true)"
primary="$(awk '$2 == "VALIDSIG" {print $NF}' <<< "$status" | head -1)"
if [ "$primary" != "$TOR_BROWSER_KEY_FPR" ]; then
  echo "Tor's checksum list is not signed by the pinned Tor Browser key" >&2
  echo "$status" >&2
  exit 1
fi
if grep -q '^\[GNUPG:\] BADSIG' <<< "$status"; then
  echo "bad signature on Tor's checksum list" >&2
  exit 1
fi

name="tor-expert-bundle-macos-$ARCH-$VERSION.tar.gz"
digest="$(awk -v n="$name" '$2 == n || $2 == "*"n {print $1}' "$WORK/sums.txt")"
if ! [[ "$digest" =~ ^[0-9a-f]{64}$ ]]; then
  echo "$name is not in Tor's signed checksum list" >&2
  exit 1
fi
echo "Signed by $primary: $name $digest" >&2
echo "$digest"
