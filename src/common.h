// Shared by every part of the plugin: the log, thread lifetime, and the module registry with the
// safety pattern every fix follows (known code only, compared with the game's own at first).
#pragma once
#include <windows.h>

#include <atomic>
#include <cstddef>
#include <string>
#include <thread>
#include <process.h>
#include <memory>
#include <new>
#include <utility>
#include <vector>

#define MXB_FIXES_VERSION "1.0.16"

void logf(const char* fmt, ...);

// ---------- lifetime ----------
// Background threads are started with life::spawn and leave when life::quitting(); hooks mark the
// time a game thread spends in our code. Shutdown waits for both.
namespace life {
inline std::atomic<bool> g_quit{false};
inline std::atomic<int> g_running{0};   // spawned threads still running
inline std::atomic<int> g_inside{0};    // game threads inside our hooks / window procedure

inline bool quitting() { return g_quit; }

struct Task { void (*run)(); void (*onError)(); };
inline unsigned __stdcall runTask(void* arg) noexcept {
    struct Done { ~Done() { --g_running; } } done;
    std::unique_ptr<Task> task(static_cast<Task*>(arg));
    try { task->run(); }
    catch (...) {
        logf("background worker stopped after a C++ exception");
        if (task->onError) try { task->onError(); } catch (...) { logf("worker cleanup failed"); }
    }
    return 0;
}
inline bool spawn(void (*run)(), void (*onError)() = nullptr) noexcept {
    if (!run || quitting()) return false;
    auto* task = new(std::nothrow) Task{run,onError};
    if (!task) return false;
    ++g_running;
    const auto h = _beginthreadex(nullptr, 0, runTask, task, 0, nullptr);
    if (!h) { delete task; --g_running; logf("worker could not start"); return false; }
    CloseHandle(reinterpret_cast<HANDLE>(h));
    return true;
}

struct Inside {
    Inside() { ++g_inside; }
    ~Inside() { --g_inside; }
};
}  // namespace life

// ---------- modules ----------
namespace fx {
enum Install : int {
    kNotInstalled = 0,   // never installed (switched off so far)
    kInstalled,          // hooks are in place (enabled or disabled, see Module::running)
    kUnknownBuild,       // the game's code is not the known one: left alone
    kForeign,            // the game's code starts with a jump: another plugin hooked it already - left alone
    kHookFailed,         // MinHook could not place the hook
    kAlreadyFixed,       // confirmed by the existing fix signature
    kDelegated,          // another plugin is present, protection not verified
};

struct Module {
    const char* id;       // key in the config
    const char* title;    // name in the menu
    const char* about;    // one line in the menu
    bool defaultOn;
    void (*install)(Module&);                 // once: finds the code and creates the hooks (not enabled)
    void (*stats)(char* out, size_t n);       // a few numbers for the menu (may be null)
    int needBits;         // every check that must pass before the module counts as verified (0: nothing to compare)
    void (*toggled)(bool on) = nullptr;       // side effects of switching: caches, patches, watch threads (may be null)

    std::atomic<bool> running{false};   // active now: its hooks are enabled (or its patch is in)
    bool known = false;     // this game build passed every check of this module before: fewer calls are compared
    bool installedOnce = false;
    std::vector<void*> targets;   // the MinHook targets of this module (enabled / disabled together)
    std::atomic<int> state{kNotInstalled};
    std::atomic<int> passed{0};        // bits of the checks that passed
    std::atomic<bool> failed{false};   // a check saw a difference
    std::atomic<bool> off{false};      // every hook of the module passes straight on to the game's own code
    std::atomic<bool> noted{false};    // "this build passed" was written to the config
    std::atomic<bool> noteReady{false};
    char failNote[64] = "";
    char who[64] = "";                 // kForeign / kAlreadyFixed: which plugin (e.g. "mxbfix.dlo"), if known
    bool nextStart = false;            // a patch that stays until the game ends: switching takes effect at the next game start
};

Module* modules();
int moduleCount();
Module& module(const char* id);

unsigned char* exe();                 // base of mxbikes.exe in memory
const std::string& dataDir();         // plugins\mxb_fixes
const std::string& buildKey();        // identifies the game build (link time + image size)

// One place in the game's code, found by a pattern of its bytes ("48 89 5c 24 08 ?? ..."; ?? = any byte: jump distances and
// addresses that differ per build). The pattern must be in the game's code EXACTLY ONCE - not found, or found twice: the
// module leaves the game alone ("unknown game build"). The patterns were made from the game's builds beta21g (Steam and
// standalone) and cover what makes the code slow (e.g. the division per byte of the checksum), so a game that fixed the
// slow code itself no longer matches. at = where the pattern starts (+ offset: the place that is hooked / patched).
struct Site {
    const char* pattern;
    int offset = 0;
    unsigned char* at = nullptr;   // set by sitesKnown
};
// True if every site was found exactly once (sites[i].at); else sets m.state and logs why:
//   another plugin hooked it (the bytes are there but start with a jump) -> kForeign ("hooked by <plugin>")
//   not there / more than once                                            -> kUnknownBuild
bool sitesKnown(Module& m, Site* sites, size_t n);
// The only place the pattern matches in the game's code (nullptr: none or more than once; count: how often, up to 2).
unsigned char* findUnique(const char* pattern, int* count = nullptr);
// All places of the pattern in the game's code (up to max, in address order); returns how many. For a place that is told apart by more than its bytes.
int findAll(const char* pattern, unsigned char** out, int max);
// The memory [p, p+n) can be read (committed, not a guard page).
bool readable(const void* p, size_t n);
// The module (file name) that holds an address, e.g. "mxbfix.dlo" (empty: none).
std::string moduleAt(const void* p);
// A known fix plugin loaded in the game (mxbfix.dlo ...): its file name, else empty.
std::string knownFixPlugin();
// Creates a hook (not enabled: setLive does that). Registered with the module. False: m.state = kHookFailed.
bool hook(Module& m, void* target, void* detour, void** original);
// Switches the module on (installs it the first time, then enables its hooks) or off (its hooks pass
// every call on; they are never disabled or removed). False: it cannot be switched on (state says why).
bool setLive(Module& m, bool on);

// How many of the first calls are compared with the game's own code.
inline int checks(const Module& m, int full, int knownBuild) { return m.known ? knownBuild : full; }
// A check finished without any difference (bit: one of m.needBits). All bits in: noted in the config.
void pass(Module& m, int bit, const char* what);
// A difference was seen: the whole module goes back to the game's own code, for good.
void fail(Module& m, const char* what);

// ---------- config (plugins\mxb_fixes\mxb_fixes.ini) ----------
int cfgInt(const char* section, const char* key, int def);
std::string cfgStr(const char* section, const char* key, const char* def);
bool cfgSet(const char* section, const char* key, const char* value);
}  // namespace fx

// ---------- counters (the load log takes them at every frame and logs the difference) ----------
struct Counters {
    double inflateSec = 0, inflateMB = 0;   // zlib + libdeflate, after their checks
    long long ldBlocks = 0;                 // whole blocks through libdeflate
    long long arcHits = 0, arcReads = 0;    // archive members from RAM / read by the game's loader
    double arcMB = 0;                       // MB served from RAM
    double arcReadMB = 0;
    long long iniValues = 0;                // INI values answered from the cache
    double mipSec = 0;                      // time in the three mip functions
    long long checksums = 0;
};

// ---------- the parts ----------
namespace ini {
void install(fx::Module&);
void stats(char*, size_t);
void noteWrite(const std::string& path);   // a file is opened for writing (any thread)
void toggled(bool on);
void count(Counters&);
}
namespace checksum { void install(fx::Module&); void stats(char*, size_t); void count(Counters&); }
namespace zlibfix { void install(fx::Module&); void stats(char*, size_t); void toggled(bool on); void count(Counters&); }
namespace arcread { void install(fx::Module&); void stats(char*, size_t); void count(Counters&); }
namespace archive_cache { void install(fx::Module&); void stats(char*, size_t); void toggled(bool on); void count(Counters&); }
namespace mipfast { void wakeForShutdown(); void install(fx::Module&); void stats(char*, size_t); void count(Counters&); }
namespace splash { void install(fx::Module&); void toggled(bool on); }
namespace animlength { void install(fx::Module&); void toggled(bool on); void stats(char*, size_t); void event(bool inEvent); }
namespace stalls {
void install(fx::Module&);
void toggled(bool on);
void stats(char*, size_t);
void onFrame();                          // every frame, from the game's drawing thread
void noteFile(const std::string& path);  // a file is opened (any thread)
}
namespace filehooks {
// CreateFileA/W are hooked the first time one of the two users needs them; the flags say who wants what.
void setWatch(bool forIni, bool forProfiler);
}
namespace loadlog {
void start();                                    // after the modules: which ones run
void onFrame();                                  // every frame, from the game's drawing thread
void event(const char* track, const char* bike); // EventInit
void summary();                                  // the game closes
int lastMs();                                    // the last / the longest load (for the menu)
int longestMs();
}
namespace overlay { bool install(bool menu); void uninstall(); bool detached(); }
namespace crashfix { void install(fx::Module&); void toggled(fx::Module&, bool on); bool written(const fx::Module&); bool owns(const fx::Module&); void startupDone(); }
namespace fx {
inline bool selectable(const Module& m) {
    const int st = m.state.load();
    return !m.failed && (st == kNotInstalled || st == kInstalled);
}
inline bool changeSetting(Module& m, bool on) {
    if (!selectable(m)) return false;
    const bool before = m.running;
    if (!setLive(m, on)) return false;
    if (cfgSet("modules", m.id, on ? "1" : "0")) return true;
    if (!setLive(m, before)) logf("%s: rollback failed", m.id);
    return false;
}
inline bool activeNow(const Module& m) {
    if (m.failed || m.state != kInstalled) return false;
    if (m.nextStart && crashfix::owns(m)) return crashfix::written(m);
    return m.running && !m.off;
}
}
namespace crashguard { void installJoin(fx::Module&); void installTexture(fx::Module&); void stats(char*, size_t); void selfTestTick(); }
namespace ui { bool start(); void publish(); void tick(); void stop(); }   // the settings in MXB-UI (Settings > Plugins), if MXB-UI is there
