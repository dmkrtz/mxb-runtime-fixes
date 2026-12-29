#pragma once
#include <atomic>
#include <cstdint>
namespace health {
// Only timestamps and process counters. No game pointers, no worker or file I/O.
inline std::atomic<unsigned> phase{0};
inline void riding(bool active) noexcept {
    const unsigned before = phase.load();
    if (bool(before & 1u) != active) phase.fetch_add(1);
}
struct Trend {
    static constexpr int N = 21;
    int64_t kib[N]{};
    unsigned count = 0;
    uint64_t last = 0;
    int growth = 0;
    bool sustained = false;
    void sample(uint64_t now, int64_t amount) noexcept {
        if (count && (now < last || now-last > 45000)) *this = {};
        if (count && now-last < 30000) return;
        last = now;
        if (count == N) { for (int i=1;i<N;++i) kib[i-1]=kib[i]; }
        else ++count;
        kib[count-1]=amount;
        if (count != N) return;
        const auto diff = amount-kib[0];
        int rises=0;
        int64_t largest=0;
        for(int i=1;i<N;++i) {
            const auto step=kib[i]-kib[i-1];
            if (step>=128) ++rises;
            if (step>largest) largest=step;
        }
        growth = int(diff/1024);
        sustained = diff>=10240 && kib[10]-kib[0]>=3072 && amount-kib[10]>=3072 &&
                    rises>=6 && largest<=diff/2;
    }
};
}
