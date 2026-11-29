# Deploy: x360-patcher

## Current hardware restriction

Resident operation across title transitions is failing in hardware testing.
Keep OpenPak entries disabled in both HDD and USB `launch.ini` files. Do not
follow the boot-enablement acceptance steps below until that failure is resolved.
Only bounded, manually launched diagnostics whose DLL workers exit before title
termination have passed. Successful loading and host tests do not establish
resident compatibility. Preserve recovery access and collect logs before updates.

Earlier diagnostic DLLs used base 0x92000000, which is where the 17559 dashboard
(`dash.xex`, 0x92000000-0x93028000) and other system titles load, and before that
0x91000000, which is Xbdm's base. Builds before this change must not be run again.

## DLL address layout

All DLLs now link at `DLL_BASE` (Makefile, currently 0x91D00000). Relocations are
stripped, so the base is checked after every DLL build by `tools/x360_layout.py`
against `tools/pins/x360-17559-modules.json`: header ranges of every 17559 system
update XEX plus resident plugins (DashLaunch 0x91F00000, Xbdm, JRPC2). A DLL must sit
in the resident system-DLL band 0x90000000-0x92000000 (titles use 0x82000000 and
0x92000000+, title DLLs 0x98000000+) and overlap nothing pinned. Regenerate the
firmware part with `python3 tools/x360_layout.py scan <firmware dir>`. The pin does
not cover other homebrew plugins; a fixed-base load into an occupied range fails.

## Console enrolment (manual, no install)

`make enroll` builds `build/openpak-enroll.xex`, a title launched by hand from
XeXMenu. It signs SHA1(`OPENPAK-X360-ENROLL-2` || 16-byte random nonce || full 424-byte certificate) with
`XeKeysConsolePrivateKeySign`, so the console key never leaves the console, and
writes `Hdd:\OpenPak\enroll-request.bin` (0x240 bytes) and `Hdd:\openpak-enroll.log`.
It writes nothing else and makes no network request. It obtains the certificate
with an initial signing call, then signs the bound request with a second call;
both calls must succeed and return the same certificate.

On the server that holds the console CA private key:

```sh
x360-kdc enrol-console /path/to/console-ca.key enroll-request.bin console-cert.bin "$APPROVED_CERT_SHA256"
```

The server verifies the signature against the key in the console's certificate and
issues a 424-byte OpenPak certificate over the same identity and key. The CA key is
never copied to a console. Installing that certificate for sign-in needs the resident
plugin, which is not enabled yet.

`APPROVED_CERT_SHA256` is the hex SHA256 digest of the full certificate independently
captured and reviewed for the intended device. Do not authorize an unknown request
by simply hashing its own certificate. This is manual operator authorization and
proof of key possession, not retail certificate-chain validation or hardware
attestation. Version 1 requests are rejected. The operator must control replay and
issuance records; this helper must not be exposed as an unauthenticated network
enrollment endpoint.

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

## Sign-in import preflight (manual, read-only)

`make signin-preflight` builds `build/openpak-signin-preflight.xex`. Launch
it manually as `Hdd1:\Applications\OpenPakSigninCheck\default.xex`. It records
`Hdd1:\openpak-signin-preflight.log` and returns to the dashboard. It checks
kernel 17559, the loaded XAM base/range, and captures the two candidate import
stubs for XeKeysGetKey and XeKeysConsolePrivateKeySign. Each decoded target
is compared with the kernel export resolver. Unknown instruction encodings
are reported, not accepted. It installs no hooks and loads no resident worker.
This capture is required because emulator dumps replace imports with syscall
stubs and cannot establish the actual console instructions. A matching thunk
is necessary but not sufficient to authorize a future hook installer; the
installer also needs firmware identity, ABI, code-cache and lifetime checks.

## Sign-in handler self-test

`src/signin_hooks.c` implements the MACS slot 0x41 replacement and console
certificate substitution. Other key slots pass through unchanged. Signing
uses the real kernel, rejects any certificate other than the provisioned
retail certificate, preserves its signature bytes and propagates failures.
The provisioning context must remain immutable for its entire use.

Generate local `build/signin-public.h` with `tools/signin_bundle.py` using
`--request`, `--certificate`, `--ca-public`, `--macs-public`,
`--approved-retail-sha256` and `--output`. The generator verifies the hardware
enrollment signature, operator-approved retail fingerprint, issued CA
signature and unchanged console identity/key. Inputs and output contain public
material only. A development CA match does not prove the live server trusts it.

`make signin-selftest` builds a manual title for
`Hdd1:\Applications\OpenPakSigninTest\default.xex`. It invokes the handlers
directly without patching XAM or loading a DLL, writes
`Hdd1:\openpak-signin-selftest.log` and `Hdd1:\OpenPak\signin-proof.bin`, then
returns to the dashboard. The proof format is magic OPST plus BE version 1
(8 bytes), digest (20), issued certificate (424), native signature (128).
Verify the certificate CA and the little-endian signature against that digest.

Live hook installation is not implemented. Replacing a two-instruction XAM
address load requires a verified synchronization/cache strategy: writing
the halves independently could make another core branch to a mixed address.
The delayed-worker residency test alone does not validate live code patching.

## Resident handler test

`make signin-resident` packages the handlers and public provisioning into
`openpak-signin-resident.xex` using the passed V20 system-thread and DLL
packaging. Upload it to `Hdd1:\OpenPak\openpak-signin-resident.xex` and its
loader to `Hdd1:\Applications\OpenPakSigninResident\default.xex`. Cold boot
before launching once, since all experimental DLLs share the same base.
Wait 30 seconds at the dashboard and reopen XeXMenu. Retrieve
`openpak-signin-resident-loader.log`, `openpak-signin-resident.log`, and
`OpenPak/signin-resident-proof.bin`. Verify the proof as in the manual test.
The DLL runs the handlers after 15 seconds, records the current title and
closes/reopens its log across the transition. The loader rejects conflicting
modules, unexpected layouts, readiness timeout, initialization failure and
a non-system worker. No XAM import is patched by this test.

## Single-instruction publication test

`make signin-patch-test` builds a disposable manual title. Run it from
`Hdd1:\Applications\OpenPakSigninPatchTest\default.xex`; retrieve
`Hdd1:\openpak-signin-patch-test.log`. It reads XAM text alignment padding
and page protections without writing XAM. Within its own code page, it
constructs a complete relay, sweeps the instruction cache, atomically
redirects one instruction, calls the probe and restores the original
instruction/protection. Expected calls: 17, 34, 17. Unknown protection or
layout stops the experiment. This tests local publication, not multicore
stress or production hook installation.

Current patch-test revision 3 is read-only: both protection APIs failed on
hardware, so it captures the relevant kernel code for local diagnosis instead
of retrying writes. It saves `OpenPak/protection-code-80080000.bin` (24 KiB)
and `OpenPak/protection-helper-80070000.bin` (8 KiB), only when module bounds
and the observed export addresses match. These are private diagnostic captures
and must not be committed or distributed. The earlier publication experiment
remains in source but is not invoked by revision 3.
