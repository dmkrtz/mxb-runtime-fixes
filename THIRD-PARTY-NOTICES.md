# Third-party notices

| What | Where | By | Licence |
|---|---|---|---|
| Crash fixes and their analysis (ported to search by pattern) | `src/fix_crash.cpp` | jay (xAmped) - mxbfix (github.com/xAmped/mxbfix) | MIT (`third_party/mxbfix/LICENSE.txt`) |
| Crash fingerprints / crash survey behind them | `src/fix_crash.cpp` | thomas4f - MXBMRP3 (github.com/thomas4f/mxbmrp3) | MIT |
| MinHook 1.3.4 | `third_party/minhook` | Tsuda Kageyu | BSD 2-Clause (`third_party/minhook/LICENSE.txt`) |
| Layout of the game's plugin interface structures (follows PiBoSo's `mxb_example.c` from the MX Bikes plugin SDK) | `src/mxb_api.h` | PiBoSo | the published plugin example of the game |
| Hacker Disassembler Engine (inside MinHook) | `third_party/minhook/src/hde` | Vyacheslav Patkov | BSD 2-Clause (in `third_party/minhook/LICENSE.txt`) |
| zlib 1.2.11 (inflate part) | `third_party/zlib` | Jean-loup Gailly, Mark Adler | zlib licence (`third_party/zlib/LICENSE`) |
| libdeflate 1.26 (decompressor part) | `third_party/libdeflate` | Eric Biggers | MIT (`third_party/libdeflate/COPYING`) |
| MinGW-w64 runtime, linked in statically (libgcc, libstdc++, winpthreads, CRT start-up code) | `build\mxb_fixes.dlo` | the GCC project, the MinGW-w64 project | libgcc / libstdc++: GPL 3 with the GCC Runtime Library Exception (no conditions on the plugin); winpthreads: MIT (+ BSD 3-Clause parts by Lockless Inc.); CRT start-up code: public domain / ZPL - texts in `third_party/mingw-runtime/` |
| MXB-UI plugin settings interface | `src/mxbui_plugin_api.h` | dmkrtz - MXB-UI | the interface header of MXB-UI, meant for other plugins |
