# Xbox 360 Patcher

OpenPak's Xbox 360 Patcher.

The phase-1 prototype is a logging-only DashLaunch module for kernel 2.0.17559.0.
It records initialization, kernel version and observed title changes to a local log.
It does not implement OpenPak sign-in. Resident loading and title transitions on a
Corona remain hardware acceptance gates.

Build with the patched x360-sdk compiler using `make` (plugin) and `make setup`
(headless setup title); build an optional auto-exiting copy of pinned upstream
XeUnshackle v1.03 with `make xeunshackle-autoexit XEUNSHACKLE_ORIG=...`; run
host checks with `make check`. Assemble a pinned, medium-specific tree with
`tools/pack.py` (HDD bundles can include the setup title, and `--xeunshackle-autoexit`
installs over `BadUpdatePayload/default.xex` with a `.openpak-original` backup);
`doctor` inspects a deployed tree. See [deployment and recovery](docs/deploy.md)
before console testing. The setup title is a scaffold: one-shot
consent/install/status/disable, no UI or enrollment yet.

| | |
| --- | --- |
| Console | Xbox 360 |
| Kind | Client patcher |
| Licence | `AGPL-3.0-only`, see [LICENSE](LICENSE) |

## Docs

- [Protocol](docs/protocol.md)
- [Deploy](docs/deploy.md)
- [Setup scaffold](docs/setup.md)
- [Console change set](docs/change-set.md)

## Licence

Licensed under the GNU Affero General Public License v3.0 only (see [LICENSE](LICENSE)).
