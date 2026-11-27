#pragma once

#include "core/config.hpp"
#include "core/state_machine.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace keepalive::platform {

class IWorkerPool {
public:
    virtual ~IWorkerPool() = default;

    virtual bool Start() = 0;
    virtual void Stop() = 0;
    virtual void SetActive(bool active) = 0;
    virtual void SetWorkloadMode(core::WorkloadMode mode) = 0;
    virtual uint32_t CoreCount() const = 0;
};

class IPowerMonitor {
public:
    virtual ~IPowerMonitor() = default;

    virtual core::PowerSnapshot QueryPower() const = 0;
};

struct RunningProcessInfo {
    std::string exe_name;
    bool has_visible_window = false;
};

class IProcessMonitor {
public:
    virtual ~IProcessMonitor() = default;

    // Returns the first matching executable name from whitelist, or empty string.
    virtual std::string FindRunningWhitelistedProcess(const std::vector<std::string>& whitelist) const = 0;

    // Returns sorted, deduplicated executable names of currently running processes for UI picking.
    virtual std::vector<std::string> ListRunningProcesses() const = 0;

    // Returns deduplicated running processes with visible-window apps sorted first.
    virtual std::vector<RunningProcessInfo> ListRunningProcessesDetailed() const = 0;

    // Returns true if a fullscreen Direct3D application is currently active.
    virtual bool IsFullscreenD3DActive() const = 0;
};

} // namespace keepalive::platform
