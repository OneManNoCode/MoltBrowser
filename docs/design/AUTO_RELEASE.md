# Automatic releases

Status: **built**, December 2026 (first runs in progress). Owner decision (2026-12-08): every
change merged into `main` that passes its tests is built, signed,
notarized and published without anyone running a command or pressing a
button, on GitHub's own Mac runners. This replaces the offline signing
ceremony in [SIGNED_UPDATES.md](../SIGNED_UPDATES.md) for macOS; Linux and
Windows are out of scope (Mac only, owner decision 2026-11-14).

## What the runners offer

Measured by a probe workflow (2026-12-08, since removed), free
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
7. **Publish:** a numbered release, published at once and marked latest.
   Releases are numbered `<kMoltBrowserVersion>.<run number>`, e.g.
   `v0.3.0.17`, so the version constant (whose edit recompiles for hours)
   never changes per release: the package step writes the run number into
   the app's Info.plist (`MoltReleaseBuild`) and the updater appends it
   (`ReleaseVersionWithBuild`, release_manifest.h).
8. **Retry:** GitHub cancels a Mac job that waits too long for a free
   runner ("not acquired by Runner"). The workflow then starts itself
   again, up to 12 times, and the new run resumes from the saved out dir.
   A failed job is never retried.

## Where it lives

| Piece | File |
|---|---|
| Trigger: every push to `main` | `.github/workflows/mac-release.yml` |
| Branch dry run (no publish): change `.github/mac-release-test.json` | `.github/workflows/mac-release-test.yml` |
| Version, resume point, stages, package, publish | `.github/workflows/mac-release-pipeline.yml` |
| One 6-hour build stage | `.github/workflows/mac-release-stage.yml`, `tools/ci/molt_mac_release.sh` |
| Speech helper, voice, whisper (built from pinned sources, cached) | `helpers` job in `mac-release-pipeline.yml` |
| Helpers, signing, launch check, DMG, notarization | `tools/ci/molt_mac_package.sh` |
| Tor's digest from its signed list (pinned Tor Browser key) | `tools/ci/molt_tor_signed_sha256.sh` |
| Manifest, update signature, GitHub release | `tools/ci/molt_mac_publish.sh` |
| Retry when GitHub has no free Mac runner (up to 12 times) | `tools/ci/molt_mac_redispatch.sh` |

Voice mode's speech helper and voice and the chat's dictation (whisper)
are built from their pinned sources by the pipeline's `helpers` job and
cached until their scripts or sources change; a release without them is
refused. Not in automatic releases yet: OCR when the runner's Homebrew
tesseract needs a newer macOS than 13. The tests: the
Linux test build still runs on request (`.github/molt-test-build.json`);
each Mac release checks that the signed app starts and renders a page.

## Updates in the browser

- **Check for updates** installs the newest release at once.
- Background updates check every 6 hours and install what they find.
- **Emergency stop (now):** mark the release a pre-release, or delete it,
  on GitHub: the updater reads only the latest full release.
- Planned: background updates in steps (a share of installs first) keyed
  on a per-install random number, and a signed "hold" flag in the manifest.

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
