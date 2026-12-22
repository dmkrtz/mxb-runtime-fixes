// Crash guards: two crashes of the game that need a check IN FRONT of a game function, so they are hooks (not byte patches):
//
//  crash_join_bike  (MXB-UI issue #18, mxbikes.exe+0x45b0 reading a wild address, "Join" in the server info window)
//    The game's "is bike N allowed by the server's classes" check (exe+0x4730, its callee 0x4580 reads the bike table record N*0x4334)
//    is called with a bike INDEX everywhere - except once, in the Join handler (path "no password"): there the address of a text
//    buffer (exe+0xe55520, "lea rcx,[..]") is passed in the index's place, and the game keeps its low 32 bits as the index. The
//    record N*0x4334 lies terabytes away from the table: the crash - but only when the server's class text names a class that is
//    installed, which is why it seemed random. The buffer holds the NAME of the chosen bike; the sibling handlers of the other server
//    windows turn it into an index first (a case-insensitive search of the names at the start of each bike table record). So the
//    guard does the same: a call whose first argument is exactly that buffer's address (found from the Join handler's own code, the
//    call that has the same two class texts) is given the index of the one bike whose name matches, and the game's check then answers
//    for the real bike. If the buffer is not known, the name is not readable or matches no bike / more than one bike, or the bike
//    table's pointer or count was not found, the check is answered "not allowed" (1) for an index that cannot be a bike of the table
//    (65536 or more, or its record not readable); the game then opens its bike selection page, as it does when the bike is not
//    allowed (with both class texts empty the game answers "allowed" itself, before it reads the index: so does the guard).
//    Every ordinary call has a bike index and is passed on untouched. Nothing of the network code or the physics.
//
//  crash_texture_null  (MXB-UI issue #20, mxbikes.exe+0x256170 reading 0x2000 while the game starts)
//    The game's mip level builder (exe+0x230580: uploads a texture and builds its smaller versions from the pixel data) never
//    checks the pixel pointer (its 5th argument); a texture whose pixels are missing (a failed allocation or decoding, or a plugin
//    that calls it without data) makes the first averaging loop read from address 0 + one row. Without pixels there is nothing to build:
//    the call returns 0 and the texture stays as it was (empty). Only a call with a NULL pointer for a texture larger than 1x1 is changed
//    (the game builds no levels for 1x1, and a size of 0 or less ends the function before the loop).
//
// Both find their function by its first bytes (exactly once - not found, found twice or already hooked by another plugin: left alone).
#include "common.h"

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace crashguard {
namespace {
// ---------- crash_join_bike ----------
using BikeCheckFn = int (*)(int bike, const char* classes, const char* extra);
BikeCheckFn oBike = nullptr;
const unsigned char* const* g_bikeTable = nullptr;   // the pointer to the bike table (0x4334-byte records), read from the game's own code
const int* g_bikeCount = nullptr;                    // the number of bikes in that table (from the game's own search loops)
const char* g_nameBuf = nullptr;                     // the buffer with the chosen bike's name (what the Join handler passes in place of an index)
constexpr size_t kBikeRecord = 0x4334, kNameMax = 128;
fx::Module* g_mJoin = nullptr;
fx::Module* g_mTex = nullptr;
std::atomic<long> g_nJoinGuard{0};
std::atomic<long> g_nTexGuard{0};
std::atomic<long> g_nTexAlloc{0};

// The index of the one bike whose name (the start of its table record) equals the name in the buffer, case-insensitive: -1 if the
// pieces are not known, the name is not readable, or no / more than one bike matches
int bikeByName(const char* nameBuf, char* nameOut, size_t nameOutSize) {
    if (!nameBuf || !g_bikeTable || !g_bikeCount || !fx::readable(nameBuf, kNameMax) || !fx::readable(g_bikeTable, 8) || !fx::readable(g_bikeCount, 4)) return -1;
    size_t n = 0;
    while (n < kNameMax && nameBuf[n]) ++n;
    if (n == 0 || n >= kNameMax) return -1;
    const int count = *g_bikeCount;
    const unsigned char* t = *g_bikeTable;
    if (!t || count < 1 || count > 0xFFFF) return -1;
    int found = -1;
    for (int i = 0; i < count; ++i) {
        const unsigned char* rec = t + (size_t)i * kBikeRecord;
        if (!fx::readable(rec, n + 1)) return -1;
        size_t k = 0;
        while (k <= n && tolower(rec[k]) == tolower((unsigned char)nameBuf[k])) { if (!nameBuf[k]) break; ++k; }
        if (k == n && !rec[n]) { if (found >= 0) return -1; found = i; }
    }
    if (found >= 0 && nameOut) snprintf(nameOut, nameOutSize, "%.*s", (int)n, nameBuf);
    return found;
}

// the first argument is the full register: the game passes an index (the upper half is 0), the Join handler an address
int hBikeCheck(uint64_t arg, const char* classes, const char* extra) {
    life::Inside in;
    if (g_mJoin && !g_mJoin->off) {
        if (g_nameBuf && arg == (uint64_t)(uintptr_t)g_nameBuf) {
            char name[kNameMax];
            const int idx = bikeByName(g_nameBuf, name, sizeof name);
            if (idx >= 0) {
                if (++g_nJoinGuard <= 3) logf("crash_join_bike: the Join handler passed the bike name buffer ('%s') - it is bike %d, the game's check answers for it", name, idx);
                return oBike(idx, classes, extra);
            }
        }
        bool ok = arg < 0x10000;
        const int bike = (int)(uint32_t)arg;
        if (ok && g_bikeTable) {
            const unsigned char* t = *g_bikeTable;
            ok = t && fx::readable(t + (size_t)bike * kBikeRecord, kBikeRecord);
        }
        if (!ok) {
            // what the game itself answers without ever reading the index: nothing to check (both texts empty) = 0 "allowed";
            // else (a text names a class) = 1 "not allowed" - the game would have crashed on the first class it knows
            const bool nothing = (!classes || !*classes) && (!extra || !*extra);
            if (++g_nJoinGuard <= 3) logf("crash_join_bike: bike index %llx is not in the bike table (name not resolved) - answered '%s' (the game would have crashed)", (unsigned long long)arg, nothing ? "allowed" : "not allowed");
            return nothing ? 0 : 1;
        }
        return oBike(bike, classes, extra);
    }
    return oBike((int)(uint32_t)arg, classes, extra);
}

// ---------- crash_texture_null ----------
// The game's function takes 7 or more values; the ones after the fourth are on the stack and are handed on as they are
using TexFn = int (*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
TexFn oTex = nullptr;
int hTexture(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t data, uint64_t a6, uint64_t a7, uint64_t a8, uint64_t a9, uint64_t a10,
             uint64_t a11, uint64_t a12) {
    life::Inside in;
    const int w = (int)(uint32_t)a3, h = (int)(uint32_t)a4;
    if (data < 0x10000 && w > 0 && h > 0 && (w > 1 || h > 1) && g_mTex && !g_mTex->off) {
        if (++g_nTexGuard <= 3) logf("crash_texture_null: a texture without pixel data (%llux%llu) - no mip levels built (the game would have crashed)", (unsigned long long)(a3 & 0xffffffff), (unsigned long long)(a4 & 0xffffffff));
        return 0;
    }
    // The next level's block: the game takes half(w) * half(h) * channels bytes (twice that when the alpha coverage is kept) from its
    // allocator (malloc((size_t)(int64)(int32 size))) and writes into the result without looking at it (MXB-UI issue #38: write to
    // address 0 in the averaging loop). A size that does not fit the game's 32-bit arithmetic, or a block the system cannot give,
    // would crash the game; the texture is then left out (empty) instead.
    const int layout = (int)(uint32_t)a6, coverage = (int)(uint32_t)a7;
    const int channels = layout == 0 ? 4 : layout == 1 ? 3 : layout == 2 ? 1 : 0;
    if (data >= 0x10000 && w > 0 && h > 0 && (w > 1 || h > 1) && channels && g_mTex && !g_mTex->off) {
        const unsigned long long hw = w > 1 ? (unsigned)w >> 1 : 1, hh = h > 1 ? (unsigned)h >> 1 : 1;
        const unsigned long long size = hw * hh * (unsigned)channels, need = coverage != 0 ? size * 2 : size;
        bool bad = need > 0x7fffffffull;
        if (!bad && need >= (1u << 20)) {   // (a block this big comes straight from the system: can it be had?)
            void* probe = VirtualAlloc(nullptr, (SIZE_T)need, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
            if (probe) VirtualFree(probe, 0, MEM_RELEASE); else bad = true;
        }
        if (bad) {
            if (++g_nTexAlloc <= 3)
                logf("crash_texture_null: the mip level block of a %dx%d texture (%llu bytes) cannot be had - no mip levels built, the texture stays empty (the game would have crashed)", w, h, need);
            return 0;
        }
    }
    return oTex(a1, a2, a3, a4, data, a6, a7, a8, a9, a10, a11, a12);
}
}  // namespace

void installJoin(fx::Module& m) {
    g_mJoin = &m;
    // the check's first bytes (push rbx,rbp,rsi,rdi,r12 ; sub rsp,0F0h ; the stack cookie ; "cmp byte [rdx],0" ; ... movsxd r12,ecx)
    fx::Site site{"40 53 55 56 57 41 54 48 81 ec f0 00 00 00 48 8b 05 ?? ?? ?? ?? 48 33 c4 48 89 84 24 e0 00 00 00 80 3a 00 49 8b f0 48 8b fa 4c 63 e1 75 12 41 80 38 00 0f 85 ?? ?? ?? ?? 33 c0 e9 ?? ?? ?? ?? 90"};
    if (!fx::sitesKnown(m, &site, 1)) return;
    // the bike table's pointer: "imul rcx,rcx,4334h ; add rcx,[table]" in this function (if it is not there, only the index range is checked)
    for (int i = 0x100; i < 0x400; ++i) {
        const unsigned char* q = site.at + i;
        if (fx::readable(q, 14) && !memcmp(q, "\x48\x69\xc9\x34\x43\x00\x00\x48\x03\x0d", 10)) {
            g_bikeTable = (const unsigned char* const*)(q + 14 + *(const int*)(q + 10));
            break;
        }
    }
    // the Join handler's call: "lea r8,[rsp+..] ; lea rdx,[rsp+..] ; lea rcx,[the name buffer] ; call <the check>" - there are more such
    // places in the game (other callees), so the one whose call goes to the check is taken; the buffer's address is in its lea
    const unsigned char* callSite = nullptr;
    {
        unsigned char* hits[8];
        const int n = fx::findAll("4c 8d 84 24 ?? ?? ?? ?? 48 8d 94 24 ?? ?? ?? ?? 48 8d 0d ?? ?? ?? ?? e8 ?? ?? ?? ??", hits, 8);
        for (int i = 0; i < n; ++i)
            if (hits[i] + 28 + *(const int*)(hits[i] + 24) == site.at) { if (callSite) { callSite = nullptr; break; } callSite = hits[i]; }
        if (callSite) g_nameBuf = (const char*)(callSite + 23 + *(const int*)(callSite + 19));
    }
    // the bike count: the Join handler compares it twice (before its loop over all bikes and in the loop), no other memory
    // operand of a "cmp r32,[rip+x]" / "cmp [rip+x],r32" in the stretch in front of the call is compared twice
    if (callSite) {
        const unsigned char* seen[16];
        int hits[16] = {0}, kinds = 0;
        for (const unsigned char* q = callSite - 0x300; q < callSite; ++q) {
            if (!fx::readable(q, 6) || (q[0] != 0x39 && q[0] != 0x3b) || (q[1] & 0xC7) != 5) continue;
            const unsigned char* target = q + 6 + *(const int*)(q + 2);
            int k = 0;
            while (k < kinds && seen[k] != target) ++k;
            if (k == kinds && kinds < 16) seen[kinds++] = target;
            if (k < kinds) ++hits[k];
        }
        const unsigned char* best = nullptr;
        int nBest = 0;
        for (int k = 0; k < kinds; ++k) if (hits[k] >= 2) { best = seen[k]; ++nBest; }
        if (nBest == 1 && fx::readable(best, 4) && *(const int*)best >= 1 && *(const int*)best <= 0xFFFF) g_bikeCount = (const int*)best;
    }
    if (!(g_nameBuf && g_bikeCount && g_bikeTable)) g_nameBuf = nullptr;   // all three or none: without them the name cannot be resolved
    if (!fx::hook(m, site.at, (void*)hBikeCheck, (void**)&oBike)) return;
    m.state = fx::kInstalled;
    if (g_nameBuf) {
        logf("crash_join_bike: name buffer exe+0x%X, bike table exe+0x%X, bike count exe+0x%X (now %d%s)", (unsigned)((const unsigned char*)g_nameBuf - fx::exe()),
             (unsigned)((const unsigned char*)g_bikeTable - fx::exe()), (unsigned)((const unsigned char*)g_bikeCount - fx::exe()), *g_bikeCount, "");
    }
    logf("crash_join_bike: found%s%s", g_bikeTable ? "" : " (bike table not located: only the index range is checked)",
         g_nameBuf ? " - the Join handler's bike name buffer, the bike table and its count are located (the name is turned into the bike's index)" : " (bike name buffer or count not located: an unusable index is answered, not resolved)");
}

void installTexture(fx::Module& m) {
    g_mTex = &m;
    // push/sub frame of the mip level builder: "mov [rsp+10h],edx ; mov [rsp+8],ecx ; push rbx,rsi,rdi,r12-r15 ; sub rsp,80h ; mov r10d,ecx ; mov ecx,[rsp+0E8h] ..."
    fx::Site site{"89 54 24 10 89 4c 24 08 53 56 57 41 54 41 55 41 56 41 57 48 81 ec 80 00 00 00 44 8b d1 8b 8c 24 e8 00 00 00 45 8b f8 0f 29 7c 24 50 41 8b f9 41 bd 01 00 00 00 44 8b c1 85 c9 74 47 45 2b c5 74 2e"};
    if (!fx::sitesKnown(m, &site, 1)) return;
    if (!fx::hook(m, site.at, (void*)hTexture, (void**)&oTex)) return;
    m.state = fx::kInstalled;
    logf("crash_texture_null: found");
}

void stats(char* out, size_t n) {
    // self-test of the name resolution: the name of bike 0 and of the last bike must give their own index (when their names are unique)
    char probe[kNameMax] = {0};
    int r0 = -9, rl = -9, count = -1;
    if (g_nameBuf && fx::readable(g_bikeTable, 8) && fx::readable(g_bikeCount, 4)) {
        const unsigned char* t = *g_bikeTable;
        count = *g_bikeCount;
        if (t && count > 0 && count <= 0xFFFF && fx::readable(t, kNameMax)) { memcpy(probe, t, kNameMax - 1); r0 = bikeByName(probe, nullptr, 0); }
        if (t && count > 1 && count <= 0xFFFF && fx::readable(t + (size_t)(count - 1) * kBikeRecord, kNameMax)) {
            char last[kNameMax] = {0};
            memcpy(last, t + (size_t)(count - 1) * kBikeRecord, kNameMax - 1);
            rl = bikeByName(last, nullptr, 0);
        }
    }
    snprintf(out, n, "stopped calls: join %ld, texture %ld (no block %ld); bike name resolution: %d bikes, first -> %d, last -> %d", g_nJoinGuard.load(), g_nTexGuard.load(), g_nTexAlloc.load(), count, r0, rl);
}
// every frame, once: when the bike table is loaded (some seconds into the game) the name of the first and of the last bike must
// resolve to their own index (checked against the game's own data; logged once)
void selfTestTick() {
    static bool done = false;
    if (done || !g_nameBuf) return;
    static const unsigned long start = GetTickCount();
    if (GetTickCount() - start < 15000) return;
    char s[200];
    stats(s, sizeof s);
    if (strstr(s, "first -> -9")) { if (GetTickCount() - start < 120000) return; }   // table not there yet: try again for 2 minutes
    done = true;
    logf("crash_join_bike: %s", strstr(s, "bike name") ? strstr(s, "bike name") : s);
}
}  // namespace crashguard
