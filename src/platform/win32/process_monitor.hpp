#pragma once

#include "platform/platform_interfaces.hpp"

#include <string>
#include <utility>
#include <vector>

namespace keepalive::platform::win32 {

class Win32ProcessMonitor final : public IProcessMonitor {
public:
    std::string FindRunningWhitelistedProcess(const std::vector<std::string>& whitelist) const override;
    std::vector<std::string> ListRunningProcesses() const override;
    std::vector<RunningProcessInfo> ListRunningProcessesDetailed() const override;
    bool IsFullscreenD3DActive() const override;

private:
    void EnsureWhitelistCache(const std::vector<std::string>& whitelist) const;

    mutable std::vector<std::string> cached_source_;
    mutable std::vector<std::pair<std::wstring, std::string>> cached_wide_entries_;
};

} // namespace keepalive::platform::win32
