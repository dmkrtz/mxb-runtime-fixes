// Menu animation length (the game's config value "ui_animlength").
//
// The rider's animation in the 3D menus (main menu, bike selection ...) plays for a fixed time, "ui_animlength" from the game's config -
// whatever the animation file really holds. A clip shorter than that time freezes at its end, a longer one is cut off and jumps back.
// Every animation (ANM file) knows its own frame count, so the right length is simply (frames - 1) / frame rate: this module reads
// the clip the menu plays (model + clip number, the game's own model registry) and writes that length into the game's variable
// while a menu animation runs - the animation plays exactly once, start to end. Switching the module off puts the game's value back.
//
// Nothing is hooked: the places (the config variable, the model / clip variables, the registry) are found at runtime by the code that
// reads them - each by a byte pattern that must match EXACTLY ONCE (the text, the config read, the model / clip call; see locate()) - and
// a build whose code does not match is left alone. No clip data is changed - only one integer, and only after its value was seen to be plausible.
#include "common.h"
#include "gamescan.h"
#include "safemem.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace animlength {
namespace {
char *pLength = nullptr, *pClip = nullptr, *pModel = nullptr, *pRegistry = nullptr;
std::vector<char*> registryCandidates;
std::atomic<bool> g_on{false}, g_inEvent{false}, g_thread{false};
bool owned = false;
int fps = 30, previous = 0, written = 0, lastModel = 0, lastClip = 0;
char* lastEntry = nullptr;
std::atomic<int> frameCount{0}, lengthMs{0};
HANDLE lease = nullptr;

// (frames - 1) intervals at the animation's frame rate
int durationMs(int frames, int rate) {
    if (frames < 2 || frames > 1000000 || rate < 1 || rate > 240) return 0;
    return (int)std::lround((frames - 1) * 1000.0 / rate);
}
// One instance only: an older MXB-UI that still has this fix of its own (before 1.0.92) takes the same lease
bool acquire(bool& have) {
    if (have) return true;
    if (!lease) {
        char name[100];
        snprintf(name, sizeof name, "Local\\MXB.UIAnimLength.v1.%lu", GetCurrentProcessId());
        lease = CreateSemaphoreA(nullptr, 1, 1, name);
    }
    if (!lease || WaitForSingleObject(lease, 0) != WAIT_OBJECT_0) return false;
    have = true;
    logf("anim_length: acquired the exclusive lease");
    return true;
}
template <class T> bool rd(const void* p, T& v) { return safemem::read(p, &v, sizeof v); }

// The selected clip is 1-based; the records of a model's clips hold the ANM frame count at +0x64 (bones at +0x68)
bool currentIn(char* registry, int& model, int& clip, int& frames, char*& entry) {
    char* table = nullptr;
    int count = 0;
    if (!rd(pModel, model) || model <= 0 || !rd(pClip, clip) || clip < 1 || !rd(registry, table) || !table || !rd(table, count) || count < 1 || count > 100000) return false;
    for (int i = 0; i < count; ++i) {
        int id = 0;
        char* object = nullptr;
        if (!rd(table + 4 + i * 16, id)) return false;
        if (id != model) continue;
        int clips = 0;
        char* entries = nullptr;
        if (!rd(table + 4 + i * 16 + 8, object) || !object || !rd(object + 0x228, clips) || clip > clips || clips > 10000 || !rd(object + 0x230, entries) || !entries) return false;
        entry = entries + (clip - 1) * 0x98;
        int bones = 0;
        return rd(entry + 0x64, frames) && rd(entry + 0x68, bones) && bones > 0 && bones <= 512 && durationMs(frames, fps) > 0;
    }
    return false;
}
bool current(int& model, int& clip, int& frames, char*& entry) {
    if (pRegistry) return currentIn(pRegistry, model, clip, frames, entry);
    for (char* c : registryCandidates)
        if (currentIn(c, model, clip, frames, entry)) {
            pRegistry = c;
            logf("anim_length: model registry at exe+0x%llx", gamescan::rva(c));
            return true;
        }
    return false;
}
bool inImageData(unsigned char* p) {
    unsigned char* b = gamescan::base();
    auto* nt = (IMAGE_NT_HEADERS*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew);
    auto* sec = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec)
        if ((sec->Characteristics & IMAGE_SCN_MEM_WRITE) && p >= b + sec->VirtualAddress && p + 8 <= b + sec->VirtualAddress + sec->Misc.VirtualSize) return true;
    return false;
}
// The config reader loads  lea r9,["ui_animlength"]; lea r8,[length]; mov ecx,<op>; call [cfg]  - and a few lines before it the menu
// animation's model / clip for another native operation:  mov edx,[model]; lea r9,[..]; lea r8,[clip]; mov ecx,<op2>; call [op]
// The operation numbers shift from build to build (Steam 0x2e / 0x82, the standalone game 0x2c / 0x80) but always by the same amount:
// op2 - op is 0x54 in both. Every step must hold EXACTLY ONCE, else the build is "not as expected" and the module stays off:
//   1. the text "ui_animlength" stands once in the game's data,  2. exactly one code place loads it in the sequence above,
//   3. exactly one model / clip load with  op2 == op + 0x54  stands right before it,  4. the config variable lies in the game's data (and before the first write its value must be a plausible time, see tick()).
bool locate() {
    auto texts = gamescan::findStrings("ui_animlength");
    if (texts.size() != 1) { logf("anim_length: the text ui_animlength stands %zu times in the game (expected once)", texts.size()); return false; }
    std::vector<unsigned char*> reads;
    for (unsigned char* q : gamescan::leaRefs(texts[0])) {   // lea r9,[text] (7) - lea r8,[length] (7) - mov ecx,<op> (5) - call [cfg] (ff 15)
        if (q[0] != 0x4c || q[1] != 0x8d || q[2] != 0x0d) continue;
        if (q[7] != 0x4c || q[8] != 0x8d || q[9] != 0x05) continue;
        if (q[14] != 0xb9 || q[16] || q[17] || q[18] || q[19] != 0xff || q[20] != 0x15) continue;
        reads.push_back(q);
    }
    if (reads.size() != 1) { logf("anim_length: %zu places read ui_animlength in the expected way (expected one)", reads.size()); return false; }
    unsigned char* q = reads[0];
    unsigned char* length = gamescan::rip(q + 10);
    const int cfgOp = q[15];
    std::vector<unsigned char*> mc;   // the model / clip load right before: same shape, operation = cfgOp + 0x54
    for (unsigned char* m : gamescan::findAll("8b 15 ? ? ? ? 4c 8d 0d ? ? ? ? 4c 8d 05 ? ? ? ? b9 ? 00 00 00 ff 15", q - 0x200, q))
        if (m[21] == cfgOp + 0x54) mc.push_back(m);
    if (mc.size() != 1) { logf("anim_length: %zu model / clip loads (operation 0x%x) before the config read (expected one)", mc.size(), cfgOp + 0x54); return false; }
    if (!inImageData(length)) return false;
    unsigned char* m = mc[0];
    pLength = (char*)length;
    pModel = (char*)gamescan::rip(m + 2);
    pClip = (char*)gamescan::rip(m + 16);
    if (!inImageData((unsigned char*)pModel) || !inImageData((unsigned char*)pClip)) { pLength = nullptr; return false; }
    // the model registry: the static table pointer loaded right before code reads a model's clip count (+0x228) and clip records (+0x230)
    for (unsigned char* h : gamescan::findAll("28 02 00 00", nullptr, nullptr, 100000)) {
        bool entries = false;
        for (int k = 4; k < 0x40 && !entries; ++k) entries = !memcmp(h + k, "0\x02\x00\x00", 4);
        if (!entries) continue;
        for (unsigned char* w = h - 0x30; w < h; ++w) {
            if (w[0] != 0x48 || w[1] != 0x8b || w[2] != 0x0d) continue;   // mov rcx,[rip+table]
            char* t = (char*)gamescan::rip(w + 3);
            bool known = false;
            for (char* c : registryCandidates) known |= c == t;
            if (!known && inImageData((unsigned char*)t)) registryCandidates.push_back(t);
        }
    }
    logf("anim_length: ui_animlength at exe+0x%llx, model exe+0x%llx, clip exe+0x%llx, %zu registry candidates", gamescan::rva(pLength), gamescan::rva(pModel), gamescan::rva(pClip),
         registryCandidates.size());
    return !registryCandidates.empty();
}
bool writeLength(int value) { return safemem::write(pLength, &value, 4); }

// Every 100 ms while a menu is up (not on a track): the length of the clip that plays now
void tick(bool& haveLease) {
    int model = 0, clip = 0, frames = 0, old = 0;
    char* entry = nullptr;
    if (!current(model, clip, frames, entry)) return;
    if (!acquire(haveLease)) return;
    if (!rd(pLength, old) || old < 0 || old > 600000) return;   // (the configured time in ms must be plausible before anything is written)
    const int ms = durationMs(frames, fps);
    if (old != ms) {
        if (!owned || old != written) previous = old;   // (a freshly loaded config value, not our last write)
        if (!writeLength(ms)) return;
        owned = true;
        written = ms;
    }
    if (model != lastModel || clip != lastClip || entry != lastEntry || frames != frameCount.load())
        logf("anim_length: model %d clip %d, %d frames at %d FPS -> ui_animlength %d ms", model, clip, frames, fps, ms);
    lastModel = model; lastClip = clip; lastEntry = entry; frameCount = frames; lengthMs = ms;
}
void restore() {
    int cur = 0;
    if (owned && pLength && rd(pLength, cur) && cur == written && previous > 0) writeLength(previous);
    owned = false;
}
}  // namespace

void install(fx::Module& m) {
    if (!locate()) {
        m.state = fx::kUnknownBuild;
        logf("anim_length: the ui_animlength code is not as expected in this game build - left alone");
        return;
    }
    fps = fx::cfgInt("anim_length", "fps", 30);
    if (fps < 1 || fps > 240) fps = 30;
    m.state = fx::kInstalled;
}
// A watch thread (not a hook): while on it follows the clip of the menu animation
void toggled(bool on) {
    g_on = on;
    if (!on) { if (!g_thread) restore(); return; }
    if (g_thread.exchange(true)) return;
    if (!life::spawn([] {
        bool haveLease = false;
        try { while (!life::quitting()) {
            Sleep(100);
            if (g_on && !g_inEvent) tick(haveLease);
            else if (!g_on && owned) restore();
        } } catch (...) {
            g_on = false;
            fx::fail(fx::module("anim_length"), "animation worker stopped");
        }
        restore();
        if (haveLease && lease) ReleaseSemaphore(lease, 1, nullptr);
        g_thread = false;
    })) {
        g_thread = false; g_on = false;
        fx::fail(fx::module("anim_length"), "cannot start animation worker");
    }
}
// the game loaded / left a track event: nothing to follow on a track
void event(bool inEvent) { g_inEvent = inEvent; }
void stats(char* out, size_t n) {
    if (frameCount.load() > 0) snprintf(out, n, "menu animation: %d frames at %d FPS -> %d ms", frameCount.load(), fps, lengthMs.load());
    else snprintf(out, n, "waiting for a menu animation");
}
}  // namespace animlength
