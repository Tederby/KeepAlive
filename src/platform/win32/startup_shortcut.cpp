#include "platform/win32/startup_shortcut.hpp"

#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>

namespace keepalive::platform::win32 {

namespace {

template <typename T>
class ComPtr {
public:
    ComPtr() = default;
    ~ComPtr() { Reset(); }

    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    void Reset() {
        if (ptr_ != nullptr) {
            ptr_->Release();
            ptr_ = nullptr;
        }
    }

    T* Get() const { return ptr_; }
    T** Put() {
        Reset();
        return &ptr_;
    }
    T* operator->() const { return ptr_; }
    explicit operator bool() const { return ptr_ != nullptr; }

private:
    T* ptr_ = nullptr;
};

} // namespace

std::filesystem::path GetStartupShortcutPath() {
    PWSTR raw_dir = nullptr;
    const HRESULT hr = SHGetKnownFolderPath(FOLDERID_Startup, 0, nullptr, &raw_dir);
    if (FAILED(hr) || raw_dir == nullptr) {
        return {};
    }
    std::filesystem::path startup_dir(raw_dir);
    CoTaskMemFree(raw_dir);
    return startup_dir / L"KeepAlive.lnk";
}

bool IsStartupShortcutEnabled() {
    const std::filesystem::path lnk = GetStartupShortcutPath();
    if (lnk.empty()) {
        return false;
    }
    std::error_code ec;
    return std::filesystem::exists(lnk, ec);
}

bool SetStartupShortcutEnabled(
    bool enable,
    const std::filesystem::path& exe_path,
    std::string* error_msg) {
    const std::filesystem::path lnk = GetStartupShortcutPath();
    if (lnk.empty()) {
        if (error_msg != nullptr) {
            *error_msg = "Failed to resolve the user Startup folder.";
        }
        return false;
    }

    if (!enable) {
        std::error_code ec;
        std::filesystem::remove(lnk, ec);
        if (ec) {
            if (error_msg != nullptr) {
                *error_msg = "Failed to remove Startup shortcut: " + ec.message();
            }
            return false;
        }
        return true;
    }

    ComPtr<IShellLinkW> shell_link;
    HRESULT hr = CoCreateInstance(
        CLSID_ShellLink,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_IShellLinkW,
        reinterpret_cast<void**>(shell_link.Put()));
    if (FAILED(hr) || !shell_link) {
        if (error_msg != nullptr) {
            *error_msg = "Failed to initialize Windows Shell Link COM object.";
        }
        return false;
    }

    const std::wstring exe_w = exe_path.wstring();
    const std::wstring dir_w = exe_path.parent_path().wstring();
    shell_link->SetPath(exe_w.c_str());
    shell_link->SetWorkingDirectory(dir_w.c_str());
    shell_link->SetDescription(L"KeepAlive Zen 2 CC6 User-Mode Guard");

    ComPtr<IPersistFile> persist_file;
    hr = shell_link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(persist_file.Put()));
    if (FAILED(hr) || !persist_file) {
        if (error_msg != nullptr) {
            *error_msg = "Failed to query IPersistFile interface for Startup shortcut.";
        }
        return false;
    }

    const std::wstring lnk_w = lnk.wstring();
    hr = persist_file->Save(lnk_w.c_str(), TRUE);
    if (FAILED(hr)) {
        if (error_msg != nullptr) {
            *error_msg = "Failed to save Startup shortcut file.";
        }
        return false;
    }

    return true;
}

} // namespace keepalive::platform::win32
