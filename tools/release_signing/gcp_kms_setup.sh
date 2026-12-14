#!/bin/bash
# MoltBrowser — one-time Google Cloud setup for automatic release signing
# Copyright 2026 GenEye AI Labs Inc. Licensed under GPLv3.
#
# Run once, by the owner, in Google Cloud Shell (shell.cloud.google.com),
# signed in with the account that will own the release key
# (docs/design/AUTO_RELEASE.md). It creates:
#   * a project, linked to your billing account (KMS needs one);
#   * an Ed25519 signing key that can never be exported (Cloud KMS keeps
#     Ed25519 keys at the SOFTWARE protection level: HSM has no Ed25519);
#   * a GitHub OIDC trust that lets ONLY this repository's release workflow,
#     on main, ask that key for signatures. No password or key file is
#     created or stored anywhere.
# It prints the values engineering needs (all public): the project number,
# the workload identity provider, the key's name and its public key.
#
# Safe to run again: every step skips what already exists.

set -euo pipefail

REPO="OneManNoCode/MoltBrowser"
WORKFLOW=".github/workflows/mac-release.yml"
PROJECT="${MOLT_GCP_PROJECT:-moltbrowser-release-$(od -An -N3 -tu4 /dev/urandom | tr -d ' ')}"
LOCATION="global"
KEYRING="molt-release"
KEY="update-signing"
POOL="github"
PROVIDER="github-actions"

say() { printf '\n==> %s\n' "$*"; }

if ! command -v gcloud >/dev/null; then
  echo "gcloud isn't installed here. Run this in Google Cloud Shell instead:"
  echo "open https://shell.cloud.google.com in your browser, sign in, and paste"
  echo "the same command there."
  exit 1
fi

say "Project $PROJECT"
if ! gcloud projects describe "$PROJECT" >/dev/null 2>&1; then
  gcloud projects create "$PROJECT" --name="MoltBrowser release"
fi
gcloud config set project "$PROJECT" >/dev/null
NUMBER="$(gcloud projects describe "$PROJECT" --format='value(projectNumber)')"

say "Billing"
if [ "$(gcloud billing projects describe "$PROJECT" --format='value(billingEnabled)')" != "True" ]; then
  mapfile -t ACCOUNTS < <(gcloud billing accounts list --filter=open=true --format='value(name)')
  if [ "${#ACCOUNTS[@]}" -eq 0 ]; then
    echo "No billing account. Create one at console.cloud.google.com/billing, then run this again"
    echo "with:  MOLT_GCP_PROJECT=$PROJECT bash gcp_kms_setup.sh"
    exit 1
  fi
  if [ "${#ACCOUNTS[@]}" -gt 1 ]; then
    echo "Several billing accounts; using the first: ${ACCOUNTS[0]}"
  fi
  gcloud billing projects link "$PROJECT" --billing-account="${ACCOUNTS[0]##*/}"
fi

say "APIs"
gcloud services enable cloudkms.googleapis.com iam.googleapis.com \
  iamcredentials.googleapis.com sts.googleapis.com

say "Key (Ed25519, not exportable)"
gcloud kms keyrings describe "$KEYRING" --location="$LOCATION" >/dev/null 2>&1 ||
  gcloud kms keyrings create "$KEYRING" --location="$LOCATION"
gcloud kms keys describe "$KEY" --keyring="$KEYRING" --location="$LOCATION" >/dev/null 2>&1 ||
  gcloud kms keys create "$KEY" --keyring="$KEYRING" --location="$LOCATION" \
    --purpose=asymmetric-signing --default-algorithm=ec-sign-ed25519 \
    --protection-level=software

say "GitHub trust: only $REPO's $WORKFLOW on main"
gcloud iam workload-identity-pools describe "$POOL" --location=global >/dev/null 2>&1 ||
  gcloud iam workload-identity-pools create "$POOL" --location=global \
    --display-name="GitHub Actions"
CONDITION="assertion.repository=='$REPO' && assertion.ref=='refs/heads/main' && assertion.job_workflow_ref.startsWith('$REPO/$WORKFLOW@')"
if ! gcloud iam workload-identity-pools providers describe "$PROVIDER" \
      --location=global --workload-identity-pool="$POOL" >/dev/null 2>&1; then
  gcloud iam workload-identity-pools providers create-oidc "$PROVIDER" \
    --location=global --workload-identity-pool="$POOL" \
    --issuer-uri="https://token.actions.githubusercontent.com" \
    --attribute-mapping="google.subject=assertion.sub,attribute.repository=assertion.repository,attribute.ref=assertion.ref,attribute.workflow=assertion.job_workflow_ref" \
    --attribute-condition="$CONDITION"
fi
PRINCIPALS="principalSet://iam.googleapis.com/projects/$NUMBER/locations/global/workloadIdentityPools/$POOL/attribute.repository/$REPO"
gcloud kms keys add-iam-policy-binding "$KEY" --keyring="$KEYRING" \
  --location="$LOCATION" --member="$PRINCIPALS" \
  --role="roles/cloudkms.signerVerifier" >/dev/null

say "Public key"
PEM="$(gcloud kms keys versions get-public-key 1 --key="$KEY" \
  --keyring="$KEYRING" --location="$LOCATION")"
PUB="$(printf '%s\n' "$PEM" | openssl pkey -pubin -outform DER | tail -c 32 | base64)"

cat <<EOF

================ Send these lines to engineering (all public) ================
MOLT_GCP_PROJECT_NUMBER=$NUMBER
MOLT_GCP_WIF_PROVIDER=projects/$NUMBER/locations/global/workloadIdentityPools/$POOL/providers/$PROVIDER
MOLT_GCP_KMS_KEY=projects/$PROJECT/locations/$LOCATION/keyRings/$KEYRING/cryptoKeys/$KEY/cryptoKeyVersions/1
MOLT_UPDATE_PUBLIC_KEY=$PUB
==============================================================================
EOF
