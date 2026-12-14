# Automatic releases

Status: **design**, December 2026. Owner decision (2026-12-08): every
change merged into `main` that passes its tests is built, signed,
notarized and published without anyone running a command or pressing a
button, on GitHub's own Mac runners. This replaces the offline signing
ceremony in [SIGNED_UPDATES.md](../SIGNED_UPDATES.md) for macOS; Linux and
Windows are out of scope (Mac only, owner decision 2026-11-14).

## What the runners offer

Measured by `.github/workflows/mac-runner-probe.yml` (2026-12-08), free
and without a minute limit for this public repository:

| Runner | CPUs | Memory | Free disk after cleanup | Xcode / SDK |
|---|---|---|---|---|
| `macos-26` (arm64) | 3 | 7 GB | 184 GB (96 GB before) | Xcode 26.6, macOS 26.5 SDK |

The SDK is the one Chromium 156's official builds use
(`mac_sdk_official_version`). Disk fits a checkout and an out dir. CPUs and
memory are the limit: a build from scratch takes several 6-hour jobs, and
a ThinLTO link of the browser framework in 7 GB is not practical.

## The pipeline

1. **Trigger:** a push to `main` (a merged pull request) whose required
   checks passed, or a newer Chromium pin. Pushes that land while a release
   is building are folded into the next one (one release run at a time).
2. **Build:** the Linux test build's staging, on `macos-26`: a chain of
   jobs of at most 6 hours that pass the out dir along as artifacts, with
   `tools/ci/molt_ci_times.py` (and its carry of changed files' times
   across stages). Each release resumes from the last release's out dir,
   so a change rebuilds only what it touches; a Chromium respin or a
   toolchain change starts clean.
3. **Profile:** optimized, DCHECKs off, not `is_official_build` (no
   ThinLTO, which does not fit the runner's memory; PGO is already off in
   the Mac configs). `release.sh` accepts this profile only when the
   pipeline names it; a hand-made `configure.sh --dev` out dir stays
   refused.
4. **Tests:** the unit and browser tests and the typed spoken suite must
   pass on the commit (the Linux test build), or nothing is published.
5. **Sign and notarize:** Developer ID signing and notarization with an
   App Store Connect API key held in GitHub secrets.
6. **Update signature:** the manifest and build provenance are signed with
   an Ed25519 key held only as the encrypted Actions secret
   `UPDATE_SIGNING_KEY` (created on the owner's Mac and stored straight
   into GitHub by `tools/release_signing/mac_ci_secrets.sh`; no copy kept).
   The public key is built into the browser (`update_signing_keys.cc`). A
   cloud key service (Google Cloud KMS) was set up first and dropped on
   2026-12-14 for the project's $0 goal: KMS has no free tier.
7. **Publish:** a numbered release (`0.3.N`), published at once.

## Updates in the browser

- **Check for updates** installs the newest release at once.
- Background updates roll out in steps (a share of installs first, then
  all) keyed on a per-install random number, so a bad release reaches few
  people.
- **Emergency stop:** a signed "hold" flag in the release manifest makes
  browsers skip that release; publishing a newer release clears it.

## Risks the owner accepted

With no human in the loop, anyone who can push to `main`, or who takes
over the GitHub account or the release workflow, can ship a signed update
to every install, and could copy the signing key out of the workflow to
sign later too (rotate it then: SIGNED_UPDATES.md, key rotation). Branch protection, required checks and the rollout limit
the damage; they do not remove it.

## v0.2.5 → first automatic release

v0.2.5's updater checks no signature and looks for
`MoltBrowser-macOS-arm64.dmg` on `releases/latest`; the pipeline keeps that
name, so v0.2.5 installs the first automatic release like any update.
