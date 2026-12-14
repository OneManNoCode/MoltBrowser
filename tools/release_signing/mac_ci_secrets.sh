#!/bin/bash
# MoltBrowser — store the secrets of the automatic Mac release workflow
# (docs/design/AUTO_RELEASE.md): Apple signing and notarization, and the
# update-signing key, created here and stored straight into GitHub.
# Copyright 2026 GenEye AI Labs Inc. Licensed under GPLv3.
#
# Run once, by the owner, on the Mac whose keychain holds
# "Developer ID Application: GenEye AI Labs Inc.", after downloading the
# App Store Connect API key (.p8). It asks for what it needs, never prints
# a secret, and writes them straight into the repository's Actions secrets
# with GitHub's own CLI (it installs it with Homebrew and signs you in
# through the browser if needed). Nothing is written to disk but a
# temporary .p12, which is deleted at the end.

set -euo pipefail

REPO="OneManNoCode/MoltBrowser"
IDENTITY="Developer ID Application: GenEye AI Labs Inc."

# Run as `curl ... | bash`, stdin is this script: everything interactive
# reads the terminal, and nothing else may read stdin.
exec 3</dev/tty || { echo "Run this in Terminal."; exit 1; }

security find-identity -v -p codesigning | grep -q "$IDENTITY" || {
  echo "This Mac's keychain has no \"$IDENTITY\" certificate."
  echo "Run this on the Mac that signs MoltBrowser releases."
  exit 1
}

command -v gh >/dev/null || { echo "Installing GitHub CLI..."; brew install gh </dev/null; }
gh auth status >/dev/null 2>&1 || gh auth login --web --git-protocol https <&3

echo
KEY_ID=""
while [ -z "$KEY_ID" ]; do read -r -u 3 -p "App Store Connect Key ID: " KEY_ID; KEY_ID="${KEY_ID//[[:space:]]/}"; done
ISSUER_ID=""
while [ -z "$ISSUER_ID" ]; do read -r -u 3 -p "App Store Connect Issuer ID: " ISSUER_ID; ISSUER_ID="${ISSUER_ID//[[:space:]]/}"; done
P8=""
while [ -z "$P8" ]; do read -r -u 3 -p "Path to the downloaded AuthKey_....p8 (drag the file here): " P8; done
P8="${P8//\\ / }"; P8="${P8%\"}"; P8="${P8#\"}"; P8="${P8% }"
[ -f "$P8" ] || { echo "No file at $P8"; exit 1; }


echo
echo "Exporting the Developer ID certificate with its private key."
echo "macOS will ask you to allow the export: enter your login password."
TMP="$(mktemp -d)"
trap 'rm -rf "${TMP:?}"' EXIT
PW="$(openssl rand -base64 24)"
# A keychain holding only the Developer ID identity, so nothing else is
# exported: copy the certificate's identity into it, then export that.
security create-keychain -p "$PW" "$TMP/one.keychain"
HASH="$(security find-identity -v -p codesigning | grep "$IDENTITY" | head -1 | awk '{print $2}')"
security export -k login.keychain-db -t identities -f pkcs12 -P "$PW" -o "$TMP/all.p12"
security import "$TMP/all.p12" -k "$TMP/one.keychain" -P "$PW" -T /usr/bin/codesign >/dev/null
security find-identity -v -p codesigning "$TMP/one.keychain" | grep -q "$HASH"
# Export the single matching identity from the temporary keychain.
security unlock-keychain -p "$PW" "$TMP/one.keychain"
for h in $(security find-identity "$TMP/one.keychain" | awk '/\)/{print $2}' | sort -u); do
  [ "$h" = "$HASH" ] || security delete-identity -Z "$h" "$TMP/one.keychain" >/dev/null
done
# Never upload anything but the Developer ID identity.
if [ "$(security find-identity "$TMP/one.keychain" | awk '/\)/{print $2}' | sort -u)" != "$HASH" ]; then
  echo "Could not isolate the Developer ID identity; nothing was uploaded."
  exit 1
fi
security export -k "$TMP/one.keychain" -t identities -f pkcs12 -P "$PW" -o "$TMP/dev-id.p12"
security delete-keychain "$TMP/one.keychain"

echo
echo "Storing secrets in $REPO..."
printf '%s' "$KEY_ID"    | gh secret set APPLE_API_KEY_ID    --repo "$REPO"
printf '%s' "$ISSUER_ID" | gh secret set APPLE_API_ISSUER_ID --repo "$REPO"
gh secret set APPLE_API_KEY_P8 --repo "$REPO" < "$P8"
base64 -i "$TMP/dev-id.p12" | tr -d '\n' | gh secret set MAC_SIGNING_P12 --repo "$REPO"
printf '%s' "$PW" | gh secret set MAC_SIGNING_P12_PASSWORD --repo "$REPO"

echo
echo "Creating the update-signing key (Ed25519). It goes straight into GitHub;"
echo "no copy is kept, and only its public half is shown."
python3 -m venv "$TMP/venv" >/dev/null </dev/null
"$TMP/venv/bin/pip" -q install cryptography </dev/null
"$TMP/venv/bin/python" - "$TMP/update.key" "$TMP/update.pub" <<'PY'
import base64, hashlib, sys
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
k = Ed25519PrivateKey.generate()
seed = k.private_bytes(serialization.Encoding.Raw, serialization.PrivateFormat.Raw,
                       serialization.NoEncryption())
pub = k.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)
open(sys.argv[1], "w").write(base64.b64encode(seed).decode())
open(sys.argv[2], "w").write("MOLT_UPDATE_PUBLIC_KEY=%s\nMOLT_UPDATE_KEY_ID=%s\n" % (
    base64.b64encode(pub).decode(), hashlib.sha256(pub).hexdigest()[:16]))
PY
gh secret set UPDATE_SIGNING_KEY --repo "$REPO" < "$TMP/update.key"
rm -f "$TMP/update.key"

echo
echo "Done: six secrets stored. You can delete the .p8 file now (keep a"
echo "copy in your password manager: Apple won't let you download it again)."
echo
echo "================ Send these lines to engineering (public) ================"
cat "$TMP/update.pub"
echo "=========================================================================="
