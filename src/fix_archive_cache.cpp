// Archive RAM cache.
//
// The game reads a member of a .pkz archive anew every time it is asked for (loader exe+0x15A490:
// open the archive, find the member, decrypt, inflate). Menus load the same rider / helmet / tyre
// models (25-45 MB each) again and again. Here the bytes the game's own loader produced are kept
// in RAM (768 MB in all, 64 MB per member, least recently used goes first) and handed out on the
// next read, as long as the archive file is unchanged (creation time, modification time, size).
// Nothing is ever written to disk. The first repeated reads are compared byte for byte with the
// game's own loader; a difference switches the module off.
#include "common.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace archive_cache {
namespace {
fx::Module* g_m = nullptr;
struct Buffer { void* data; int size, position; };
using Load = int (*)(Buffer*, const char*, const char*);
using Allocate = int (*)(Buffer*, int);
Load original = nullptr;
Allocate allocate = nullptr;   // exe+0x159860: the game's own allocation of a buffer

struct Stamp {
    FILETIME created, modified;
    DWORD high, low;
    bool operator==(const Stamp& b) const {
        return !CompareFileTime(&created, &b.created) && !CompareFileTime(&modified, &b.modified) && high == b.high && low == b.low;
    }
};
struct Entry { Stamp stamp; std::shared_ptr<std::vector<unsigned char>> bytes; unsigned long long used; };
std::unordered_map<std::string, Entry> entries;
std::mutex mx;
size_t resident = 0;
constexpr size_t limit = 768u << 20, maxEntry = 64u << 20, maxEntries = 4096;
unsigned long long clock = 0;
std::atomic<unsigned long long> hits{0}, misses{0}, avoided{0}, invalidated{0};
std::atomic<int> g_verify{16};

bool stamp(const char* path, Stamp& s) {
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &a) || (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return false;
    s = {a.ftCreationTime, a.ftLastWriteTime, a.nFileSizeHigh, a.nFileSizeLow};
    return true;
}
std::string keyFor(const char* archive, const char* member) {
    char full[32768];
    const auto n = GetFullPathNameA(archive, sizeof full, full, nullptr);
    if (!n || n >= sizeof full) return {};
    std::string key(full);
    for (char& c : key) {
        if (c == '/') c = '\\';
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    }
    key += '\n';   // (the member lookup is case sensitive in the game's reader)
    for (const char* p = member; *p; ++p) key += *p == '\\' ? '/' : *p;
    return key;
}
void erase(std::unordered_map<std::string, Entry>::iterator it) {
    resident -= it->second.bytes->size();
    entries.erase(it);
}
int hooked(Buffer* out, const char* archive, const char* member) {
    life::Inside inside;
    if (life::quitting() || g_m->off || !archive || !member || !out) return original(out, archive, member);
    // only the game's .pkz archives
    const size_t length = strlen(archive);
    if (length < 4 || _stricmp(archive + length - 4, ".pkz")) return original(out, archive, member);
    Stamp before{};
    if (!stamp(archive, before)) return original(out, archive, member);
    const auto key = keyFor(archive, member);
    if (key.empty()) return original(out, archive, member);
    std::shared_ptr<std::vector<unsigned char>> cached;
    {
        std::lock_guard<std::mutex> lock(mx);
        auto it = entries.find(key);
        if (it != entries.end()) {
            if (!(it->second.stamp == before)) { erase(it); ++invalidated; }
            else { cached = it->second.bytes; it->second.used = ++clock; }
        }
    }
    if (cached) {
        if (g_verify > 0) {   // (safety: the first repeated reads still go through the game's loader and are compared)
            const int result = original(out, archive, member);
            if (result || out->size != (int)cached->size() || out->position != 0 || !out->data || memcmp(out->data, cached->data(), cached->size())) {
                { std::lock_guard<std::mutex> lock(mx); entries.clear(); resident = 0; }
                fx::fail(*g_m, "repeated archive read");
            } else if (--g_verify == 0) fx::pass(*g_m, 1, "repeated archive reads");
            return result;
        }
        if (allocate(out, (int)cached->size()) != 0) return 1;
        memcpy(out->data, cached->data(), cached->size());
        ++hits;
        avoided += cached->size();
        return 0;
    }
    ++misses;
    const int result = original(out, archive, member);
    Stamp after{};
    if (result || out->size <= 0 || out->size > (int)maxEntry || out->position != 0 || !out->data || !stamp(archive, after) || !(before == after))
        return result;
    try {
        auto data = std::make_shared<std::vector<unsigned char>>((unsigned char*)out->data, (unsigned char*)out->data + out->size);
        std::lock_guard<std::mutex> lock(mx);
        if (auto it = entries.find(key); it != entries.end()) erase(it);
        while (!entries.empty() && (resident + data->size() > limit || entries.size() >= maxEntries)) {
            auto oldest = std::min_element(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.second.used < b.second.used; });
            erase(oldest);
        }
        entries.emplace(key, Entry{before, data, ++clock});
        resident += data->size();
    } catch (...) { /* (no memory for the cache must never fail a read the game did successfully) */ }
    return result;
}
}  // namespace

void install(fx::Module& m) {
    g_m = &m;
    g_verify = fx::checks(m, 16, 3);
    // loader: push rbx ; push r12 ; push r14 ; mov eax,2CA0h ; call __chkstk ; sub rsp,rax ; mov rax,[__security_cookie] ...
    // allocator: mov [rsp+8],rbx ; push rdi ; sub rsp,20h ; mov rbx,rcx ; mov ecx,edx ; mov edi,edx ; call malloc ; mov [rbx],rax ...
    fx::Site sites[] = {
        {"40 53 41 54 41 56 b8 a0 2c 00 00 e8 ?? ?? ?? ?? 48 2b e0 48 8b 05 ?? ?? ?? ?? 48 33 c4 48 89 84 24 80 2c 00 00"},
        {"48 89 5c 24 08 57 48 83 ec 20 48 8b d9 8b ca 8b fa e8 ?? ?? ?? ?? 48 89 03 48 85 c0 75 ?? b8 01 00 00 00"},
    };
    if (!fx::sitesKnown(m, sites, 2)) return;
    allocate = (Allocate)sites[1].at;
    if (!fx::hook(m, sites[0].at, (void*)hooked, (void**)&original)) return;
    m.state = fx::kInstalled;
    logf("archive_cache: on (768 MB in all, 64 MB per member; the first %d repeated reads are compared)", g_verify.load());
}

void toggled(bool on) {
    if (on) return;
    std::lock_guard<std::mutex> lock(mx);   // off: the RAM goes back at once
    entries.clear();
    resident = 0;
}

void stats(char* out, size_t n) {
    size_t res, cnt;
    { std::lock_guard<std::mutex> lock(mx); res = resident; cnt = entries.size(); }
    snprintf(out, n, "%llu reads from RAM (%.0f MB not read again), %llu first reads, %.0f MB held in %zu members", hits.load(),
             avoided.load() / 1048576.0, misses.load(), res / 1048576.0, cnt);
}
void count(Counters& c) {
    c.arcHits = (long long)hits.load();
    c.arcReads = (long long)misses.load();
    c.arcMB = avoided.load() / 1048576.0;
}
}  // namespace archive_cache
