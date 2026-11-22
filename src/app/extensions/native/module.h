#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include "../manifest.h"
#include "../../../../sdk/native/include/keel/abi.h"
namespace keel::extensions::native {
// Construct, operate and destroy on the owning UI thread. Trusted in-process
// code: this is neither a sandbox nor protection against malicious callbacks.
class Module final {
public:
    Module() noexcept;
    ~Module();
    Module(const Module&) = delete;
    Module& operator=(const Module&) = delete;
    KeelStatus Load(const std::wstring& absolute_path, const KeelHostV1& host);
    KeelStatus LoadVerified(const std::wstring& absolute_path, const std::string& expected_sha256,
        const KeelHostV1& host);
    KeelStatus LoadVerified(const std::wstring& absolute_path, const NativeRuntime& native, const KeelHostV1& host);
    KeelStatus Activate();
    KeelStatus Deactivate();
    KeelStatus Close();
    bool Loaded() const noexcept { return library_ != nullptr; }
    bool Active() const noexcept { return active_; }
    // The loaded image, for crash attribution only; never FreeLibrary it.
    HMODULE Library() const noexcept { return library_; }
private:
    DWORD thread_;
    HMODULE library_ = nullptr;
    HANDLE verified_file_ = INVALID_HANDLE_VALUE;
    std::vector<HANDLE> ancestor_locks_;
    KeelHostV1 host_{};
    KeelPluginV1 plugin_{};
    std::vector<HANDLE> package_locks_;
    bool package_dependencies_ = false;
    bool active_ = false;
    bool invoking_ = false;
};
}
