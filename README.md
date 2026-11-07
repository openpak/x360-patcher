# Xbox 360 Patcher

OpenPak's Xbox 360 Patcher.

The phase-1 prototype is a logging-only DashLaunch module for kernel 2.0.17559.0.
It records initialization, kernel version and observed title changes to a local log.
It does not implement OpenPak sign-in. Resident loading and title transitions on a
Corona remain hardware acceptance gates.

Build with the patched x360-sdk compiler using `make`; run host checks with
`make check`. See [deployment and recovery](docs/deploy.md) before console testing.

| | |
| --- | --- |
| Console | Xbox 360 |
| Kind | Client patcher |
| Licence | `AGPL-3.0-only`, see [LICENSE](LICENSE) |

## Docs

- [Protocol](docs/protocol.md)
- [Deploy](docs/deploy.md)

## Licence

Licensed under the GNU Affero General Public License v3.0 only (see [LICENSE](LICENSE)).
