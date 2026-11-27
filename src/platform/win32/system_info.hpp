#pragma once

#include <cstdint>
#include <string>

namespace keepalive::platform::win32 {

struct HostSystemInfo {
    std::string cpu_brand_raw;
    std::string cpu_brand_short;
    uint32_t physical_cores = 0;
    uint32_t logical_threads = 0;
    uint32_t process_id = 0;
};

// Queries real CPU brand string (via user-mode CPUID), physical/logical topology,
// and current process ID without kernel drivers or WMI overhead.
HostSystemInfo QueryHostSystemInfo();

} // namespace keepalive::platform::win32
