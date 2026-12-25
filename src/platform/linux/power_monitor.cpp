#include "platform/linux/power_monitor.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <string>

namespace keepalive::platform::linux_backend {

namespace {

bool ReadTrimmedLine(const std::filesystem::path& path, std::string& out) {
    std::ifstream file(path);
    if (!file.is_open()) {
        return false;
    }
    if (!std::getline(file, out)) {
        return false;
    }
    while (!out.empty() && std::isspace(static_cast<unsigned char>(out.back()))) {
        out.pop_back();
    }
    size_t start = 0;
    while (start < out.size() && std::isspace(static_cast<unsigned char>(out[start]))) {
        ++start;
    }
    if (start > 0) {
        out.erase(0, start);
    }
    return !out.empty();
}

bool ReadIntFile(const std::filesystem::path& path, int& out) {
    std::string text;
    if (!ReadTrimmedLine(path, text)) {
        return false;
    }
    try {
        out = std::stoi(text);
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace

LinuxPowerMonitor::LinuxPowerMonitor(std::filesystem::path power_supply_dir)
    : power_supply_dir_(std::move(power_supply_dir)) {}

core::PowerSnapshot LinuxPowerMonitor::QueryPower() const {
    core::PowerSnapshot snap{};
    snap.on_ac_power = true;
    snap.battery_present = false;
    snap.battery_percent = 100;

    std::error_code ec;
    if (!std::filesystem::exists(power_supply_dir_, ec)) {
        return snap;
    }

    bool found_mains = false;
    bool any_mains_online = false;
    bool found_system_battery = false;
    bool any_battery_discharging = false;
    int battery_capacity_sum = 0;
    int battery_capacity_count = 0;

    for (const auto& entry : std::filesystem::directory_iterator(power_supply_dir_, ec)) {
        if (ec) {
            break;
        }
        const std::filesystem::path dir = entry.path();
        std::string type;
        if (!ReadTrimmedLine(dir / "type", type)) {
            continue;
        }

        if (type == "Mains") {
            int online = 0;
            if (ReadIntFile(dir / "online", online)) {
                found_mains = true;
                if (online != 0) {
                    any_mains_online = true;
                }
            }
            continue;
        }

        if (type == "Battery") {
            // Skip peripheral/device batteries (e.g. wireless mouse or headset).
            std::string scope;
            if (ReadTrimmedLine(dir / "scope", scope) && scope != "System") {
                continue;
            }

            int present = 1;
            if (ReadIntFile(dir / "present", present) && present == 0) {
                continue;
            }

            found_system_battery = true;

            int capacity = -1;
            if (ReadIntFile(dir / "capacity", capacity)) {
                battery_capacity_sum += std::clamp(capacity, 0, 100);
                ++battery_capacity_count;
            }

            std::string status;
            if (ReadTrimmedLine(dir / "status", status) && status == "Discharging") {
                any_battery_discharging = true;
            }
        }
    }

    if (found_mains) {
        snap.on_ac_power = any_mains_online;
    } else if (found_system_battery) {
        snap.on_ac_power = !any_battery_discharging;
    }

    if (found_system_battery) {
        snap.battery_present = true;
        if (battery_capacity_count > 0) {
            snap.battery_percent = battery_capacity_sum / battery_capacity_count;
        }
    }

    return snap;
}

} // namespace keepalive::platform::linux_backend
