#include "platform/linux/worker_pool.hpp"

#include "core/workload.hpp"

#include <pthread.h>
#include <sched.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>

namespace keepalive::platform::linux_backend {

namespace {

std::vector<uint32_t> DetectAvailableCpuIds() {
    std::vector<uint32_t> ids;

    cpu_set_t mask;
    CPU_ZERO(&mask);
    if (sched_getaffinity(0, sizeof(mask), &mask) == 0) {
        for (uint32_t cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
            if (CPU_ISSET(cpu, &mask)) {
                ids.push_back(cpu);
            }
        }
    }

    if (ids.empty()) {
        long online = sysconf(_SC_NPROCESSORS_ONLN);
        if (online <= 0) {
            online = 1;
        }
        const uint32_t count = static_cast<uint32_t>(online);
        ids.reserve(count);
        for (uint32_t cpu = 0; cpu < count; ++cpu) {
            ids.push_back(cpu);
        }
    }

    return ids;
}

bool ReadUint32File(const std::filesystem::path& path, uint32_t& out) {
    std::ifstream file(path);
    if (!file.is_open()) {
        return false;
    }
    unsigned long long val = 0;
    if (!(file >> val)) {
        return false;
    }
    if (val > std::numeric_limits<uint32_t>::max()) {
        val = std::numeric_limits<uint32_t>::max();
    }
    out = static_cast<uint32_t>(val);
    return true;
}

void AddMicroseconds(struct timespec& ts, uint32_t us) noexcept {
    const long ns_add = static_cast<long>(us % 1000000U) * 1000L;
    ts.tv_sec += static_cast<time_t>(us / 1000000U);
    ts.tv_nsec += ns_add;
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec += 1;
        ts.tv_nsec -= 1000000000L;
    }
}

bool TimespecPassed(const struct timespec& target, const struct timespec& now) noexcept {
    if (now.tv_sec != target.tv_sec) {
        return now.tv_sec > target.tv_sec;
    }
    return now.tv_nsec >= target.tv_nsec;
}

} // namespace

LinuxWorkerPool::~LinuxWorkerPool() {
    Stop();
}

bool LinuxWorkerPool::Start() {
    if (!threads_.empty()) {
        return true;
    }

    cpu_ids_ = DetectAvailableCpuIds();
    core_count_ = static_cast<uint32_t>(cpu_ids_.size());
    if (core_count_ == 0) {
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_.store(false, std::memory_order_release);
        active_.store(false, std::memory_order_release);
    }

    threads_.reserve(core_count_);
    try {
        for (uint32_t cpu_id : cpu_ids_) {
            threads_.emplace_back(&LinuxWorkerPool::RunWorker, this, cpu_id);
        }
    } catch (...) {
        Stop();
        return false;
    }

    return true;
}

void LinuxWorkerPool::Stop() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_.store(true, std::memory_order_release);
        active_.store(false, std::memory_order_release);
    }
    cv_.notify_all();

    for (auto& thread : threads_) {
        if (thread.joinable()) {
            thread.join();
        }
    }

    threads_.clear();
    cpu_ids_.clear();
    core_count_ = 0;
}

void LinuxWorkerPool::SetActive(bool active) {
    bool notify = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const bool prev = active_.exchange(active, std::memory_order_acq_rel);
        notify = (active && !prev);
    }
    if (notify) {
        cv_.notify_all();
    }
}

void LinuxWorkerPool::SetWorkloadMode(core::WorkloadMode mode) {
    mode_.store(mode, std::memory_order_relaxed);
}

uint32_t LinuxWorkerPool::CoreCount() const {
    return core_count_;
}

void LinuxWorkerPool::SetPaceIntervalUs(uint32_t pace_us) {
    pace_us_.store(pace_us, std::memory_order_relaxed);
}

uint32_t LinuxWorkerPool::PaceIntervalUs() const {
    return pace_us_.load(std::memory_order_relaxed);
}

uint32_t LinuxWorkerPool::DetectRecommendedC1PaceUs() {
    // Inspect CPU0 cpuidle states: find the smallest residency among deep states
    // (latency >= 50 us, e.g., ACPI C2/C3 -> Zen 2 CC6) and pick ~40% of it so
    // Linux's menu/teo cpuidle governor stays strictly in shallow C1.
    const std::filesystem::path cpuidle_dir("/sys/devices/system/cpu/cpu0/cpuidle");
    std::error_code ec;
    uint32_t min_deep_residency_us = std::numeric_limits<uint32_t>::max();

    if (std::filesystem::exists(cpuidle_dir, ec)) {
        for (const auto& entry : std::filesystem::directory_iterator(cpuidle_dir, ec)) {
            if (ec) {
                break;
            }
            const std::filesystem::path dir = entry.path();
            uint32_t latency = 0;
            uint32_t residency = 0;
            if (!ReadUint32File(dir / "latency", latency)) {
                continue;
            }
            if (!ReadUint32File(dir / "residency", residency)) {
                continue;
            }
            if (latency >= 50 && residency > 0) {
                min_deep_residency_us = std::min(min_deep_residency_us, residency);
            }
        }
    }

    if (min_deep_residency_us == std::numeric_limits<uint32_t>::max()) {
        return 250;
    }

    // Target ~35% of the shallowest deep-idle residency, clamped to [100, 350] us.
    const uint32_t recommended = (min_deep_residency_us * 35U) / 100U;
    return std::clamp<uint32_t>(recommended, 100U, 350U);
}

void LinuxWorkerPool::RunWorker(uint32_t cpu_id) {
    if (cpu_id < CPU_SETSIZE) {
        cpu_set_t cpuset;
        CPU_ZERO(&cpuset);
        CPU_SET(cpu_id, &cpuset);
        (void)pthread_setaffinity_np(pthread_self(), sizeof(cpu_set_t), &cpuset);
    }

    // Use SCHED_IDLE so interactive desktop, audio, and game threads always preempt keepalive workers.
    sched_param param{};
    param.sched_priority = 0;
    if (pthread_setschedparam(pthread_self(), SCHED_IDLE, &param) != 0) {
        // Fallback to lowest standard nice priority if SCHED_IDLE is restricted.
        (void)setpriority(PRIO_PROCESS, 0, 19);
    }

    // Tighten per-thread timer slack so short C1-guard sleeps stay well below
    // deep C-state (C2/C3) target residencies without kernel coalescing drift.
    (void)prctl(PR_SET_TIMERSLACK, 10000UL, 0, 0, 0);

    std::string thread_name = "ka-cpu" + std::to_string(cpu_id);
    if (thread_name.size() > 15) {
        thread_name.resize(15);
    }
    (void)pthread_setname_np(pthread_self(), thread_name.c_str());

    uint64_t state = 0x9E3779B97F4A7C15ULL ^ (static_cast<uint64_t>(cpu_id + 1) * 0xBF58476D1CE4E5B9ULL);

    while (true) {
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this]() {
                return stopping_.load(std::memory_order_acquire) ||
                       active_.load(std::memory_order_acquire);
            });
            if (stopping_.load(std::memory_order_acquire)) {
                break;
            }
        }

        struct timespec next_wakeup{};
        bool have_wakeup = false;

        while (active_.load(std::memory_order_acquire) &&
               !stopping_.load(std::memory_order_acquire)) {
            const uint32_t pace_us = pace_us_.load(std::memory_order_relaxed);
            if (pace_us == 0) {
                have_wakeup = false;
                core::RunWorkloadBatch(state, mode_.load(std::memory_order_relaxed));
                continue;
            }

            // Execute a minimal scalar integer batch to confirm C0 wakeup, then
            // sleep strictly shorter than deep C-state residency (staying in C1).
            core::RunWorkloadBatch(state, core::WorkloadMode::Pulsed);

            struct timespec now{};
            clock_gettime(CLOCK_MONOTONIC, &now);
            if (!have_wakeup || TimespecPassed(next_wakeup, now)) {
                next_wakeup = now;
                have_wakeup = true;
            }
            AddMicroseconds(next_wakeup, pace_us);
            (void)clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next_wakeup, nullptr);
        }
    }
}

} // namespace keepalive::platform::linux_backend
