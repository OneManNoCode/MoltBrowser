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
# through the browser if needed). The Developer ID certificate comes from a
# .p12 you export in Keychain Access; delete that file afterwards.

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


TMP="$(mktemp -d)"
trap 'rm -rf "${TMP:?}"' EXIT

echo
echo "Export the certificate from Keychain Access first (see the steps you were given):"
echo "My Certificates > right-click \"$IDENTITY ...\" > Export > .p12, with a password."
P12=""
while [ -z "$P12" ]; do read -r -u 3 -p "Path to the exported .p12 (drag the file here): " P12; done
P12="${P12//\\ / }"; P12="${P12%\"}"; P12="${P12#\"}"; P12="${P12% }"
[ -f "$P12" ] || { echo "No file at $P12"; exit 1; }
PW=""
while [ -z "$PW" ]; do read -r -s -u 3 -p "The password you gave the .p12 (not shown): " PW; echo; done
# Check the file opens with that password and holds exactly one
# certificate, the Developer ID one, before anything is uploaded.
CERTS="$(/usr/bin/openssl pkcs12 -in "$P12" -passin fd:4 -nokeys 4<<<"$PW" 2>/dev/null | grep -c 'BEGIN CERTIFICATE' || true)"
SUBJ="$(/usr/bin/openssl pkcs12 -in "$P12" -passin fd:4 -nokeys -clcerts 4<<<"$PW" 2>/dev/null | grep '^subject' || true)"
if [ "$CERTS" != "1" ] || ! grep -q "Developer ID Application" <<<"$SUBJ"; then
  echo "That .p12 doesn't open with that password, or holds more than the"
  echo "Developer ID certificate. Export only that certificate and try again."
  exit 1
fi
cp "$P12" "$TMP/dev-id.p12"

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
