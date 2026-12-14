// The settings in MXB-UI (Settings > Plugins > "MXB Runtime Fixes"), through MXB-UI's plugin settings interface
// (mxbui_plugin_api.h). Without MXB-UI the plugin keeps its own menu (overlay.cpp, F7).
// One switch per module with its state after the name; a switch takes effect at once (the crash fixes: at the next game start).
#include "common.h"
#include "mxbui_plugin_api.h"

// updates through MXB-UI (mxbui_plugin_api.h "Updates"): MXB-UI offers this plugin's update in its update window and replaces
// mxb_fixes.dlo (in use: used from the next game start). Signed with MXB-UI's key (no "key").
MXBUI_UPDATE_INFO("{\"id\":\"runtime-fixes\",\"name\":\"MXB Runtime Fixes\",\"version\":\"" MXB_FIXES_VERSION "\",\"stable\":\"https://github.com/dmkrtz/mxb-runtime-fixes/releases/download/updates/fixes-update.json\",\"preview\":\"https://github.com/dmkrtz/mxb-runtime-fixes/releases/download/updates/fixes-update-preview.json\",\"key\":\"ecd534f85cc993b1955929fc83755947178fd92494eab2117d7c42f5ea230e2884d0217f74e4230f062d3f57143c6ba547720de218f8a078cd499596c9f6b000\",\"files\":[\"mxb_fixes.dlo\"]}");

#include <cstdio>
#include <cstring>
#include <string>

namespace ui {
namespace {
const MXBUI_Api* g_api = nullptr;
int g_h = 0;
DWORD g_lastPublish = 0;

void esc(std::string& o, const std::string& s) {
    o += '"';
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
        else if (c == '\n') o += "\\n";
        else if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += (char)c;
    }
    o += '"';
}
bool isCrash(const fx::Module& m) { return !strncmp(m.id, "crash_", 6); }
// crash fixes inside the physics: they can change how a ride goes, so they are off unless the player switches them on
bool isGameplay(const fx::Module& m) { return !strcmp(m.id, "crash_ground_nan") || !strcmp(m.id, "crash_fence_nan"); }
bool wanted(const fx::Module& m) { return fx::cfgInt("modules", m.id, m.defaultOn ? 1 : 0) != 0; }

// the state after the name: short, in the player's words
std::string state(const fx::Module& m) {
    const std::string who = m.who[0] ? m.who : "another plugin";
    if (m.failed) return "check failed - off";
    switch (m.state.load()) {
    case fx::kUnknownBuild: return "not in this game build - left alone";
    case fx::kForeign: return "hooked by " + who + " - left alone";
    case fx::kAlreadyFixed: return "fixed by " + who;
    case fx::kHookFailed: return "could not hook - off";
    default: break;
    }
    if (isCrash(m)) {
        const bool w = crashfix::written(m);
        if (w && m.running) return "active";
        if (w) return "active until the game ends - off from the next start";
        if (wanted(m)) return "on from the next game start";
        return "off";
    }
    if (!m.running) return "off";
    if (!m.needBits) return "on";
    return (m.passed.load() & m.needBits) == m.needBits ? "on - checked against the game's code" : "on - checking the first calls";
}
void toggle(std::string& j, const fx::Module& m) {
    const int st = m.state.load();
    const bool usable = !m.failed && st != fx::kUnknownBuild && st != fx::kForeign && st != fx::kAlreadyFixed && st != fx::kHookFailed;
    char stats[256] = "";
    if (m.stats && m.running) m.stats(stats, sizeof stats);
    std::string tip = std::string(m.about) + ".";
    if (stats[0]) tip += std::string("\n") + stats;
    j += "{\"type\":\"toggle\",\"id\":"; esc(j, m.id);
    j += ",\"label\":"; esc(j, std::string(m.title) + "  \xC2\xB7  " + state(m));
    j += ",\"tooltip\":"; esc(j, tip);
    j += std::string(",\"value\":") + (usable && wanted(m) ? "true" : "false");
    j += std::string(",\"enabled\":") + (usable ? "true" : "false");
    j += std::string(",\"modified\":") + (wanted(m) != m.defaultOn ? "true" : "false") + "},";
}
void note(std::string& j, const char* text) { j += "{\"type\":\"note\",\"text\":"; esc(j, text); j += "},"; }
void heading(std::string& j, const char* text) { j += "{\"type\":\"heading\",\"label\":"; esc(j, text); j += "},"; }

std::string describe() {
    int on = 0, all = 0;
    for (int i = 0; i < fx::moduleCount(); ++i) {
        const fx::Module& m = fx::modules()[i];
        if (!strcmp(m.id, "stall_profiler")) continue;
        ++all;
        if (m.running || (isCrash(m) && crashfix::written(m))) ++on;
    }
    std::string j = "{\"pages\":[";
    // ---- Loading and menus
    j += "{\"id\":\"speed\",\"label\":\"Loading\",\"items\":[";
    note(j, "Faster loading and fewer hangs: slow routines of the game are replaced by fast ones that give the same result. Each fix is "
            "used only where this game build still has the slow code, and its first calls are compared with the game's own code.");
    heading(j, "Fixes");
    for (int i = 0; i < fx::moduleCount(); ++i) {
        const fx::Module& m = fx::modules()[i];
        if (!isCrash(m) && strcmp(m.id, "stall_profiler")) toggle(j, m);
    }
    heading(j, "Diagnostics");
    toggle(j, fx::module("stall_profiler"));
    j.back() = ']'; j += "},";
    // ---- Crash fixes
    j += "{\"id\":\"crash\",\"label\":\"Crash fixes\",\"items\":[";
    note(j, "Known crashes of the game, fixed in its code in memory. Each fix is written only where the faulty code is found exactly "
            "once; with mxbfix installed its fixes are left to it. Switching takes effect at the next game start.");
    heading(j, "Crash fixes");
    for (int i = 0; i < fx::moduleCount(); ++i) if (isCrash(fx::modules()[i]) && !isGameplay(fx::modules()[i])) toggle(j, fx::modules()[i]);
    heading(j, "Possible gameplay changes (might cause online bans - use wisely)");
    note(j, "These fixes sit inside the bike and rider physics. They only act on a value that is not a number, which would crash "
            "the game, but a server or league may see any change to the physics as a modification. Off by default.");
    for (int i = 0; i < fx::moduleCount(); ++i) if (isGameplay(fx::modules()[i])) toggle(j, fx::modules()[i]);
    j.back() = ']'; j += "},";
    // ---- About
    j += "{\"id\":\"about\",\"label\":\"About\",\"items\":[";
    heading(j, "MXB Runtime Fixes " MXB_FIXES_VERSION);
    note(j, ("Game build " + fx::buildKey() + " (link time and size of mxbikes.exe - the comparisons passed for it are remembered per build).").c_str());
    note(j, "Changes the game's code in memory only - no game file is touched. Every fix finds its place by a pattern of the game's "
            "bytes and leaves the game alone if the place is not there exactly once, is hooked by another plugin, or is fixed already.");
    note(j, "A replacement that ever gives a different result than the game's own code switches itself off for good (log: "
            "plugins\\mxb_fixes\\mxb_fixes.log). Load times: plugins\\mxb_fixes\\loads.log.");
    heading(j, "Credits");
    note(j, "Crash fixes and their analysis: mxbfix by jay (xAmped, MIT), from MXBMRP3's crash survey by thomas4f. MinHook by Tsuda Kageyu "
            "(BSD 2-Clause), zlib 1.2.11 by Jean-loup Gailly and Mark Adler (zlib licence), libdeflate by Eric Biggers (MIT). "
            "Built with MinGW-w64: its runtime (libgcc, libstdc++ under the GCC Runtime Library Exception; winpthreads, MIT) is linked in.");
    note(j, "MX Bikes is made by PiBoSo. This plugin is not affiliated with PiBoSo.");
    j.back() = ']'; j += "}],";
    j += "\"status\":"; esc(j, std::to_string(on) + " of " + std::to_string(all) + " active");
    j += "}";
    return j;
}

void onEvent(int, const char* ev, void*) {
    if (!ev || !strstr(ev, "\"type\":\"set\"")) return;
    const char* idp = strstr(ev, "\"id\":\"");
    if (!idp) return;
    idp += 6;
    const char* e = strchr(idp, '"');
    if (!e || e - idp > 40) return;
    const std::string id(idp, e - idp);
    const bool on = strstr(ev, "\"value\":true") != nullptr;
    for (int i = 0; i < fx::moduleCount(); ++i) {
        fx::Module& m = fx::modules()[i];
        if (id != m.id) continue;
        fx::cfgSet("modules", m.id, on ? "1" : "0");
        logf("%s: switched %s in MXB-UI", m.id, on ? "on" : "off");
        fx::setLive(m, on);
    }
    publish();
}
}  // namespace

bool start() {
    g_api = MXBUI_Load();
    if (!g_api) return false;
    g_h = g_api->Register("mxb-fixes", "MXB Runtime Fixes", MXB_FIXES_VERSION, "insane / dmkrtz");
    if (g_h <= 0) { g_api = nullptr; return false; }
    g_api->SetCallback(g_h, onEvent, nullptr);
    logf("settings: in MXB-UI (Settings > Plugins > MXB Runtime Fixes)");
    return true;
}
void publish() {
    if (!g_api || g_h <= 0) return;
    g_api->Publish(g_h, describe().c_str());
    g_lastPublish = GetTickCount();
}
// every frame (the game's drawing thread): the numbers and states anew every 2 s while the page shows this plugin
void tick() {
    if (!g_api || g_h <= 0 || GetTickCount() - g_lastPublish < 2000) return;
    g_lastPublish = GetTickCount();
    if (g_api->IsShown(g_h)) publish();
}
void stop() {
    if (!g_api || g_h <= 0) return;
    g_api->SetCallback(g_h, nullptr, nullptr);
    g_api->Unregister(g_h);
    g_api = nullptr; g_h = 0;
}
}  // namespace ui
