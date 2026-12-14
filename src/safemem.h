// Guarded memory access for the modules (MinGW has no __try/__except): ReadProcessMemory / WriteProcessMemory on our
// own process fail cleanly instead of crashing when the memory is gone or not accessible.
#pragma once
#include <windows.h>
#include <cstddef>
namespace safemem {
inline bool read(const void* p, void* out, size_t n) {
    SIZE_T got = 0; return p && ReadProcessMemory(GetCurrentProcess(), p, out, n, &got) && got == n;
}
inline bool write(void* p, const void* in, size_t n) {
    SIZE_T put = 0; return p && WriteProcessMemory(GetCurrentProcess(), p, in, n, &put) && put == n;
}
}  // namespace safemem
