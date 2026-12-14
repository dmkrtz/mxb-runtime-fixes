#pragma once
// gamescan.h - finds places in mxbikes.exe at runtime, so the plugin works with
// every game build (public, beta, dev) instead of fixed addresses.
// Code is searched by byte patterns ("48 8b 0d ? ? ? ?", '?' = any byte) in the
// executable's code section; data addresses come from the rip-relative operands
// of the instructions found.
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <vector>
#include <string>

namespace gamescan {

inline unsigned char* base() { return (unsigned char*)GetModuleHandleW(nullptr); }

// The executable's code (all executable sections together, as [begin, end)).
inline bool code(unsigned char*& begin, unsigned char*& end) {
    unsigned char* b = base();
    auto* nt = (IMAGE_NT_HEADERS*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew);
    auto* sec = IMAGE_FIRST_SECTION(nt);
    begin = end = nullptr;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        unsigned char* s = b + sec->VirtualAddress;
        unsigned char* e = s + sec->Misc.VirtualSize;
        if (!begin || s < begin) begin = s;
        if (e > end) end = e;
    }
    return begin != nullptr;
}

struct Pattern { std::vector<int> bytes; };   // -1 = any byte
inline Pattern parse(const char* s) {
    Pattern p;
    while (*s) {
        while (*s == ' ') ++s;
        if (!*s) break;
        if (*s == '?') { p.bytes.push_back(-1); ++s; if (*s == '?') ++s; continue; }
        p.bytes.push_back((int)strtoul(std::string(s, 2).c_str(), nullptr, 16));
        s += 2;
    }
    return p;
}

// Every match of `pattern` in [from, to) (default: the whole code).
inline std::vector<unsigned char*> findAll(const char* pattern, unsigned char* from = nullptr, unsigned char* to = nullptr, size_t max = 4096) {
    std::vector<unsigned char*> r;
    unsigned char *b, *e;
    if (!code(b, e)) return r;
    if (from && from > b) b = from;
    if (to && to < e) e = to;
    const Pattern p = parse(pattern);
    const size_t n = p.bytes.size();
    if (!n || e - b < (ptrdiff_t)n) return r;
    int first = p.bytes[0];
    for (unsigned char* q = b; q + n <= e; ++q) {   // (the image is mapped and readable as a whole)
        if (first >= 0) {
            q = (unsigned char*)memchr(q, first, (size_t)(e - n + 1 - q));
            if (!q) break;
        }
        size_t k = 1;
        while (k < n && (p.bytes[k] < 0 || q[k] == p.bytes[k])) ++k;
        if (k == n) { r.push_back(q); if (r.size() >= max) break; }
    }
    return r;
}
// The single match, or null when there is none or more than one.
inline unsigned char* findUnique(const char* pattern) {
    auto r = findAll(pattern, nullptr, nullptr, 2);
    return r.size() == 1 ? r[0] : nullptr;
}
// The target of a rip-relative operand: disp32 at `disp`, instruction ends `tail` bytes after it.
inline unsigned char* rip(unsigned char* disp, int tail = 4) {
    int32_t d;
    memcpy(&d, disp, 4);
    return disp + tail + d;
}
// The first copy of the zero-terminated string `s` in the image (any section).
inline unsigned char* findString(const char* s) {
    unsigned char* b = base();
    auto* nt = (IMAGE_NT_HEADERS*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew);
    auto* sec = IMAGE_FIRST_SECTION(nt);
    const size_t n = strlen(s) + 1;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
        if (sec->Characteristics & IMAGE_SCN_MEM_EXECUTE) continue;
        unsigned char* q = b + sec->VirtualAddress;
        unsigned char* e = q + sec->Misc.VirtualSize;
        while (q + n <= e) {
            q = (unsigned char*)memchr(q, s[0], (size_t)(e - n + 1 - q));
            if (!q) break;
            if (!memcmp(q, s, n) && (q == b + sec->VirtualAddress || q[-1] == 0)) return q;
            ++q;
        }
    }
    return nullptr;
}
// Every copy of the zero-terminated string `s` in the image (any non-executable section), each standing alone (the byte before is 0).
inline std::vector<unsigned char*> findStrings(const char* s) {
    std::vector<unsigned char*> r;
    unsigned char* b = base();
    auto* nt = (IMAGE_NT_HEADERS*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew);
    auto* sec = IMAGE_FIRST_SECTION(nt);
    const size_t n = strlen(s) + 1;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
        if (sec->Characteristics & IMAGE_SCN_MEM_EXECUTE) continue;
        unsigned char* q = b + sec->VirtualAddress;
        unsigned char* e = q + sec->Misc.VirtualSize;
        while (q + n <= e) {
            q = (unsigned char*)memchr(q, s[0], (size_t)(e - n + 1 - q));
            if (!q) break;
            if (!memcmp(q, s, n) && (q == b + sec->VirtualAddress || q[-1] == 0)) r.push_back(q);
            ++q;
        }
    }
    return r;
}
// Code that loads the address of `target` with a rip-relative lea (48/4c 8d modrm disp32).
inline std::vector<unsigned char*> leaRefs(unsigned char* target) {
    std::vector<unsigned char*> r;
    unsigned char *b, *e;
    if (!target || !code(b, e)) return r;
    for (unsigned char* q = b; q + 7 <= e; ++q) {
        if ((q[0] != 0x48 && q[0] != 0x4c) || q[1] != 0x8d || (q[2] & 0xc7) != 0x05) continue;
        if (rip(q + 3) == target) r.push_back(q);
    }
    return r;
}
inline unsigned long long rva(const void* p) { return p ? (unsigned long long)((const unsigned char*)p - base()) : 0; }

}  // namespace gamescan
