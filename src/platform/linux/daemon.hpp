#pragma once

#include <sys/types.h>

#include <filesystem>
#include <string>
#include <string_view>

namespace keepalive::platform::linux_backend {

std::filesystem::path DefaultLockPath();

class SingleInstanceLock {
public:
    SingleInstanceLock() = default;
    ~SingleInstanceLock();

    SingleInstanceLock(const SingleInstanceLock&) = delete;
    SingleInstanceLock& operator=(const SingleInstanceLock&) = delete;

    bool Acquire(std::string& error_out, const std::filesystem::path& lock_path = {});
    void Release();

    const std::filesystem::path& Path() const { return lock_path_; }

private:
    int fd_ = -1;
    std::filesystem::path lock_path_;
};

class PidFileGuard {
public:
    PidFileGuard() = default;
    ~PidFileGuard();

    PidFileGuard(const PidFileGuard&) = delete;
    PidFileGuard& operator=(const PidFileGuard&) = delete;

    bool Write(const std::filesystem::path& pid_path, std::string& error_out);
    void Remove();

private:
    std::filesystem::path pid_path_;
    bool active_ = false;
};

struct RunningInstanceInfo {
    bool running = false;
    pid_t pid = -1;
    std::filesystem::path source_path;
};

RunningInstanceInfo QueryRunningInstance(const std::filesystem::path& pid_file = {});

bool SendSignalToRunningInstance(
    int sig,
    const std::filesystem::path& pid_file,
    pid_t& out_pid,
    std::string& error_out);

bool StopRunningInstance(
    const std::filesystem::path& pid_file,
    int timeout_ms,
    pid_t& out_pid,
    std::string& error_out);

bool RedirectOutputToFile(const std::filesystem::path& log_file, std::string& error_out);

enum class DaemonizeOutcome {
    InDaemon,
    ParentSuccess,
    ParentFailed
};

class DaemonStartupChannel {
public:
    DaemonStartupChannel() = default;
    ~DaemonStartupChannel();

    DaemonStartupChannel(const DaemonStartupChannel&) = delete;
    DaemonStartupChannel& operator=(const DaemonStartupChannel&) = delete;

    void AttachWriteFd(int fd);
    void NotifyReady();
    void NotifyError(std::string_view message);
    void Close();

private:
    int write_fd_ = -1;
};

DaemonizeOutcome DaemonizeProcess(
    const std::filesystem::path& log_file,
    DaemonStartupChannel& channel_out,
    pid_t& daemon_pid_out,
    std::string& error_out);

} // namespace keepalive::platform::linux_backend
