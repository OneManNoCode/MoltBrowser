#!/usr/bin/env bash
# Start the Mac release workflow again when this run lost a job to GitHub's
# Mac runner capacity ("The job was not acquired by Runner ... even after
# multiple attempts"). The new run resumes from the newest saved out dir, so
# nothing that was built is lost. Real failures are never retried.
#
#   molt_mac_redispatch.sh WORKFLOW_FILE REF ATTEMPT MAX FROM_SCRATCH
#
# Needs GH_TOKEN (actions: write, checks: read), GITHUB_REPOSITORY and
# GITHUB_RUN_ID.
# Copyright 2026 GenEye AI Labs Inc.
set -euo pipefail

WF="${1:?workflow file}"
REF="${2:?ref}"
ATTEMPT="${3:-0}"
MAX="${4:?max attempts}"
FROM_SCRATCH="${5:-false}"
[[ "$ATTEMPT" =~ ^[0-9]+$ ]] || ATTEMPT=0
[[ "$MAX" =~ ^[0-9]+$ ]] || { echo "::error::bad max"; exit 1; }
REPO="${GITHUB_REPOSITORY:?}"
RUN="${GITHUB_RUN_ID:?}"

jobs_json="$(mktemp)"
for page in 1 2 3; do
  gh api "repos/$REPO/actions/runs/$RUN/jobs?per_page=100&page=$page" -q '.jobs[]' \
    | jq -c '{id, name, status, conclusion, runner_name, steps: (.steps // [] | length)}'
done > "$jobs_json"

# A failed job means a real problem (or a test that caught one): not ours.
if jq -e 'select(.conclusion == "failure" or .conclusion == "timed_out")' \
    "$jobs_json" > /dev/null; then
  echo "A job failed; not retrying."
  exit 0
fi

lost=""
while read -r id; do
  if gh api "repos/$REPO/check-runs/$id/annotations" -q '.[].message' 2>/dev/null \
      | grep -q 'was not acquired by Runner'; then
    lost="$id"
    break
  fi
done < <(jq -r 'select(.conclusion == "cancelled" and (.runner_name // "") == ""
                 and .steps == 0) | .id' "$jobs_json")

if [ -z "$lost" ]; then
  echo "No job lost to runner capacity; nothing to do."
  exit 0
fi

next=$((ATTEMPT + 1))
if [ "$next" -gt "$MAX" ]; then
  echo "::error::Job $lost found no Mac runner, and $MAX retries are used up."
  exit 1
fi

# Keep from_scratch only if this run saved nothing: a retry after a stage
# saved its out dir must resume from it.
if gh api "repos/$REPO/actions/runs/$RUN/artifacts?per_page=100" \
    -q '.artifacts[].name' | grep -qE '^mac-s[0-9]+-meta$'; then
  FROM_SCRATCH=false
fi
[ "$FROM_SCRATCH" = true ] || FROM_SCRATCH=false

echo "Job $lost found no Mac runner; starting $WF on $REF again (retry $next of $MAX)."
gh api -X POST "repos/$REPO/actions/workflows/$WF/dispatches" \
  -f ref="$REF" -f "inputs[attempt]=$next" -f "inputs[from_scratch]=$FROM_SCRATCH" > /dev/null
