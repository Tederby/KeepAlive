#pragma once

#include "platform/platform_interfaces.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

namespace keepalive::platform::linux_backend {

class LinuxWorkerPool final : public IWorkerPool {
public:
    LinuxWorkerPool() = default;
    ~LinuxWorkerPool() override;

    LinuxWorkerPool(const LinuxWorkerPool&) = delete;
    LinuxWorkerPool& operator=(const LinuxWorkerPool&) = delete;

    bool Start() override;
    void Stop() override;
    void SetActive(bool active) override;
    void SetWorkloadMode(core::WorkloadMode mode) override;
    uint32_t CoreCount() const override;

    // Linux-specific microsecond pacing interval between workload batches.
    // 0 = pure C0 spin (legacy behavior); > 0 = sleep between short batches so
    // the cpuidle governor stays in shallow C1 and blocks deep C2/C3 (CC6).
    void SetPaceIntervalUs(uint32_t pace_us);
    uint32_t PaceIntervalUs() const;

    // Queries sysfs cpuidle residencies to compute a safe C1-only pace interval
    // strictly below the shallowest deep-idle state (C2/C3).
    static uint32_t DetectRecommendedC1PaceUs();

private:
    void RunWorker(uint32_t cpu_id);

    std::atomic<bool> active_{false};
    std::atomic<bool> stopping_{false};
    std::atomic<core::WorkloadMode> mode_{core::WorkloadMode::Continuous};
    std::atomic<uint32_t> pace_us_{0};

    std::mutex mutex_;
    std::condition_variable cv_;
    std::vector<uint32_t> cpu_ids_;
    std::vector<std::thread> threads_;
    uint32_t core_count_ = 0;
};

} // namespace keepalive::platform::linux_backend
