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

private:
    void RunWorker(uint32_t cpu_id);

    std::atomic<bool> active_{false};
    std::atomic<bool> stopping_{false};
    std::atomic<core::WorkloadMode> mode_{core::WorkloadMode::Continuous};

    std::mutex mutex_;
    std::condition_variable cv_;
    std::vector<uint32_t> cpu_ids_;
    std::vector<std::thread> threads_;
    uint32_t core_count_ = 0;
};

} // namespace keepalive::platform::linux_backend
