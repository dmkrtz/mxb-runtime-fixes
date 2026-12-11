// Optimised zlib + libdeflate: places the hooks for zfast.c.
//
// The game links zlib 1.2.11 compiled WITHOUT optimisation; every archive member and every block
// inside the track / model files goes through it. zfast.c holds the same zlib 1.2.11 built with
// optimisation (same data structures - checked at compile time) and sends whole raw deflate blocks
// through libdeflate.
#include "common.h"

extern "C" {
struct z_stream_s;
void mxb_zfast(z_stream_s* strm, unsigned start);
void mxb_zfast_init(void* orig);
int mxb_zinflate(z_stream_s* strm, int flush);
unsigned long mxb_zcrc(unsigned long crc, const unsigned char* buf, size_t len);
void mxb_zinflate_init(void* inflateOrig, void* crcOrig);
void mxb_z_blocksonly(int on);
void mxb_z_known(void);
void mxb_z_switch(int off);
void mxb_zstats(double* v);
long mxb_ld_used(void);
}

namespace zlibfix {
namespace { fx::Module* g_m = nullptr; }

void install(fx::Module& m) {
    g_m = &m;
    if (m.known) mxb_z_known();
    // inflate: mov [rsp+10h],edx ; mov [rsp+8],rcx ; sub rsp,0B8h ; mov rcx,[rsp+0C0h] ; call inflateStateCheck ...
    // crc32 (crc32_little): mov [rsp+18h],r8 ; mov [rsp+10h],rdx ; mov [rsp+8],ecx ; sub rsp,18h ; mov eax,[rsp+20h] ...
    // (zlib 1.2.11 built without optimisation: every value goes through the stack)
    fx::Site sites[] = {
        {"89 54 24 10 48 89 4c 24 08 48 81 ec b8 00 00 00 48 8b 8c 24 c0 00 00 00 e8 ?? ?? ?? ?? 85 c0 75 ?? 48 8b 84 24 c0 00 00 00"},
        {"4c 89 44 24 18 48 89 54 24 10 89 4c 24 08 48 83 ec 18 8b 44 24 20 89 44 24 08 8b 44 24 08 f7 d0"},
    };
    if (!fx::sitesKnown(m, sites, 2)) return;
    // inflate_fast, the hot loop: still the slow C build (mov [rsp+10h],edx ; mov [rsp+8],rcx ; sub rsp,0A8h ; mov rax,[rsp+0B0h] ;
    // mov rax,[rax+28h] - beta21f and before)? Since beta21g the game has zlib's x64 assembly version there (fast already): then it
    // is left alone, and only whole raw deflate blocks go through libdeflate, checked against the game's own inflate.
    unsigned char* slowFast = fx::findUnique("89 54 24 10 48 89 4c 24 08 48 81 ec a8 00 00 00 48 8b 84 24 b0 00 00 00 48 8b 40 28");
    void *oFast = nullptr, *oInfl = nullptr, *oCrc = nullptr;
    if ((slowFast && !fx::hook(m, slowFast, (void*)mxb_zfast, &oFast)) || !fx::hook(m, sites[0].at, (void*)mxb_zinflate, &oInfl) ||
        !fx::hook(m, sites[1].at, (void*)mxb_zcrc, &oCrc))
        return;
    mxb_zinflate_init(oInfl, oCrc);
    if (slowFast) {
        mxb_zfast_init(oFast);
        logf("zlib: inflate, inflate_fast and crc32 optimised, whole blocks through libdeflate (the first calls of each are compared)");
    } else {
        mxb_z_blocksonly(1);
        m.needBits = 8;   // (libdeflate against the game's inflate)
        logf("zlib: the game's inflate_fast is fast already (assembly) - left alone; whole raw blocks through libdeflate, crc32 optimised "
             "(the first calls are compared with the game's own)");
    }
    m.state = fx::kInstalled;
}

void toggled(bool on) {
    if (!g_m) return;
    if (!on) mxb_z_switch(1);
    else if (!g_m->failed) mxb_z_switch(0);   // (a difference found earlier stays off for good)
}

void stats(char* out, size_t n) {
    double v[6];
    mxb_zstats(v);
    const double s = v[0] + v[3], mb = v[1] + v[4];
    snprintf(out, n, "%.0f MB inflated in %.2f s (%.0f MB/s), %ld blocks through libdeflate", mb, s, s > 0.001 ? mb / s : 0.0, mxb_ld_used());
}
void count(Counters& c) {
    double v[6];
    mxb_zstats(v);
    c.inflateSec = v[0] + v[3];
    c.inflateMB = v[1] + v[4];
    c.ldBlocks = mxb_ld_used();
}
}  // namespace zlibfix

// (called from zfast.c)
extern "C" void mxb_z_passed(int bit, const char* what) { fx::pass(*zlibfix::g_m, bit, what); }
extern "C" void mxb_z_failed(const char* what) { fx::fail(*zlibfix::g_m, what); }
