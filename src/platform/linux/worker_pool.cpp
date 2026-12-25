#include "platform/linux/worker_pool.hpp"

#include "core/workload.hpp"

#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#include <unistd.h>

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

        while (active_.load(std::memory_order_acquire) &&
               !stopping_.load(std::memory_order_acquire)) {
            core::RunWorkloadBatch(state, mode_.load(std::memory_order_relaxed));
        }
    }
}

} // namespace keepalive::platform::linux_backend
