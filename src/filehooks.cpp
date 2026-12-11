// CreateFileA / CreateFileW of the whole process, for two users:
//  - the INI cache must know when a file is opened for writing (its parsed values are read anew);
//  - the stall profiler notes which files the game's main thread opens during a hang.
// The hooks are created the first time one of them is switched on; afterwards they stay in place
// and only the two flags decide what they do (switching a user off makes its part a pass-through).
#include "common.h"

#include <MinHook.h>

namespace filehooks {
namespace {
std::atomic<bool> g_ini{false}, g_profiler{false};
std::atomic<bool> g_created{false};
using CreateFileWFn = HANDLE(WINAPI*)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
using CreateFileAFn = HANDLE(WINAPI*)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
CreateFileWFn oCreateFileW = nullptr;
CreateFileAFn oCreateFileA = nullptr;
const DWORD kWrite = GENERIC_WRITE | FILE_WRITE_DATA | FILE_APPEND_DATA;

std::string utf8(LPCWSTR w) {
    if (!w) return "";
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? n - 1 : 0, '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}
HANDLE WINAPI hCreateFileW(LPCWSTR n, DWORD a, DWORD s, LPSECURITY_ATTRIBUTES sa, DWORD c, DWORD f, HANDLE t) {
    life::Inside in;
    if (n && !life::quitting()) {
        const bool write = g_ini && (a & kWrite);
        if (g_profiler || write) {
            const std::string p = utf8(n);
            if (g_profiler) stalls::noteFile(p);
            if (write) ini::noteWrite(p);
        }
    }
    return oCreateFileW(n, a, s, sa, c, f, t);
}
HANDLE WINAPI hCreateFileA(LPCSTR n, DWORD a, DWORD s, LPSECURITY_ATTRIBUTES sa, DWORD c, DWORD f, HANDLE t) {
    life::Inside in;
    if (n && !life::quitting()) {
        if (g_profiler) stalls::noteFile(n);
        if (g_ini && (a & kWrite)) ini::noteWrite(n);
    }
    return oCreateFileA(n, a, s, sa, c, f, t);
}
}  // namespace

void setWatch(bool forIni, bool forProfiler) {
    g_ini = forIni;
    g_profiler = forProfiler;
    if (!(forIni || forProfiler) || g_created.exchange(true)) return;
    HMODULE k = GetModuleHandleW(L"kernelbase.dll");
    if (!k) k = GetModuleHandleW(L"kernel32.dll");
    int n = 0;
    if (void* p = (void*)GetProcAddress(k, "CreateFileW"))
        n += MH_CreateHook(p, (void*)hCreateFileW, (void**)&oCreateFileW) == MH_OK && MH_EnableHook(p) == MH_OK;
    if (void* p = (void*)GetProcAddress(k, "CreateFileA"))
        n += MH_CreateHook(p, (void*)hCreateFileA, (void**)&oCreateFileA) == MH_OK && MH_EnableHook(p) == MH_OK;
    logf("file hooks: %d of 2", n);
    if (n < 2 && forIni) {
        // without them a file the game rewrites could be answered from the old values for up to 200 ms
        fx::Module& m = fx::module("ini_cache");
        m.state = fx::kHookFailed;
        fx::setLive(m, false);
        logf("ini_cache: off (it needs the file hooks)");
    }
}
}  // namespace filehooks
