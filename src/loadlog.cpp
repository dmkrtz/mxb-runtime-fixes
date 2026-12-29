// Load log (plugins\mxb_fixes\loads.log).
//
// The game loads on the thread that draws: while a track, a bike or a menu loads, no new frame
// comes. Every gap of 1 s or more between two frames gets one line here: how long, whether the
// game was in front, the event the game announced meanwhile (track, bike), and what the fixes did
// in that time (MB inflated and how fast, archive members served from RAM, archive reads, mip levels, INI
// values, checksums).
//
// A track load is usually several such gaps: the game draws its loading screen in between. Gaps
// with work that follow each other with less than 5 s of frames in between form one loading
// sequence; when it is over, one "LOADING" line gives its whole time (first gap's start to last
// gap's end), the time without frames, the steps and the fixes' work over all of it.
//
// It works with the game in the background too. Whether a gap was a load is decided by the work
// the fixes saw, not by the window being in front: a gap with archive reads or inflating is a load
// wherever the window is; a gap without any work is a pause (in the background the game may simply
// draw less) or, in front, a hang the fixes cannot explain.
#include "common.h"

#include <cstring>
#include <mutex>

namespace loadlog {
namespace {
const double kSequenceGapSec = 5.0;   // frames in between for longer than this: the sequence is over

LARGE_INTEGER g_qpf{}, g_last{};
Counters g_before;   // the counters at the last frame
std::atomic<int> g_lastMs{0}, g_longestMs{0};
std::mutex g_mx;   // the file, the event, the sequence, the session numbers
std::string g_path, g_track, g_bike;
ULONGLONG g_eventAt = 0;
int g_loads = 0, g_sequences = 0;
double g_loadSec = 0, g_longestSeqSec = 0, g_inflateMB = 0, g_ramMB = 0;

// the loading sequence in progress
bool g_seq = false;
long long g_seqStart = 0, g_seqEnd = 0;   // QPC: start of its first gap, end of its last gap
ULONGLONG g_seqStartTick = 0;
int g_seqSteps = 0;
double g_seqGapSec = 0;
Counters g_seqBefore;   // the counters before its first gap

Counters collect() {
    Counters c;
    zlibfix::count(c);
    archive_cache::count(c);
    arcread::count(c);
    ini::count(c);
    mipfast::count(c);
    checksum::count(c);
    return c;
}
Counters minus(const Counters& z, const Counters& a) {
    Counters d;
    d.inflateSec = z.inflateSec - a.inflateSec;
    d.inflateMB = z.inflateMB - a.inflateMB;
    d.ldBlocks = z.ldBlocks - a.ldBlocks;
    d.arcHits = z.arcHits - a.arcHits;
    d.arcReads = z.arcReads - a.arcReads;
    d.arcMB = z.arcMB - a.arcMB;
    d.arcReadMB = z.arcReadMB - a.arcReadMB;
    d.iniValues = z.iniValues - a.iniValues;
    d.mipSec = z.mipSec - a.mipSec;
    d.checksums = z.checksums - a.checksums;
    return d;
}
bool worked(const Counters& d) { return d.inflateMB > 0.01 || d.arcHits > 0 || d.arcReads > 0 || d.arcReadMB > 0.01 || d.mipSec > 0.001; }
// what the fixes did, as " | ..." parts
std::string details(const Counters& d) {
    std::string line;
    char b[200];
    if (d.inflateMB > 0.01) {
        snprintf(b, sizeof b, "  | inflate %.0f MB in %.2f s (%.0f MB/s)", d.inflateMB, d.inflateSec, d.inflateSec > 0.001 ? d.inflateMB / d.inflateSec : 0.0);
        line += b;
        if (d.ldBlocks) { snprintf(b, sizeof b, ", %lld blocks via libdeflate", d.ldBlocks); line += b; }
    }
    if (d.arcHits || d.arcReads) {
        snprintf(b, sizeof b, "  | archive: %lld from RAM (%.0f MB), %lld read", d.arcHits, d.arcMB, d.arcReads);
        line += b;
    }
    if (d.arcReadMB > 0.01) { snprintf(b, sizeof b, "  | archive read %.1f MB", d.arcReadMB); line += b; }
    if (d.mipSec > 0.001) { snprintf(b, sizeof b, "  | mip levels %.2f s", d.mipSec); line += b; }
    if (d.iniValues) { snprintf(b, sizeof b, "  | %lld ini values from the cache", d.iniValues); line += b; }
    if (d.checksums) { snprintf(b, sizeof b, "  | %lld checksums", d.checksums); line += b; }
    return line;
}
bool foreground() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}
std::string stamp() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    char b[32];
    snprintf(b, sizeof b, "%02d:%02d:%02d.%03d", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    return b;
}
// once per game start: a log grown above 1 MB keeps its newest half (whole lines)
void trim() {
    FILE* f = fopen(g_path.c_str(), "rb"); if (!f) return;
    _fseeki64(f, 0, SEEK_END); const long long n = _ftelli64(f);
    if (n <= (1 << 20)) { fclose(f); return; }
    std::string keep((size_t)(512 * 1024), '\0');
    _fseeki64(f, n - (long long)keep.size(), SEEK_SET);
    keep.resize(fread(&keep[0], 1, keep.size(), f)); fclose(f);
    const size_t nl = keep.find('\n');
    if (nl != std::string::npos) keep.erase(0, nl + 1);
    if (FILE* o = fopen(g_path.c_str(), "wb")) { fwrite(keep.data(), 1, keep.size(), o); fclose(o); }
}
void write(const std::string& line) {   // (g_mx held)
    if (g_path.empty()) { g_path = fx::dataDir() + "\\loads.log"; trim(); }
    if (FILE* f = fopen(g_path.c_str(), "ab")) {
        const std::string l = stamp() + "  " + line + "\r\n";
        fwrite(l.data(), 1, l.size(), f);
        fclose(f);
    }
}
// the event the game announced since the tick (the track and bike being loaded)
std::string eventSince(ULONGLONG tick) {   // (g_mx held)
    if (!g_eventAt || g_eventAt + 1000 < tick) return "";
    return "  track \"" + g_track + "\", bike \"" + g_bike + "\"";
}

// The loading sequence is over: one line for all of it. (g_mx held)
void finishSequence(const Counters& now) {
    if (!g_seq) return;
    g_seq = false;
    const double wall = (double)(g_seqEnd - g_seqStart) / g_qpf.QuadPart;
    char head[200];
    snprintf(head, sizeof head, "=== LOADING %.1f s  (%.1f s without frames, %d step%s)", wall, g_seqGapSec, g_seqSteps, g_seqSteps == 1 ? "" : "s");
    write(std::string(head) + eventSince(g_seqStartTick) + details(minus(now, g_seqBefore)));
    ++g_sequences;
    if (wall > g_longestSeqSec) g_longestSeqSec = wall;
    g_lastMs = (int)(wall * 1000);
    if (g_lastMs > g_longestMs) g_longestMs = g_lastMs.load();
    logf("loading: %.1f s (%.1f s without frames, %d steps; loads.log)", wall, g_seqGapSec, g_seqSteps);
}

void report(int ms, long long tEnd, const Counters& a, const Counters& z) {
    const Counters d = minus(z, a);
    const bool fg = foreground(), work = worked(d);
    const double s = ms / 1000.0;
    char head[160];
    snprintf(head, sizeof head, "%-5s %5.1f s  [%s]", work ? "LOAD" : fg ? "HANG" : "PAUSE", s, fg ? "in front" : "background");
    std::lock_guard<std::mutex> lk(g_mx);
    const ULONGLONG gapStartTick = GetTickCount64() - (ULONGLONG)ms;
    std::string line = std::string("   ") + head + eventSince(gapStartTick) + details(d);
    if (!work) line += fg ? "  | no work seen by the fixes" : "  | no work seen by the fixes (the game may draw less in the background)";
    if (work) {
        // part of the loading sequence in progress, or the start of a new one
        const long long tStart = tEnd - (long long)ms * g_qpf.QuadPart / 1000;
        if (g_seq && (double)(tStart - g_seqEnd) / g_qpf.QuadPart > kSequenceGapSec) finishSequence(a);
        if (!g_seq) {
            g_seq = true;
            g_seqStart = tStart;
            g_seqStartTick = gapStartTick;
            g_seqSteps = 0;
            g_seqGapSec = 0;
            g_seqBefore = a;
        }
        ++g_seqSteps;
        g_seqGapSec += s;
        g_seqEnd = tEnd;
        ++g_loads;
        g_loadSec += s;
        g_inflateMB += d.inflateMB;
        g_ramMB += d.arcMB;
    }
    write(line);
}
}  // namespace

// The game started: which fixes run this time (to compare runs with and without them).
void start() {
    std::string on, off;
    for (int i = 0; i < fx::moduleCount(); ++i) {
        const fx::Module& m = fx::modules()[i];
        (fx::activeNow(m) ? on : off) += std::string(" ") + m.id;
    }
    std::lock_guard<std::mutex> lk(g_mx);
    write("--- game start, build " + fx::buildKey() + ", plugin " MXB_FIXES_VERSION + ".  on:" + (on.empty() ? " -" : on) +
          "   off:" + (off.empty() ? " -" : off));
}

// Every frame, from the game's drawing thread (the SwapBuffers hook).
void onFrame() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    if (!g_qpf.QuadPart) QueryPerformanceFrequency(&g_qpf);
    const Counters c = collect();
    if (g_last.QuadPart) {
        const int ms = (int)((t.QuadPart - g_last.QuadPart) * 1000 / g_qpf.QuadPart);
        if (ms >= 1000) report(ms, t.QuadPart, g_before, c);
    }
    if (g_seq && (double)(t.QuadPart - g_seqEnd) / g_qpf.QuadPart > kSequenceGapSec) {   // frames for 5 s: loading is over
        std::lock_guard<std::mutex> lk(g_mx);
        finishSequence(c);
    }
    g_before = c;
    g_last = t;
}

// The game announced an event (EventInit: a track with a bike was loaded).
void event(const char* track, const char* bike) {
    const Counters c = collect();
    std::lock_guard<std::mutex> lk(g_mx);
    // a new track load begins here: what was loading before (start-up, menus) is a sequence of its own
    finishSequence(c);
    g_track.assign(track, strnlen(track, 100));
    g_bike.assign(bike, strnlen(bike, 100));
    g_eventAt = GetTickCount64();
    write("   event: track \"" + g_track + "\", bike \"" + g_bike + "\"");
}

// The game closes: the session in one line.
void summary() {
    const Counters c = collect();
    std::lock_guard<std::mutex> lk(g_mx);
    finishSequence(c);
    char b[260];
    snprintf(b, sizeof b, "--- game closed: %d loading sequences (longest %.1f s), %d gaps with work (%.1f s without frames); %.0f MB inflated, %.0f MB served from RAM",
             g_sequences, g_longestSeqSec, g_loads, g_loadSec, g_inflateMB, g_ramMB);
    write(b);
    logf("%s", b + 4);
}

int lastMs() { return g_lastMs; }
int longestMs() { return g_longestMs; }
}  // namespace loadlog
