# Protocol: x360-patcher

## Phase-1 module

`openpak.xex` is a DLL-style XEX with a three-argument loader entry point. Process
attach starts one system worker; thread notifications do nothing. Process detach
signals the worker and joins it before code can be unmapped. Hot unload is not yet
an accepted hardware flow; disable the plugin and reboot for recovery.

The worker writes its version and kernel version, then samples
`XamGetCurrentTitleId` once per second on exactly 2.0.17559.0. Other kernel versions
are logged and the monitor stops. This observes changes; it is not a title-load
hook and can miss titles that start and stop between samples.

Logs use `openpak-plugin.log` at the HDD partition root, falling back to Mass0,
Mass1, then Mass2. These are absolute device paths, independent of `game:`. Each
load replaces the previous log. Copy it before rebooting. At most 256 records of
less than 96 bytes are emitted per load; reaching the cap stops the monitor.
Missing storage or a failed/short write falls back to debugger output. There are
no file-open retry loops. Kernel synchronous I/O latency still requires testing
with removed/failing media.

Values in the log are hexadecimal. Build 17559 is `4497`, so `kernel build/qfe`
is `44970000`. An initial title and subsequent changed title IDs are recorded.
No account, profile, keys or credentials are read or logged.

The module makes no network requests and changes no authentication, DNS, trust,
firmware or exploit behavior. An optional auto-exit patch for pinned upstream
XeUnshackle BETA v1.03 is provided separately via `tools/xeunshackle_patch.py`
(see [deploy.md](deploy.md) and [change-set.md](change-set.md)).

## ABI and packaging references

- Xenia `src/xenia/kernel/{xam,xboxkrnl}/*_table.inc`: import ordinals.
- Xenia `src/xenia/kernel/kernel_state.h`: kernel version layout.
- Xenia `src/xenia/kernel/xthread.cc`: thread startup callback arguments.
- Xenia `src/xenia/kernel/util/xex2_info.h` and `third_party/pe/pe_image.h`:
  XEX DLL flag and PE DLL characteristic.
- [XeUnshackle Dashlaunch.cpp](https://github.com/Byrom90/XeUnshackle/blob/main/Dashlaunch.cpp):
  system-thread creation flag `0x2` and system DLL loading.

The prototype uses the SDK's import generator and patched GCC ABI, without linking
its standalone-title CRT. The fixed experimental base is `0x91000000`; there is no
relocation directory. A free address range, successful loader callbacks, system
thread lifetime and persistence across titles must be established on hardware.
Packaging tests alone do not establish these properties.
