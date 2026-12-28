#include "core/workload.hpp"

namespace keepalive::core {

namespace {

inline void CpuRelax() noexcept {
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#if defined(__GNUC__) || defined(__clang__)
    asm volatile("pause" ::: "memory");
#else
    _mm_pause();
#endif
#endif
}

inline void KeepInRegister(uint64_t& val) noexcept {
#if defined(__GNUC__) || defined(__clang__)
    asm volatile("" : "+r"(val));
#else
    volatile uint64_t sink = val;
    val = sink;
#endif
}

} // namespace

#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
void RunWorkloadBatch(uint64_t& state, WorkloadMode mode) noexcept {
    uint64_t x = state != 0 ? state : 0x9E3779B97F4A7C15ULL;

    if (mode == WorkloadMode::Continuous) {
        // 4096 scalar integer xorshift steps take only a few microseconds,
        // keeping the core in C0 while allowing near-instant pause response.
        for (int i = 0; i < 4096; ++i) {
            x ^= x << 13;
            x ^= x >> 7;
            x ^= x << 17;
            KeepInRegister(x);
        }
    } else if (mode == WorkloadMode::Relax) {
        // Low-switching C0 mode: keeps core strictly in C0 (0% C1/C2/C3,
        // zero OS sleep) using x86 PAUSE hints to minimize dynamic ALU power
        // when CPU boost is capped or disabled.
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        KeepInRegister(x);
        for (int i = 0; i < 4096; ++i) {
            CpuRelax();
        }
    } else {
        // Experimental pulsed mode: shorter integer bursts interleaved with
        // x86 PAUSE hints to test lower package power draw.
        for (int i = 0; i < 512; ++i) {
            x ^= x << 13;
            x ^= x >> 7;
            x ^= x << 17;
            KeepInRegister(x);
        }
        for (int i = 0; i < 64; ++i) {
            CpuRelax();
        }
    }

    state = x != 0 ? x : 0x9E3779B97F4A7C15ULL;
}

} // namespace keepalive::core
