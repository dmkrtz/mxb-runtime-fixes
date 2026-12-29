// MXB Runtime Fixes - the plugin the game loads (mxb_fixes.dlo): log, config, the module list,
// and the MX Bikes plugin interface. The fixes themselves are in the other files, one per module.
#include "common.h"
#include "health.h"
#include "mxb_api.h"

#include <MinHook.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <vector>
#include <mutex>

#define EXPORT extern "C" __declspec(dllexport)

namespace {
std::string g_dataDir, g_pluginsDir, g_configIni, g_buildKey;

fx::Module g_modules[] = {
    {"ini_cache", "INI cache", "INI files are parsed once instead of re-read for every value (Best laps, menus)", true, ini::install, ini::stats, 1},
    {"checksum", "Fast checksum", "the game's Fletcher-16 checksum without two divisions per byte (menu hitches)", true, checksum::install, checksum::stats, 1},
    {"zlib", "Faster unpacking", "whole compressed blocks of tracks and models through libdeflate, crc32 optimised; up to beta21f also the game's slow zlib inflate (loading)", true, zlibfix::install,
     zlibfix::stats, 2 | 8},   // (inflate and libdeflate; inflate_fast and crc32 are compared too, but not every game start calls them)
    {"archive_read", "Fast archive reading", "protected mod archives are read with the routine's counters kept in registers (loading)", true, arcread::install, arcread::stats, 1},
    {"archive_cache", "Archive RAM cache", "members read from .pkz archives are kept in RAM (up to 768 MB) for the next read", true, archive_cache::install,
     archive_cache::stats, 1},
    {"mip_threads", "Mip levels on all cores", "texture mip levels are computed on all CPU cores instead of one (loading)", true, mipfast::install,
     mipfast::stats, 7},
    {"splash", "No splash minimum time", "the start-up splash goes as soon as the game is ready (instead of at least 3 s)", true, splash::install, nullptr, 0},
    {"anim_length", "Menu animation length", "the rider's animation in the 3D menus plays exactly once, start to end - the game's fixed ui_animlength froze or cut it", true, animlength::install,
     animlength::stats, 0},
    {"stall_profiler", "Stall profiler", "diagnostics: writes every hang of 150 ms or more of the game's main thread to stalls.log", false, stalls::install,
     stalls::stats, 0},
    // crash fixes (from mxbfix, by pattern - fix_crash.cpp): written at the game's start, switching takes effect at the next start
    {"crash_ground_nan", "Rider position (crash while riding)", "possible gameplay change (might cause online bans): a rider position that is not a number no longer reads the ground far outside the map (mxbfix: ground-nan-guard)", true, crashfix::install, nullptr, 0},
    {"crash_gate_vertex", "Crash right after riding out", "a render batch's 64-bit addresses are read as 64-bit (mxbfix: gate-vertex-pointer)", true, crashfix::install, nullptr, 0},
    {"crash_fence_nan", "Bike blow-up at a thin fence", "possible gameplay change (might cause online bans): a contact depth that is not a number is skipped like a negative one (mxbfix: fence-contact-nan)", false, crashfix::install, nullptr, 0},
    {"crash_trainer_series", "Damaged ghost lap file (track loading)", "a damaged trainer file's series lookup decides, not an uninitialised index (mxbfix: trainer-series-lookup)", true, crashfix::install, nullptr, 0},
    {"crash_trainer_cleanup", "Leaving or cancelling a server join", "the trainer cleanup runs once, not again on destroyed objects (mxbfix: trainer-cleanup-reset)", true, crashfix::install, nullptr, 0},
    {"crash_tyre_lookup", "Unknown tyre type (loading a bike)", "a tyre type that is not found takes the first tyre type, not a leftover stack value that crashed the game while it loaded the bike's model", true, crashfix::install, nullptr, 0},
    {"crash_anim_phase", "Animation phase (crash while riding)", "an animation phase that is not a number is set to 0 like a negative one, not stored: the animation blend no longer reads its key table far outside the memory (MXB-UI issue #36)", true, crashfix::install, nullptr, 0},
    // crash guards: a check in front of a game function (hooks - they switch at once)
    {"crash_join_bike", "Joining a server (crash)", "the bike check of the Join button gets the name of the chosen bike where a bike number belongs (a text address): the name is turned into the bike's index; if that is not possible the check answers 'not allowed' (bike selection opens) as before", true, crashguard::installJoin, crashguard::stats, 0},
    {"crash_texture_null", "Texture without pixels (crash while loading)", "no mip levels are built for a texture whose pixel data is missing, which crashed the game while it loaded", true, crashguard::installTexture, crashguard::stats, 0},
};
}  // namespace

FILE* g_log = nullptr;
std::mutex g_logMx;

void logf(const char* fmt, ...) {
    std::lock_guard<std::mutex> lk(g_logMx);
    if (!g_log) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(g_log, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

namespace fx {
Module* modules() { return g_modules; }
int moduleCount() { return (int)(sizeof g_modules / sizeof g_modules[0]); }
Module& module(const char* id) {
    for (Module& m : g_modules) if (!strcmp(m.id, id)) return m;
    return g_modules[0];
}
unsigned char* exe() { return (unsigned char*)GetModuleHandleW(nullptr); }
const std::string& dataDir() { return g_dataDir; }
const std::string& buildKey() { return g_buildKey; }

int cfgInt(const char* section, const char* key, int def) { return (int)GetPrivateProfileIntA(section, key, def, g_configIni.c_str()); }
std::string cfgStr(const char* section, const char* key, const char* def) {
    char b[256] = "";
    GetPrivateProfileStringA(section, key, def, b, sizeof b, g_configIni.c_str());
    return b;
}
bool cfgSet(const char* section, const char* key, const char* value) {
    if (WritePrivateProfileStringA(section, key, value, g_configIni.c_str())) return true;
    logf("config: could not save [%s] %s (Windows %lu)", section, key, GetLastError());
    return false;
}

bool readable(const void* p, size_t n) {
    const unsigned char* q = (const unsigned char*)p;
    const unsigned char* const e = q + n;
    while (q < e) {
        MEMORY_BASIC_INFORMATION mi;
        if (!VirtualQuery(q, &mi, sizeof mi) || mi.State != MEM_COMMIT || (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !mi.Protect) return false;
        q = (const unsigned char*)mi.BaseAddress + mi.RegionSize;
    }
    return true;
}
std::string moduleAt(const void* p) {
    HMODULE m = nullptr;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)p, &m) || !m) return "";
    char path[MAX_PATH] = "";
    GetModuleFileNameA(m, path, MAX_PATH);
    const char* s = strrchr(path, 0x5c);   // (the last backslash)
    return s ? s + 1 : path;
}
// loaded, or in the plugins folder (the game loads the plugins in name order: mxbfix.dlo comes after mxb_fixes.dlo)
std::string knownFixPlugin() {
    static const char* const kKnown[] = {"mxbfix.dlo"};
    const std::string& plugins = g_pluginsDir;
    for (const char* k : kKnown) {
        if (GetModuleHandleA(k)) return k;
        const DWORD attrs = GetFileAttributesA((plugins + "\\" + k).c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY)) return k;
    }
    return "";
}

namespace {
// The game's code in memory (the executable sections of mxbikes.exe).
struct Range { unsigned char* lo; unsigned char* hi; };
int codeRanges(Range* out, int max) {
    unsigned char* base = exe();
    auto* nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    int n = 0;
    for (int i = 0; i < nt->FileHeader.NumberOfSections && n < max; ++i)
        if ((sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) && sec[i].Misc.VirtualSize && readable(base + sec[i].VirtualAddress, sec[i].Misc.VirtualSize))
            out[n++] = {base + sec[i].VirtualAddress, base + sec[i].VirtualAddress + sec[i].Misc.VirtualSize};
    return n;
}
// "48 8b ?? 05": bytes and a mask (0 = any)
struct Pat { std::vector<unsigned char> b, m; };
Pat parse(const char* s) {
    Pat p;
    for (const char* q = s; *q;) {
        while (*q == ' ') ++q;
        if (!*q) break;
        if (q[0] == '?') { p.b.push_back(0); p.m.push_back(0); q += 2; continue; }
        unsigned v = 0;
        sscanf(q, "%2x", &v);
        p.b.push_back((unsigned char)v); p.m.push_back(1); q += 2;
    }
    return p;
}
bool matchAt(const unsigned char* at, const Pat& p) {
    for (size_t i = 0; i < p.b.size(); ++i) if (p.m[i] && at[i] != p.b[i]) return false;
    return true;
}
// the pattern's places in the game's code, up to 2 (the first in *first); the first byte of the pattern must be fixed
int count(const Pat& p, unsigned char** first) {
    Range r[16];
    const int k = codeRanges(r, 16);
    int found = 0;
    size_t lead = 0;
    while (lead < p.m.size() && !p.m[lead]) ++lead;   // (a pattern may start with ?? - search by its first fixed byte)
    if (lead == p.m.size()) return 0;
    for (int i = 0; i < k && found < 2; ++i)
        for (unsigned char* q = r[i].lo + lead; q + p.b.size() - lead <= r[i].hi;) {
            q = (unsigned char*)memchr(q, p.b[lead], (size_t)(r[i].hi - q) - (p.b.size() - lead) + 1);
            if (!q) break;
            if (matchAt(q - lead, p) && ++found == 1) *first = q - lead;
            if (found >= 2) break;
            ++q;
        }
    return found;
}
}  // namespace

unsigned char* findUnique(const char* pattern, int* howOften) {
    const Pat p = parse(pattern);
    unsigned char* first = nullptr;
    const int c = p.b.empty() ? 0 : count(p, &first);
    if (howOften) *howOften = c;
    return c == 1 ? first : nullptr;
}

int findAll(const char* pattern, unsigned char** out, int max) {
    const Pat p = parse(pattern);
    Range r[16];
    const int k = codeRanges(r, 16);
    size_t lead = 0;
    while (lead < p.m.size() && !p.m[lead]) ++lead;
    if (lead == p.m.size()) return 0;
    int found = 0;
    for (int i = 0; i < k && found < max; ++i)
        for (unsigned char* q = r[i].lo + lead; q + p.b.size() - lead <= r[i].hi && found < max;) {
            q = (unsigned char*)memchr(q, p.b[lead], (size_t)(r[i].hi - q) - (p.b.size() - lead) + 1);
            if (!q) break;
            if (matchAt(q - lead, p)) out[found++] = q - lead;
            ++q;
        }
    return found;
}

bool sitesKnown(Module& m, Site* sites, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        Site& s = sites[i];
        int c = 0;
        s.at = findUnique(s.pattern, &c);
        if (s.at) { s.at += s.offset; continue; }
        // hooked by another plugin? The same pattern with its first 5 bytes open (a jmp rel32 written over them) - found once,
        // and there is a jump: another plugin owns this function, it is left alone
        if (!c) {
            std::string open = s.pattern;
            for (int k = 0, pos = 0; k < 5 && pos + 2 <= (int)open.size(); ++k, pos += 3) { open[pos] = '?'; open[pos + 1] = '?'; }
            int c2 = 0;
            unsigned char* p = findUnique(open.c_str(), &c2);
            if (p && (p[0] == 0xE9 || p[0] == 0xEB || (p[0] == 0xFF && p[1] == 0x25))) {
                const unsigned char* to = p[0] == 0xE9 ? p + 5 + *(const int*)(p + 1) : p[0] == 0xEB ? p + 2 + (signed char)p[1] : nullptr;
                if (to && to[0] == 0xFF && to[1] == 0x25) {   // (MinHook: a relay jump [rip+0] -> the detour)
                    const unsigned char* const* slot = (const unsigned char* const*)(to + 6 + *(const int*)(to + 2));
                    if (readable(slot, 8)) to = *slot;
                }
                const std::string who = to ? moduleAt(to) : "";
                m.state = kForeign;
                strncpy(m.who, who.empty() ? "another plugin" : who.c_str(), sizeof m.who - 1);
                logf("%s: exe+0x%X is hooked by %s already - left alone", m.id, (unsigned)(p - exe()), m.who);
                return false;
            }
        }
        m.state = kUnknownBuild;
        logf("%s: site %d of %d %s in this game build - left alone", m.id, (int)i + 1, (int)n, c > 1 ? "is there more than once" : "is not there");
        return false;
    }
    for (size_t i = 0; i < n; ++i) logf("%s: site %d at exe+0x%X", m.id, (int)i + 1, (unsigned)(sites[i].at - exe()));
    return true;
}
bool hook(Module& m, void* target, void* detour, void** original) {
    const MH_STATUS s = MH_CreateHook(target, detour, original);
    if (s == MH_OK) { m.targets.push_back(target); return true; }
    m.state = kHookFailed;
    logf("%s: hook at %p failed (%s)", m.id, target, MH_StatusToString(s));
    return false;
}
bool setLive(Module& m, bool on) {
    if (on) {
        if (m.failed) { logf("%s: cannot be switched on: a check failed earlier in this session", m.id); return false; }
        if (m.running) return true;
        if (!m.installedOnce) {
            m.installedOnce = true;
            try { m.install(m); }
            catch (...) {
                m.off = true; m.failed = true;
                logf("%s: exception during installation, leaving module off", m.id);
                return false;
            }
        }
        if (m.failed) { m.off = true; return false; }
        if (m.state != kInstalled) { logf("%s: cannot be switched on (state %d)", m.id, m.state.load()); return false; }
        m.off = false;
        try { if (m.toggled) m.toggled(true); }
        catch (...) { m.failed = true; logf("%s: activation callback failed", m.id); }   // (caches, patches, watch threads: before the hooks take calls)
        if (m.failed) { m.off = true; m.running = false; if (m.toggled) try { m.toggled(false); } catch (...) { m.failed = true; logf("%s: cleanup failed", m.id); } return false; }
        // every hook of the module must go on - one that fails takes the module back off (never half enabled)
        size_t on = 0; MH_STATUS bad = MH_OK;
        for (void* t : m.targets) { const MH_STATUS st = MH_EnableHook(t); if (st != MH_OK && st != MH_ERROR_ENABLED) { bad = st; break; } on++; }
        if (bad != MH_OK) {
            for (size_t i = 0; i < on; i++) MH_DisableHook(m.targets[i]);
            m.off = true; m.failed = true;
            if (m.toggled) try { m.toggled(false); } catch (...) { m.failed = true; logf("%s: cleanup failed", m.id); }
            logf("%s: a hook could not be switched on (MinHook %d) - the module stays off", m.id, (int)bad);
            return false;
        }
        m.running = true;
        logf("%s: on", m.id);
        return true;
    }
    if (!m.running) return true;
    // The hooks stay in place: a switched-off module passes every call straight on to the game's own
    // code (m.off). Disabling them would write the game's bytes back over another plugin's hook on the same function.
    m.off = true;
    if (m.toggled) try { m.toggled(false); } catch (...) { m.failed = true; logf("%s: cleanup failed", m.id); }
    m.running = false;
    logf("%s: off", m.id);
    return !m.failed;
}
void recordChecks(const Module& m, const std::string& build) {
    if (!m.needBits || !m.installedOnce || !strncmp(m.id, "crash_", 6) || build.empty()) return;
    if (!m.failed && !m.noted) return;
    const auto previous = cfgStr("failed_check", m.id, "");
    if (!m.failed) {
        if (!previous.empty()) cfgSet("failed_check", m.id, nullptr);
        return;
    }
    const std::string key = build + "/" MXB_FIXES_VERSION;
    if (previous != key) { cfgSet("failed_check", m.id, key.c_str()); return; }
    if (cfgSet("modules", m.id, "0")) {
        cfgSet("failed_check", m.id, nullptr);
        logf("%s: failed twice on %s, switched off until manually enabled", m.id, key.c_str());
    }
}
void pass(Module& m, int bit, const char* what) {
    const int now = m.passed.fetch_or(bit) | bit;
    logf("%s: %s: checked against the game's own code, all equal", m.id, what);
    if ((now & m.needBits) == m.needBits && !m.failed && !m.noted.exchange(true)) {
        if (!m.known) cfgSet("verified", m.id, g_buildKey.c_str());
        // A concurrent comparison can fail while the successful check is being saved.
        if (m.failed) { cfgSet("verified", m.id, ""); return; }
        logf("%s: every check passed for game build %s%s", m.id, g_buildKey.c_str(), m.known ? "" : " - noted (later starts compare only a few calls)");
    }
}
void fail(Module& m, const char* what) {
    m.off = true;
    if (m.failed.exchange(true)) return;
    strncpy(m.failNote, what, sizeof m.failNote - 1);
    m.noteReady = true;
    cfgSet("verified", m.id, "");
    logf("%s: %s - module disabled for this session", m.id, what);
}
}  // namespace fx

namespace {
std::string makeBuildKey() {
    auto* base = fx::exe();
    auto* nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    char b[64];
    snprintf(b, sizeof b, "%08lx-%08lx", (unsigned long)nt->FileHeader.TimeDateStamp, (unsigned long)nt->OptionalHeader.SizeOfImage);
    return b;
}
// A first start: the config with every switch in it, so it can be read and edited by hand too.
void writeDefaultConfig() {
    if (GetFileAttributesA(g_configIni.c_str()) != INVALID_FILE_ATTRIBUTES) return;
    FILE* f = fopen(g_configIni.c_str(), "w");
    if (!f) return;
    fputs("; MXB Runtime Fixes - 1 = on, 0 = off. Changes apply at once (the menu writes them too).\n"
          "; The same switches are in the in-game menu (hotkey below).\n[modules]\n", f);
    for (const fx::Module& m : g_modules) fprintf(f, "; %s\n%s=%d\n", m.about, m.id, m.defaultOn ? 1 : 0);
    fputs("\n[menu]\n; F1 ... F12 (the game itself uses F5, F9, F10 and F11)\nhotkey=F7\n; the hint with the hotkey shown for a few seconds after the game started\nhint=1\n"
          "\n; game builds whose replaced functions passed every comparison with the game's own code (written by the plugin)\n[verified]\n", f);
    fclose(f);
}
// The side effects of switching a module (caches, patches, the profiler's threads) live in their parts.
void wireModules() {
    fx::module("ini_cache").toggled = ini::toggled;
    fx::module("archive_cache").toggled = archive_cache::toggled;
    fx::module("splash").toggled = splash::toggled;
    fx::module("anim_length").toggled = animlength::toggled;
    fx::module("zlib").toggled = zlibfix::toggled;
    fx::module("stall_profiler").toggled = stalls::toggled;
    fx::module("crash_ground_nan").toggled = [](bool on) { crashfix::toggled(fx::module("crash_ground_nan"), on); };
    fx::module("crash_gate_vertex").toggled = [](bool on) { crashfix::toggled(fx::module("crash_gate_vertex"), on); };
    fx::module("crash_fence_nan").toggled = [](bool on) { crashfix::toggled(fx::module("crash_fence_nan"), on); };
    fx::module("crash_trainer_series").toggled = [](bool on) { crashfix::toggled(fx::module("crash_trainer_series"), on); };
    fx::module("crash_trainer_cleanup").toggled = [](bool on) { crashfix::toggled(fx::module("crash_trainer_cleanup"), on); };
    fx::module("crash_tyre_lookup").toggled = [](bool on) { crashfix::toggled(fx::module("crash_tyre_lookup"), on); };
    fx::module("crash_anim_phase").toggled = [](bool on) { crashfix::toggled(fx::module("crash_anim_phase"), on); };
}
}  // namespace

// ---------- the game's plugin interface ----------
namespace { bool g_started = false; }
EXPORT char* GetModID() { return (char*)"mxbikes"; }
EXPORT int GetModDataVersion() { return 8; }
EXPORT int GetInterfaceVersion() { return 9; }

EXPORT int Startup(char* /*szSavePath*/) {
    const int kRate = 3;   // telemetry rate asked from the game: 10 Hz, the lowest (the telemetry is not used)
    if (g_started) return kRate;
    g_started = true;
    char path[MAX_PATH];
    HMODULE self = nullptr;
    // (pinned: the game's code jumps into this file from now on, it must never be unloaded)
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCSTR)&Startup, &self);
    GetModuleFileNameA(self, path, MAX_PATH);
    std::string dir(path);
    dir = dir.substr(0, dir.find_last_of("\\/"));
    g_pluginsDir = dir;
    g_dataDir = dir + "\\mxb_fixes";
    CreateDirectoryA(g_dataDir.c_str(), nullptr);
    {   // the plugins folder of a game in C:\Program Files is not writable for a game that does not run as administrator: config and logs go to
        // %LOCALAPPDATA%\MXBRuntimeFixes then (else they would silently never be saved)
        const std::string probe = g_dataDir + "\\.write-test";
        if (FILE* t = fopen(probe.c_str(), "wb")) { fclose(t); remove(probe.c_str()); }
        else {
            char la[MAX_PATH] = "";
            if (GetEnvironmentVariableA("LOCALAPPDATA", la, MAX_PATH)) {
                g_dataDir = std::string(la) + "\\MXBRuntimeFixes";
                CreateDirectoryA(g_dataDir.c_str(), nullptr);
            }
        }
    }
    g_configIni = g_dataDir + "\\mxb_fixes.ini";
    g_log = fopen((g_dataDir + "\\mxb_fixes.log").c_str(), "w");
    g_buildKey = makeBuildKey();
    logf("MXB Runtime Fixes %s starting - game build %s", MXB_FIXES_VERSION, g_buildKey.c_str());
    writeDefaultConfig();
    for (const char* name : {"mxbfix.dlo", "overhaul64.dlo", "mxb_fpvdrone.dlo", "mxb_htmlui.dlo"}) {
        const DWORD a = GetFileAttributesA((g_pluginsDir + "\\" + name).c_str());
        if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY))
            logf("compatibility: %s %s", name, GetModuleHandleA(name) ? "loaded at startup" : "present, load status unknown");
    }

    if (MH_Initialize() != MH_OK) { logf("ERROR: MinHook could not be initialised - nothing is changed"); return kRate; }
    wireModules();
    const bool inUi = ui::start();   // MXB-UI there: the settings in its Settings > Plugins, no own menu
    overlay::install(!inUi);         // (its own hooks: enabled there, not by the modules)
    // 1.0.3: the module "rc4" is called "archive_read" - its switch and its checked builds taken over once
    {
        const std::string was = fx::cfgStr("modules", "rc4", "");
        const std::string ver = fx::cfgStr("verified", "rc4", "");
        for (const char* section : {"modules", "verified"}) {
            const auto& prior = !strcmp(section, "modules") ? was : ver;
            if (prior.empty()) continue;
            if (!fx::cfgStr(section, "archive_read", "").empty() || fx::cfgSet(section, "archive_read", prior.c_str()))
                fx::cfgSet(section, "rc4", nullptr);
        }
    }
    // 1.0.1: the fixes that touch the physics are off by default - switched off once in older configs
    if (!fx::cfgInt("migrate", "gameplay_off", 0)) {
        if (fx::cfgSet("modules", "crash_ground_nan", "0") && fx::cfgSet("modules", "crash_fence_nan", "0"))
            fx::cfgSet("migrate", "gameplay_off", "1");
    }
    // 1.0.13: the rider-position fix (MXB-UI issue #40) is on by default - switched on once in older configs
    if (!fx::cfgInt("migrate", "ground_nan_on", 0)) {
        if (fx::cfgInt("migrate", "gameplay_off", 0) && fx::cfgSet("modules", "crash_ground_nan", "1"))
            fx::cfgSet("migrate", "ground_nan_on", "1");
    }
    for (fx::Module& m : g_modules) {
        const bool want = fx::cfgInt("modules", m.id, m.defaultOn ? 1 : 0) != 0;
        m.known = m.needBits && fx::cfgStr("verified", m.id, "") == g_buildKey;
        if (!want) { logf("%s: off (config)", m.id); continue; }
        if (m.known) logf("%s: this game build passed every check before - comparing only a few calls", m.id);
        fx::setLive(m, true);
    }
    for (const fx::Module& m : g_modules) {
        static const char* names[] = {"off", "on", "unknown game build - left alone", "hooked by another plugin - left alone", "hook failed - off", "already fixed", "delegated, protection unverified"};
        logf("module %-22s %s%s%s", m.id, m.failed ? "failed - off" : names[m.state.load()], m.who[0] ? " - " : "", m.who);
    }
    crashfix::startupDone();
    loadlog::start();
    ui::publish();
    return kRate;
}

EXPORT void Shutdown() {
    if (!g_started) return;
    life::g_quit = true;
    mipfast::wakeForShutdown();
    // Hooks off: new calls go straight to the game's functions. MH_Uninitialize is NOT called: it
    // frees the trampolines a game thread inside one of our hooks still returns through.
    MH_DisableHook(MH_ALL_HOOKS);
    ui::stop();
    overlay::uninstall();
    for (int i = 0; i < 200 && (life::g_running > 0 || life::g_inside > 0); ++i) Sleep(10);
    if (life::g_running || life::g_inside) {
        logf("shutdown: still busy (workers=%d callbacks=%d), skipping summary", life::g_running.load(), life::g_inside.load());
        return;
    }
    // Only completed sessions count. Never disable a crash guard by this policy.
    for (const auto& m : g_modules) fx::recordChecks(m, g_buildKey);
    loadlog::summary();
    logf("shutdown");
    std::lock_guard<std::mutex> lk(g_logMx);
    if (g_log) fclose(g_log), g_log = nullptr;
}

// (nothing of the game's events and telemetry is used)
EXPORT void EventInit(void* p, int size) {   // a track with a bike was loaded: named in loads.log
    if (!g_started || !p || size < (int)sizeof(SPluginsBikeEvent_t)) return;
    const auto* e = (const SPluginsBikeEvent_t*)p;
    animlength::event(true);   // (a track: no menu animation to follow)
    loadlog::event(e->m_szTrackName, e->m_szBikeName);
}
EXPORT void EventDeinit() { health::riding(false); if (g_started) animlength::event(false); }
EXPORT void RunInit(void*, int) {}
EXPORT void RunDeinit() { health::riding(false); }
EXPORT void RunStart() { health::riding(true); }
EXPORT void RunStop() { health::riding(false); }
EXPORT void RunLap(void*, int) {}
EXPORT void RunSplit(void*, int) {}
EXPORT void RunTelemetry(void*, int, float, float) {}
