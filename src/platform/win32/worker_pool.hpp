#pragma once

#include "platform/platform_interfaces.hpp"
#include "platform/win32/win32_raii.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace keepalive::platform::win32 {

class Win32WorkerPool final : public IWorkerPool {
public:
    Win32WorkerPool() = default;
    ~Win32WorkerPool() override;

    Win32WorkerPool(const Win32WorkerPool&) = delete;
    Win32WorkerPool& operator=(const Win32WorkerPool&) = delete;

    bool Start() override;
    void Stop() override;
    void SetActive(bool active) override;
    void SetWorkloadMode(core::WorkloadMode mode) override;
    uint32_t CoreCount() const override;

private:
    struct WorkerContext {
        Win32WorkerPool* pool = nullptr;
        uint32_t core_index = 0;
    };

    static DWORD WINAPI WorkerThreadProc(LPVOID param);
    void RunWorker(uint32_t core_index);

    std::atomic<bool> active_{false};
    std::atomic<bool> stopping_{false};
    std::atomic<core::WorkloadMode> mode_{core::WorkloadMode::Continuous};

    UniqueHandle run_event_;
    UniqueHandle stop_event_;
    std::vector<UniqueHandle> threads_;
    std::vector<std::unique_ptr<WorkerContext>> contexts_;
    uint32_t core_count_ = 0;
};

} // namespace keepalive::platform::win32
