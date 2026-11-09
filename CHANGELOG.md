# Changelog — x360-patcher

Generated from git history on 2026-11-04. `git log` stays the source
of truth; this file is the readable summary.

## v0.2.0 — 2026-11-09

- Add the logging-only resident module prototype, recovery instructions and host lifecycle tests.
- Build using the SDK module packer and the patched PowerPC ABI; hardware acceptance remains pending.
- Add the host-side bundle packager: pinned hashes, plugin-slot reservation,
  credential/path rejection, medium-specific `launch.ini` and verification tests.
- Add a `plan` command that prints the plugin slot and `launch.ini` diff without
  writing, and a console change-set reference.
- Add the headless Setup XEX scaffold: one-shot `status`/`install`/`disable`,
  backup-first `launch.ini` slot edit, free-slot and bad-config refusal, status
  log, and host core tests. No UI, enrollment, network or reboot API yet.
- Bundle the Setup XEX and a safe first-run `setup.ini` in HDD bundles
  (`--setup-xex`), reject it on USB, and verify the setup manifest.
- Write bundles atomically (temporary file plus replace) and add `doctor` to
  inspect deployed trees while accepting user-modified `setup.ini` state.

## v0.1.0 — 2026-11-04

- docs: README + protocol + deploy only; PRDs move to openpak/prds
- docs: drop time-stamped status notes
- docs: standardise README and docs layout
- Add the Xbox 360 Patcher placeholder
