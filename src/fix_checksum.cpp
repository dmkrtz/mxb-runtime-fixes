// Fast checksum.
//
// The game's Fletcher-16 (exe+0x15C070: data, length -> sum2 << 8 | sum1, both mod 255) does two
// divisions per byte through memory: about 2/3 of the hitch when a menu opens. Same numbers,
// computed the usual fast way (reduced every 5802 bytes - no overflow before that). The first
// results are compared with the game's own; a difference switches the module off.
#include "common.h"

namespace checksum {
namespace {
fx::Module* g_m = nullptr;
std::atomic<int> g_verify{50};
std::atomic<long long> g_calls{0}, g_bytes{0};
using SumFn = unsigned (*)(const unsigned char* data, int len);
SumFn oSum = nullptr;

unsigned fastSum(const unsigned char* p, int len) {
    unsigned s1 = 0, s2 = 0;
    while (len > 0) {
        int n = len < 5802 ? len : 5802;
        len -= n;
        do { s1 += *p++; s2 += s1; } while (--n);
        s1 %= 255; s2 %= 255;
    }
    return s2 << 8 | s1;
}
unsigned hSum(const unsigned char* data, int len) {
    life::Inside in;
    if (g_m->off) return oSum(data, len);
    const unsigned mine = len > 0 && data ? fastSum(data, len) : 0;
    if (g_verify > 0 && len < (1 << 20)) {
        const int left = --g_verify;
        const unsigned theirs = oSum(data, len);
        if (theirs != mine) {
            logf("checksum: difference (len %d): game %08x ours %08x", len, theirs, mine);
            fx::fail(*g_m, "checksum");
        } else if (left == 0) fx::pass(*g_m, 1, "checksum");
        return theirs;
    }
    ++g_calls;
    g_bytes += len > 0 ? len : 0;
    return mine;
}
}  // namespace

void install(fx::Module& m) {
    g_m = &m;
    g_verify = fx::checks(m, 50, 3);
    // the whole function: Fletcher-16 with two "idiv 255" per byte (cdq ; mov ecx,0FFh ; idiv ecx) - the slow form; the pattern
    // covers it, so a game whose checksum is fast already does not match
    fx::Site site{"89 54 24 10 48 89 4c 24 08 48 83 ec 18 33 c0 66 89 44 24 08 0f b7 44 24 08 66 89 04 24 c7 44 24 04 00 00 00 00 eb ?? "
                  "8b 44 24 04 83 c0 01 89 44 24 04 8b 44 24 28 39 44 24 04 7d ?? 0f b7 14 24 48 63 4c 24 04 48 8b 44 24 20 0f b6 0c 08 "
                  "8b c2 03 c1 99 b9 ff 00 00 00 f7 f9 66 89 14 24 0f b7 44 24 08 0f b7 0c 24 03 c1 99 b9 ff 00 00 00 f7 f9 66 89 54 24 08 "
                  "eb ?? 0f b7 44 24 08 c1 e0 08 0f b7 0c 24 0b c1 48 83 c4 18 c3"};
    if (!fx::sitesKnown(m, &site, 1) || !fx::hook(m, site.at, (void*)hSum, (void**)&oSum)) return;
    m.state = fx::kInstalled;
    logf("checksum: computed fast (the first %d results are compared)", g_verify.load());
}

void stats(char* out, size_t n) { snprintf(out, n, "%lld checksums over %.1f MB", g_calls.load(), g_bytes.load() / 1048576.0); }
void count(Counters& c) { c.checksums = g_calls.load(); }
}  // namespace checksum
