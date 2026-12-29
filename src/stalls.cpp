// Stall profiler (diagnostics, off by default): finds out where the game hangs.
//
// The game does almost everything on one thread (the one that draws). When it shows no new
// frame for a while, a watchdog thread of ours looks at that thread every 15 ms: it stops it
// for a moment, copies its registers and the top of its stack (plain memory copies - nothing
// that could wait for a lock the game holds), lets it go on, and only then works out where it
// was (the code address and the game's callers found on the stack). The files the game thread
// opens are noted too (filehooks.cpp). Every hang of 150 ms or more is written to
// plugins\mxb_fixes\stalls.log: how long, where most of the time went, which files.
// Also timed while it is on: building a texture with its mip levels and the uploads to OpenGL.
#include "common.h"

#include <algorithm>
#include <climits>
#include <map>
#include <mutex>
#include <vector>

namespace stalls {
namespace {
const double kStallMs = 150;   // a hang worth noting
const double kWatchMs = 100;   // from here on the thread is sampled

std::atomic<bool> g_on{false};   // the profiler is switched on (the watch thread only samples then)
std::string g_logPath;
std::atomic<DWORD> g_mainTid{0};
HANDLE g_main = nullptr;
std::atomic<long long> g_lastFrame{0};   // QPC of the last frame
LARGE_INTEGER g_freq{};
std::mutex g_mx;                         // files
struct FileOpen { long long t; std::string path; };
std::vector<FileOpen> g_files;           // ring of the game thread's last file opens
size_t g_fileNext = 0;
std::atomic<bool> g_inStall{false};      // the watchdog sees a hang: every file open is kept
std::vector<FileOpen> g_stallFiles;
std::atomic<int> g_hangs{0};
std::atomic<long long> g_hangMs{0}, g_longestMs{0};

uintptr_t g_exeLo = 0, g_exeHi = 0;

long long now() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
double ms(long long d) { return d * 1000.0 / g_freq.QuadPart; }

// ---------- sampling ----------
struct Sample { uintptr_t rip; uintptr_t calls[12]; int n; };

// (the stack of the suspended main thread / code bytes: read without faulting - ReadProcessMemory fails instead)
bool copyStack(const void* from, void* to, size_t n) { SIZE_T got = 0; return ReadProcessMemory(GetCurrentProcess(), from, to, n, &got) && got == n; }
bool readable(const unsigned char* p, size_t n) { return fx::readable(p, n); }
// A return address into the game: the bytes before it are a call.
bool isReturnAddress(uintptr_t a) {
    if (a < g_exeLo + 8 || a >= g_exeHi) return false;
    const unsigned char* p = (const unsigned char*)a;
    if (!readable(p - 7, 7)) return false;
    return p[-5] == 0xE8 ||                                   // call rel32
           (p[-6] == 0xFF && (p[-5] & 0x38) == 0x10) ||       // call [rip+x] / [reg+x32]
           (p[-2] == 0xFF && (p[-1] & 0x38) == 0x10) ||       // call reg / [reg]
           (p[-3] == 0xFF && (p[-2] & 0x38) == 0x10) ||       // call [reg+x8]
           (p[-7] == 0xFF && (p[-6] & 0x38) == 0x10);         // call [reg+reg*s+x32]
}
bool sample(Sample& s) {
    static std::vector<uintptr_t> stack(1024);   // (8 KB of the top of the stack)
    if (SuspendThread(g_main) == (DWORD)-1) return false;
    CONTEXT c{};
    c.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
    const bool ok = GetThreadContext(g_main, &c) && copyStack((const void*)c.Rsp, stack.data(), stack.size() * sizeof(uintptr_t));
    ResumeThread(g_main);   // (only copies were made while it stood)
    if (!ok) return false;
    s.rip = c.Rip;
    s.n = 0;
    for (size_t i = 0; i < stack.size() && s.n < 12; ++i)
        if (isReturnAddress(stack[i])) s.calls[s.n++] = stack[i];
    return true;
}
std::string where(uintptr_t a) {
    HMODULE m = nullptr;
    char name[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)a, &m) && m) {
        char full[MAX_PATH] = "";
        GetModuleFileNameA(m, full, MAX_PATH);
        const char* b = strrchr(full, '\\');
        snprintf(name, sizeof name, "%s+0x%llx", b ? b + 1 : full, (unsigned long long)(a - (uintptr_t)m));
    } else snprintf(name, sizeof name, "0x%llx", (unsigned long long)a);
    return name;
}

void write(const std::string& text) {
    WIN32_FILE_ATTRIBUTE_DATA a;   // the log stays small: above 2 MB it is moved aside (one older file is kept)
    if (GetFileAttributesExA(g_logPath.c_str(), GetFileExInfoStandard, &a) && (a.nFileSizeHigh || a.nFileSizeLow > 2u * 1024 * 1024))
        MoveFileExA(g_logPath.c_str(), (g_logPath + ".old").c_str(), MOVEFILE_REPLACE_EXISTING);
    if (FILE* f = fopen(g_logPath.c_str(), "ab")) { fwrite(text.data(), 1, text.size(), f); fclose(f); }
}
std::string stamp() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    char b[32];
    snprintf(b, sizeof b, "%02d:%02d:%02d.%03d", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    return b;
}

// One hang is over: what it was.
void report(double dur, long long t0, long long t1, const std::vector<Sample>& samples, bool fg) {
    // where the time went: the game's innermost caller (or the code address, if in the game) per sample
    std::map<uintptr_t, int> top;
    std::map<uintptr_t, const Sample*> example;
    std::map<std::string, int> mods;   // the module the thread was in (game / Windows / driver ...)
    for (const Sample& s : samples) {
        const uintptr_t k = (s.rip >= g_exeLo && s.rip < g_exeHi) ? s.rip : (s.n ? s.calls[0] : s.rip);
        ++top[k];
        if (!example.count(k)) example[k] = &s;
        std::string w = where(s.rip);
        ++mods[w.substr(0, w.find('+'))];
    }
    std::vector<std::pair<int, uintptr_t>> order;
    for (auto& [k, n] : top) order.push_back({n, k});
    std::sort(order.rbegin(), order.rend());
    std::string o = stamp() + "  HANG " + std::to_string((int)dur) + " ms" + (fg ? "" : "  (game not in front)") + "  samples " +
                    std::to_string(samples.size()) + "\r\n";
    o += "   in:";
    for (auto& [m, n] : mods) o += " " + m + " " + std::to_string(n * 100 / (int)(samples.empty() ? 1 : samples.size())) + "%";
    o += "\r\n";
    // per function of the game (its start: the int3 padding before it): itself / with what it calls
    static std::map<uintptr_t, uintptr_t> starts;
    auto fnOf = [](uintptr_t a) -> uintptr_t {
        auto it = starts.find(a);
        if (it != starts.end()) return it->second;
        uintptr_t s = a;
        for (int i = 0; i < 0x4000 && s > g_exeLo + 2; ++i, --s) {
            const unsigned char* p = (const unsigned char*)s;
            if (!readable(p - 2, 2)) break;
            if (p[-1] == 0xCC && p[-2] == 0xCC) break;
        }
        return starts[a] = s;
    };
    if (dur >= 1000) {
        std::map<uintptr_t, int> self, incl;
        for (const Sample& s : samples) {
            const uintptr_t k = (s.rip >= g_exeLo && s.rip < g_exeHi) ? s.rip : (s.n ? s.calls[0] : 0);
            if (k) ++self[fnOf(k)];
            std::vector<uintptr_t> seen;
            for (int j = -1; j < s.n; ++j) {
                const uintptr_t a = j < 0 ? s.rip : s.calls[j];
                if (a < g_exeLo || a >= g_exeHi) continue;
                const uintptr_t f = fnOf(a);
                if (std::find(seen.begin(), seen.end(), f) == seen.end()) { seen.push_back(f); ++incl[f]; }
            }
        }
        auto list = [&](const char* title, std::map<uintptr_t, int>& m, size_t n) {
            std::vector<std::pair<int, uintptr_t>> v;
            for (auto& [f, c] : m) v.push_back({c, f});
            std::sort(v.rbegin(), v.rend());
            o += std::string("   ") + title;
            for (size_t i = 0; i < v.size() && i < n; ++i) o += "  " + where(v[i].second) + " " + std::to_string(v[i].first * 100 / (int)samples.size()) + "%";
            o += "\r\n";
        };
        list("functions (self):", self, 10);
        list("functions (with callees):", incl, 12);
    }
    for (size_t i = 0; i < order.size() && i < 4; ++i) {
        const Sample* s = example[order[i].second];
        o += "   " + std::to_string(order[i].first * 100 / (int)samples.size()) + "%  " + where(order[i].second) + "   stack: " + where(s->rip);
        for (int j = 0; j < s->n && j < 8; ++j) o += " < " + where(s->calls[j]);
        o += "\r\n";
    }
    // the files opened in the meantime
    std::vector<std::string> files;
    {
        std::lock_guard<std::mutex> lk(g_mx);
        const long long firstKept = g_stallFiles.empty() ? LLONG_MAX : g_stallFiles.front().t;
        for (const FileOpen& f : g_files) if (f.t >= t0 && f.t <= t1 && f.t < firstKept) files.push_back(f.path);
        for (const FileOpen& f : g_stallFiles) if (f.t >= t0 && f.t <= t1) files.push_back(f.path);
    }
    if (!files.empty()) {
        o += "   files opened: " + std::to_string(files.size()) + "\r\n";
        std::map<std::string, int> dirs;
        for (const std::string& f : files) { const size_t s = f.find_last_of("\\/"); ++dirs[s == std::string::npos ? "." : f.substr(0, s)]; }
        int shown = 0;
        for (auto& [d, n] : dirs) { if (++shown > 6) { o += "     ...\r\n"; break; } o += "     " + std::to_string(n) + "x " + d + "\r\n"; }
        std::map<std::string, int> names;
        for (const std::string& f : files) ++names[f];
        std::vector<std::pair<int, std::string>> byCount;
        for (auto& [f, n] : names) byCount.push_back({n, f});
        std::sort(byCount.rbegin(), byCount.rend());
        o += "   different files: " + std::to_string(names.size()) + ", most opened:\r\n";
        for (size_t i = 0; i < byCount.size() && i < 6; ++i) o += "     " + std::to_string(byCount[i].first) + "x " + byCount[i].second + "\r\n";
    }
    write(o);
    if (fg) {
        ++g_hangs;
        g_hangMs += (long long)dur;
        if ((long long)dur > g_longestMs) g_longestMs = (long long)dur;
    }
}

void watch() {
    std::vector<Sample> samples;
    samples.reserve(4000);
    bool stalled = false;
    long long t0 = 0, lastSample = 0;
    bool fg = true;
    while (!life::quitting()) {
        if (!g_on) { Sleep(50); continue; }
        Sleep(5);
        const long long last = g_lastFrame, t = now();
        if (!g_main || !last) continue;
        if (!stalled) {
            if (ms(t - last) < kWatchMs) continue;
            stalled = true;
            t0 = last;
            { std::lock_guard<std::mutex> lk(g_mx); g_stallFiles.clear(); }
            g_inStall = true;
            samples.clear();
            DWORD pid = 0;
            GetWindowThreadProcessId(GetForegroundWindow(), &pid);
            fg = pid == GetCurrentProcessId();
        }
        if (last != t0) {   // frames again: the hang is over
            stalled = false;
            g_inStall = false;
            const double dur = ms(last - t0);
            if (dur >= kStallMs && !samples.empty()) report(dur, t0, last, samples, fg);
            continue;
        }
        if (ms(t - lastSample) >= 15 && samples.size() < 4000) {
            Sample s;
            if (sample(s)) samples.push_back(s);
            lastSample = t;
        }
    }
}

// ---------- textures (measured) ----------
// exe+0x231960: a texture with all its mip levels (each level made on the CPU from the one above,
// then uploaded); exe+0x231800: one level to GL (glTexImage2D). Both only timed.
using TexFn = unsigned long long (*)(unsigned long long, unsigned long long, unsigned long long, unsigned long long, unsigned long long,
                                     unsigned long long, unsigned long long, unsigned long long);   // (every argument passed on in full width)
TexFn oTexAll = nullptr, oTexLevel = nullptr;
std::atomic<long long> g_texAllTicks{0}, g_texLevelTicks{0}, g_texAllCalls{0}, g_texLevelCalls{0};
unsigned long long hTexAll(unsigned long long a, unsigned long long b, unsigned long long w, unsigned long long h, unsigned long long data,
                           unsigned long long format, unsigned long long flag, unsigned long long x) {
    life::Inside in;
    const long long t0 = now();
    const unsigned long long r = oTexAll(a, b, w, h, data, format, flag, x);
    g_texAllTicks += now() - t0;
    ++g_texAllCalls;
    return r;
}
unsigned long long hTexLevel(unsigned long long a, unsigned long long b, unsigned long long w, unsigned long long h, unsigned long long data,
                             unsigned long long format, unsigned long long flag, unsigned long long x) {
    life::Inside in;
    const long long t0 = now();
    const unsigned long long r = oTexLevel(a, b, w, h, data, format, flag, x);
    g_texLevelTicks += now() - t0;
    ++g_texLevelCalls;
    return r;
}
bool g_texTimed = false;
}  // namespace

// A file is opened: noted if it is the game's main thread (filehooks.cpp).
void noteFile(const std::string& p) {
    if (GetCurrentThreadId() != g_mainTid) return;
    std::lock_guard<std::mutex> lk(g_mx);
    if (g_inStall && g_stallFiles.size() < 50000) g_stallFiles.push_back({now(), p});
    if (g_files.size() < 256) g_files.push_back({now(), p});
    else { g_files[g_fileNext] = {now(), p}; g_fileNext = (g_fileNext + 1) % g_files.size(); }
}

// Switched on / off: the file hooks follow (they note the files of a hang), the log says so.
void toggled(bool on) {
    g_on = on;
    if (on) write(stamp() + "  --- profiler on (hangs >= 150 ms of the game thread) ---\r\n");
    filehooks::setWatch(fx::module("ini_cache").running, on);
    logf("stall_profiler: %s (log: %s, texture timing %s)", on ? "on" : "off", g_logPath.c_str(), g_texTimed ? "on" : "off");
}

void install(fx::Module& m) {
    QueryPerformanceFrequency(&g_freq);
    g_logPath = fx::dataDir() + "\\stalls.log";
    g_exeLo = (uintptr_t)fx::exe();
    auto* nt = (IMAGE_NT_HEADERS*)(fx::exe() + ((IMAGE_DOS_HEADER*)fx::exe())->e_lfanew);
    g_exeHi = g_exeLo + nt->OptionalHeader.SizeOfImage;
    {   // the texture timing: only for the known code, and not needed for the profiler itself
        fx::Site sites[] = {
            {"89 54 24 10 89 4c 24 08 53 56 57 41 54 41 55 41 56 41 57 48 81 ec 80 00 00 00 44 8b d1 8b 8c 24 e8 00 00 00"},
            {"40 55 41 54 41 55 41 56 41 57 48 83 ec 50 41 81 f8 f0 83 00 00 45 8b e9 41 8b e8 44 8b f2 44 8b f9"},
        };
        static fx::Module probe{"texture timing", "", ""};   // (a miss here must not mark the profiler itself)
        g_texTimed = fx::sitesKnown(probe, sites, 2) && fx::hook(probe, sites[0].at, (void*)hTexAll, (void**)&oTexAll) &&
                     fx::hook(probe, sites[1].at, (void*)hTexLevel, (void**)&oTexLevel);
        for (void* t : probe.targets) m.targets.push_back(t);   // (the module's own: switched with it)
    }
    m.state = fx::kInstalled;
    if (!life::spawn(watch, [] { g_on = false; fx::fail(fx::module("stall_profiler"), "watch worker stopped"); }))
        fx::fail(m, "cannot start watch worker");   // (started once; it only samples while the module is on)
}

void stats(char* out, size_t n) {
    const int k = snprintf(out, n, "%d hangs, %.1f s in all, longest %.1f s", g_hangs.load(), g_hangMs.load() / 1000.0, g_longestMs.load() / 1000.0);
    if (g_texTimed && k > 0 && (size_t)k < n)
        snprintf(out + k, n - k, "; %lld textures %.2f s, GL uploads %.2f s", g_texAllCalls.load(), (double)g_texAllTicks / g_freq.QuadPart,
                 (double)g_texLevelTicks / g_freq.QuadPart);
}

// Every frame, from the game's drawing thread (the SwapBuffers hook): that thread and the time.
void onFrame() {
    if (!g_on) return;   // (the profiler is off)
    const DWORD tid = GetCurrentThreadId();
    if (g_mainTid != tid) {
        if (g_main) CloseHandle(g_main);
        g_main = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, tid);
        g_mainTid = tid;
    }
    g_lastFrame = now();
}
}  // namespace stalls
