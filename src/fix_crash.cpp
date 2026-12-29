// Crash fixes: known crashes of MX Bikes, fixed in the game's code in memory (nothing on disk changes).
//
// The fixes and their analysis come from mxbfix (github.com/xAmped/mxbfix, MIT licence - see THIRD-PARTY-NOTICES.md), whose crash
// fingerprints come from MXBMRP3's crash survey (github.com/thomas4f/mxbmrp3). mxbfix finds its spots by fixed addresses of one game
// build (Beta 21e); this plugin finds them by their BYTES (with the jump distances / addresses inside left open), so the same fix
// works on other builds - only where the faulty code is still there:
//   - every spot must be found EXACTLY ONCE in the game's code (and a fix's partner spots exactly where they belong), else the fix
//     stays off and the log says why - nothing is written on a guess;
//   - mxbfix.dlo in the plugins folder: its fixes are left to it (unverified) - it loads after this plugin;
//   - a spot that already holds the fixed bytes (another plugin, or a game update) is left alone: "already fixed";
//   - all spots of a fix are checked before any byte is written, then written together (all or nothing);
//   - every write has the length of the original instructions; addresses inside a rewritten block are worked out at the spot found.
// The fixes are written at the game's start and stay until the game ends: switching one takes effect at the next game start.
//
// Which mxbfix fix each module is (the same names): ground-nan-guard, gate-vertex-pointer, fence-contact-nan, trainer-series-lookup,
// trainer-cleanup-reset. crash_tyre_lookup is not from mxbfix (found in MXB-UI issue #30, same kind as trainer-series-lookup).
// The two crashes that need a check in front of a game function (a pointer passed as an index; a texture without pixels) are
// hooks, not patches: fix_crash_guard.cpp.
#include "common.h"

#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace crashfix {
namespace {
std::vector<uint8_t> bytesOf(const char* pattern) {   // a pattern without ?? as bytes ("?? " -> 0)
    std::vector<uint8_t> v;
    for (const char* q = pattern; *q;) {
        while (*q == ' ') ++q;
        if (!*q) break;
        unsigned x = 0;
        if (q[0] != '?') sscanf(q, "%2x", &x);
        v.push_back((uint8_t)x);
        q += 2;
    }
    return v;
}
bool matchAt(const uint8_t* at, const char* pattern) {
    const std::vector<uint8_t> b = bytesOf(pattern);
    if (!fx::readable(at, b.size())) return false;
    size_t i = 0;
    for (const char* q = pattern; *q && i < b.size();) {
        while (*q == ' ') ++q;
        if (!*q) break;
        if (q[0] != '?' && at[i] != b[i]) return false;
        ++i; q += 2;
    }
    return true;
}
int32_t rel32(const uint8_t* p) { int32_t v; memcpy(&v, p, 4); return v; }
void putRel32(std::vector<uint8_t>& out, size_t at, int64_t v) { const int32_t x = (int32_t)v; memcpy(out.data() + at, &x, 4); }
std::vector<uint8_t> edited(const uint8_t* at, size_t len, std::initializer_list<std::pair<int, uint8_t>> edits) {
    std::vector<uint8_t> v(at, at + len);
    for (auto& e : edits) v[e.first] = e.second;
    return v;
}

// ---- writing: all spans of a fix together
struct Span { uint8_t* at; std::vector<uint8_t> bytes; };
bool write(const std::vector<Span>& spans) {
    std::vector<std::vector<uint8_t>> old;
    for (const Span& s : spans) old.emplace_back(s.at, s.at + s.bytes.size());
    size_t done = 0;
    bool ok = true;
    for (; done < spans.size() && ok; ++done) {
        DWORD prot = 0;
        if (!VirtualProtect(spans[done].at, spans[done].bytes.size(), PAGE_EXECUTE_READWRITE, &prot)) { ok = false; break; }
        memcpy(spans[done].at, spans[done].bytes.data(), spans[done].bytes.size());
        VirtualProtect(spans[done].at, spans[done].bytes.size(), prot, &prot);
    }
    if (!ok)
        for (size_t i = 0; i < done; ++i) {   // (back as it was)
            DWORD prot = 0;
            if (VirtualProtect(spans[i].at, old[i].size(), PAGE_EXECUTE_READWRITE, &prot)) {
                memcpy(spans[i].at, old[i].data(), old[i].size());
                VirtualProtect(spans[i].at, old[i].size(), prot, &prot);
            }
        }
    FlushInstructionCache(GetCurrentProcess(), nullptr, 0);
    return ok;
}

// What a fix found: the spans to write (empty: nothing to do - why in "why").
struct Found { std::vector<Span> spans; bool fixedAlready = false; std::string why; };

// ground-nan-guard (physics contact blow-up, crash mxbikes.exe+0x1f1ba3 on 21g): a rider position that is NaN passes the terrain
// lookups' "outside the map" checks (comiss + ja) and the height grid is read gigabytes away. Each lookup's "below the map" checks
// for x and z become comiss (swapped) + jb: NaN takes the lookup's own "off the map" exit; every ordinary value gives the same result.
Found groundNanGuard() {
    Found f;
    const char* hx = "0f 10 89 64 07 00 00 0f 29 bc 24 f0 00 00 00 44 0f 29 84 24 e0 00 00 00 0f 2f cb 0f 87 ?? ?? ?? ??";
    const char* bx = "48 8d 1c 92 0f 28 fb f3 0f 10 04 df 41 0f 2f c0 0f 87 ?? ?? ?? ??";
    const char* sx = "45 0f 2f d6 44 0f 29 64 24 30 44 0f 29 6c 24 20 44 0f 29 3c 24 0f 87 ?? ?? ?? ??";
    uint8_t* h = fx::findUnique(hx); uint8_t* b = fx::findUnique(bx); uint8_t* s = fx::findUnique(sx);
    if (!h && !b && !s && fx::findUnique("0f 10 89 64 07 00 00 0f 29 bc 24 f0 00 00 00 44 0f 29 84 24 e0 00 00 00 0f 2f d9 0f 82 ?? ?? ?? ??")) { f.fixedAlready = true; return f; }
    if (!h || !b || !s) { f.why = "not found exactly once in this game build"; return f; }
    h += 24; b += 12;
    uint8_t *hz = h + 0x33, *bz = b + 0x1c, *sz = s + 0x4a;
    if (!matchAt(hz, "41 0f 2f d0 0f 87 ?? ?? ?? ??") || !matchAt(bz, "0f 2f c7 0f 87 ?? ?? ?? ??") || !matchAt(sz, "45 0f 2f df 0f 87 ?? ?? ?? ??")) {
        f.why = "a partner spot differs in this game build";
        return f;
    }
    f.spans = {
        {h, edited(h, 9, {{2, 0xd9}, {4, 0x82}})},               // comiss xmm1,xmm3 ; ja  ->  comiss xmm3,xmm1 ; jb
        {hz, edited(hz, 10, {{0, 0x44}, {3, 0xc2}, {5, 0x82}})},  // comiss xmm2,xmm8 ; ja  ->  comiss xmm8,xmm2 ; jb
        {b, edited(b, 10, {{0, 0x44}, {5, 0x82}})},               // comiss xmm0,xmm8 ; ja  ->  comiss xmm8,xmm0 ; jb
        {bz, edited(bz, 9, {{2, 0xf8}, {4, 0x82}})},              // comiss xmm0,xmm7 ; ja  ->  comiss xmm7,xmm0 ; jb
        {s, edited(s, 27, {{3, 0xf2}, {22, 0x82}})},              // comiss xmm10,xmm14 ... ja  ->  comiss xmm14,xmm10 ... jb
        {sz, edited(sz, 10, {{3, 0xfb}, {5, 0x82}})},             // comiss xmm11,xmm15 ; ja  ->  comiss xmm15,xmm11 ; jb
    };
    return f;
}
// gate-vertex-pointer (crash right after riding out, 21g +0x240adc): a render batch without a GPU buffer has 64-bit addresses in four
// fields that are read with 32-bit loads - above 4 GB the address loses its top half. The block reads them as 64-bit.
Found gateVertexPointer() {
    Found f;
    const char* orig = "49 8b 54 fd 00 33 f6 8b 8a c8 00 00 00 48 03 c8 48 89 8a 80 00 00 00 49 8b 54 fd 00 8b 8a d8 00 00 00 48 03 c8 48 89 8a 88 00 00 00 "
                       "49 8b 54 fd 00 8b 8a d0 00 00 00 48 03 c8 48 89 8a 90 00 00 00 49 8b 54 fd 00 8b 8a f8 00 00 00 48 03 c8 48 89 8a 98 00 00 00";
    const char* fixed = "49 8b 54 fd 00 33 f6 48 8b 8a c8 00 00 00 48 03 c8 48 89 8a 80 00 00 00 48 8b 8a d8 00 00 00 48 03 c8 48 89 8a 88 00 00 00 "
                        "48 8b 8a d0 00 00 00 48 03 c8 48 89 8a 90 00 00 00 48 8b 8a f8 00 00 00 48 03 c8 48 89 8a 98 00 00 00 0f 1f 84 00 00 00 00 00 0f 1f 00";
    uint8_t* at = fx::findUnique(orig);
    if (!at) {
        if (fx::findUnique(fixed)) f.fixedAlready = true; else f.why = "not found exactly once in this game build";
        return f;
    }
    f.spans = {{at, bytesOf(fixed)}};
    return f;
}
// fence-contact-nan (bike blow-up at a thin fence): the sphere-vs-track contact divides 0 by 0 and the NaN depth passes "skip if
// negative" (comiss + ja). Swapped comparison + jb: NaN is skipped like a negative value.
Found fenceContactNan() {
    Found f;
    uint8_t* at = fx::findUnique("f3 44 0f 5e d0 45 0f 2f ca 77 ??");
    if (!at) {
        if (fx::findUnique("f3 44 0f 5e d0 45 0f 2f d1 72 ??")) f.fixedAlready = true; else f.why = "not found exactly once in this game build";
        return f;
    }
    f.spans = {{at, edited(at, 11, {{8, 0xd1}, {9, 0x72}})}};
    return f;
}
// trainer-series-lookup (track-load crash in msvcr90.dll+0x36ede): a damaged trainer file's junk series name is looked up, the failed
// lookup is ignored and an uninitialised index is used. Rewritten so the lookup's result decides; not found = the game's "no series".
Found trainerSeriesLookup() {
    Found f;
    uint8_t* at = fx::findUnique("48 8d 35 ?? ?? ?? ?? 48 8d 3d ?? ?? ?? ?? b9 01 00 00 00 f3 a6 75 05 49 8b fd eb ?? 48 8d 15 ?? ?? ?? ?? 48 8d 8c 24 b8 00 00 00 e8 ?? ?? ?? ?? 48 8b 05 ?? ?? ?? ??");
    if (!at) {
        if (fx::findUnique("48 8d 15 ?? ?? ?? ?? 48 8d 8c 24 b8 00 00 00 e8 ?? ?? ?? ?? 85 c0 74 08 49 8b fd e9 ?? ?? ?? ?? 48 8b 05 ?? ?? ?? ?? 0f 1f 84 00 00 00 00 00 0f 1f 84 00 00 00 00 00"))
            f.fixedAlready = true;
        else f.why = "not found exactly once in this game build";
        return f;
    }
    const uint8_t* name = at + 7 + rel32(at + 3);            // lea rsi, [series name]
    const uint8_t* noSeries = at + 28 + (int8_t)at[27];      // jmp rel8 -> the "no series" path
    const uint8_t* lookup = at + 48 + rel32(at + 44);        // call lookup
    const uint8_t* table = at + 55 + rel32(at + 51);         // mov rax, [series table]
    std::vector<uint8_t> p = bytesOf("48 8d 15 00 00 00 00 48 8d 8c 24 b8 00 00 00 e8 00 00 00 00 85 c0 74 08 49 8b fd e9 00 00 00 00 48 8b 05 00 00 00 00 "
                                     "0f 1f 84 00 00 00 00 00 0f 1f 84 00 00 00 00 00");
    putRel32(p, 3, name - (at + 7));          // lea rdx, [series name]
    putRel32(p, 16, lookup - (at + 20));      // call lookup
    putRel32(p, 28, noSeries - (at + 32));    // jmp "no series"
    putRel32(p, 35, table - (at + 39));       // found: mov rax, [series table]
    f.spans = {{at, p}};
    return f;
}
// trainer-cleanup-reset (session teardown crash, 21g +0x11d6d3 - cancelling a server join after riding offline): the trainer cleanup
// never clears its "trainer loaded" flag and runs again on destroyed objects. (1) the flag is read and cleared in one xchg; (2) the
// "destroy object" step skips an already empty entry.
Found trainerCleanupReset() {
    Found f;
    uint8_t* st = fx::findUnique("48 83 ec 28 83 3d ?? ?? ?? ?? 00 75 0a b8 01 00 00 00 48 83 c4 28 c3 83 3d ?? ?? ?? ?? 00 48 89 5c 24 30 48 89 74 24 38 48 89 7c 24 20 74 ?? 8b 15 ?? ?? ?? ?? b9 ?? ?? 00 00 ff 15");
    uint8_t* de = fx::findUnique("48 8b 0c df 48 8b 49 10 e8 ?? ?? ?? ?? 48 8b 0c df e8 ?? ?? ?? ?? 48 c7 04 df 00 00 00 00");
    if (!st && !de && fx::findUnique("48 8b 0c df e3 12 48 8b 49 10 e8 ?? ?? ?? ?? 48 8b 0c df e8 ?? ?? ?? ?? 48 83 24 df 00 90")) { f.fixedAlready = true; return f; }
    if (!st || !de) { f.why = "not found exactly once in this game build"; return f; }
    st += 4;
    const uint8_t* flag = st + 7 + rel32(st + 2);                        // cmp dword [flag], 0
    std::vector<uint8_t> a = bytesOf("31 c0 87 05 00 00 00 00 85 c0 75 07 ff c0 48 83 c4 28 c3");
    putRel32(a, 4, flag - (st + 8));                                     // xchg [flag], eax
    const uint8_t *free1 = de + 13 + rel32(de + 9), *free2 = de + 22 + rel32(de + 18);
    std::vector<uint8_t> b = bytesOf("48 8b 0c df e3 12 48 8b 49 10 e8 00 00 00 00 48 8b 0c df e8 00 00 00 00 48 83 24 df 00 90");
    putRel32(b, 11, free1 - (de + 15));
    putRel32(b, 20, free2 - (de + 24));
    f.spans = {{st, a}, {de, b}};
    return f;
}

// tyre-lookup-default (crash while loading a bike model, msvcrt sprintf called from 21g +0x41b78 - MXB-UI issue #30): the game looks a tyre
// type up by name in its table of tyres; when the name is not there the loop ends and the index is taken from a stack variable
// that nothing has written yet ("mov ebp,[rsp+0xb8]" - the variable is only written much later, as the out value of a config read).
// Its leftover value is used as an index into the 0x608-byte tyre records: the file name of the bike model's tyre
// ("%styres\%s\gfx.cfg") is then read from far outside the table and the C runtime crashes. The three places that take the
// stack variable load 0 instead (the first tyre type): xor ebp,ebp + a 5-byte nop (the same 7 bytes). Only a lookup that FAILED
// reads the variable, so a tyre type that is found is not touched.
Found tyreLookupDefault() {
    Found f;
    // cmp [tyre count],ebx ; mov ebp,ebx ; jle ; the name loop (strcmp over the 0x608-byte records) ; not found: mov ebp,[rsp+0xb8] ; ... twice,
    // and the empty table's own "mov ebp,[rsp+0xb8]"
    const char* orig =
        "39 1d ?? ?? ?? ?? 8b eb 7e 74 48 63 cd 48 8d 94 24 40 06 00 00 48 69 c9 08 06 00 00 48 03 0d ?? ?? ?? ?? e8 ?? ?? ?? ?? 85 c0 74 59 ff c5 "
        "3b 2d ?? ?? ?? ?? 7c d4 8b ac 24 b8 00 00 00 eb 46 39 1d ?? ?? ?? ?? 8b eb 7e 35 90 48 63 cd 48 8d 15 ?? ?? ?? ?? 48 69 c9 08 06 00 00 "
        "48 03 0d ?? ?? ?? ?? e8 ?? ?? ?? ?? 85 c0 74 1a ff c5 3b 2d ?? ?? ?? ?? 7c d5 8b ac 24 b8 00 00 00 eb 07 8b ac 24 b8 00 00 00";
    const char* done =
        "39 1d ?? ?? ?? ?? 8b eb 7e 74 48 63 cd 48 8d 94 24 40 06 00 00 48 69 c9 08 06 00 00 48 03 0d ?? ?? ?? ?? e8 ?? ?? ?? ?? 85 c0 74 59 ff c5 "
        "3b 2d ?? ?? ?? ?? 7c d4 31 ed 0f 1f 44 00 00 eb 46 39 1d ?? ?? ?? ?? 8b eb 7e 35 90 48 63 cd 48 8d 15 ?? ?? ?? ?? 48 69 c9 08 06 00 00 "
        "48 03 0d ?? ?? ?? ?? e8 ?? ?? ?? ?? 85 c0 74 1a ff c5 3b 2d ?? ?? ?? ?? 7c d5 31 ed 0f 1f 44 00 00 eb 07 31 ed 0f 1f 44 00 00";
    uint8_t* at = fx::findUnique(orig);
    if (!at) {
        if (fx::findUnique(done)) f.fixedAlready = true; else f.why = "not found exactly once in this game build";
        return f;
    }
    for (int off : {0x36, 0x75, 0x7e})
        if (!matchAt(at + off, "8b ac 24 b8 00 00 00")) { f.why = "a spot differs in this game build"; return f; }
    const std::vector<uint8_t> zero = bytesOf("31 ed 0f 1f 44 00 00");   // xor ebp,ebp ; nop dword [rax+rax+0]
    f.spans = {{at + 0x36, zero}, {at + 0x75, zero}, {at + 0x7e, zero}};
    return f;
}

// anim-phase-nan (crash while riding, MXB-UI issue #36, quatDot in the animation blend, 21g +0x268700): the game's "set animation phase"
// clamps the phase to 0..1 with comiss + jbe, which is also taken for NaN, so a NaN phase is stored. The animation update then turns
// (keys-1)*phase into an index with cvttss2si (NaN gives INT_MIN) and reads the key table 0x1c * INT_MIN bytes away. The first clamp
// becomes comiss phase,0 + jae: NaN falls to the "set 0" branch like a negative phase; every ordinary phase is unchanged.
Found animPhaseNan() {
    Found f;
    const char* head = "40 53 48 83 ec 30 48 63 da 8b d1 48 8b 0d ?? ?? ?? ?? 0f 29 74 24 20 0f 28 f2 e8 ?? ?? ?? ?? 4c 8b d8 48 85 c0 75 10 b8 01 00 00 00 "
                       "0f 28 74 24 20 48 83 c4 30 5b c3 8b 80 28 02 00 00 83 f8 01 7c e5 83 fb 01 7c e0 3b d8 7f dc 49 8b 83 30 02 00 00 0f 57 c0 48 8b cb "
                       "48 69 c9 98 00 00 00 f3 0f 11 74 08 ec 49 8b 83 30 02 00 00 ";
    const std::string orig = std::string(head) + "0f 2f 44 08 ec 76 08 c7 44 08 ec 00 00 00 00 49 8b 83 30 02 00 00 f3 0f 10 44 08 ec 0f 2f 05 ?? ?? ?? ?? 76 08";
    const std::string done = std::string(head) + "0f 2f f0 66 90 73 08 c7 44 08 ec 00 00 00 00 49 8b 83 30 02 00 00 f3 0f 10 44 08 ec 0f 2f 05 ?? ?? ?? ?? 76 08";
    uint8_t* at = fx::findUnique(orig.c_str());
    if (!at) {
        if (fx::findUnique(done.c_str())) f.fixedAlready = true; else f.why = "not found exactly once in this game build";
        return f;
    }
    uint8_t* sp = at + bytesOf(head).size();
    f.spans = {{sp, bytesOf("0f 2f f0 66 90 73 08")}};   // comiss xmm6,xmm0 (xmm6 = the phase, xmm0 = 0) ; nop ; jae
    return f;
}

struct Fix { const char* id; Found (*find)(); std::vector<Span> spans; bool written = false; bool ownFix = false; };   // ownFix: not one of mxbfix's fixes
Fix g_fixes[] = {
    {"crash_ground_nan", groundNanGuard},
    {"crash_gate_vertex", gateVertexPointer},
    {"crash_fence_nan", fenceContactNan},
    {"crash_trainer_series", trainerSeriesLookup},
    {"crash_trainer_cleanup", trainerCleanupReset},
    {"crash_tyre_lookup", tyreLookupDefault, {}, false, true},
    {"crash_anim_phase", animPhaseNan, {}, false, true},
};
Fix* fixOf(const fx::Module& m) {
    for (Fix& f : g_fixes) if (!strcmp(f.id, m.id)) return &f;
    return nullptr;
}
bool g_startup = true;   // the fixes are written only while the game starts (no game thread runs this code yet)
}  // namespace

void install(fx::Module& m) {
    Fix* f = fixOf(m);
    if (!f) return;
    m.nextStart = true;
    // mxbfix.dlo in the plugins folder: these are its fixes - it may load later, so do not claim the patch is active
    const std::string other = f->ownFix ? std::string() : fx::knownFixPlugin();
    if (!other.empty()) {
        m.state = fx::kDelegated;
        strncpy(m.who, other.c_str(), sizeof m.who - 1);
        logf("%s: not applied by Runtime Fixes: %s present, protection unverified", m.id, m.who);
        return;
    }
    Found found = f->find();
    if (found.fixedAlready) {
        m.state = fx::kAlreadyFixed;
        strncpy(m.who, "another plugin or the game", sizeof m.who - 1);
        logf("%s: the game's code holds the fix already - nothing to do", m.id);
        return;
    }
    if (found.spans.empty()) {
        m.state = fx::kUnknownBuild;
        logf("%s: %s - left alone", m.id, found.why.c_str());
        return;
    }
    f->spans = std::move(found.spans);
    m.state = fx::kInstalled;
    logf("%s: found (%d spots)", m.id, (int)f->spans.size());
}

void toggled(fx::Module& m, bool on) {
    Fix* f = fixOf(m);
    if (!f || !on || f->written) return;
    if (!g_startup) { logf("%s: switched on - written at the next game start", m.id); return; }
    f->written = write(f->spans);
    logf("%s: %s", m.id, f->written ? "fixed in the game's code" : "could not be written - off");
    if (!f->written) fx::fail(m, "could not write");
}
bool written(const fx::Module& m) { const Fix* f = fixOf(m); return f && f->written; }
bool owns(const fx::Module& m) { return fixOf(m) != nullptr; }
void startupDone() { g_startup = false; }
}  // namespace crashfix
