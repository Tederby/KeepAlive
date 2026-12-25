#pragma once

#include "platform/platform_interfaces.hpp"

#include <filesystem>

namespace keepalive::platform::linux_backend {

class LinuxPowerMonitor final : public IPowerMonitor {
public:
    explicit LinuxPowerMonitor(std::filesystem::path power_supply_dir = "/sys/class/power_supply");

    core::PowerSnapshot QueryPower() const override;

private:
    std::filesystem::path power_supply_dir_;
};

} // namespace keepalive::platform::linux_backend
