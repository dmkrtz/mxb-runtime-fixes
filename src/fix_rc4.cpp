// Fast RC4.
//
// Protected mod archives (bikes, helmets ...) are RC4 streams. The game's routine (exe+0x15B1B0;
// state: int i, int j, byte S[256]; data; length) writes i and j back to memory after every byte.
// Same cipher, i/j kept in registers. The data is only ever decrypted in memory, exactly where the
// game asked for it. The first calls are compared with the game's own; a difference switches the
// module off.
#include "common.h"

#include <cstring>
#include <vector>

namespace rc4 {
namespace {
fx::Module* g_m = nullptr;
std::atomic<int> g_verify{20};
std::atomic<long long> g_calls{0}, g_bytes{0};
using Rc4Fn = void (*)(int* state, unsigned char* data, int len);
Rc4Fn oRc4 = nullptr;

void fastRc4(int* st, unsigned char* p, int len) {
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
void hRc4(int* st, unsigned char* data, int len) {
    life::Inside in;
    if (g_m->off || len <= 0 || !st || !data) { oRc4(st, data, len); return; }
    if (g_verify > 0) {
        if (len > (16 << 20)) { oRc4(st, data, len); return; }   // (too big to copy for a comparison: the game's own until checked)
        int st2[2 + 64];   // i, j, S[256]
        memcpy(st2, st, sizeof st2);
        std::vector<unsigned char> mine(data, data + len);
        fastRc4(st2, mine.data(), len);
        oRc4(st, data, len);
        if (memcmp(st2, st, sizeof st2) != 0 || memcmp(mine.data(), data, (size_t)len) != 0) fx::fail(*g_m, "rc4");
        else if (--g_verify == 0) fx::pass(*g_m, 1, "rc4");
        return;
    }
    fastRc4(st, data, len);
    ++g_calls;
    g_bytes += len;
}
}  // namespace

void install(fx::Module& m) {
    g_m = &m;
    g_verify = fx::checks(m, 20, 3);
    // the whole function: RC4 that writes both counters back after every byte (mov [r11],r9d ; mov [r11+4],edx in the loop) - the
    // slow form; the pattern covers it
    fx::Site site{"45 85 c0 7e ?? 48 89 5c 24 08 48 89 74 24 10 48 89 7c 24 18 48 8b f2 4c 8b d9 33 db 49 63 f8 90 41 8b 03 48 ff c3 "
                  "ff c0 44 0f b6 c8 41 8b 43 04 47 0f b6 54 19 08 41 8d 0c 02 0f b6 d1 42 0f b6 4c 1a 08 43 88 4c 19 08 46 88 54 1a 08 "
                  "44 02 d1 45 89 0b 41 89 53 04 41 0f b6 c2 42 0f b6 4c 18 08 30 4c 33 ff 48 3b df 7c ?? 48 8b 5c 24 08 48 8b 74 24 10 "
                  "48 8b 7c 24 18 f3 c3"};
    if (!fx::sitesKnown(m, &site, 1) || !fx::hook(m, site.at, (void*)hRc4, (void**)&oRc4)) return;
    m.state = fx::kInstalled;
    logf("rc4: fast (the first %d calls are compared)", g_verify.load());
}

void stats(char* out, size_t n) { snprintf(out, n, "%.1f MB decrypted in %lld calls", g_bytes.load() / 1048576.0, g_calls.load()); }
void count(Counters& c) { c.rc4MB = g_bytes.load() / 1048576.0; }
}  // namespace rc4
