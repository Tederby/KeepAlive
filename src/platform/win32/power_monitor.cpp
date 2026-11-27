#include "platform/win32/power_monitor.hpp"

#include <windows.h>

namespace keepalive::platform::win32 {

core::PowerSnapshot Win32PowerMonitor::QueryPower() const {
    core::PowerSnapshot snap{};
    SYSTEM_POWER_STATUS sps{};
    if (!GetSystemPowerStatus(&sps)) {
        snap.on_ac_power = true;
        snap.battery_present = false;
        snap.battery_percent = 100;
        return snap;
    }

    // ACLineStatus: 0 = Offline (DC battery), 1 = Online (AC), 255 = Unknown.
    snap.on_ac_power = (sps.ACLineStatus != 0);
    // BatteryFlag bit 128 means no system battery; 255 means unknown.
    snap.battery_present = ((sps.BatteryFlag & 128) == 0 && sps.BatteryFlag != 255 && sps.BatteryLifePercent <= 100);
    snap.battery_percent = (sps.BatteryLifePercent <= 100)
        ? static_cast<int>(sps.BatteryLifePercent)
        : 100;
    return snap;
}

} // namespace keepalive::platform::win32
