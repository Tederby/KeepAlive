#pragma once

#include "platform/platform_interfaces.hpp"

namespace keepalive::platform::win32 {

class Win32PowerMonitor final : public IPowerMonitor {
public:
    core::PowerSnapshot QueryPower() const override;
};

} // namespace keepalive::platform::win32
