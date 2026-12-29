# Changelog - MXB Runtime Fixes

All notable changes, newest first.

## 1.0.16 - 2026-12-29
- New **Stability** page with MXB-UI 1.2.31. Check private memory, ten-minute growth and active crash guards. Memory alerts are on by default and can be turned off separately.
- Screen out isolated allocation spikes. A sustained rise can prompt a comparison run. A low system commit budget triggers a separate warning.
- Recover from worker startup failures and unavailable texture comparison buffers. Wake texture workers on shutdown.
- Failed settings writes roll back. A failed migration keeps the original settings. Invalid or duplicate boolean values are ignored.
- Optional performance modules that fail checks in two separate completed sessions on the same game and plugin build stay off until re-enabled. Crash guards are excluded.
- Correct the counts for delayed activation, removal and failed modules. Overlapping guards are marked unverified when xAmped MXBFix is present. The crash in MXB-UI #45 remains under investigation.
- The source installation helper offers a reversible, opt-in rename for the verified xAmped MXBFix 0.1.8 file. Loading Runtime Fixes alone leaves it in place.

## 1.0.15 - 2026-12-26
- **Animation phase fix is now actually written** (`crash_anim_phase`, on by default; MXB-UI issue #36): since 1.0.13 the plugin found the spot in the game but never wrote the patch, because the module was not wired to the patch writer like the other crash fixes. It is now written at the game start. Not yet confirmed in a game run.

## 1.0.14 - 2026-12-26
- **Settings text corrected**: the note under "Possible gameplay changes" said both fixes are off by default; it now says that the rider position fix (`crash_ground_nan`) is on by default (since 1.0.13) and only the fence contact fix is off - in all 7 languages. No change in what the plugin patches.

## 1.0.13 - 2026-12-22
- **Animation phase (crash while riding)** (`crash_anim_phase`, on; MXB-UI issue #36): the game's "set animation phase" clamps to 0..1 with a comparison that lets NaN through; the animation blend then turns NaN into the index INT_MIN and reads its key table far outside the memory (`mxbikes.exe+0x268700`, quaternion dot). A NaN phase is now set to 0 like a negative one. A byte patch found by pattern (exactly once, else left alone). Which caller produces the NaN is not known.
- **`crash_texture_null` also guards the next mip level block** (MXB-UI issue #38, write to address 0 at `mxbikes.exe+0x25619f`): the game allocates the next level's block (width/2 * height/2 * channels, twice with alpha coverage) without checking the result. A size that does not fit its 32-bit arithmetic, or a block the system cannot give, leaves that texture empty instead of crashing. Whether that crash came from low memory or from an oversized texture is not known. Only textures that go through the game's level builder are covered.
- MXB-UI issue #40 (`mxbikes.exe+0x1f1ba3`) is the rider-position crash that `crash_ground_nan` fixes ; it is now **on by default** (older configs switched on once; it can be switched off again). `crash_fence_nan` stays off.

## 1.0.12 - 2026-12-22
- **Joining a server (crash), better answer** (`crash_join_bike`, MXB-UI issue #18): the Join button hands the game's bike check the address of the buffer that holds the chosen bike's name where a bike number belongs. Instead of only answering "not allowed" (which opens the bike selection), the plugin now looks up the bike by that name (case-insensitive, among all installed bikes) and lets the game's own check answer for it. If the name is not found, matches more than one bike or any needed place is not found, the answer is the same as before. Some seconds into the game the log notes once whether the first and the last bike's name resolve to their own index. The buffer, the bike table and the bike count are found by byte patterns (Steam and standalone), nothing fixed. Checked in the Steam game: the places are found and the names of the first and last bike resolve to their own index; the online Join itself is not tested.

## 1.0.11 - 2026-12-18
- **Three more crash fixes** for crashes reported through MXB-UI (found by pattern, exactly once, else left alone):
  - `crash_tyre_lookup` - **Unknown tyre type (loading a bike)** (on): the game's lookup of a tyre type by name took its index from a stack variable that nothing had written when the name was not found; the leftover value was then used as an index into the tyre records and the file name of the bike model's tyres was read from far outside the table (crash in the C runtime's `sprintf`, MXB-UI issue #30). The three places now take 0 (the first tyre type). Same kind of fix as `crash_trainer_series`.
  - `crash_join_bike` - **Joining a server (crash)** (on): the Join handler of the server info window passes the address of a text buffer to the bike check where a bike number belongs (the game keeps its low 32 bits as the index and reads the bike table record at index * 0x4334 - terabytes away; MXB-UI issue #18, only for servers whose class text names an installed class). For an index that cannot be a bike (negative, 65536 or more, record not readable) the check answers what the game answers without ever reading the index: "allowed" when both class texts are empty, else "not allowed" (the game opens its bike selection page). A hook; every call with a real bike number is passed on.
  - `crash_texture_null` - **Texture without pixels (crash while loading)** (on): the game's texture upload / mip level builder never checks its pixel pointer; with none, the first averaging loop read address 0 + one row (MXB-UI issue #20). A call without pixel data for a texture larger than 1x1 now returns without building mip levels. A hook; only that call is changed.
- The settings pages show the crash guards' state correctly (they switch at once, unlike the byte patches) and count them as active; the crash page and the module list name the new fixes.
- Own update channel documented per plugin: README "Updates", `UPDATES.md`, the per-plugin channel in MXB-UI 1.1.3+ (Settings > Interface > Updates > Plugin Updates); `tools/Publish-Update.ps1` / `tools/Publish-Release.ps1` publish to it (docs and tools only, nothing in the plugin).
- Translations completed: the texts missing in the language files were added in all seven languages; `tools/i18n-check.js` checks files, placeholders and the texts in the source.
- `crash_trainer_cleanup` (MXB-UI issue #33, crash at `mxbikes.exe+0x11d6d3`) was checked against beta21g: its two patterns match exactly once in the Steam and in the standalone build, the faulting instruction is the one the fix guards - the reporter had removed the plugin.

## 1.0.10 - 2026-12-15
- **Own translations**: the plugin brings its texts in German, French, Spanish, Italian, Portuguese, Russian and Finnish itself - MXB-UI 1.1.0 and newer shows its settings pages in the interface language.

## 1.0.9 - 2026-12-14
- **Own update channel**: updates come from its own releases, signed with its own key.
- Author shown as insane / dmkrtz.

## 1.0.8 - 2026-12-14
- **A module whose hooks cannot all be switched on stays off** (never half enabled): the result of every hook is checked; one that fails takes the module's other hooks back off and says so in the log.
- Credits: the layout of the game's plugin interface structures follows PiBoSo's `mxb_example.c`; MinHook's disassembler (Hacker Disassembler Engine) by Vyacheslav Patkov.

## 1.0.7 - 2026-12-14
- **Menu animation length is found by patterns that must match exactly once** (the text `ui_animlength`, the one code place that reads it, the one model / clip load before it with the matching operation number) - before, the first plausible hit counted. This also makes it work in the **standalone** game (it stayed off there before: the operation numbers differ from Steam's by a constant that is now checked).
- **Config and logs in a protected game folder:** when `plugins\mxb_fixes\` cannot be written (a game in C:\Program Files that does not run as administrator), they go to `%LOCALAPPDATA%\MXBRuntimeFixes\` - before, they were silently never saved.

## 1.0.6 - 2026-12-14
- Documentation made complete and exact (README "Safety" and "Files"): how every spot is found and checked, which fixes are compared with the game and which are checked another way, that `CreateFile` is hooked for the whole game while the INI cache or the stall profiler is on, that the stall profiler briefly suspends the main thread, that without MXB-UI the F7 menu takes the keyboard and mouse (also from other plugins) while it is open, that the plugin tells the game it needs no telemetry (rate 3), and what is in `stalls.log` (file paths, they can contain the Windows user name).
- `stalls.log` is moved aside above 2 MB (it had no limit).
- The licence text of MXBMRP3 (MIT), credited in the notices, is now in `third_party/mxbmrp3/`.

## 1.0.5 - 2026-12-14
- New module **Menu animation length** (`anim_length`, on by default; moved here from MXB-UI): the rider's animation in the 3D menus (main menu, bike selection ...) plays for a fixed time, the game's config value `ui_animlength`, whatever the animation holds - shorter clips froze at their end, longer ones were cut off and jumped back. The module reads the frame count of the clip that plays (the game's own model registry) and sets the length to `(frames - 1) / 30 FPS`, so the animation plays exactly once, start to end. Only one integer of the game is written (and put back when the module is switched off); no hooks; a game build whose code does not match is left alone. The frame rate can be set in `mxb_fixes.ini` (`[anim_length] fps=30`).

## 1.0.4 - 2026-12-12
- Updates through MXB-UI: MXB-UI's update window offers this plugin's updates (its own signed package fixes-update(-preview).json; used from the next game start).

## 1.0.3 - 2026-12-11
- The module for protected mod archives is called "Fast archive reading" (`archive_read`); its switch and checked game builds are taken over once from the old name.

## 1.0.2 - 2026-12-11
- loads.log keeps its newest half when it grows above 1 MB (checked once per game start).
- Licences: the texts of the MinGW-w64 runtime linked into the plugin (winpthreads, GCC Runtime Library Exception) in `third_party/mingw-runtime/`; MinHook named as 1.3.4 (the vendored version).
- Docs: the compiler the releases are built with; mip levels use all cores but one; which reads are not compared with the game.

## 1.0.1 - 2026-12-11
- New section **Possible gameplay changes (might cause online bans - use wisely)**: the two crash fixes inside the physics (rider position, thin fence) are listed there and are off by default - also switched off once in existing configs.
- Credits: the MinGW-w64 runtime that is linked into the plugin.
- Docs: the README no longer says "no gameplay changes".

## 1.0.0 - 2026-12-11
- First release as a plugin of its own, shipped and updated with MXB-UI; the settings are in MXB-UI (Settings > Plugins > MXB Runtime Fixes), the own menu (F7) only without MXB-UI.
- Every fix finds its place by a pattern of the game's bytes (made from beta21g, Steam and standalone) instead of a fixed address, and only where the slow or faulty code is still there exactly once. Hooked by another plugin or fixed already: left alone, the settings say by whom.
- Crash fixes (from mxbfix, by pattern) moved here from MXB-UI: rider position, crash after riding out, thin fence, damaged ghost lap file, leaving a server join. With mxbfix.dlo in the plugins folder they are left to it.
- zlib: since beta21g the game has zlib's assembly inflate_fast (fast already) - it is left alone; whole raw deflate blocks still go through libdeflate, checked against the game's own inflate.
- Built with MinGW-w64 (like MXB-UI) instead of Visual Studio.
