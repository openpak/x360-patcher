# Setup scaffold (phase 3)

`build/openpak-setup.xex` is a standalone title that performs one setup action
chosen by `Hdd:\OpenPak\setup.ini`. It is deliberately headless: there is no UI,
enrollment, network access or reboot API yet. The action is one-shot and the app
resets it to `status`.

Status: host-tested only. The patched `powerpc-xsdk-elf` toolchain was not
available when this scaffold was written, so the XEX has not been built or run.
Do not treat a source review as console acceptance.

## What it changes

| File | Purpose |
| --- | --- |
| `Hdd:\OpenPak\openpak.xex` | resident module to enable (must already exist) |
| `Hdd:\OpenPak\setup.ini` | consent, enrollment placeholder and the next action |
| `Hdd:\OpenPak\xeunshackle-autoexit.xex` | optional staged auto-exit XeUnshackle v1.03 build; when present, installed on `action=install` |
| `Hdd:\BadUpdatePayload\default.xex` | replaced only when `xeunshackle-autoexit.xex` is staged (`action=install`), restored on `action=disable` if backup exists |
| `Hdd:\BadUpdatePayload\default.xex.openpak-original` | written once before replacing `default.xex`; never overwritten |
| `Hdd:\launch.ini` | one unused `[Plugins]` slot, only for `action=install` or `action=disable` |
| `Hdd:\launch.ini.openpak-original` | written once, before the first `launch.ini` edit |
| `Hdd:\openpak-setup.log` | one-run status/result log; replaced on each launch |

It does not touch the NAND, hypervisor, kernel, eFuses, keyvault, the ABadAvatar
avatar/stages, profiles, saves, games, `Sfc:\dash.xex` or DNS. `BadUpdatePayload\default.xex`
is left untouched unless `Hdd:\OpenPak\xeunshackle-autoexit.xex` is staged (or a
backup exists during `action=disable`). See the [console change set](change-set.md).

## Install and use

1. Build the module and setup title on a host with the patched toolchain:

   ```sh
   make TOOLCHAIN=/absolute/path/to/bin/powerpc-xsdk-elf-
   make setup
   make check
   ```

2. Copy `build/openpak.xex` to `Hdd:\OpenPak\openpak.xex`.
3. Copy `build/openpak-setup.xex` to
   `Hdd:\Applications\OpenPakSetup\default.xex` (or another application path you
   launch from XeXMenu/Aurora). Do **not** put the setup title in a `[Plugins]` slot.
4. Create `Hdd:\OpenPak\setup.ini` with the first-run defaults:

   ```ini
   version=1
   consent=0
   enrollment=unlinked
   action=status
   last_result=first-run
   module_version=
   ```

5. Launch the setup title once. It writes `openpak-setup.log`, reports the module,
   `launch.ini` and backup state, and leaves `launch.ini` untouched.
6. Edit `setup.ini` and set `action=install`. Launch the title again. With the
   module present and a free `[Plugins]` slot it:
   - writes `launch.ini.openpak-original` before changing anything;
   - fills the first empty `pluginN` slot with `Hdd:\OpenPak\openpak.xex`;
   - sets `consent=1` and logs `result: installed` / `next: reboot to apply`.
7. Reboot. DashLaunch should load `OpenPak\openpak.xex`; check
   `Hdd:\openpak-plugin.log` for the phase-1 records.
8. To disable, set `action=disable` and launch the title. It clears only the
   OpenPak slot; the backup stays. Reboot to unload the module.
9. `action=status` only reports. The app always resets `action` to `status`.

## State reference

| Key | Values | Meaning |
| --- | --- | --- |
| `consent` | `0` / `1` | Set to `1` by a successful install; launching with `action=install` is the consent gesture. |
| `enrollment` | `unlinked` / `pending` / `linked` | Placeholder only; this scaffold makes no network request and does not enroll. |
| `action` | `status` / `install` / `disable` | One-shot; reset to `status` after each run. |
| `last_result` | short token | Result of the last run, for example `installed`, `no-free-slot`, `missing-module`. |
| `module_version` | free text | Optional informational field; the scaffold does not validate it. |

## Safety behavior

- First run and `action=status` never edit `launch.ini`.
- The backup is written before the first edit; it is never overwritten afterwards.
- A missing module, missing `launch.ini`, missing `[Plugins]` section, full plugin
  list or unreadable state leaves `launch.ini` unchanged.
- A malformed `setup.ini` is reported and left in place; fix it and relaunch.
- Only `pluginN` entries in `[Plugins]` are considered. Other sections and
  unrelated lines are preserved, including CRLF.
- If the state read fails, nothing is written; the log names the read status.
- `Hdd:\OpenPak\` is assumed to exist because the module lives there. The app does
  not create directories.

## Limitations

- The scaffold targets the HDD only and caps `launch.ini` at 16 KiB.
- Writes are direct, not temporary-file plus rename. If power is lost during a
  write, restore `launch.ini.openpak-original` with XeXMenu/FTP.
- There is no reboot API in the SDK yet. On success the title logs
  `reboot to apply`, returns to the dashboard, and the user powers the console off
  and on.
- Enrollment is a state string, not implemented identity. Device credentials,
  network policy and player sign-in belong to later phases.
- A HDD bundle built with `--setup-xex` supplies the title and a safe first-run
  `OpenPak/setup.ini`; a USB bundle cannot include the setup title. `doctor`
  reports the deployed state without treating a user-edited `setup.ini` as
  corruption.

## Host checks

`make check` compiles the pure logic with the host compiler and runs
`tests/setup_test.c`. The tests cover config parsing/formatting, invalid values,
empty-slot selection, already-active idempotence, no-free-slot and missing-section
refusal, CRLF and comment preservation, slot removal, and capacity limits. The
kernel entry point is checked for syntax against the SDK headers but needs the
cross toolchain for a real build.
