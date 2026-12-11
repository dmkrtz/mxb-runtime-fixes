// No splash minimum time.
//
// The game keeps its start-up splash for at least 3000 ms (its dialog handler: "mov eax,[now] ; sub eax,[shown at] ;
// cmp eax, 3000 ; jge -> main menu"). The 3000 is set to 0 in memory: the menu comes as soon as the game is ready. Not a hook -
// two bytes of the running game are changed, only where the pattern is found exactly once with the 3000 in it. Switching the
// module off puts the 3000 back (only if it was ours).
#include "common.h"

#include <cstring>

namespace splash {
namespace {
unsigned char* g_p = nullptr;   // the "cmp eax, imm32" (set by install)
bool g_owned = false;           // the bytes were changed by us (not by another plugin)
const unsigned char kOrig[] = {0x3D, 0xB8, 0x0B, 0x00, 0x00};   // cmp eax, 0BB8h
const unsigned char kZero[] = {0x3D, 0x00, 0x00, 0x00, 0x00};   // cmp eax, 0

bool writeBytes(unsigned char* p, const unsigned char* bytes) {
    DWORD old = 0;
    if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old)) return false;
    memcpy(p + 1, bytes + 1, 2);   // only the 16-bit value changes: bytes 1 and 2
    VirtualProtect(p, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 5);
    return true;
}
}  // namespace

void install(fx::Module& m) {
    // mov eax,[now] ; sub eax,[splash shown at] ; cmp eax,3000 ; jge main menu ; cmp dword [..],0
    fx::Site site{"8b 05 ?? ?? ?? ?? 2b 05 ?? ?? ?? ?? 3d b8 0b 00 00 7d ?? 83 3d ?? ?? ?? ?? 00", 12};
    if (!fx::sitesKnown(m, &site, 1)) {
        // the same place with the minimum already 0: another plugin (or the game itself) did it
        if (m.state == fx::kUnknownBuild && fx::findUnique("8b 05 ?? ?? ?? ?? 2b 05 ?? ?? ?? ?? 3d 00 00 00 00 7d ?? 83 3d ?? ?? ?? ?? 00")) {
            m.state = fx::kAlreadyFixed;
            const std::string who = fx::knownFixPlugin();
            strncpy(m.who, who.empty() ? "another plugin" : who.c_str(), sizeof m.who - 1);
            logf("splash: the minimum time is 0 already (%s) - nothing to do", m.who);
        }
        return;
    }
    g_p = site.at;
    m.state = fx::kInstalled;
    logf("splash: found, the minimum time is changed when the module is on");
}

void toggled(bool on) {
    if (!g_p) return;
    if (on && !g_owned && memcmp(g_p, kOrig, sizeof kOrig) == 0) {
        if (writeBytes(g_p, kZero)) { g_owned = true; logf("splash: minimum time 3000 ms -> 0"); }
    } else if (!on && g_owned) {
        if (writeBytes(g_p, kOrig)) { g_owned = false; logf("splash: minimum time back to 3000 ms"); }
    }
}
}  // namespace splash
