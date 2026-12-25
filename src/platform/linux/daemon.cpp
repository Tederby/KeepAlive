#include "platform/linux/daemon.hpp"

#include <csignal>
#include <cstdlib>
#include <ctime>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <fstream>
#include <sstream>

namespace keepalive::platform::linux_backend {

namespace {

bool SetCloseOnExec(int fd) {
    const int flags = fcntl(fd, F_GETFD);
    if (flags < 0) {
        return false;
    }
    return fcntl(fd, F_SETFD, flags | FD_CLOEXEC) == 0;
}

bool WriteAll(int fd, std::string_view data) {
    size_t offset = 0;
    while (offset < data.size()) {
        const ssize_t n = write(fd, data.data() + offset, data.size() - offset);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        offset += static_cast<size_t>(n);
    }
    return true;
}

bool ReadPidFromFd(int fd, pid_t& out_pid) {
    char buf[64]{};
    const ssize_t n = pread(fd, buf, sizeof(buf) - 1, 0);
    if (n <= 0) {
        return false;
    }
    buf[n] = '\0';
    char* end = nullptr;
    errno = 0;
    const long val = std::strtol(buf, &end, 10);
    if (errno != 0 || end == buf || val <= 1) {
        return false;
    }
    out_pid = static_cast<pid_t>(val);
    return true;
}

bool ReadPidFromFile(const std::filesystem::path& path, pid_t& out_pid) {
    std::ifstream in(path);
    if (!in.is_open()) {
        return false;
    }
    long val = 0;
    if (!(in >> val) || val <= 1) {
        return false;
    }
    out_pid = static_cast<pid_t>(val);
    return true;
}

bool IsProcessAlive(pid_t pid) {
    if (pid <= 1) {
        return false;
    }
    if (kill(pid, 0) == 0) {
        return true;
    }
    return errno == EPERM;
}

void SleepMs(int milliseconds) {
    if (milliseconds <= 0) {
        return;
    }
    struct timespec req{};
    req.tv_sec = milliseconds / 1000;
    req.tv_nsec = static_cast<long>(milliseconds % 1000) * 1000000L;
    (void)nanosleep(&req, nullptr);
}

std::string SanitizeSingleLine(std::string_view msg) {
    std::string out;
    out.reserve(msg.size());
    for (char c : msg) {
        if (c == '\n' || c == '\r') {
            out.push_back(' ');
        } else {
            out.push_back(c);
        }
    }
    return out;
}

} // namespace

std::filesystem::path DefaultLockPath() {
    const char* runtime_dir = std::getenv("XDG_RUNTIME_DIR");
    if (runtime_dir != nullptr && runtime_dir[0] != '\0') {
        return std::filesystem::path(runtime_dir) / "keepalive.lock";
    }
    return std::filesystem::path("/tmp") / ("keepalive-" + std::to_string(getuid()) + ".lock");
}

SingleInstanceLock::~SingleInstanceLock() {
    Release();
}

bool SingleInstanceLock::Acquire(std::string& error_out, const std::filesystem::path& lock_path) {
    Release();

    lock_path_ = lock_path.empty() ? DefaultLockPath() : lock_path;
    fd_ = open(lock_path_.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (fd_ < 0) {
        error_out = "Failed to open lock file " + lock_path_.string() + ": " + std::strerror(errno);
        return false;
    }

    if (flock(fd_, LOCK_EX | LOCK_NB) != 0) {
        if (errno == EWOULDBLOCK) {
            error_out = "Another KeepAlive instance is already running (" + lock_path_.string() + ").";
        } else {
            error_out = "Failed to lock " + lock_path_.string() + ": " + std::strerror(errno);
        }
        close(fd_);
        fd_ = -1;
        return false;
    }

    if (ftruncate(fd_, 0) == 0) {
        const std::string pid_line = std::to_string(getpid()) + "\n";
        (void)WriteAll(fd_, pid_line);
    }
    return true;
}

void SingleInstanceLock::Release() {
    if (fd_ >= 0) {
        close(fd_);
        fd_ = -1;
    }
}

PidFileGuard::~PidFileGuard() {
    Remove();
}

bool PidFileGuard::Write(const std::filesystem::path& pid_path, std::string& error_out) {
    Remove();
    if (pid_path.empty()) {
        return true;
    }

    std::error_code ec;
    if (pid_path.has_parent_path()) {
        std::filesystem::create_directories(pid_path.parent_path(), ec);
        if (ec) {
            error_out = "Failed to create directory for PID file " + pid_path.string() + ": " + ec.message();
            return false;
        }
    }

    const int fd = open(pid_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) {
        error_out = "Failed to open PID file " + pid_path.string() + ": " + std::strerror(errno);
        return false;
    }

    const std::string pid_line = std::to_string(getpid()) + "\n";
    const bool ok = WriteAll(fd, pid_line);
    const int saved_errno = errno;
    close(fd);
    if (!ok) {
        error_out = "Failed to write PID file " + pid_path.string() + ": " + std::strerror(saved_errno);
        return false;
    }

    pid_path_ = pid_path;
    active_ = true;
    return true;
}

void PidFileGuard::Remove() {
    if (active_ && !pid_path_.empty()) {
        std::error_code ec;
        std::filesystem::remove(pid_path_, ec);
    }
    active_ = false;
    pid_path_.clear();
}

RunningInstanceInfo QueryRunningInstance(const std::filesystem::path& pid_file) {
    RunningInstanceInfo info{};
    if (!pid_file.empty()) {
        info.source_path = pid_file;
        pid_t pid = -1;
        if (ReadPidFromFile(pid_file, pid) && IsProcessAlive(pid)) {
            info.running = true;
            info.pid = pid;
        }
        return info;
    }

    const std::filesystem::path lock_path = DefaultLockPath();
    info.source_path = lock_path;
    const int fd = open(lock_path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return info;
    }

    if (flock(fd, LOCK_EX | LOCK_NB) == 0) {
        // Lock acquired -> no active KeepAlive instance holds it.
        (void)flock(fd, LOCK_UN);
        close(fd);
        return info;
    }

    if (errno == EWOULDBLOCK) {
        pid_t pid = -1;
        if (ReadPidFromFd(fd, pid)) {
            info.running = true;
            info.pid = pid;
        }
    }
    close(fd);
    return info;
}

bool SendSignalToRunningInstance(
    int sig,
    const std::filesystem::path& pid_file,
    pid_t& out_pid,
    std::string& error_out) {
    out_pid = -1;
    const RunningInstanceInfo info = QueryRunningInstance(pid_file);
    if (!info.running || info.pid <= 1) {
        error_out = "No running KeepAlive instance found.";
        return false;
    }

    if (kill(info.pid, sig) != 0) {
        error_out = "Failed to signal KeepAlive (PID " + std::to_string(info.pid) + "): " + std::strerror(errno);
        return false;
    }

    out_pid = info.pid;
    return true;
}

bool StopRunningInstance(
    const std::filesystem::path& pid_file,
    int timeout_ms,
    pid_t& out_pid,
    std::string& error_out) {
    if (!SendSignalToRunningInstance(SIGTERM, pid_file, out_pid, error_out)) {
        return false;
    }

    constexpr int kPollStepMs = 50;
    int waited_ms = 0;
    while (waited_ms < timeout_ms) {
        if (!IsProcessAlive(out_pid)) {
            return true;
        }
        const RunningInstanceInfo current = QueryRunningInstance(pid_file);
        if (!current.running || current.pid != out_pid) {
            return true;
        }
        SleepMs(kPollStepMs);
        waited_ms += kPollStepMs;
    }

    error_out = "Timed out waiting for KeepAlive (PID " + std::to_string(out_pid) + ") to stop.";
    return false;
}

bool RedirectOutputToFile(const std::filesystem::path& log_file, std::string& error_out) {
    if (log_file.empty()) {
        return true;
    }

    std::error_code ec;
    if (log_file.has_parent_path()) {
        std::filesystem::create_directories(log_file.parent_path(), ec);
        if (ec) {
            error_out = "Failed to create directory for log file " + log_file.string() + ": " + ec.message();
            return false;
        }
    }

    const int fd = open(log_file.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0) {
        error_out = "Failed to open log file " + log_file.string() + ": " + std::strerror(errno);
        return false;
    }

    if (dup2(fd, STDOUT_FILENO) < 0 || dup2(fd, STDERR_FILENO) < 0) {
        const int saved_errno = errno;
        close(fd);
        error_out = "Failed to redirect output to " + log_file.string() + ": " + std::strerror(saved_errno);
        return false;
    }

    if (fd != STDOUT_FILENO && fd != STDERR_FILENO) {
        close(fd);
    }
    return true;
}

DaemonStartupChannel::~DaemonStartupChannel() {
    Close();
}

void DaemonStartupChannel::AttachWriteFd(int fd) {
    Close();
    write_fd_ = fd;
}

void DaemonStartupChannel::NotifyReady() {
    if (write_fd_ < 0) {
        return;
    }
    const std::string msg = "OK " + std::to_string(getpid()) + "\n";
    (void)WriteAll(write_fd_, msg);
    Close();
}

void DaemonStartupChannel::NotifyError(std::string_view message) {
    if (write_fd_ < 0) {
        return;
    }
    const std::string msg = "ERR " + SanitizeSingleLine(message) + "\n";
    (void)WriteAll(write_fd_, msg);
    Close();
}

void DaemonStartupChannel::Close() {
    if (write_fd_ >= 0) {
        close(write_fd_);
        write_fd_ = -1;
    }
}

DaemonizeOutcome DaemonizeProcess(
    const std::filesystem::path& log_file,
    DaemonStartupChannel& channel_out,
    pid_t& daemon_pid_out,
    std::string& error_out) {
    daemon_pid_out = -1;

    int status_pipe[2]{-1, -1};
    if (pipe(status_pipe) != 0) {
        error_out = "Failed to create daemon startup pipe: " + std::string(std::strerror(errno));
        return DaemonizeOutcome::ParentFailed;
    }
    (void)SetCloseOnExec(status_pipe[0]);
    (void)SetCloseOnExec(status_pipe[1]);

    const pid_t first_pid = fork();
    if (first_pid < 0) {
        error_out = "Failed to fork daemon process: " + std::string(std::strerror(errno));
        close(status_pipe[0]);
        close(status_pipe[1]);
        return DaemonizeOutcome::ParentFailed;
    }

    if (first_pid > 0) {
        // Original parent: wait for intermediate child and read grandchild startup status.
        close(status_pipe[1]);

        int child_status = 0;
        while (waitpid(first_pid, &child_status, 0) < 0 && errno == EINTR) {
        }

        std::string response;
        char buf[256];
        while (true) {
            const ssize_t n = read(status_pipe[0], buf, sizeof(buf));
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                break;
            }
            if (n == 0) {
                break;
            }
            response.append(buf, static_cast<size_t>(n));
            if (response.size() >= 4096) {
                break;
            }
        }
        close(status_pipe[0]);

        while (!response.empty() && (response.back() == '\n' || response.back() == '\r')) {
            response.pop_back();
        }

        if (response.rfind("OK ", 0) == 0) {
            const std::string pid_str = response.substr(3);
            char* end = nullptr;
            errno = 0;
            const long val = std::strtol(pid_str.c_str(), &end, 10);
            if (errno == 0 && end != pid_str.c_str() && val > 1) {
                daemon_pid_out = static_cast<pid_t>(val);
                return DaemonizeOutcome::ParentSuccess;
            }
        }

        if (response.rfind("ERR ", 0) == 0) {
            error_out = response.substr(4);
        } else {
            error_out = "Daemon process exited unexpectedly during startup.";
        }
        return DaemonizeOutcome::ParentFailed;
    }

    // Intermediate child: create a new session and fork again so daemon cannot acquire a TTY.
    close(status_pipe[0]);

    if (setsid() < 0) {
        DaemonStartupChannel fail_channel;
        fail_channel.AttachWriteFd(status_pipe[1]);
        fail_channel.NotifyError(std::string("setsid() failed: ") + std::strerror(errno));
        _exit(1);
    }

    struct sigaction sa_ignore{};
    sa_ignore.sa_handler = SIG_IGN;
    sigemptyset(&sa_ignore.sa_mask);
    sa_ignore.sa_flags = 0;
    sigaction(SIGHUP, &sa_ignore, nullptr);

    const pid_t second_pid = fork();
    if (second_pid < 0) {
        DaemonStartupChannel fail_channel;
        fail_channel.AttachWriteFd(status_pipe[1]);
        fail_channel.NotifyError(std::string("Second fork() failed: ") + std::strerror(errno));
        _exit(1);
    }

    if (second_pid > 0) {
        // Intermediate child exits immediately; grandchild continues.
        close(status_pipe[1]);
        _exit(0);
    }

    // Grandchild (actual daemon process).
    channel_out.AttachWriteFd(status_pipe[1]);

    umask(022);
    (void)chdir("/");

    const int devnull_fd = open("/dev/null", O_RDWR);
    if (devnull_fd < 0) {
        channel_out.NotifyError(std::string("Failed to open /dev/null: ") + std::strerror(errno));
        _exit(1);
    }

    if (dup2(devnull_fd, STDIN_FILENO) < 0) {
        const int saved_errno = errno;
        close(devnull_fd);
        channel_out.NotifyError(std::string("Failed to redirect stdin to /dev/null: ") + std::strerror(saved_errno));
        _exit(1);
    }

    if (log_file.empty()) {
        if (dup2(devnull_fd, STDOUT_FILENO) < 0 || dup2(devnull_fd, STDERR_FILENO) < 0) {
            const int saved_errno = errno;
            close(devnull_fd);
            channel_out.NotifyError(std::string("Failed to redirect stdout/stderr to /dev/null: ") + std::strerror(saved_errno));
            _exit(1);
        }
        if (devnull_fd > STDERR_FILENO) {
            close(devnull_fd);
        }
    } else {
        if (devnull_fd > STDERR_FILENO) {
            close(devnull_fd);
        }
        std::string log_err;
        if (!RedirectOutputToFile(log_file, log_err)) {
            channel_out.NotifyError(log_err);
            _exit(1);
        }
    }

    return DaemonizeOutcome::InDaemon;
}

} // namespace keepalive::platform::linux_backend
