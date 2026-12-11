// Fast archive reading.
//
// The game's routine for reading protected mod archives writes its two counters back to memory after
// every byte. The same routine with the counters kept in registers, run on the state and the buffer the
// game passes in - only in memory, exactly where the game asked for it. The first calls are compared
// with the game's own; a difference switches the module off.
#include "common.h"

#include <cstring>
#include <vector>

namespace arcread {
namespace {
fx::Module* g_m = nullptr;
std::atomic<int> g_verify{20};
std::atomic<long long> g_calls{0}, g_bytes{0};
using ReadFn = void (*)(int* state, unsigned char* data, int len);
ReadFn oRead = nullptr;

void fastRead(int* st, unsigned char* p, int len) {
    unsigned i = (unsigned)st[0], j = (unsigned)st[1];
    unsigned char* S = (unsigned char*)(st + 2);
    for (int k = 0; k < len; ++k) {
        i = (i + 1) & 255;
        const unsigned char a = S[i];
        j = (j + a) & 255;
        const unsigned char b = S[j];
        S[i] = b; S[j] = a;
        p[k] ^= S[(unsigned char)(a + b)];
    }
    st[0] = (int)i; st[1] = (int)j;
}
void hRead(int* st, unsigned char* data, int len) {
    life::Inside in;
    if (g_m->off || len <= 0 || !st || !data) { oRead(st, data, len); return; }
    if (g_verify > 0) {
        if (len > (16 << 20)) { oRead(st, data, len); return; }   // (too big to copy for a comparison: the game's own until checked)
        int st2[2 + 64];   // i, j, S[256]
        memcpy(st2, st, sizeof st2);
        std::vector<unsigned char> mine(data, data + len);
        fastRead(st2, mine.data(), len);
        oRead(st, data, len);
        if (memcmp(st2, st, sizeof st2) != 0 || memcmp(mine.data(), data, (size_t)len) != 0) fx::fail(*g_m, "archive_read");
        else if (--g_verify == 0) fx::pass(*g_m, 1, "archive_read");
        return;
    }
    fastRead(st, data, len);
    ++g_calls;
    g_bytes += len;
}
}  // namespace

void install(fx::Module& m) {
    g_m = &m;
    g_verify = fx::checks(m, 20, 3);
    // the whole function in its slow form (both counters written back after every byte); the pattern covers it
    fx::Site site{"45 85 c0 7e ?? 48 89 5c 24 08 48 89 74 24 10 48 89 7c 24 18 48 8b f2 4c 8b d9 33 db 49 63 f8 90 41 8b 03 48 ff c3 "
                  "ff c0 44 0f b6 c8 41 8b 43 04 47 0f b6 54 19 08 41 8d 0c 02 0f b6 d1 42 0f b6 4c 1a 08 43 88 4c 19 08 46 88 54 1a 08 "
                  "44 02 d1 45 89 0b 41 89 53 04 41 0f b6 c2 42 0f b6 4c 18 08 30 4c 33 ff 48 3b df 7c ?? 48 8b 5c 24 08 48 8b 74 24 10 "
                  "48 8b 7c 24 18 f3 c3"};
    if (!fx::sitesKnown(m, &site, 1) || !fx::hook(m, site.at, (void*)hRead, (void**)&oRead)) return;
    m.state = fx::kInstalled;
    logf("archive_read: fast (the first %d calls are compared)", g_verify.load());
}

void stats(char* out, size_t n) { snprintf(out, n, "%.1f MB read in %lld calls", g_bytes.load() / 1048576.0, g_calls.load()); }
void count(Counters& c) { c.arcReadMB = g_bytes.load() / 1048576.0; }
}  // namespace arcread
