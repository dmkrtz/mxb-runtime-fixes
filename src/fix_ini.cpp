// INI cache (records.ini, profile.ini ...).
//
// The game keeps INI files in memory, but before EVERY value it reads it asks Windows for the
// file's modification time (open, GetFileTime, close - exe+0x1579D0), and its "get a value"
// (exe+0x287260) walks the whole file line by line for every single value. Opening "Best laps"
// did that 50 000+ times for records.ini: ~4 s of a frozen game.
//
// Here the modification time is kept for 200 ms, and every file on disk is parsed once (again when
// it changed or was opened for writing) and answered from that, with the game's exact rules. The
// first answers are compared with the game's own; a difference switches the module off.
#include "common.h"

#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace ini {
namespace {
fx::Module* g_m = nullptr;
std::atomic<int> g_verify{2000};   // how many answers are still compared with the game's
std::atomic<long long> g_served{0}, g_timeServed{0}, g_passedOn{0};

// ---------- modification time ----------
using MTimeFn = int (*)(FILETIME* out, const char* path);   // 0 = ok, 1 = no such file
MTimeFn oMTime = nullptr;
struct Entry { std::string path; FILETIME ft; int rc; ULONGLONG at; };
std::mutex g_mx;
std::vector<Entry> g_cache;
const ULONGLONG kKeepMs = 200;

int hMTime(FILETIME* out, const char* path) {
    life::Inside in;
    if (!path || g_m->off) return oMTime(out, path);
    const ULONGLONG now = GetTickCount64();
    {
        std::lock_guard<std::mutex> lk(g_mx);
        for (const Entry& e : g_cache)
            if (now - e.at < kKeepMs && e.path == path) {
                if (e.rc == 0 && out) *out = e.ft;
                ++g_timeServed;
                return e.rc;
            }
    }
    const int rc = oMTime(out, path);
    std::lock_guard<std::mutex> lk(g_mx);
    Entry* slot = nullptr;
    for (Entry& e : g_cache) if (e.path == path) { slot = &e; break; }
    if (!slot) {
        if (g_cache.size() >= 64) {
            size_t oldest = 0;
            for (size_t i = 1; i < g_cache.size(); ++i) if (g_cache[i].at < g_cache[oldest].at) oldest = i;
            slot = &g_cache[oldest];
        } else { g_cache.push_back({}); slot = &g_cache.back(); }
        slot->path = path;
    }
    slot->rc = rc;
    if (rc == 0 && out) slot->ft = *out;
    slot->at = now;
    return rc;
}

// ---------- values ----------
// The game's rules (exe+0x287260: file, section, key, out, out size; 0 = found): lines cut at ';',
// trimmed; a section is the first line starting with "[section]"; in it the first "key = value"
// with exactly that key; the section ends at the next "[...]" line.
using IniGetFn = int (*)(const char* file, const char* section, const char* key, char* out, int outSize);
IniGetFn oIniGet = nullptr;
struct Section { std::string head; std::unordered_map<std::string, std::string> keys; };
struct Parsed {
    std::vector<Section> sections;
    ULONGLONG checked = 0;
    FILETIME mtime{};
    ULONGLONG size = 0;
    bool onDisk = false;
    std::unordered_map<std::string, std::pair<int, std::string>> answers;   // section \1 key -> (rc, value)
};
std::mutex g_iniMx;
std::unordered_map<std::string, Parsed> g_ini;   // by the path as the game gives it

bool isTrail(char c) { return c == 9 || c == 10 || c == 13 || c == 32; }
bool isLead(char c) { return c == 9 || c == 32; }
void parse(Parsed& p, const std::string& data) {
    p.sections.clear();
    p.answers.clear();
    size_t i = 0;
    while (i < data.size()) {
        // a line as the game reads it: up to '\n', at most 299 characters at a time
        const size_t e = data.find('\n', i);
        size_t end = e == std::string::npos ? data.size() : e + 1;
        if (end - i > 299) end = i + 299;
        size_t a = i, z = end;
        i = end;
        while (z > a && isTrail(data[z - 1])) --z;
        const size_t sc = data.find(';', a);
        if (sc != std::string::npos && sc < z) z = sc;
        while (a < z && isLead(data[a])) ++a;
        if (a >= z) continue;   // (blank)
        const bool head = data[a] == '[' && data.find(']', a) < z;
        if (head) { p.sections.push_back({data.substr(a, z - a), {}}); continue; }
        if (p.sections.empty()) continue;   // (before any section: never found)
        // "key = value": the first one of a key in its section wins
        const size_t eq = data.find('=', a);
        if (eq == std::string::npos || eq >= z) continue;
        size_t ke = eq;
        while (ke > a && isTrail(data[ke - 1])) --ke;
        size_t v = eq + 1;
        while (v < z && isLead(data[v])) ++v;
        p.sections.back().keys.emplace(data.substr(a, ke - a), v < z ? data.substr(v, z - v) : std::string());
    }
}
// Looks a value up the game's way; rc 0 = found, 1 = not there, 2 = the game must be asked.
// The game does not mind upper and lower case ("[sound]" finds "[SOUND]"). Answered from here is
// only what does not depend on how exactly it treats case: a name that is there with exactly the
// asked spelling, or not there in any spelling. Everything in between is left to the game itself.
const int kAskGame = 2;
std::pair<int, std::string> lookup(const Parsed& p, const char* section, const char* key) {
    const std::string head = std::string("[") + section + "]";
    for (const Section& sec : p.sections) {
        if (sec.head.size() < head.size() || _strnicmp(sec.head.c_str(), head.c_str(), head.size()) != 0) continue;   // (the first section starting so)
        if (sec.head.compare(0, head.size(), head) != 0) return {kAskGame, ""};   // (other spelling)
        const std::string k = std::string(key).substr(0, 300);
        const auto it = sec.keys.find(k);
        if (it != sec.keys.end()) return {0, it->second};
        for (const auto& [name, value] : sec.keys)
            if (_stricmp(name.c_str(), k.c_str()) == 0) return {kAskGame, ""};   // (other spelling)
        return {1, ""};
    }
    return {1, ""};
}
int hIniGet(const char* file, const char* section, const char* key, char* out, int outSize) {
    life::Inside in;
    if (g_m->off || !file || !section || !key || !out || outSize <= 0) return oIniGet(file, section, key, out, outSize);
    std::unique_lock<std::mutex> lk(g_iniMx);
    Parsed& p = g_ini[file];
    const ULONGLONG now = GetTickCount64();
    if (!p.checked || now - p.checked >= kKeepMs) {   // (changed on disk? at most every 200 ms)
        WIN32_FILE_ATTRIBUTE_DATA fa{};
        const bool disk = GetFileAttributesExA(file, GetFileExInfoStandard, &fa) && !(fa.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
        const ULONGLONG size = disk ? ((ULONGLONG)fa.nFileSizeHigh << 32 | fa.nFileSizeLow) : 0;
        if (!disk) { p.onDisk = false; p.sections.clear(); p.answers.clear(); }   // (inside the game's archives: its own way)
        else if (!p.onDisk || p.size != size || CompareFileTime(&p.mtime, &fa.ftLastWriteTime) != 0) {
            std::string data;
            if (FILE* f = fopen(file, "rb")) {
                char buf[65536];
                size_t n;
                while ((n = fread(buf, 1, sizeof buf, f)) > 0) data.append(buf, n);
                fclose(f);
                parse(p, data);
                p.onDisk = true; p.size = size; p.mtime = fa.ftLastWriteTime;
            } else p.onDisk = false;
        }
        p.checked = now;
    }
    if (!p.onDisk) { lk.unlock(); ++g_passedOn; return oIniGet(file, section, key, out, outSize); }
    const std::string k = std::string(section) + '\1' + key;
    auto it = p.answers.find(k);
    if (it == p.answers.end()) it = p.answers.emplace(k, lookup(p, section, key)).first;
    const std::pair<int, std::string> mine = it->second;
    lk.unlock();
    if (mine.first == kAskGame) { ++g_passedOn; return oIniGet(file, section, key, out, outSize); }
    // (safety: the first answers are compared with the game's own; on a difference the game's is
    //  returned and the module switches itself off)
    if (g_verify > 0) {
        const int left = --g_verify;
        std::vector<char> theirs((size_t)outSize, 0);
        const int rc = oIniGet(file, section, key, theirs.data(), outSize);
        const std::string mineOut = mine.second.substr(0, (size_t)outSize - 1);
        if (rc != mine.first || (rc == 0 && mineOut != theirs.data())) {
            logf("ini_cache: difference %s [%s] %s: game %d '%s', ours %d '%s'", file, section, key, rc, rc == 0 ? theirs.data() : "", mine.first,
                 mineOut.c_str());
            fx::fail(*g_m, "ini values");
        } else if (left == 0) fx::pass(*g_m, 1, "ini values");
        memcpy(out, theirs.data(), (size_t)outSize);
        return rc;
    }
    ++g_served;
    if (mine.first != 0) return 1;
    strncpy(out, mine.second.c_str(), (size_t)outSize - 1);
    out[outSize - 1] = 0;
    return 0;
}
}  // namespace

void install(fx::Module& m) {
    g_m = &m;
    g_verify = fx::checks(m, 2000, 100);
    // the file time: mov [rsp+8],rbx ; push rdi ; sub rsp,40h ; mov rdi,rcx ; xor ecx,ecx ; mov rax,rdx ; ...
    // CreateFile(path, GENERIC_READ = mov edx,80000000h ...) on every call - the slow part
    // "get value": push rdi ; push r13 ; push r14 ; sub rsp,460h ; mov rax,[__security_cookie] ; xor rax,rsp ; ... mov rdi,rdx
    fx::Site sites[] = {
        {"48 89 5c 24 08 57 48 83 ec 40 48 8b f9 33 c9 48 8b c2 48 89 4c 24 30 89 4c 24 28 44 8d 41 01 45 33 c9 ba 00 00 00 80 48 8b c8"},
        {"40 57 41 55 41 56 48 81 ec 60 04 00 00 48 8b 05 ?? ?? ?? ?? 48 33 c4 48 89 84 24 30 04 00 00 48 8b fa"},
    };
    if (!fx::sitesKnown(m, sites, 2)) return;
    if (!fx::hook(m, sites[0].at, (void*)hMTime, (void**)&oMTime) || !fx::hook(m, sites[1].at, (void*)hIniGet, (void**)&oIniGet)) return;
    m.state = fx::kInstalled;
    logf("ini_cache: file time kept for 200 ms, values parsed once per file (the first %d answers are compared)", g_verify.load());
}

void stats(char* out, size_t n) {
    snprintf(out, n, "%lld values answered from the cache, %lld file-time lookups saved", g_served.load(), g_timeServed.load());
}

// A file is opened for writing (any thread): its parsed values are read anew.
void toggled(bool on) {   // switched off and on again: nothing parsed before is trusted
    {
        std::lock_guard<std::mutex> lk(g_iniMx);
        g_ini.clear();
    }
    {
        std::lock_guard<std::mutex> lk(g_mx);
        g_cache.clear();
    }
    filehooks::setWatch(on, fx::module("stall_profiler").running);
}

void noteWrite(const std::string& path) {
    {
        std::lock_guard<std::mutex> lk(g_iniMx);
        for (auto& [k, p] : g_ini)
            if (_stricmp(k.c_str(), path.c_str()) == 0 || (path.size() >= k.size() && _stricmp(path.c_str() + path.size() - k.size(), k.c_str()) == 0))
                p.checked = 0, p.onDisk = false;
    }
    std::lock_guard<std::mutex> lk2(g_mx);
    g_cache.clear();
}
void count(Counters& c) { c.iniValues = g_served.load(); }
}  // namespace ini
