#pragma once

#include <filesystem>
#include <string>

namespace keepalive::platform::win32 {

// Returns the path to KeepAlive.lnk inside the current user's Startup folder,
// or an empty path if the folder cannot be resolved.
std::filesystem::path GetStartupShortcutPath();

// Returns true if the opt-in Startup folder shortcut currently exists.
bool IsStartupShortcutEnabled();

// Explicitly creates or removes the opt-in Startup folder shortcut without
// touching the Windows Registry.
bool SetStartupShortcutEnabled(
    bool enable,
    const std::filesystem::path& exe_path,
    std::string* error_msg = nullptr);

} // namespace keepalive::platform::win32
