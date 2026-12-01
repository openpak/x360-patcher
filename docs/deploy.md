# Deploy: x360-patcher

## Build

Requires Python 3, make and the patched `powerpc-xsdk-elf` toolchain documented in
x360-sdk. A stock PowerPC compiler does not implement the required kernel-call ABI.

```sh
make TOOLCHAIN=/absolute/path/to/bin/powerpc-xsdk-elf-
make setup
make check
```

The default SDK checkout is `../../tools/x360-sdk`; override `SDK` if needed.
That checkout must include `elf2xex.py --dll --image-base` support. Output is
`build/openpak.xex` (plugin) and `build/openpak-setup.xex` (standalone setup
title), with their ELFs and linker maps alongside them. No proprietary SDK or
runtime is linked. Host tests exercise mocks, not console execution.

## Bundles

`tools/pack.py` assembles a medium-specific tree from a reviewed source directory,
verifies pinned hashes, reserves one free `[Plugins]` slot and writes
`openpak-bundle.json`. It never downloads or extracts upstream archives and refuses
credential paths, symlinks and path traversal.

```sh
python3 tools/pack.py pin --source /reviewed/abadavatar --layout layout.json --out pins.json
python3 tools/pack.py plan --source /reviewed/abadavatar --pins pins.json \
  --module build/openpak.xex --launch-ini /path/to/active/launch.ini --medium hdd
python3 tools/pack.py build --source /reviewed/abadavatar --pins pins.json \
  --module build/openpak.xex --launch-ini /path/to/active/launch.ini \
  --setup-xex build/openpak-setup.xex --out /media/hdd --medium hdd
python3 tools/pack.py verify --root /media/hdd --pins pins.json --medium hdd
python3 tools/pack.py doctor --root /media/hdd --pins pins.json --medium hdd
```

`plan` prints the module hash, the chosen plugin slot and the exact `launch.ini`
diff without writing anything; add `--verbose` to list every pinned static file.
The deploy reference for what is and is not written is
[the console change set](change-set.md).

`--setup-xex` is HDD-only: it adds `Applications/OpenPakSetup/default.xex` and a
safe first-run `OpenPak/setup.ini`. A USB bundle is built without the setup title.
`doctor` inspects a deployed tree and accepts the user state a first run writes to
`setup.ini`, while still checking the module, plugin slot, setup XEX and pinned
files; it reports missing backups and logs as warnings.

The layout lists `source` and `dest` pairs for the static reviewed files; the
packager adds `OpenPak/openpak.xex` and an edited `launch.ini`. The input
`launch.ini` is copied verbatim except for the reserved slot, so pass the active
console config when preparing a real install. A bundle built from a template is a
preview: do not copy its `launch.ini` over the live one; either rebuild with the
live config or copy only `OpenPak/openpak.xex` and make the single slot edit in
place. `--force` allows a non-empty output directory. A bundle manifest records the
module, the plugin slot and every copied hash. Do not include
`OpenPak/credentials/` or key stores; the packager rejects those paths.

`tools/pins/current-hdd.pins.json` pins the working HDD set (ABadAvatar payload,
XeXMenu tree and the XeXMenu LIVE package); `tools/pins/current-hdd.layout.json`
regenerates it. Aurora and the profile are not part of that set.

### Auto-exit XeUnshackle (optional)

Upstream XeUnshackle BETA v1.03 (`github.com/Byrom90/XeUnshackle`, `v1.03`) waits
indefinitely for a Back press before exiting to the dashboard, and DashLaunch
loads configured plugins only when XeUnshackle exits. `tools/xeunshackle_patch.py`
produces a deterministic auto-exiting copy from a pinned upstream
`BadUpdatePayload/default.xex` (never bundled in this repo):

```sh
make xeunshackle-autoexit XEUNSHACKLE_ORIG=/path/to/BadUpdatePayload/default.xex
# or directly:
python3 tools/xeunshackle_patch.py build \
  --in /path/to/BadUpdatePayload/default.xex \
  --out build/xeunshackle-autoexit.xex \
  --delay-ms 2000
python3 tools/xeunshackle_patch.py verify build/xeunshackle-autoexit.xex \
  --expect-delay-ms 2000 --expect-skip-video
```

The tool verifies the upstream SHA-256 (`4260e707…`), XEX2 header SHA-1 digest,
all 65 retail AES/LZX blocks, and all 109 64-KiB page SHA-1 hashes before
injecting the helper into `.text` alignment padding and repacking a valid
retail-encrypted basic-compressed XEX2 with updated page hashes and header
digest. At boot the patched XEX2 runs all upstream HV/kernel patches,
BadStorage, DashLaunch and MAC backup, skips the chain-break video by default
(use `--keep-video` to preserve it), displays the keys/status screen, and calls
`XLaunchNewImage(XLAUNCH_KEYWORD_DEFAULT_APP, 0)` after ~2 s unless:

- any controller button is held/pressed or either trigger is pulled (`>= 30`),
  which latches auto-exit off for that boot so CPUKey/DVDKey/Save/Dump 1BL stay
  reachable until Back is pressed;
- DashLaunch failed to load (`bDLisLoaded == 0`), keeping the error visible; or
- `DisableButtons != 0` (save/1BL dump in progress).

Install via the host packager (`--xeunshackle-autoexit` requires pinned
`BadUpdatePayload/default.xex` and copies the verified original to
`BadUpdatePayload/default.xex.openpak-original`):

```sh
python3 tools/pack.py plan --source /reviewed/abadavatar --pins pins.json \
  --module build/openpak.xex --launch-ini /path/to/active/launch.ini \
  --xeunshackle-autoexit build/xeunshackle-autoexit.xex --medium hdd
python3 tools/pack.py build --source /reviewed/abadavatar --pins pins.json \
  --module build/openpak.xex --launch-ini /path/to/active/launch.ini \
  --setup-xex build/openpak-setup.xex \
  --xeunshackle-autoexit build/xeunshackle-autoexit.xex \
  --out /media/hdd --medium hdd
```

Alternatively, stage `build/xeunshackle-autoexit.xex` at
`Hdd:\OpenPak\xeunshackle-autoexit.xex` and run `OpenPakSetup` with
`action=install` (backs up `BadUpdatePayload\default.xex` to
`BadUpdatePayload\default.xex.openpak-original` before replacing; `action=disable`
restores the backup). **Hardware gate:** do not deploy to a console until the
Setup/plugin hardware acceptance test has passed.

### Setup scaffold

`make setup` builds `build/openpak-setup.xex`, a standalone title that edits one
`[Plugins]` slot after the user sets `action=install` in
`Hdd:\OpenPak\setup.ini`. A HDD bundle built with `--setup-xex` installs the title
and a safe first-run state file under `Applications/OpenPakSetup/` and
`OpenPak/setup.ini`; `doctor` tolerates later edits to that file. The title writes
`launch.ini.openpak-original` before the first
edit, refuses to overwrite a non-empty slot, logs the result to
`openpak-setup.log`, and resets the action to `status`. It never runs as a plugin.
The scaffold has no UI, enrollment, network access or reboot API yet; see
[setup.md](setup.md) for the state file, install steps and recovery.

## Hardware acceptance (not yet verified)

1. Preserve the active `launch.ini` and establish XeXMenu/recovery access before
   enabling the prototype. Keep the current exploit payload and profile intact.
2. Copy the built module to `Usb:\OpenPak\openpak.xex` for the USB trial, then
   `Hdd:\OpenPak\openpak.xex` for the separate HDD trial. Verify copied bytes.
3. In the active `launch.ini`, set one unused `[Plugins]` slot to the chosen path,
   for example `plugin1 = Usb:\OpenPak\openpak.xex` **only if slot 1 is free**.
   Preserve other plugins and all unrelated settings. Do not add a second active
   copy of this module or replace the configuration wholesale.
4. Boot through the existing exploit and XeUnshackle handoff. Confirm the original
   dashboard loads, launch one known-working game, return to the dashboard, then
   retrieve `openpak-plugin.log` via XeXMenu FTP. The log prefers HDD even when
   the module was loaded from USB. Verify initial title, game and return records.
5. Repeat for the other medium and a cold boot. Record payload/config hashes,
   module hash, kernel, observed loader behavior, log and any failure.
6. Remove only this plugin entry and reboot. Verify dashboard/game operation and
   recovery with the module absent. A successful test needs all these observations.

This module is not a standalone title: do not launch it as an application in
XeXMenu. It does not alter the existing XeUnshackle prompt or enable sign-in.
Do not treat a successful build as authorization to claim console compatibility.

## Rollback

Disable the added slot or restore the preserved `launch.ini`, then fully reboot.
If startup fails, use the previously established recovery route to edit the
configuration without loading this module. No NAND or firmware restoration is
part of this prototype. Dynamic unload is not the recovery mechanism.

## Missing-log diagnostic

`make probe` builds `build/openpak-loader.xex`, a standalone diagnostic title.
Install it as `Applications/OpenPakLoader/default.xex` and launch through XeXMenu.
It records whether DashLaunch and OpenPak are loaded, then, if OpenPak is absent,
attempts to load `\Device\Mass0\OpenPak\openpak.xex` as a system DLL from a system
thread. The log is `openpak-loader.log` at the HDD root (USB fallback).
It returns to the dashboard after recording the result; reopen XeXMenu for FTP.
If the loader itself hangs, restart and retrieve the partial log. This probe uses
the same kernel-only file logger, so absence of both logs also leaves logger/ABI
failure as a possibility. Do not put this diagnostic title in a plugin slot.
