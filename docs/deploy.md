# Deploy: x360-patcher

## Build

Requires Python 3, make and the patched `powerpc-xsdk-elf` toolchain documented in
x360-sdk. A stock PowerPC compiler does not implement the required kernel-call ABI.

```sh
make TOOLCHAIN=/absolute/path/to/bin/powerpc-xsdk-elf-
make check
```

The default SDK checkout is `../../tools/x360-sdk`; override `SDK` if needed.
That checkout must include `elf2xex.py --dll --image-base` support. Output is
`build/openpak.xex`, with its ELF and linker map alongside it. No proprietary SDK
or runtime is linked. Host tests exercise mocks, not console execution.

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
