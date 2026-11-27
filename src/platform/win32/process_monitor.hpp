#pragma once

#include "platform/platform_interfaces.hpp"

namespace keepalive::platform::win32 {

class Win32ProcessMonitor final : public IProcessMonitor {
public:
    std::string FindRunningWhitelistedProcess(const std::vector<std::string>& whitelist) const override;
    std::vector<std::string> ListRunningProcesses() const override;
    bool IsFullscreenD3DActive() const override;
};

} // namespace keepalive::platform::win32
