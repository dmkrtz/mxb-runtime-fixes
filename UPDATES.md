# MXB Runtime Fixes - updates

MXB Runtime Fixes updates through its **own channel**, independent of every other plugin: the release [`updates`](https://github.com/dmkrtz/mxb-runtime-fixes/releases/tag/updates) of this repository. MXB-UI's update window (Settings > Interface > Updates, or the question at game start) reads it; nothing is installed without your OK.

| Channel | Description (signed) |
|---|---|
| Stable | <https://github.com/dmkrtz/mxb-runtime-fixes/releases/download/updates/fixes-update.json> |
| Preview | <https://github.com/dmkrtz/mxb-runtime-fixes/releases/download/updates/fixes-update-preview.json> |

The current version is the `version` in that file; the ZIP lies next to it in the same release. A version appears in Preview first and in Stable once it has been tested.

## Choosing the channel

Settings > Interface > Updates: one channel for all plugins, or per plugin under **Plugin Updates** (MXB-UI 1.1.3+). Stable is the default.

## What MXB-UI checks

- The description carries an ECDSA P-256 signature (`.sig` file or `sig` member); the public key is compiled into the plugin (src/ui.cpp) and pinned by MXB-UI per plugin id.
- SHA-256 and size of the ZIP must match; only the plugin's own files (`files` in `MXBUI_UPDATE_INFO`) are written.
- MXB Runtime Fixes uses exactly the same interface as any third-party plugin (`MXBUI_UpdateInfo`); see [Plugin updates for authors](https://github.com/dmkrtz/mxb-ui/blob/main/documentation/PLUGIN-UPDATES-FOR-AUTHORS.md).

## Release ZIP and update ZIP

The Stable release ZIP contains a `plugins` directory and licence notices. Extract it into the MX Bikes root directory. The smaller update ZIP contains `mxb_fixes.dlo` at its root. Extract that one into `plugins` with MX Bikes closed. The archives have different hashes. Use the matching release checksum list or signed update description. Restart the game for a new build to take effect.

## Installing by hand

Download the ZIP of the channel's `version` from the release `updates`, close the game, unpack it into the game's `plugins` folder (the entries of the ZIP are the plugin's files). Verify the ZIP against the SHA-256 in the matching channel description before extracting it.

## Older versions

Very old versions (see the README) still look at MXB-UI's release `updates`, a frozen copy kept only so they can reach a version with their own channel. Update once and they use this channel.
