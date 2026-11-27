#include "platform/win32/worker_pool.hpp"

#include "core/workload.hpp"

#include <algorithm>

namespace keepalive::platform::win32 {

Win32WorkerPool::~Win32WorkerPool() {
    Stop();
}

bool Win32WorkerPool::Start() {
    if (!threads_.empty()) {
        return true;
    }

    // Keep the process at BELOW_NORMAL so the UI, poll timer, and hotkeys stay
    // responsive under heavy load while each worker thread stays at THREAD_PRIORITY_IDLE.
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);

    DWORD detected = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if (detected == 0) {
        SYSTEM_INFO si{};
        GetSystemInfo(&si);
        detected = si.dwNumberOfProcessors > 0 ? si.dwNumberOfProcessors : 1;
    }
    // Single-group DWORD_PTR affinity supports up to 64 logical processors on x64.
    const uint32_t max_bits = static_cast<uint32_t>(sizeof(DWORD_PTR) * 8);
    core_count_ = std::min<uint32_t>(static_cast<uint32_t>(detected), max_bits);

    stopping_.store(false, std::memory_order_release);
    active_.store(false, std::memory_order_release);

    run_event_.Reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    stop_event_.Reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!run_event_.IsValid() || !stop_event_.IsValid()) {
        Stop();
        return false;
    }

    threads_.reserve(core_count_);
    contexts_.reserve(core_count_);

    for (uint32_t i = 0; i < core_count_; ++i) {
        auto ctx = std::make_unique<WorkerContext>();
        ctx->pool = this;
        ctx->core_index = i;

        HANDLE h = CreateThread(nullptr, 0, &Win32WorkerPool::WorkerThreadProc, ctx.get(), 0, nullptr);
        if (h == nullptr) {
            Stop();
            return false;
        }
        threads_.emplace_back(h);
        contexts_.push_back(std::move(ctx));
    }

    return true;
}

void Win32WorkerPool::Stop() {
    stopping_.store(true, std::memory_order_release);
    active_.store(false, std::memory_order_release);

    if (run_event_.IsValid()) {
        ResetEvent(run_event_.Get());
    }
    if (stop_event_.IsValid()) {
        SetEvent(stop_event_.Get());
    }

    for (auto& thread : threads_) {
        if (thread.IsValid()) {
            WaitForSingleObject(thread.Get(), 5000);
        }
    }

    threads_.clear();
    contexts_.clear();
    run_event_.Reset();
    stop_event_.Reset();
}

void Win32WorkerPool::SetActive(bool active) {
    active_.store(active, std::memory_order_release);
    if (!run_event_.IsValid()) {
        return;
    }
    if (active) {
        SetEvent(run_event_.Get());
    } else {
        ResetEvent(run_event_.Get());
    }
}

void Win32WorkerPool::SetWorkloadMode(core::WorkloadMode mode) {
    mode_.store(mode, std::memory_order_relaxed);
}

uint32_t Win32WorkerPool::CoreCount() const {
    return core_count_;
}

DWORD WINAPI Win32WorkerPool::WorkerThreadProc(LPVOID param) {
    auto* ctx = static_cast<WorkerContext*>(param);
    if (ctx != nullptr && ctx->pool != nullptr) {
        ctx->pool->RunWorker(ctx->core_index);
    }
    return 0;
}

void Win32WorkerPool::RunWorker(uint32_t core_index) {
    const DWORD_PTR affinity_mask = (static_cast<DWORD_PTR>(1) << core_index);
    SetThreadAffinityMask(GetCurrentThread(), affinity_mask);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_IDLE);

    uint64_t state = 0x9E3779B97F4A7C15ULL ^ (static_cast<uint64_t>(core_index + 1) * 0xBF58476D1CE4E5B9ULL);
    HANDLE wait_handles[2] = {stop_event_.Get(), run_event_.Get()};

    while (!stopping_.load(std::memory_order_acquire)) {
        // Block at strictly 0.0% CPU while paused.
        const DWORD wait_res = WaitForMultipleObjects(2, wait_handles, FALSE, INFINITE);
        if (wait_res == WAIT_OBJECT_0) {
            break;
        }
        if (wait_res != WAIT_OBJECT_0 + 1) {
            break;
        }

        while (active_.load(std::memory_order_acquire) &&
               !stopping_.load(std::memory_order_acquire)) {
            core::RunWorkloadBatch(state, mode_.load(std::memory_order_relaxed));
        }
    }
}

} // namespace keepalive::platform::win32
