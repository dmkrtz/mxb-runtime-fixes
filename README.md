# MXB Runtime Fixes

A plugin for [MX Bikes](https://mx-bikes.com/) that makes the game load faster and removes known crashes. Every speed fix
replaces a slow routine of the game with a faster one that gives the same result, and every crash fix closes a crash at the
exact spot where the faulty code is. Two of the crash fixes sit inside the physics; they are listed apart as **possible
gameplay changes**: the rider-position fix is on by default (since 1.0.13), the thin-fence fix is off and only runs if you switch it on.

One file, `mxb_fixes.dlo`, in the game's `plugins` folder (its notices in `plugins\mxb_fixes\licenses`). Its own download: the ZIP or
`MXB-Runtime-Fixes-Setup.exe` (the setup comes with Stable releases; MXB-UI is an option there; MXB-UI's setup offers this plugin as an option, too). Updates come through
[MXB-UI](https://github.com/dmkrtz/mxb-ui)'s update window from this repository's own channel; its settings are in the game's
**Settings > Plugins > MXB Runtime Fixes** (MXB-UI). Without MXB-UI the plugin
has a small menu of its own (**F7**).

## Memory alerts and crash protection

With MXB-UI 1.2.31, open **Settings > Plugins > MXB Runtime Fixes > Stability** in the menu. The page shows the current private memory of MX Bikes, its recent change, and the number of active guards. Check failed or delegated modules here before assuming a guard is active.

**Memory alerts** starts enabled. Turning it off leaves crash protection active. After two minutes on track, the plugin samples private memory every 30 seconds in a fixed 21-entry buffer. A rise of at least 10 MiB over ten minutes must span both halves and several increments. Each five-minute half must gain at least 3 MiB. At least six intervals must gain 128 KiB or more each. A single step above half the total gain rules out a trend. A gap longer than 45 seconds resets the sample window. The next run starts a new warm-up. A separate warning can appear when available system commit falls below both 256 MiB and 5% of the limit.

Alerts wait for a free menu or pit screen. **Later** pauses alerts of the same or lower severity for ten minutes. **OK** acknowledges that severity for the current UI session. A low-memory alert can still follow a trend alert. **View details** shows memory and the active guard count. **Mute alerts** changes the saved preference. To turn alerts back on, enable **Memory alerts** on the Stability page. A trend alone cannot identify a faulty plugin. Save your progress and restart if system memory is low.

The standalone F7 menu does not include this page. The guard count covers active crash modules, including startup patches. Failed modules and delegated protection are shown separately when present.

### Failed self-checks

An eligible performance module that fails a self-check in two completed sessions on the same game build and plugin version is switched off when the setting can be saved. A successful check clears the earlier failure. Crash guards are excluded. Restart after a failed check before trying to re-enable a module in settings.

## Only where it is needed

Every fix finds its place in the game's code by a **pattern of bytes** (with the jump distances and addresses inside left
open), not by a fixed address. The patterns cover what makes the code slow or faulty - for example the two divisions per byte
of the checksum. So a fix does nothing when:

- the place is **not there exactly once** ("not in this game build - left alone"): the game changed it, maybe fixed it itself ;
- **another plugin hooked it** first ("hooked by ... - left alone");
- the fix was detected in the game code ("fixed by ...").
- [mxbfix](https://github.com/xAmped/mxbfix) is present. Runtime Fixes skips the overlapping changes to avoid applying them twice. The status shows “protection unverified” because plugin presence alone cannot confirm which guards are enabled.

The patterns were made from the game's build **beta21g** and match exactly once in the Steam game and in the standalone game.

## The fixes

| Module | What the game does | What the fix does |
|---|---|---|
| **INI cache** (`ini_cache`) | Before every single value it reads from an INI file (records.ini, profile.ini ...) it opens the file to read its time and then walks the whole file line by line. Opening "Best laps" did that more than 50 000 times. | The file time is kept for 200 ms; every file is parsed once and read again only when it changed or was opened for writing. Same lookup rules as the game. |
| **Fast checksum** (`checksum`) | Its Fletcher-16 checksum does two divisions per byte. | The same checksum computed the usual fast way. |
| **libdeflate / zlib** (`zlib`) | The game's zlib 1.2.11 is built without optimisation. | Whole raw deflate blocks (inside track and model files) through libdeflate; crc32 optimised. Up to beta21f also inflate / inflate_fast optimised - since beta21g the game has zlib's assembly inflate_fast, which is left alone. |
| **Fast archive reading** (`archive_read`) | Protected mod archives are read writing two counters back to memory after every byte. | The same routine with the counters in registers - in memory only, never to disk. |
| **Archive RAM cache** (`archive_cache`) | A member of a `.pkz` archive is read, decoded and inflated anew every time it is needed (rider, helmet and tyre models of 25-45 MB again and again). | The bytes the game's loader produced are kept in RAM (768 MB in all, 64 MB per member) for the next read, while the archive file is unchanged. |
| **Mip levels on all cores** (`mip_threads`) | The smaller versions of every texture are computed pixel by pixel on the one main thread. | The same three pixel loops split over all CPU cores but one. |
| **No splash minimum time** (`splash`) | The start-up splash stays at least 3 seconds. | The minimum is set to 0. |
| **Menu animation length** (`anim_length`) | The rider's animation in the 3D menus plays for a fixed time (the config value `ui_animlength`), whatever it holds: a shorter clip freezes at its end, a longer one is cut off and jumps back. | The length is set to the clip's own length, `(frames - 1) / 30 FPS` - read from the game's model registry; one integer written, put back when switched off. |
| **Stall profiler** (`stall_profiler`, off) | - | Diagnostics: every hang of 150 ms or more of the main thread goes to `stalls.log`. |
| **Crash fixes** (`crash_gate_vertex`, `crash_trainer_series`, `crash_trainer_cleanup`) | Three known crashes (a render batch above 4 GB, a damaged ghost lap file, leaving a server join). | The faulty instructions corrected in memory - the fixes of mxbfix, found by pattern. Written at the game's start. |
| **Crash fixes found in MXB-UI reports** (`crash_join_bike`, `crash_texture_null`, `crash_tyre_lookup`, `crash_anim_phase`) | Four more crashes inside the game's own code: the Join button of the server info window hands the address of the chosen bike's name to the bike check where a bike number belongs (the record it computes lies terabytes away - only when the server's class text names an installed class); a texture without pixel data goes into the mip level builder, which reads from address 0, and the builder does not check the memory it asks for the next level (a size that overflows or memory the system cannot give writes to address 0); a tyre type that is not found takes its table index from a stack variable nothing has written (the bike model's tyre file name is then read from far outside the table); a NaN animation phase gets past the game's 0..1 clamp and the animation blend then reads its key table far outside the memory. | `crash_join_bike` / `crash_texture_null`: a check in front of the game's function (hook, switches at once). Join: the name is looked up among the installed bikes (case-insensitive) and the game's own check answers for that bike; if the name is not found, matches several bikes or a needed place is not found, an index that cannot be a bike is answered as the game answers a call without class texts ("allowed", else "not allowed" - the game opens its bike selection page). Texture: a texture without pixels (larger than 1x1), or whose next level block does not fit or cannot be had, builds no mip levels. Every ordinary call is passed on untouched. No network code, no timing, no physics. `crash_tyre_lookup`: the three places that take the unwritten stack variable load 0 (the first tyre type) - same-length patch, written at the game's start; only a lookup that failed (the game would crash) reads it. `crash_anim_phase`: the phase clamp compares so that NaN is set to 0 like a negative phase - a same-length patch at the game's start; every ordinary phase is unchanged. All four are on by default. |
| **Possible gameplay changes** (`crash_ground_nan` **on** since 1.0.13, `crash_fence_nan` **off**) | Two crashes in the physics (a rider position that is not a number, a thin fence). | The same kind of fix. They act only on a value that is not a number, but they sit in the physics, and a server or league may see any change there as a modification (might cause online bans - use wisely). The rider-position fix is on by default (MXB-UI issue #40); the thin-fence fix stays off. |

## Safety

The game's code is changed in memory only; no game file is touched. Where the changes are, how they are found and what is checked:

- **Found by pattern, exactly once.** Every spot is found by a byte pattern in the game's program (with wildcards). It must match
  **exactly once**; if it is not found, found twice, or another plugin already put a jump there, the spot is left alone and the log says why.
- **Compared with the game** (the function replacements: INI cache, checksum, zlib, archive reading, archive cache, mip levels). For
  its first calls every replacement runs next to the game's own function and the results are compared byte for byte; the game's result is
  the one used (not compared: the INI cache's 200 ms file time - a shortcut, not a result; archive reads above 16 MB and checksums of 1 MiB or more, which only
  the first smaller calls vouch for). Any difference switches the module back to the game's own code for good, and the log says so.
  When every comparison passed, the game build is noted (`[verified]` in the config) and later starts compare only a few calls.
- **Not compared, checked another way.** The splash fix writes only if the five bytes there are exactly the expected ones. The crash
  patches (all `crash_*` except the two guards) check **all** their spots first and write them together or not at all (rolled back if one fails), only at game start. The menu animation
  length finds the game's config value `ui_animlength` through the code that reads it: the text must stand once in the game, exactly one code place must load it in the expected way,
  and exactly one model / clip load with the matching operation number must stand right before it (the numbers differ between Steam and standalone by the same amount - that difference is checked, too). It then
  writes that one number, only in the menus (never in an event) and only while the configured time and the model data look plausible; it does not compare bytes at the target (it is data, not code), and puts the old value back.
- **The two crash guards** (`crash_join_bike`, `crash_texture_null`) are hooks in front of one game function each; their function is found by its first bytes (exactly once, not hooked by another plugin). They look at one argument (a bike
  index; a pixel pointer, and for a texture the size of the next level block) and only a value that would crash the game is answered differently - the join check looks the bike up by its name, else "not allowed" (the game's own bike
  selection page opens), the texture builder "nothing to do"; every other call goes straight on. The Join bike table, the bike count and the name buffer are found by byte patterns, too; once, some seconds into the game, the log notes whether the first and the last bike's name resolve to their own index. Not compared with the game (there is nothing to compare: the game's answer is a crash).
- **Nothing that matters online.** No fix touches the game's network code, lap times or timing. The two fixes inside the physics
  (`crash_ground_nan` - on by default since 1.0.13 -, `crash_fence_nan` - off) are labelled "possible gameplay change". The plugin tells the game it
  needs no telemetry (rate 3, the lowest).
- **Always on, whatever is switched:** hooks on `wglSwapBuffers` / `SwapBuffers` (the plugin's once-per-frame tick).
- **Two things that reach further than the fixes themselves:** with the INI cache or the stall profiler on, Windows' `CreateFile` is hooked for the
  whole game process (it only watches which files are opened and answers cache questions - every call is passed on); the stall profiler
  (off) briefly suspends the game's main thread every 15 ms while it hangs, to see where it is.
- **Without MXB-UI** the plugin has a small menu of its own (F7). While it is open it takes the keyboard and the mouse away from the
  game **and from other plugins** (it subclasses the game window and answers `GetAsyncKeyState` / `GetKeyState` / the DirectInput mouse with "nothing
  pressed"); with MXB-UI the settings are shown there and none of this happens. Without MXB-UI the F7 key is withheld from the game even while the menu is closed, and while the menu is open DirectInput **keyboards** (not only the mouse) are silenced.
- **Switching** takes effect at once: a switched-off module's hooks pass every call straight on to the game's own code (they are
  not removed, so another plugin's hook on the same function stays intact). The crash patches (not the two guards, which switch at once) take effect at the next game start and stay
  active until the game ends, also when switched off in between.
- The plugin is not reloaded while the game runs: a new version is used from the next game start.
- **Updates** come only through MXB-UI's update window (signed, SHA-256 and ECDSA P-256 checked by MXB-UI); this plugin never connects to the internet.
  Since 1.0.9 the update description comes from this repository's release `updates`
  (`https://github.com/dmkrtz/mxb-runtime-fixes/releases/download/updates/fixes-update(-preview).json`), signed with the plugin's
  **own** key - its public key is compiled in (`MXBUI_UPDATE_INFO` in `src/ui.cpp`). 1.0.8 and older still look at MXB-UI's
  release `updates` (MXB-UI's key), which offers them the same version.
  Since MXB-UI 1.1.3 the channel (Stable / Preview) can be chosen for this plugin alone: Settings > Interface > Updates > **Plugin Updates**.

## Updates

Runtime Fixes updates through its own channel, independent of MXB-UI and of every other plugin: the release [`updates`](https://github.com/dmkrtz/mxb-runtime-fixes/releases/tag/updates) of this repository.

- Stable: <https://github.com/dmkrtz/mxb-runtime-fixes/releases/download/updates/fixes-update.json>
- Preview: <https://github.com/dmkrtz/mxb-runtime-fixes/releases/download/updates/fixes-update-preview.json>

Each description is signed (`.sig`) with the plugin's own key; the public key and both addresses are compiled in (`MXBUI_UPDATE_INFO`, `src/ui.cpp`). MXB-UI's update window reads them (channel per plugin: Settings > Interface > Updates). The current versions are the `version` in the two files; Preview gets a version first, Stable follows once it has been tested.
Update page: [UPDATES.md](UPDATES.md). Publishing: `tools\Publish-Update.ps1 -Channel preview|stable -Zip <update zip>` (signs, checks the signature against the compiled-in key, uploads; deletes nothing). Version 1.0.8 and older still look at MXB-UI's release `updates` (frozen bridge).

## Files

`plugins\mxb_fixes\` (when the game folder is not writable - e.g. in `C:\Program Files` without administrator rights - `%LOCALAPPDATA%\MXBRuntimeFixes\` instead) holds the config (`mxb_fixes.ini`), the log (`mxb_fixes.log`, new at every game start), `loads.log`
(one line per load: how long, the track and bike, what the fixes did; trimmed above 1 MB) and, with the stall profiler on, `stalls.log`
(every hang with the game files that were open - **these can contain your Windows user name in their paths**; moved aside above 2 MB).
**Config file** (`mxb_fixes.ini`; the settings page writes it, edit by hand only with the game closed): `[modules]` one `id=1|0` line per fix (the ids in the tables above; a missing line means the default), `[menu]` `hotkey` (F1 ... F24, default `F7`; only for the own menu without MXB-UI) and `hint` (1 = show the hint that the menu exists, 0 = no), `[anim_length]` `fps` (1 ... 240, default 30: the frame rate the menu animation is stepped at). `[ui]` holds `memory_alerts=1` by default. Set it to `0` to silence both memory alerts. Sampling continues while the MXB-UI integration is active. `[failed_check]` stores the build marker for failed self-checks. `[verified]` (the game build a fix was checked against) and `[migrate]` (one-time changes, e.g. the gameplay fixes switched off once in 1.0.1 and the rider-position fix switched on once in 1.0.13) are kept by the plugin itself - leave them alone.

Nothing is sent anywhere. To uninstall, delete `mxb_fixes.dlo` (and a `mxb_fixes.dlo.old` an update may have left) and that folder - or use the uninstaller of the setup you installed it with: `Uninstall MXB Runtime Fixes.exe`, or `Uninstall MXB-UI.exe` (it asks whether MXB Runtime Fixes goes, too).

## Build

Windows x64, MinGW-w64 g++ - the same compiler as MXB-UI. The releases are built with **winlibs GCC 16.2.0 UCRT
posix-seh r3** (`g++ --version`: "MinGW-W64 x86_64-ucrt-posix-seh, built by Brecht Sanders, r3) 16.2.0"); with it the
build gives the release file byte for byte:

```powershell
.\build.ps1 -Gxx C:\path\to\mingw64\bin\g++.exe        # -> build\mxb_fixes.dlo
```

The workflow `.github/workflows/build.yml` runs the same script on GitHub's runners (started by hand on a version tag) and
signs the build provenance: `gh attestation verify mxb_fixes.dlo --repo dmkrtz/mxb-runtime-fixes`.

```
src/plugin.cpp             the MX Bikes plugin interface, log, config, module list, the pattern search
src/common.h               module registry and the safety pattern shared by all fixes
src/ui.cpp                 the settings in MXB-UI (mxbui_plugin_api.h)
src/overlay.cpp            the frame tick; the own menu (F7) without MXB-UI
src/fix_*.cpp, src/zfast.c one file per fix
src/filehooks.cpp          CreateFile hooks (INI cache: writes; profiler: files opened in a hang)
src/fix_crash.cpp          the crash patches (byte patches written at the game's start)
src/fix_crash_guard.cpp    the crash guards (hooks in front of a game function)
src/stalls.cpp, loadlog.cpp the stall profiler, the load log
lang/<code>.json           the plugin's own translations (de, es, fi, fr, it, pt, ru); tools/i18n-check.js checks them
tools/                     Publish-Release.ps1, Publish-Update.ps1 (release and update channel), i18n-check.js
tests/menu_host.cpp        a stand-in for the game (a window with OpenGL) to try the own menu without MX Bikes
third_party/               MinHook 1.3.4, zlib 1.2.11 (inflate part), libdeflate 1.26 (decompressor part), mxbfix's licence,
                           the licences of the MinGW-w64 runtime linked into the plugin (mingw-runtime/)
```

## Licence

Source-available: read, review and build to verify - see [LICENSE](LICENSE). Third-party parts: [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).

MX Bikes is made by PiBoSo. This project is not affiliated with PiBoSo.

### Switching from xAmped MXBFix

On Steam build 6B09C7BA, MXBFix 0.1.8 reported four overlapping fixes inactive while Runtime Fixes skipped them. Cancelling a second offline load reproduced MXB-UI #45. Close the game first. The source installer (build.ps1 -Install) offers to rename the verified 0.1.8 file to mxbfix.dlo.disabled. Copying a .dlo by hand leaves MXBFix in place. MXB-UI 1.2.31 also offers a separate Windows confirmation after you choose **Restart now** and the game has exited. It uses the Windows display language. Choosing No or waiting 45 seconds keeps both plugins. An existing backup prevents the rename. For an existing installation use PowerShell in this repository.

```powershell
.\tools\Switch-MxbFix.ps1 -Game 'C:\Program Files (x86)\Steam\steamapps\common\MX Bikes'
```

Add -WhatIf to preview or -Restore to undo. Restoring can bring the conflict back. Disabling MXBFix also stops its crash reporting and trainer repair. Settings and saved reports are retained. Other builds and existing backups are left alone. Check the Runtime Fixes startup log for module crash_trainer_cleanup on after restart.
