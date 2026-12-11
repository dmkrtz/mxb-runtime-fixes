/* zfast.c - the game's zlib 1.2.11 (inflate_fast exe+0x155770, inflate exe+0x14D140, crc32
 * exe+0x154A70; built without optimisation: about half of a track's loading time) replaced by the
 * same zlib 1.2.11 code built with optimisation (third_party/zlib). Same data structures, same
 * results - checked byte for byte for the first calls against the game's own (a difference: the
 * game's result is kept and all of this is off). Whole raw deflate blocks go through libdeflate.
 * The hooks are placed by fix_zlib.cpp.
 */
#include <windows.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#include "../third_party/zlib/zutil.h"
#include "../third_party/zlib/inftrees.h"
#include "../third_party/zlib/inflate.h"
#include "../third_party/zlib/inffast.h"
#include "../third_party/libdeflate/libdeflate.h"

/* the game's layout (read from its code): if the compiler lays it out differently, no build */
#define SAME(field, off) typedef char check_##field[(offsetof(struct inflate_state, field) == (off)) ? 1 : -1]
SAME(wsize, 0x34); SAME(whave, 0x38); SAME(wnext, 0x3c); SAME(window, 0x40);
SAME(hold, 0x48); SAME(bits, 0x4c); SAME(lencode, 0x60); SAME(distcode, 0x68); SAME(lenbits, 0x70); SAME(distbits, 0x74);
typedef char check_state[(offsetof(z_stream, state) == 0x28) ? 1 : -1];
typedef char check_size[(sizeof(struct inflate_state) == 0x1bf0) ? 1 : -1];   /* the game's ZALLOC size */
typedef char check_stream[(sizeof(z_stream) == 0x58) ? 1 : -1];

/* ---------- inflate() (exe+0x14D140) and crc32 (exe+0x154A70, crc32_little) ---------- */
typedef int (*InflateFn)(z_streamp strm, int flush);
typedef unsigned long (*CrcFn)(unsigned long crc, const unsigned char* buf, size_t len);
static InflateFn g_inflateOrig = 0;
static CrcFn g_crcOrig = 0;
static volatile long g_infVerify = 20, g_infOff = 0, g_crcVerify = 50, g_crcOff = 0;
static volatile long g_verify = 30, g_off = 0;       /* inflate_fast */
static volatile long g_ldVerify = 30, g_ldOff = 0, g_ldUsed = 0;   /* libdeflate */
/* fix_zlib.cpp: a replacement passed its check (bits: 1 inflate_fast, 2 inflate, 4 crc32, 8 libdeflate) / one did not */
void mxb_z_passed(int bit, const char* what);
void mxb_z_failed(const char* what);
/* a difference anywhere: everything here goes back to the game's own code */
static void zfail(const char* what) { g_infOff = g_crcOff = g_off = g_ldOff = 1; mxb_z_failed(what); }
void mxb_z_off(void) { g_infOff = g_crcOff = g_off = g_ldOff = 1; }

/* this exact game build passed every check before: only a few calls are compared now */
void mxb_z_known(void) { g_infVerify = 3; g_crcVerify = 3; g_ldVerify = 3; g_verify = 3; }
void mxb_zinflate_init(void* inflateOrig, void* crcOrig) { g_inflateOrig = (InflateFn)inflateOrig; g_crcOrig = (CrcFn)crcOrig; }
/* blocks only (1): the game's inflate_fast is fast already (beta21g: zlib's x64 assembly version) - only whole raw deflate blocks go
   through libdeflate, checked against the game's OWN inflate (a whole block has one result, however the inflater buffers its bits);
   everything else is the game's inflate unchanged. 0: the full replacement (the game's whole zlib is the slow C build). */
static volatile long g_blocksOnly = 0;
void mxb_z_blocksonly(int on) { g_blocksOnly = on; }
long mxb_ld_used(void) { return g_ldUsed; }
static int samePtrsMasked(const unsigned char* a, const unsigned char* b) {
    /* the whole state, except pointers that may differ legitimately: static fixed tables of each
       module (lencode / distcode) and a freshly allocated window (its content is compared apart) */
    size_t skip[3] = {offsetof(struct inflate_state, lencode), offsetof(struct inflate_state, distcode), offsetof(struct inflate_state, window)};
    size_t i = 0;
    while (i < sizeof(struct inflate_state)) {
        int k, masked = 0;
        for (k = 0; k < 3; ++k) if (i == skip[k]) masked = 1;
        if (masked) { i += sizeof(void*); continue; }
        if (a[i] != b[i]) return 0;
        ++i;
    }
    return 1;
}
static volatile long long g_zTicks[2], g_zBytes[2], g_zCalls[2];   /* 0 raw blocks, 1 zlib streams */
/* v[0..5]: per class seconds, megabytes, calls */
void mxb_zstats(double* v) {
    LARGE_INTEGER f; int i;
    QueryPerformanceFrequency(&f);
    for (i = 0; i < 2; ++i) { v[i * 3] = (double)g_zTicks[i] / (double)f.QuadPart; v[i * 3 + 1] = (double)g_zBytes[i] / 1048576.0; v[i * 3 + 2] = (double)g_zCalls[i]; }
}
/* A whole raw deflate block in one call (the blocks inside the track / model files): libdeflate
   inflates such whole buffers 2-3x faster than zlib. Same bytes out (deflate is a fixed format);
   the first 30 are compared with zlib, a difference switches it off. */
static _Thread_local struct libdeflate_decompressor* t_ld = 0;   // (one per thread)
static int wholeBlock(z_streamp strm, struct inflate_state* st, int flush) {
    size_t used = 0, made = 0;
    enum libdeflate_result r;
    if (g_ldOff || st->wrap != 0 || strm->avail_in <= 10000 || !strm->avail_out) return -1;   /* (the archive reader feeds 10000-byte pieces) */
    if (!t_ld) t_ld = libdeflate_alloc_decompressor();
    if (!t_ld) return -1;
    if (g_ldVerify > 0) {   /* compare: libdeflate into a copy, then zlib for real */
        unsigned char* mine = (unsigned char*)malloc(strm->avail_out);
        unsigned long tin0 = strm->total_in, tout0 = strm->total_out;
        unsigned char* out0 = strm->next_out;
        int rc, same;
        if (!mine) return -1;
        r = libdeflate_deflate_decompress_ex(t_ld, strm->next_in, strm->avail_in, mine, strm->avail_out, &used, &made);
        rc = g_blocksOnly ? g_inflateOrig(strm, flush) : inflate(strm, flush);
        same = r == LIBDEFLATE_SUCCESS && rc == Z_STREAM_END && strm->total_in - tin0 == used && strm->total_out - tout0 == made &&
               memcmp(out0, mine, made) == 0;
        if (r == LIBDEFLATE_SUCCESS || rc == Z_STREAM_END) {   /* (both failing alike: not a difference) */
            if (!same) zfail("libdeflate (against zlib)");
            else if (InterlockedDecrement(&g_ldVerify) == 0) mxb_z_passed(8, "libdeflate (against zlib)");
        }
        free(mine);
        return rc;
    }
    r = libdeflate_deflate_decompress_ex(t_ld, strm->next_in, strm->avail_in, strm->next_out, strm->avail_out, &used, &made);
    if (r != LIBDEFLATE_SUCCESS) return -1;   /* (not whole / no room: zlib as before - nothing was changed) */
    strm->next_in += used; strm->avail_in -= (uInt)used; strm->total_in += (uLong)used;
    strm->next_out += made; strm->avail_out -= (uInt)made; strm->total_out += (uLong)made;
    strm->data_type = 64;
    st->mode = DONE;
    InterlockedIncrement(&g_ldUsed);
    return Z_STREAM_END;
}
static int inflateImpl(z_streamp strm, int flush) {
    struct inflate_state* st;
    if (g_infOff || !strm || !strm->state) return g_inflateOrig(strm, flush);
    st = (struct inflate_state*)strm->state;
    if (g_blocksOnly) {   /* (whole raw blocks through libdeflate, the rest the game's own) */
        int rc = -1;
        if (!g_ldOff && strm->total_in == 0 && st->mode == HEAD && st->strm == strm && strm->next_in && strm->next_out) rc = wholeBlock(strm, st, flush);
        return rc == -1 ? g_inflateOrig(strm, flush) : rc;
    }
    if (g_infVerify <= 0) {
        /* (measured: time and bytes of the real inflating, raw blocks / zlib streams apart) */
        const int cls = st->wrap ? 1 : 0;
        const unsigned aout = strm->avail_out;
        LARGE_INTEGER t0, t1;
        int rc = -1;
        QueryPerformanceCounter(&t0);
        if (strm->total_in == 0 && st->mode == HEAD && st->strm == strm && strm->next_in && strm->next_out) rc = wholeBlock(strm, st, flush);
        if (rc == -1) rc = inflate(strm, flush);
        QueryPerformanceCounter(&t1);
        g_zTicks[cls] += t1.QuadPart - t0.QuadPart; g_zBytes[cls] += aout - strm->avail_out; ++g_zCalls[cls];
        return rc;
    }
    st = (struct inflate_state*)strm->state;
    if (!strm->next_out || strm->avail_out > (64u << 20) || st->strm != strm) return g_inflateOrig(strm, flush);
    {
        const size_t SZ = sizeof(struct inflate_state);
        z_stream s0 = *strm, sO;
        unsigned char *st0 = (unsigned char*)malloc(SZ), *stO = (unsigned char*)malloc(SZ);
        unsigned wsz0 = st->window ? (1u << st->wbits) : 0, wszO;
        unsigned char *w0 = wsz0 ? (unsigned char*)malloc(wsz0) : 0, *wO = 0;
        unsigned char *out0 = (unsigned char*)malloc(s0.avail_out + 1), *outO = (unsigned char*)malloc(s0.avail_out + 1);
        unsigned char* ourWin;
        size_t written;
        int rcO, rcG, same;
        const char* msgO;
        if (!st0 || !stO || (wsz0 && !w0) || !out0 || !outO) { free(st0); free(stO); free(w0); free(out0); free(outO); return g_inflateOrig(strm, flush); }
        memcpy(st0, st, SZ);
        if (wsz0) memcpy(w0, st->window, wsz0);
        memcpy(out0, s0.next_out, s0.avail_out);
        /* ours */
        rcO = inflate(strm, flush);
        sO = *strm; msgO = strm->msg;
        memcpy(stO, st, SZ);
        wszO = st->window ? (1u << st->wbits) : 0;
        if (wszO) { wO = (unsigned char*)malloc(wszO); if (wO) memcpy(wO, st->window, wszO); }
        written = (size_t)(sO.next_out - s0.next_out);
        memcpy(outO, s0.next_out, written);
        ourWin = (!((struct inflate_state*)st0)->window && st->window) ? st->window : 0;
        /* back to before, then the game's */
        memcpy(st, st0, SZ);
        *strm = s0;
        if (wsz0) memcpy(st->window, w0, wsz0);
        memcpy(s0.next_out, out0, s0.avail_out);
        if (ourWin) strm->zfree(strm->opaque, ourWin);
        rcG = g_inflateOrig(strm, flush);
        same = rcG == rcO && strm->next_in == sO.next_in && strm->avail_in == sO.avail_in && strm->total_in == sO.total_in &&
               strm->next_out == sO.next_out && strm->avail_out == sO.avail_out && strm->total_out == sO.total_out &&
               strm->data_type == sO.data_type && strm->adler == sO.adler &&
               ((!strm->msg && !msgO) || (strm->msg && msgO && strcmp(strm->msg, msgO) == 0)) &&
               samePtrsMasked((const unsigned char*)st, stO) &&
               memcmp(s0.next_out, outO, written) == 0 &&
               (wszO == (st->window ? (1u << st->wbits) : 0)) && (!wszO || !wO || memcmp(st->window, wO, wszO) == 0);
        free(st0); free(stO); free(w0); free(wO); free(out0); free(outO);
        if (!same) zfail("inflate()");
        else if (InterlockedDecrement(&g_infVerify) == 0) mxb_z_passed(2, "inflate()");
        return rcG;
    }
}
static unsigned long crcImpl(unsigned long crc, const unsigned char* buf, size_t len) {
    unsigned long mine, theirs;
    if (g_crcOff || !buf) return g_crcOrig(crc, buf, len);
    mine = crc32_z(crc, buf, (z_size_t)len);
    if (g_crcVerify <= 0) return mine;
    theirs = g_crcOrig(crc, buf, len);
    if ((mine & 0xffffffffUL) != (theirs & 0xffffffffUL)) zfail("crc32");
    else if (InterlockedDecrement(&g_crcVerify) == 0) mxb_z_passed(4, "crc32");
    return theirs;
}

typedef void (*FastFn)(z_streamp strm, unsigned start);
static FastFn g_orig = 0;
void mxb_zfast_init(void* orig) { g_orig = (FastFn)orig; }

static void fastImpl(z_streamp strm, unsigned start) {
    struct inflate_state* st = (struct inflate_state*)strm->state;
    if (g_off) { g_orig(strm, start); return; }
    if (g_verify <= 0 || strm->avail_out > (64u << 20)) { inflate_fast(strm, start); return; }
    {
        /* before: what inflate_fast reads and writes */
        z_stream s0 = *strm;
        unsigned long hold0 = st->hold; unsigned bits0 = st->bits; inflate_mode mode0 = st->mode;
        unsigned char* out0 = (unsigned char*)malloc(strm->avail_out + 1);
        unsigned char* outOurs = (unsigned char*)malloc(strm->avail_out + 1);
        z_stream sOurs;
        unsigned long holdOurs; unsigned bitsOurs; inflate_mode modeOurs;
        size_t written;
        if (!out0 || !outOurs) { free(out0); free(outOurs); g_orig(strm, start); return; }
        memcpy(out0, strm->next_out, strm->avail_out);
        /* ours */
        inflate_fast(strm, start);
        sOurs = *strm; holdOurs = st->hold; bitsOurs = st->bits; modeOurs = st->mode;
        written = (size_t)(sOurs.next_out - s0.next_out);
        memcpy(outOurs, s0.next_out, written);
        /* back to before, then the game's */
        *strm = s0; st->hold = hold0; st->bits = bits0; st->mode = mode0;
        memcpy(strm->next_out, out0, s0.avail_out);
        g_orig(strm, start);
        if (strm->next_in != sOurs.next_in || strm->avail_in != sOurs.avail_in || strm->next_out != sOurs.next_out ||
            strm->avail_out != sOurs.avail_out || st->hold != holdOurs || st->bits != bitsOurs || st->mode != modeOurs ||
            memcmp(s0.next_out, outOurs, written) != 0) {
            zfail("inflate_fast");
        } else if (InterlockedDecrement(&g_verify) == 0) {
            mxb_z_passed(1, "inflate_fast");
        }
        free(out0); free(outOurs);
    }
}

/* (mxb_zbusy counts the game threads inside these; not needed for the switch, kept for diagnostics) */
static volatile LONG g_zBusy = 0;
long mxb_zbusy(void) { return g_zBusy; }
/* the module switched off (1): every call goes to the game's own zlib; on (0) again */
void mxb_z_switch(int off) { g_infOff = g_crcOff = g_off = g_ldOff = off; }
int mxb_zinflate(z_streamp strm, int flush) { int r; InterlockedIncrement(&g_zBusy); r = inflateImpl(strm, flush); InterlockedDecrement(&g_zBusy); return r; }
unsigned long mxb_zcrc(unsigned long crc, const unsigned char* buf, size_t len) { unsigned long r; InterlockedIncrement(&g_zBusy); r = crcImpl(crc, buf, len); InterlockedDecrement(&g_zBusy); return r; }
void mxb_zfast(z_streamp strm, unsigned start) { InterlockedIncrement(&g_zBusy); fastImpl(strm, start); InterlockedDecrement(&g_zBusy); }

/* zlib's default allocators (inflateInit2_ refers to them; the game's streams bring their own) */
voidpf ZLIB_INTERNAL zcalloc(voidpf opaque, unsigned items, unsigned size) { (void)opaque; return calloc(items, size); }
void ZLIB_INTERNAL zcfree(voidpf opaque, voidpf ptr) { (void)opaque; free(ptr); }
