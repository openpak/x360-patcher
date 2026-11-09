# Console change set: x360-patcher

This is the current planned change set for the ABadAvatar/XeUnshackle path on
kernel 2.0.17559.0. It is the reference for the Setup XEX and for manual installs.
The packager and deploy documents cover the mechanics; this file lists what is and
is not touched on the console.

## Persistent changes

| Path | Purpose | Backup / removal |
| --- | --- | --- |
| `Hdd:\OpenPak\openpak.xex` | OpenPak resident module (phase 1 logging prototype) | delete the file |
| `Hdd:\OpenPak\openpak.json` | module state and enrollment status (planned) | delete with `OpenPak\` |
| `Hdd:\OpenPak\setup.ini` | Setup scaffold consent, enrollment placeholder and one-shot action | delete with `OpenPak\`; delete resets to first run |
| `Hdd:\Applications\OpenPakSetup\default.xex` | Setup scaffold title (path is a suggestion) | delete the application folder |
| `Hdd:\OpenPak\credentials\` | per-device material (planned); never in a bundle | revoke and delete; never copy |
| `Hdd:\launch.ini` | one unused `[Plugins]` slot points at the module | `launch.ini.openpak-original` written before the first edit |
| `Hdd:\launch.ini.openpak-original` | first pre-edit config backup | keep until rollback is verified; then delete |
| `Hdd:\openpak-plugin.log` | diagnostic log; replaced on each load | copy before reboot |
| `Hdd:\openpak-setup.log` | setup run status/result; replaced on each run | copy before reboot |

The Setup scaffold writes `launch.ini.openpak-original` before its first edit,
fills only an empty `[Plugins]` slot, and does not copy a bundle `launch.ini` over
the live one. A bundle built from a template is a preview. The scaffold's
`launch.ini` write is direct, not temporary-file plus rename; restore the backup
if a write is interrupted.

## Not changed

- NAND, hypervisor, kernel, eFuses, DVD keys or keyvault.
- The ABadAvatar avatar/profile item, the exploit stages or
  `BadUpdatePayload/default.xex`.
- Player profiles, saves, installed games, title updates or the dashboard.
- `Sfc:\dash.xex`.
- DNS, hosts or `launch.ini` network settings in phase 1.

## Boot chain

`ABadAvatar avatar -> stage chain -> BadUpdatePayload/default.xex (XeUnshackle) ->
DashLaunch -> OpenPak/openpak.xex + dashboard`

OpenPak does not replace the avatar item or `default.xex` in this phase. The
resident module only logs version, kernel and title transitions; it makes no
network requests and does not change authentication or trust.

## Network endpoints (later phases)

The eventual policy covers the hosts in `platforms/xbox360/infra/x360-dns`:
`xemacs`, `xeas`, `xetgs`, `xexds`, `xncsi`, `notice.xbox.com`,
`nexus.passport.com`, `login.live.com`, `xuacs`, and the content, profile and
progress hosts. `sts`, `xam`, `xlink`, `msac` and `macs` are answered to the
primary but are not served yet. Phase 1 changes none of this.

## Rollback

1. Set `action=disable` in `OpenPak\setup.ini` and run the setup title, or remove
   the OpenPak `[Plugins]` slot manually.
2. Restore `launch.ini.openpak-original` if any unrelated edit is suspected.
3. Delete `Hdd:\OpenPak\` and the setup application folder; keep logs if needed.
4. Reboot through the exploit and verify the dashboard and one game.

No NAND or firmware restore is involved. Dynamic unload is not the recovery path;
disable the slot and reboot. If startup fails, use XeXMenu or another established
recovery route to edit the configuration without loading the module.

## Failure handling

Implemented in the Setup scaffold:

- Refuse to edit `launch.ini` if the module, active config or a free `[Plugins]`
  slot is missing, or if `setup.ini` is unreadable or malformed.
- Write `launch.ini.openpak-original` before the first edit and never overwrite it.
- Fill only an empty `pluginN` value; never replace a non-empty slot.
- Log the action, slot, backup and result to `openpak-setup.log`; leave
  `launch.ini` untouched on failure.
- Reset the one-shot action to `status` after each run.

Still planned:

- Write config to a temporary file, flush, then rename atomically; keep the
  previous copy. The scaffold's launch.ini write is direct.
- Do not fall through to Microsoft authentication when OpenPak is unavailable.
