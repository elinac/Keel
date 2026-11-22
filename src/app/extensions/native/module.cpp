#include "module.h"
#include "../native_image_verify.h"
#include <filesystem>
namespace keel::extensions::native {
Module::Module() noexcept : thread_(GetCurrentThreadId()) {}
Module::~Module() { Close(); }
KeelStatus Module::LoadVerified(const std::wstring& path, const std::string& expected_sha256,
    const KeelHostV1& host) {
    if (thread_ != GetCurrentThreadId() || invoking_ || library_ || verified_file_ != INVALID_HANDLE_VALUE)
        return KEEL_ERROR_STATE;
    if (host.size < sizeof(KeelHostV1) || host.version != KEEL_ABI_VERSION_1 || !host.query_interface)
        return KEEL_ERROR_ABI;
    std::string error;
    if (!OpenVerifiedNativeImage(path, expected_sha256, verified_file_, error, &ancestor_locks_)) {
        OutputDebugStringA(("Keel extension native: " + error + "\n").c_str());
        return KEEL_ERROR_LOAD;
    }
    const auto status = Load(path, host);
    if (status != KEEL_OK) {
        CloseHandle(verified_file_);
        verified_file_ = INVALID_HANDLE_VALUE;
        for (HANDLE directory : ancestor_locks_) CloseHandle(directory);
        ancestor_locks_.clear();
    }
    return status;
}
KeelStatus Module::LoadVerified(const std::wstring& path, const NativeRuntime& native, const KeelHostV1& host) {
    if (native.files.empty()) return LoadVerified(path, native.sha256, host);
    if (thread_ != GetCurrentThreadId() || invoking_ || library_ || !package_locks_.empty()) return KEEL_ERROR_STATE;
    std::string error;
    if (!OpenVerifiedNativePackage(path, native, package_locks_, error)) {
        OutputDebugStringA(("Keel extension native: " + error + "\n").c_str());
        return KEEL_ERROR_LOAD;
    }
    package_dependencies_ = true;
    const auto status = Load(path, host);
    if (status != KEEL_OK) {
        for (HANDLE handle : package_locks_) CloseHandle(handle);
        package_locks_.clear(); package_dependencies_ = false;
    }
    return status;
}
KeelStatus Module::Load(const std::wstring& path, const KeelHostV1& host) {
    if (thread_ != GetCurrentThreadId() || invoking_ || library_) return KEEL_ERROR_STATE;
    if (path.empty() || path.find(L'\0') != std::wstring::npos || !std::filesystem::path(path).is_absolute()) return KEEL_ERROR_ARGUMENT;
    if (host.size < sizeof(KeelHostV1) || host.version != KEEL_ABI_VERSION_1 || !host.query_interface) return KEEL_ERROR_ABI;
    // Private dependency search is enabled only for a fully verified package.
    const DWORD search = LOAD_LIBRARY_SEARCH_SYSTEM32 |
        ((package_dependencies_ || (verified_file_ == INVALID_HANDLE_VALUE && package_locks_.empty())) ? LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR : 0);
    library_ = LoadLibraryExW(path.c_str(), nullptr, search);
    if (!library_) return KEEL_ERROR_LOAD;
    // Before 1.0 the SDK changes between previews: refuse a plugin built
    // against another one before any of its entry code runs.
    const auto preview = reinterpret_cast<KeelPluginSdkPreviewFn>(GetProcAddress(library_, "KeelPluginSdkPreview"));
    const uint32_t built = preview ? preview() : 0;
    if (built != KEEL_SDK_PREVIEW) {
        const auto message = "Keel extension native: built against SDK preview " + std::to_string(built) +
            (preview ? ", this Keel requires preview " : " (export missing), this Keel requires preview ") + std::to_string(KEEL_SDK_PREVIEW) +
            "; rebuild with the current SDK and KEEL_PLUGIN_SDK_PREVIEW()\n";
        OutputDebugStringA(message.c_str());
        FreeLibrary(library_); library_ = nullptr;
        return KEEL_ERROR_SDK_PREVIEW;
    }
    const auto entry = reinterpret_cast<KeelPluginEntryV1Fn>(GetProcAddress(library_, "KeelPluginEntryV1"));
    if (!entry) { FreeLibrary(library_); library_ = nullptr; return KEEL_ERROR_ENTRY; }
    host_ = host;
    plugin_ = {}; plugin_.size = sizeof(plugin_); plugin_.version = KEEL_ABI_VERSION_1;
    invoking_ = true;
    const auto status = entry(&host_, &plugin_);
    invoking_ = false;
    const bool valid = plugin_.size >= sizeof(KeelPluginV1) && plugin_.version == KEEL_ABI_VERSION_1 &&
        plugin_.instance && plugin_.activate && plugin_.deactivate && plugin_.destroy;
    if (status != KEEL_OK || !valid) {
        if (plugin_.instance && plugin_.destroy) { invoking_ = true; plugin_.destroy(plugin_.instance); invoking_ = false; }
        plugin_ = {}; host_ = {};
        FreeLibrary(library_); library_ = nullptr;
        return status == KEEL_OK ? KEEL_ERROR_ABI : status;
    }
    return KEEL_OK;
}
KeelStatus Module::Activate() {
    if (thread_ != GetCurrentThreadId() || invoking_ || !library_) return KEEL_ERROR_STATE;
    if (active_) return KEEL_OK;
    invoking_ = true;
    const auto status = plugin_.activate(plugin_.instance);
    invoking_ = false;
    if (status == KEEL_OK) active_ = true;
    else {
        // Failed activation must also release any partially registered work.
        invoking_ = true; plugin_.deactivate(plugin_.instance); invoking_ = false;
    }
    return status;
}
KeelStatus Module::Deactivate() {
    if (thread_ != GetCurrentThreadId() || invoking_) return KEEL_ERROR_STATE;
    if (!active_) return KEEL_OK;
    active_ = false;
    invoking_ = true; plugin_.deactivate(plugin_.instance); invoking_ = false;
    return KEEL_OK;
}
KeelStatus Module::Close() {
    if (thread_ != GetCurrentThreadId() || invoking_) return KEEL_ERROR_STATE;
    Deactivate();
    if (library_) {
        invoking_ = true; plugin_.destroy(plugin_.instance); invoking_ = false;
        plugin_ = {}; host_ = {};
        // Contract requires all plugin threads/callbacks stopped before return
        // from destroy. This is controlled shutdown, not arbitrary hot unload.
        FreeLibrary(library_); library_ = nullptr;
    }
    if (verified_file_ != INVALID_HANDLE_VALUE) {
        CloseHandle(verified_file_);
        verified_file_ = INVALID_HANDLE_VALUE;
    }
    for (HANDLE directory : ancestor_locks_) CloseHandle(directory);
    ancestor_locks_.clear();
    for (HANDLE handle : package_locks_) CloseHandle(handle);
    package_locks_.clear(); package_dependencies_ = false;
    return KEEL_OK;
}
}
