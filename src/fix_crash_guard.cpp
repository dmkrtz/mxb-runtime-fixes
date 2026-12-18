// Crash guards: two crashes of the game that need a check IN FRONT of a game function, so they are hooks (not byte patches):
//
//  crash_join_bike  (MXB-UI issue #18, mxbikes.exe+0x45b0 reading a wild address, "Join" in the server info window)
//    The game's "is bike N allowed by the server's classes" check (exe+0x4730, its callee 0x4580 reads the bike table record N*0x4334)
//    is called with a bike INDEX everywhere - except once, in the Join handler (path "no password"): there the address of a text
//    buffer (exe+0xe55520, "lea rcx,[..]") is passed in the index's place, and the game keeps its low 32 bits as the index. The
//    record N*0x4334 lies terabytes away from the table: the crash - but only when the server's class text names a class that is
//    installed, which is why it seemed random. The check is answered "not allowed" (1) for an index that cannot be a bike of the table (negative,
//    65536 or more, or its record not readable); the game then opens its bike selection page, as it does when the bike is not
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

#include <cstdint>
#include <cstring>

namespace crashguard {
namespace {
// ---------- crash_join_bike ----------
using BikeCheckFn = int (*)(int bike, const char* classes, const char* extra);
BikeCheckFn oBike = nullptr;
const unsigned char* const* g_bikeTable = nullptr;   // the pointer to the bike table (0x4334-byte records), read from the game's own code
fx::Module* g_mJoin = nullptr;
fx::Module* g_mTex = nullptr;
std::atomic<long> g_nJoinGuard{0};
std::atomic<long> g_nTexGuard{0};

int hBikeCheck(int bike, const char* classes, const char* extra) {
    life::Inside in;
    if (g_mJoin && !g_mJoin->off) {
        bool ok = bike >= 0 && bike < 0x10000;
        if (ok && g_bikeTable) {
            const unsigned char* t = *g_bikeTable;
            ok = t && fx::readable(t + (size_t)bike * 0x4334, 0x4334);
        }
        if (!ok) {
            // what the game itself answers without ever reading the index: nothing to check (both texts empty) = 0 "allowed";
            // else (a text names a class) = 1 "not allowed" - the game would have crashed on the first class it knows
            const bool nothing = (!classes || !*classes) && (!extra || !*extra);
            if (++g_nJoinGuard <= 3) logf("crash_join_bike: bike index %d is not in the bike table - answered '%s' (the game would have crashed)", bike, nothing ? "allowed" : "not allowed");
            return nothing ? 0 : 1;
        }
    }
    return oBike(bike, classes, extra);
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
    if (!fx::hook(m, site.at, (void*)hBikeCheck, (void**)&oBike)) return;
    m.state = fx::kInstalled;
    logf("crash_join_bike: found%s", g_bikeTable ? "" : " (bike table not located: only the index range is checked)");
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
    snprintf(out, n, "stopped calls: join %ld, texture %ld", g_nJoinGuard.load(), g_nTexGuard.load());
}
}  // namespace crashguard
