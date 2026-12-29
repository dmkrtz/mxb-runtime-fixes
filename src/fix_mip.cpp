// Texture mip levels on all cores (load times).
//
// For every texture the game builds its mip levels on the main thread (exe+0x231960). Per level:
//   exe+0x257500  2x2 box filter (integer average)
//   exe+0x2576B0  alpha coverage: share of pixels whose alpha * scale (rounded by exe+0x269470)
//                 reaches a threshold - for alpha-tested textures (grass, trees, fences) up to
//                 9 times per level, to keep their coverage in the smaller levels
//   exe+0x2575B0  alpha * scale (rounded, at most 255) into a second buffer
// All three work pixel by pixel: here the pixels are split over the cores (cores - 2 workers plus the calling thread: all but one;
// free for the game and the system). The rounding is the game's (floor(x + 0.5)), so the numbers
// are the game's. The first calls of each are compared with the game's own; a difference switches
// the module off.
#include "common.h"

#include <algorithm>
#include <cmath>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace mipfast {
namespace {
fx::Module* g_m = nullptr;
// ---------- a small pool: the caller and the workers share one job ----------
// Each job is its own object: a worker that wakes late only helps with chunks still open, and the
// caller waits until every chunk is DONE (not merely until nobody is busy).
struct Job {
    const std::function<void(long long, long long)>* fn = nullptr;
    long long n = 0, chunk = 1;
    std::atomic<long long> next{0}, done{0};
};
std::mutex g_jobMx, g_mx;
std::condition_variable g_cv, g_doneCv;
std::shared_ptr<Job> g_job;
unsigned long long g_gen = 0;
int g_threads = 0;
std::atomic<bool> g_poolUp{false};

void runChunks(Job& j) {
    for (;;) {
        const long long b = j.next.fetch_add(j.chunk);
        if (b >= j.n) break;
        const long long e = (std::min)(j.n, b + j.chunk);
        (*j.fn)(b, e);
        if (j.done.fetch_add(e - b) + (e - b) >= j.n) { std::lock_guard<std::mutex> lk(g_mx); g_doneCv.notify_all(); }
    }
}
void worker() {
    unsigned long long seen = 0;
    for (;;) {
        std::shared_ptr<Job> j;
        {
            std::unique_lock<std::mutex> lk(g_mx);
            g_cv.wait_for(lk, std::chrono::milliseconds(500), [&] { return life::quitting() || g_gen != seen; });
            if (life::quitting()) break;
            if (g_gen == seen) continue;
            seen = g_gen;
            j = g_job;
        }
        if (j) runChunks(*j);
    }
}
void startPool() {
    if (g_poolUp) return;
    const int wanted = (std::max)(1, (int)std::thread::hardware_concurrency() - 2);
    for (; g_threads < wanted; ++g_threads) if (!life::spawn(worker)) break;
    if (g_threads < wanted) logf("mip_threads: %d of %d workers available, caller handles remaining work", g_threads, wanted);
    g_poolUp = g_threads > 0;
}
// fn(begin, end) over [0, n): split over the pool when big enough, else here
void parallelFor(long long n, const std::function<void(long long, long long)>& fn, long long minN = 65536, long long minChunk = 8192) {
    if (n < minN || !g_poolUp || life::quitting()) { fn(0, n); return; }
    std::unique_lock<std::mutex> one(g_jobMx, std::try_to_lock);
    if (!one.owns_lock()) { fn(0, n); return; }   // (another thread uses the pool: do it here)
    std::shared_ptr<Job> j;
    try { j = std::make_shared<Job>(); }
    catch (const std::bad_alloc&) { fn(0,n); return; }
    j->fn = &fn; j->n = n; j->chunk = (std::max)(minChunk, n / (g_threads * 4 + 4));
    { std::lock_guard<std::mutex> lk(g_mx); g_job = j; ++g_gen; }
    g_cv.notify_all();
    runChunks(*j);
    std::unique_lock<std::mutex> lk(g_mx);
    g_doneCv.wait(lk, [&] { return j->done.load() >= j->n; });
    if (g_job == j) g_job.reset();
}

// ---------- the three functions ----------
// the game's rounding (exe+0x269470: (int)floor(x + 0.5)) inline; for x + 0.5 >= 0 floor is the truncation itself
inline int roundLikeGame(double x) { x += 0.5; return x >= 0 ? (int)x : (int)floor(x); }
using BoxFn = int (*)(const unsigned char* src, unsigned char* dst, int w, int h, int ch);
using CovFn = float (*)(const unsigned char* data, int w, int h, int fmt, float threshold, float scale);
using ApplyFn = int (*)(unsigned char* data, int w, int h, int fmt, float scale);
BoxFn oBox = nullptr;
CovFn oCov = nullptr;
ApplyFn oApply = nullptr;
std::atomic<int> g_vBox{20}, g_vCov{30}, g_vApply{20};
std::atomic<long long> g_tBox{0}, g_tCov{0}, g_tApply{0}, g_nBox{0}, g_nCov{0}, g_nApply{0};   // (measured: ticks, calls)
struct Timed {
    std::atomic<long long>& t; LARGE_INTEGER a;
    Timed(std::atomic<long long>& t, std::atomic<long long>& n) : t(t) { ++n; QueryPerformanceCounter(&a); }
    ~Timed() { LARGE_INTEGER b; QueryPerformanceCounter(&b); t += b.QuadPart - a.QuadPart; }
};

void boxRows(const unsigned char* src, unsigned char* dst, int w, int ch, long long y0, long long y1) {
    const size_t rowIn = (size_t)2 * w * ch, rowOut = (size_t)w * ch;
    for (long long y = y0; y < y1; ++y) {
        const unsigned char* a = src + (size_t)(2 * y) * rowIn;
        const unsigned char* b = a + rowIn;
        unsigned char* o = dst + (size_t)y * rowOut;
        if (ch == 4) {
            for (int x = 0; x < w; ++x, a += 8, b += 8, o += 4)
                for (int c = 0; c < 4; ++c) o[c] = (unsigned char)(((int)a[c] + a[c + 4] + b[c] + b[c + 4]) >> 2);
        } else {
            for (int x = 0; x < w; ++x) {
                for (int c = 0; c < ch; ++c) o[c] = (unsigned char)(((int)a[c] + a[c + ch] + b[c] + b[c + ch]) >> 2);
                a += 2 * ch; b += 2 * ch; o += ch;
            }
        }
    }
}
int hBox(const unsigned char* src, unsigned char* dst, int w, int h, int ch) {
    life::Inside in;
    Timed tm(g_tBox, g_nBox);
    if (g_m->off || w <= 0 || h <= 0 || ch <= 0 || ch > 4 || (size_t)w > SIZE_MAX / 4 / ch / h || (long long)w * h < 65536) return oBox(src, dst, w, h, ch);
    auto mine = [&](unsigned char* out) { parallelFor(h, [&](long long a, long long b) { boxRows(src, out, w, ch, a, b); }, 32, 2); };   // (by rows)
    if (g_vBox > 0) {
        const size_t n = (size_t)w * h * ch;
        std::vector<unsigned char> m;
        try { m.resize(n); } catch (const std::exception&) { return oBox(src,dst,w,h,ch); }
        mine(m.data());
        const int r = oBox(src, dst, w, h, ch);
        if (memcmp(m.data(), dst, n)) fx::fail(*g_m, "box filter");
        else if (--g_vBox == 0) fx::pass(*g_m, 1, "box filter");
        return r;
    }
    mine(dst);
    return 0;
}
float hCov(const unsigned char* data, int w, int h, int fmt, float threshold, float scale) {
    life::Inside in;
    Timed tm(g_tCov, g_nCov);
    if (w <= 0 || h <= 0 || w > INT_MAX / h) return oCov(data, w, h, fmt, threshold, scale);
    const int n = w * h;   // (as the game: 32-bit)
    if (g_m->off || (fmt != 0 && fmt != 2) || n < 65536) return oCov(data, w, h, fmt, threshold, scale);
    const int stride = fmt == 0 ? 4 : 1;
    const unsigned char* p = data + (fmt == 0 ? 3 : 0);
    const unsigned limit = (unsigned)(long long)((double)threshold * 255.0);
    std::atomic<long long> count{0};
    parallelFor(n, [&](long long a, long long b) {
        long long c = 0;
        for (long long i = a; i < b; ++i) {
            const float v = (float)p[i * stride] * scale;
            if ((unsigned)roundLikeGame((double)v) >= limit) ++c;
        }
        count += c;
    });
    const float mine = (float)(int)count.load() / (float)n;
    if (g_vCov > 0) {
        const float theirs = oCov(data, w, h, fmt, threshold, scale);
        if (memcmp(&mine, &theirs, 4)) { logf("mip_threads: coverage %g, the game's %g", mine, theirs); fx::fail(*g_m, "alpha coverage"); }
        else if (--g_vCov == 0) fx::pass(*g_m, 2, "alpha coverage");
        return theirs;
    }
    return mine;
}
int hApply(unsigned char* data, int w, int h, int fmt, float scale) {
    life::Inside in;
    Timed tm(g_tApply, g_nApply);
    if (w <= 0 || h <= 0 || w > INT_MAX / h) return oApply(data, w, h, fmt, scale);
    const int n = w * h;
    if (g_m->off || (fmt != 0 && fmt != 2) || n < 65536) return oApply(data, w, h, fmt, scale);
    auto mine = [&](unsigned char* out) {
        if (fmt == 2) {
            parallelFor(n, [&](long long a, long long b) {
                for (long long i = a; i < b; ++i) { unsigned r = (unsigned)roundLikeGame((double)((float)data[i] * scale)); out[i] = (unsigned char)(r > 255 ? 255 : r); }
            });
        } else {
            const unsigned* src = (const unsigned*)data;
            unsigned* dst = (unsigned*)out;
            parallelFor(n, [&](long long a, long long b) {
                for (long long i = a; i < b; ++i) {
                    const unsigned px = src[i];
                    unsigned r = (unsigned)roundLikeGame((double)((float)(px >> 24) * scale));
                    if (r > 255) r = 255;
                    dst[i] = (px & 0xffffff) | (r << 24);
                }
            });
        }
    };
    const size_t bytes = (size_t)n * (fmt == 0 ? 4 : 1);
    if (g_vApply > 0) {
        std::vector<unsigned char> m;
        try { m.resize(bytes); } catch (const std::exception&) { return oApply(data,w,h,fmt,scale); }
        mine(m.data());
        const int r = oApply(data, w, h, fmt, scale);
        if (memcmp(m.data(), data + bytes, bytes)) fx::fail(*g_m, "alpha scale");
        else if (--g_vApply == 0) fx::pass(*g_m, 4, "alpha scale");
        return r;
    }
    mine(data + bytes);   // (the game writes the result right after the level)
    return 0;
}
}  // namespace

void stats(char* out, size_t n) {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    snprintf(out, n, "box filter %.2f s (%lld), alpha coverage %.2f s (%lld), alpha scale %.2f s (%lld), %d threads", (double)g_tBox / f.QuadPart,
             g_nBox.load(), (double)g_tCov / f.QuadPart, g_nCov.load(), (double)g_tApply / f.QuadPart, g_nApply.load(), g_threads + 1);
}

void install(fx::Module& m) {
    g_m = &m;
    if (m.known) g_vBox = g_vCov = g_vApply = 3;
    // box filter / alpha coverage / alpha scale: the three per-pixel loops of the mip level code, on the game's one main thread
    fx::Site sites[] = {
        {"48 89 5c 24 18 48 89 6c 24 20 56 41 55 8b 5c 24 38 41 8b c0 45 8b e8 48 8b f2 4c 8b d1 0f af c3"},
        {"40 53 41 54 48 83 ec 38 44 8b e2 48 8b d9 45 85 c9 74 ?? 41 83 f9 02 74 ?? f3 0f 10 05 ?? ?? ?? ??"},
        {"48 89 5c 24 10 48 89 6c 24 18 48 89 74 24 20 57 48 83 ec 30 0f 29 74 24 20 48 8b f9 45 85 c9 74 ??"},
    };
    if (!fx::sitesKnown(m, sites, 3)) return;
    if (!fx::hook(m, sites[0].at, (void*)hBox, (void**)&oBox) || !fx::hook(m, sites[1].at, (void*)hCov, (void**)&oCov) ||
        !fx::hook(m, sites[2].at, (void*)hApply, (void**)&oApply))
        return;
    startPool();
    m.state = fx::kInstalled;
    logf("mip_threads: box filter, alpha coverage and alpha scale on %d threads (the first calls of each are compared)", g_threads + 1);
}
void wakeForShutdown() { g_cv.notify_all(); }
void count(Counters& c) {
    static LARGE_INTEGER f{};
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    c.mipSec = (double)(g_tBox + g_tCov + g_tApply) / f.QuadPart;
}
}  // namespace mipfast
