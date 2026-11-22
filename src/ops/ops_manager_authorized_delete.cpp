#include "ops_manager.h"
#include "native_delete_stream.h"
#include "elevated_delete.h"
#include "elevated_transfer_client.h"
#include "fast_recycle.h"
#include "transfer_rate_estimator.h"
#include "../common/current_user_security.h"
#include "../common/localization.h"
#include "../common/path_utils.h"
#include "../common/runtime_log.h"
#include "../common/delete_diagnostics.h"
#include "../fs/drive_kind.h"
#include <shlobj.h>
#include <optional>
#include <sherrors.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <iterator>
#include <mutex>
#include <vector>
#include <unordered_set>

namespace keel::ops {
namespace {
using native_delete::DeleteNative;
using native_delete::NativeDeleteOutcome;
bool PermissionFailure(HRESULT hr) {
    return hr == E_ACCESSDENIED || hr == HRESULT_FROM_WIN32(ERROR_PRIVILEGE_NOT_HELD) ||
        hr == HRESULT_FROM_WIN32(ERROR_ELEVATION_REQUIRED) ||
        hr == static_cast<HRESULT>(0x80270021L) || hr == static_cast<HRESULT>(0x80270022L);
}
// Localized text for the failures users actually hit; the elevated helper
// has no localization and FormatMessage knows nothing about COPYENGINE_E_*.
std::wstring KnownDeleteError(HRESULT hr) {
    switch (static_cast<uint32_t>(hr)) {
    case 0x80070005u:  // E_ACCESSDENIED
    case 0x80270021u:  // COPYENGINE_E_ACCESS_DENIED_SRC
    case 0x80270022u:  // COPYENGINE_E_ACCESS_DENIED_DEST
        return l10n::Get(l10n::StringId::AccessDeniedTheItemMayBeProtectedItsPermissionsMayNotAllowDe).c_str();
    case 0x80070020u:  // ERROR_SHARING_VIOLATION
    case 0x80070021u:  // ERROR_LOCK_VIOLATION
    case 0x80270027u:  // COPYENGINE_E_SHARING_VIOLATION_SRC
    case 0x80270028u:  // COPYENGINE_E_SHARING_VIOLATION_DEST
        return l10n::Get(l10n::StringId::TheItemIsInUseByAnotherProgramCloseItAndTryAgain).c_str();
    case static_cast<uint32_t>(kRecycleBinTooSmall):
    case static_cast<uint32_t>(COPYENGINE_E_RECYCLE_SIZE_TOO_BIG):
        return l10n::Get(l10n::StringId::RecycleBinTooSmallNotDeleted).c_str();
    case static_cast<uint32_t>(COPYENGINE_E_RECYCLE_BIN_NOT_FOUND):
    case static_cast<uint32_t>(COPYENGINE_E_RECYCLE_FORCE_NUKE):
        return l10n::Get(l10n::StringId::ThisLocationCannotBeSafelySentToTheRecycleBinTheItemWasNotDe).c_str();
    case static_cast<uint32_t>(COPYENGINE_E_RECYCLE_PATH_TOO_LONG):
        return l10n::Get(l10n::StringId::RecyclePathTooLongNotDeleted).c_str();
    default:
        return {};
    }
}

// The Recycle Bin would not keep the item, so it is still there untouched:
// the Shell would have deleted it for good (#276). None for other failures.
RecycleRefusal RecycleRefusalOf(HRESULT hr, const std::wstring& source) {
    switch (static_cast<uint32_t>(hr)) {
    case static_cast<uint32_t>(kRecycleBinTooSmall):
    case static_cast<uint32_t>(COPYENGINE_E_RECYCLE_SIZE_TOO_BIG):
        return RecycleRefusal::TooLarge;
    case static_cast<uint32_t>(COPYENGINE_E_RECYCLE_FORCE_NUKE):
        return RecycleRefusal::Disabled;
    case static_cast<uint32_t>(COPYENGINE_E_RECYCLE_BIN_NOT_FOUND):
        return ReadRecycleBinLimits(source).disabled ? RecycleRefusal::Disabled : RecycleRefusal::Location;
    default:
        return RecycleRefusal::None;
    }
}

// Held open by someone for a moment: a thumbnailer, the indexer, a virus
// scan. Access denied is not one of these (see PermissionFailure).
bool InUseFailure(HRESULT hr) {
    return hr == HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION) || hr == HRESULT_FROM_WIN32(ERROR_LOCK_VIOLATION) ||
        hr == HRESULT_FROM_WIN32(ERROR_USER_MAPPED_FILE) || hr == COPYENGINE_E_SHARING_VIOLATION_SRC;
}
// Waits before an item in use is tried again; a run of failures skips them.
constexpr DWORD kInUseRetryMs[] = {100, 250, 500};
constexpr size_t kInUseRetryMaxFailuresInARow = 3;
// As for copies: a run of failures with no success between stops the task.
constexpr size_t kStopAfterFailuresInARow = 64;

// Sleeps `ms`; false when the task is cancelled meanwhile.
bool WaitUnlessCancelled(std::atomic<bool>& cancel, DWORD ms) {
    const ULONGLONG until = GetTickCount64() + ms;
    for (ULONGLONG now = GetTickCount64(); now < until; now = GetTickCount64()) {
        if (cancel.load()) return false;
        Sleep(static_cast<DWORD>((std::min<ULONGLONG>)(until - now, 25)));
    }
    return !cancel.load();
}
std::wstring DeleteError(const ShellTransferResult& result) {
    if (auto known = KnownDeleteError(result.hr); !known.empty()) return known;
    if (!result.error.empty()) return result.error;
    if (result.hr == HRESULT_FROM_WIN32(ERROR_CANCELLED))
        return l10n::Get(l10n::StringId::AdministratorPermissionWasNotGrantedRetryOrSkipThisItem).c_str();
    wchar_t* text = nullptr;
    std::wstring error;
    if (FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
            FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, static_cast<DWORD>(result.hr), 0,
            reinterpret_cast<LPWSTR>(&text), 0, nullptr) && text) error = text;
    if (text) LocalFree(text);
    if (!error.empty()) return error;
    wchar_t code[16];
    swprintf_s(code, L"0x%08X", static_cast<unsigned>(result.hr));
    return std::wstring(l10n::Get(l10n::StringId::CouldNotDeleteThisItemError).c_str()) + code +
           l10n::Get(l10n::StringId::Text3072).c_str();
}

// Permanent delete without the Shell. IFileOperation spends ~20 ms per item
// on setup; a handle with POSIX delete semantics removes the name at once,
// so a folder is empty, and deletable, as soon as its children are gone.
bool NativeInUse(DWORD error) {
    return error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION || error == ERROR_USER_MAPPED_FILE;
}

std::wstring ExtendedPath(const std::wstring& path) {
    if (path.starts_with(L"\\\\?\\")) return path;
    if (path.starts_with(L"\\\\")) return L"\\\\?\\UNC\\" + path.substr(2);
    return L"\\\\?\\" + path;
}

std::vector<std::wstring> OneDriveRoots() {
    std::vector<std::wstring> roots;
    const auto read = [&](HKEY key) {
        wchar_t buffer[1024]{};
        DWORD bytes = sizeof(buffer);
        if (RegGetValueW(key, nullptr, L"UserFolder", RRF_RT_REG_SZ, nullptr, buffer, &bytes) == ERROR_SUCCESS &&
            buffer[0])
            roots.emplace_back(buffer);
    };
    HKEY onedrive = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\OneDrive", 0, KEY_READ, &onedrive) == ERROR_SUCCESS) {
        read(onedrive);
        RegCloseKey(onedrive);
    }
    HKEY accounts = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\OneDrive\\Accounts", 0, KEY_READ, &accounts) ==
        ERROR_SUCCESS) {
        wchar_t name[256]{};
        for (DWORD index = 0; RegEnumKeyW(accounts, index, name, 256) == ERROR_SUCCESS; ++index) {
            HKEY account = nullptr;
            if (RegOpenKeyExW(accounts, name, 0, KEY_READ, &account) == ERROR_SUCCESS) {
                read(account);
                RegCloseKey(account);
            }
        }
        RegCloseKey(accounts);
    }
    return roots;
}

bool RecycleSizePolicySet() {
    const auto set = [](HKEY hive) {
        DWORD value = 0, bytes = sizeof(value);
        return RegGetValueW(hive, L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer",
            L"RecycleBinSize", RRF_RT_REG_DWORD, nullptr, &value, &bytes) == ERROR_SUCCESS;
    };
    return set(HKEY_CURRENT_USER) || set(HKEY_LOCAL_MACHINE);
}

// Bytes from directory listings. A listing that cannot be read is unknown.
std::optional<uint64_t> ListedBytes(const std::wstring& path, uint64_t limit, bool directory) {
    if (!directory) {
        WIN32_FILE_ATTRIBUTE_DATA info{};
        if (!GetFileAttributesExW(ExtendedPath(path).c_str(), GetFileExInfoStandard, &info)) return std::nullopt;
        return (static_cast<uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    }
    uint64_t total = 0;
    std::vector<std::wstring> pending{path};
    while (!pending.empty()) {
        const std::wstring current = std::move(pending.back());
        pending.pop_back();
        const std::wstring pattern = ExtendedPath(current + (current.ends_with(L'\\') ? L"*" : L"\\*"));
        WIN32_FIND_DATAW data{};
        const HANDLE find = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr,
                                              FIND_FIRST_EX_LARGE_FETCH);
        if (find == INVALID_HANDLE_VALUE) return std::nullopt;
        do {
            const wchar_t* name = data.cFileName;
            if (name[0] == L'.' && (name[1] == 0 || (name[1] == L'.' && name[2] == 0))) continue;
            if (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
            if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                pending.push_back(current + (current.ends_with(L'\\') ? L"" : L"\\") + name);
            } else {
                total += (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
                if (total > limit) {
                    FindClose(find);
                    return total;
                }
            }
        } while (FindNextFileW(find, &data));
        FindClose(find);
    }
    return total;
}

bool BinIndexesAreV2(const std::wstring& bin) {
    WIN32_FIND_DATAW data{};
    const HANDLE find = FindFirstFileExW(ExtendedPath(bin + L"\\$I*").c_str(), FindExInfoBasic, &data,
                                          FindExSearchNameMatch, nullptr, 0);
    if (find == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND;
    bool ok = true;
    int seen = 0;
    do {
        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        const HANDLE file = CreateFileW(ExtendedPath(bin + L"\\" + data.cFileName).c_str(), GENERIC_READ,
                                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                         FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) { ok = false; break; }
        uint8_t head[8]{};
        DWORD got = 0;
        const BOOL read = ReadFile(file, head, sizeof(head), &got, nullptr);
        CloseHandle(file);
        if (!read || got != 8) { ok = false; break; }
        uint64_t version = 0;
        for (int i = 0; i < 8; ++i) version |= static_cast<uint64_t>(head[i]) << (8 * i);
        if (version != 2) { ok = false; break; }
        if (++seen >= 8) break;
    } while (FindNextFileW(find, &data));
    FindClose(find);
    return ok;
}

}  // namespace

FastRecycleOutcome TryFastRecycle(const std::wstring& source) {
    const std::wstring path = keel::path::StripExtendedPathPrefix(source);
    if (path.size() < 3 || path[1] != L':') return FastRecycleOutcome::Engine;
    // An item already in a bin is a restore or a permanent delete, not a recycle.
    std::wstring folded = path;
    for (wchar_t& ch : folded) ch = static_cast<wchar_t>(towlower(ch));
    if (folded.find(L"\\$recycle.bin\\") != std::wstring::npos || folded.ends_with(L"\\$recycle.bin"))
        return FastRecycleOutcome::Engine;
    if (keel::fs::IsRemoteLikeDrive(path)) return FastRecycleOutcome::Engine;
    wchar_t device[1024]{};
    const wchar_t drive[3] = {path[0], L':', 0};
    if (!QueryDosDeviceW(drive, device, 1024)) return FastRecycleOutcome::Engine;
    if (DeviceIsSubst(device)) return FastRecycleOutcome::Engine;
    const std::wstring root = std::wstring(drive) + L"\\";
    if (GetDriveTypeW(root.c_str()) != DRIVE_FIXED) return FastRecycleOutcome::Engine;
    wchar_t filesystem[32]{};
    if (!GetVolumeInformationW(root.c_str(), nullptr, 0, nullptr, nullptr, nullptr, filesystem, 32))
        return FastRecycleOutcome::Engine;
    if (_wcsicmp(filesystem, L"NTFS") != 0 && _wcsicmp(filesystem, L"ReFS") != 0)
        return FastRecycleOutcome::Engine;
    WIN32_FILE_ATTRIBUTE_DATA attributes{};
    if (!GetFileAttributesExW(ExtendedPath(path).c_str(), GetFileExInfoStandard, &attributes))
        return FastRecycleOutcome::Engine;
    constexpr DWORD kCloud = FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE | 0x00400000 | 0x00040000;
    if (attributes.dwFileAttributes & kCloud) return FastRecycleOutcome::Engine;
    static const std::vector<std::wstring> clouds = OneDriveRoots();
    for (const std::wstring& folder : clouds)
        if (PathUnderFolder(path, folder)) return FastRecycleOutcome::Engine;
    if (RecycleSizePolicySet()) return FastRecycleOutcome::Engine;
    const RecycleBinLimits limits = ReadRecycleBinLimits(path);
    if (limits.disabled || limits.max_bytes == 0) return FastRecycleOutcome::Engine;
    const bool directory = (attributes.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    const std::optional<uint64_t> bytes = ListedBytes(path, limits.max_bytes, directory);
    if (!bytes) return FastRecycleOutcome::Engine;
    if (*bytes > limits.max_bytes) return FastRecycleOutcome::TooBig;
    const std::wstring sid = keel::CurrentUserSidString();
    if (sid.empty()) return FastRecycleOutcome::Engine;
    const std::wstring bin = std::wstring(drive) + L"\\$Recycle.Bin\\" + sid;
    const DWORD bin_attributes = GetFileAttributesW(ExtendedPath(bin).c_str());
    if (bin_attributes == INVALID_FILE_ATTRIBUTES || !(bin_attributes & FILE_ATTRIBUTE_DIRECTORY))
        return FastRecycleOutcome::Engine;
    if (!BinIndexesAreV2(bin)) return FastRecycleOutcome::Engine;
    std::wstring extension;
    if (!directory) {
        const size_t slash = path.find_last_of(L'\\');
        const size_t dot = path.find_last_of(L'.');
        if (dot != std::wstring::npos && (slash == std::wstring::npos || dot > slash)) extension = path.substr(dot);
    }
    const wchar_t alphabet[] = L"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    for (int attempt = 0; attempt < 32; ++attempt) {
        std::wstring tag(6, L'A');
        unsigned mixed = static_cast<unsigned>(GetTickCount64()) ^ static_cast<unsigned>(attempt * 0x9E3779B9u);
        for (int i = 0; i < 6; ++i) {
            mixed = mixed * 1664525u + 1013904223u;
            tag[static_cast<size_t>(i)] = alphabet[(mixed >> 16) % 36];
        }
        const std::wstring index = bin + L"\\$I" + tag + extension;
        const std::wstring payload = bin + L"\\$R" + tag + extension;
        FILETIME deleted{};
        GetSystemTimeAsFileTime(&deleted);
        const std::vector<uint8_t> record = BuildRecycleIndexV2(path, *bytes, deleted);
        const HANDLE created = CreateFileW(ExtendedPath(index).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                            FILE_ATTRIBUTE_HIDDEN, nullptr);
        if (created == INVALID_HANDLE_VALUE) {
            if (GetLastError() == ERROR_FILE_EXISTS) continue;
            return FastRecycleOutcome::Engine;
        }
        DWORD written = 0;
        const BOOL wrote = WriteFile(created, record.data(), static_cast<DWORD>(record.size()), &written, nullptr);
        CloseHandle(created);
        if (!wrote || written != record.size()) {
            DeleteFileW(ExtendedPath(index).c_str());
            return FastRecycleOutcome::Engine;
        }
        if (!MoveFileExW(ExtendedPath(path).c_str(), ExtendedPath(payload).c_str(), MOVEFILE_WRITE_THROUGH)) {
            const DWORD moved = GetLastError();
            DeleteFileW(ExtendedPath(index).c_str());
            if (moved == ERROR_ALREADY_EXISTS) continue;
            return FastRecycleOutcome::Engine;
        }
        SHChangeNotify(directory ? SHCNE_RMDIR : SHCNE_DELETE, SHCNF_PATHW, path.c_str(), nullptr);
        SHChangeNotify(SHCNE_UPDATEDIR, SHCNF_PATHW, bin.c_str(), nullptr);
        return FastRecycleOutcome::Recycled;
    }
    return FastRecycleOutcome::Engine;
}

void OpsManager::RunAuthorizedDelete(const OpRequest& req, uint64_t task_id) {
    transfer_cancel_.store(shell_cancel_requested_.load());
    transfer_pause_.store(false);
    transfer_active_.store(true);
    SetStatus([](OpStatus& status) { status.can_pause = false; });
    const bool permanent = req.type == OpType::RealDelete;
    std::vector<std::wstring> completed;
    std::unordered_set<std::wstring> completed_roots;
    completed.reserve(req.sources.size());
    size_t skipped = 0;
    HRESULT failure = S_OK;
    std::wstring error;
    // An item that fails no longer stops the task (as for copies): it is
    // listed, the rest go on, and the dialog can retry what failed. Items the
    // Recycle Bin refuses are left for the UI to offer a permanent delete.
    std::vector<OpFailure> item_failures;
    bool request_replay_unsafe = false;
    uint64_t failed_items = 0;
    size_t failures_in_a_row = 0;
    std::vector<std::wstring> refused;
    RecycleRefusal refusal = RecycleRefusal::None;
    bool defer_authorization = false;
    std::wstring authorization_error;
    const auto started = GetTickCount64();
    TransferRateEstimator rate;
    rate.SetEtaFloor(0.0);
    rate.Reset(started, 0);
    const auto update_rate = [&](OpStatus& status) {
        // Only confirmed source deletions count, including on the elevated path.
        // Skipped sources reduce remaining work without inflating the delete rate.
        rate.Observe(GetTickCount64(), completed.size(), req.sources.size() - skipped);
        status.items_per_second = rate.speed();
        status.peak_items_per_second = (std::max)(status.peak_items_per_second,
                                                status.items_per_second);
        status.eta_seconds = rate.eta_seconds();
    };
    // Set while the authorization view is up; leaving it is shown at once,
    // ordinary per-item progress is throttled.
    bool authorization_shown = false;
    RecycleCache recycle_cache;
    for (size_t index = 0; index < req.sources.size(); ++index) {
        const std::wstring& source = req.sources[index];
        if (transfer_cancel_.load()) break;
        if (permanent) {
            bool covered = completed_roots.contains(source);
            for (size_t boundary = source.find_last_of(L'\\'); !covered && boundary != std::wstring::npos;) {
                covered = completed_roots.contains(source.substr(0, boundary)) ||
                          completed_roots.contains(source.substr(0, boundary + 1));
                if (boundary == 0) break;
                boundary = source.find_last_of(L'\\', boundary - 1);
            }
            if (covered && GetFileAttributesW(native_delete::NativePath(source).c_str()) == INVALID_FILE_ATTRIBUTES) {
                const DWORD code = GetLastError();
                if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) {
                    ++skipped;
                    continue;
                }
            }
        }
        if (transfer_cancel_.load()) break;
        const auto current_item = item_control_.Begin(task_id, transfer_cancel_);
        diagnostics::runtime::Event("operation_item_begin", {{"task", task_id}, {"token", current_item->token},
            {"type", static_cast<uint64_t>(req.type)}, {"index", index}});
        SetStatus([&](OpStatus& status) {
            status.current_item_token = current_item->token;
            status.current_item = source;
            status.last_error.clear();
            status.phase = OpPhase::Running;
        });
        // After "Retry", stay on the authorization view until the attempt
        // actually deletes something or ends; the helper's "ready" signal and
        // its initial 0% progress otherwise flash the progress/estimate view
        // just before the same error brings the authorization view back.
        bool retrying = false;
        ElevatedTransferCallbacks callbacks;
        callbacks.authorization = [&](bool awaiting) {
            if (retrying && !awaiting) return;
            authorization_shown = awaiting;
            SetStatus([&](OpStatus& status) {
                status.authorization = awaiting ? AuthorizationState::Requesting : AuthorizationState::None;
                status.authorization_retrying = false;
                status.summary = awaiting
                    ? l10n::Get(l10n::StringId::RequestingAdministratorPermission).c_str()
                    : l10n::Get(l10n::StringId::Deleting).c_str();
            });
        };
        auto progress = [&](const std::wstring& item, float percent) {
            if (retrying) {
                if (percent <= 0) return;
                retrying = false;
            }
            const auto update = [&](OpStatus& status) {
                status.authorization = AuthorizationState::None;
                status.authorization_retrying = false;
                status.current_item = source; // The skip target is this selected root, not a changing child.
                (void)item;
                status.completed_items = completed.size();
                status.percent = req.sources.empty() ? 0.0f :
                    static_cast<float>((completed.size() + skipped + failed_items + refused.size() +
                                        (percent < 0 ? 0 : percent / 100.0)) * 100.0 / req.sources.size());
                update_rate(status);
            };
            if (authorization_shown) { authorization_shown = false; SetStatus(update); }
            else SetProgressStatus(update);
        };
        callbacks.progress = [&](const OpStatus& status) { progress(status.current_item, status.percent); };
        ShellTransferResult result;
        bool native_mutated = false;
        bool native_terminal = false;
        bool fast_done = false;
        size_t in_use_retries = 0;
        // A rename into the bin, only for an ordinary recycle that qualifies.
        // Permanent delete, and anything uncertain, keeps the path below.
        if (!permanent && fast_recycle_.load()) {
            switch (TryFastRecycle(source)) {
            case FastRecycleOutcome::Recycled:
                result.hr = S_OK;
                result.sources = {source};
                fast_done = true;
                break;
            case FastRecycleOutcome::TooBig:
                result.hr = kRecycleBinTooSmall;
                fast_done = true;
                break;
            case FastRecycleOutcome::Engine:
                break;
            }
        }
        if (permanent) {
            const bool remote =
                (source.starts_with(L"\\\\") && !source.starts_with(L"\\\\?\\")) ||
                source.starts_with(L"\\\\?\\UNC\\") || ::keel::fs::IsRemoteLikeDrive(source);
            const unsigned workers = remote ? 8u : 1u;
            diagnostics::runtime::Event("operation_delete_backend_begin", {{"task", task_id}, {"token", current_item->token}, {"backend", 0}});
            NativeDeleteOutcome native = DeleteNative(source, current_item->cancel, progress, workers);
            diagnostics::runtime::Event("operation_delete_backend_end", {{"task", task_id}, {"token", current_item->token},
                {"backend", 0}, {"error", native.error}, {"cancelled", native.cancelled}, {"mutated", native.mutated}});
            // In use for a moment: tried again here, at once, rather than by
            // the Shell, whose attempt takes about a second on an item held.
            while (!native.done && !native.cancelled && !native.enumeration_failed && !native.mutated && !native_mutated && NativeInUse(native.error) &&
                   in_use_retries < std::size(kInUseRetryMs) && failures_in_a_row < kInUseRetryMaxFailuresInARow) {
                native_mutated = native_mutated || native.mutated;
                if (!WaitUnlessCancelled(current_item->cancel, kInUseRetryMs[in_use_retries++])) {
                    native.cancelled = true;
                    break;
                }
                native = DeleteNative(source, current_item->cancel, progress, workers);
            }
            native_mutated = native_mutated || native.mutated;
            native_terminal = native.mutated || native.enumeration_failed || native.cancelled;
            request_replay_unsafe = request_replay_unsafe || (!native.done && native_terminal);
            if (native.done || native_terminal) {
                if (!native.done && native.error != ERROR_SUCCESS) result.hr = HRESULT_FROM_WIN32(native.error);
                result.mutated = native.mutated;
                if (native.done) result.sources = {source};
                if (native.cancelled) {
                    result.cancelled = true;
                    result.hr = HRESULT_FROM_WIN32(ERROR_CANCELLED);
                }
            }
        }
        // What the native pass could not delete takes the Shell path, which
        // brings the elevation and in-use prompts.
        const bool handled = fast_done || !result.sources.empty() || result.cancelled || native_terminal;
        // The operation itself checks access. Probing each source and its parent
        // first duplicates file-system work for every ordinary recycle. A denied
        // attempt with no mutation still enters the existing elevation path.
        bool authorized = false;
        for (; !handled;) {
            if (authorized && defer_authorization) {
                const auto choice = WaitForAuthorization(task_id, authorization_error, source);
                if (choice == AuthorizationChoice::Cancel) break;
                if (choice == AuthorizationChoice::Skip) { ++skipped; result = ShellTransferResult{}; break; }
                defer_authorization = false;
            }
            diagnostics::runtime::Event("operation_delete_backend_begin", {{"task", task_id}, {"token", current_item->token}, {"backend", authorized ? 2u : 1u}});
            result = authorized
                ? DeleteWithElevatedHelper({source}, permanent, UiWindow(), current_item->cancel, callbacks)
                : DeleteWithCurrentToken({source}, permanent, UiWindow(), current_item->cancel, progress,
                                         permanent ? nullptr : &recycle_cache);
            diagnostics::runtime::Event("operation_delete_backend_end", {{"task", task_id}, {"token", current_item->token},
                {"backend", authorized ? 2u : 1u}, {"hr", static_cast<uint32_t>(result.hr)},
                {"cancelled", result.cancelled}, {"mutated", result.mutated}});
            if (!authorized && !result.mutated && PermissionFailure(result.hr) && !current_item->cancel.load()) {
                authorized = true;
                continue;
            }
            if (!authorized && !result.mutated && !result.cancelled && InUseFailure(result.hr) &&
                in_use_retries < std::size(kInUseRetryMs) && failures_in_a_row < kInUseRetryMaxFailuresInARow) {
                if (!WaitUnlessCancelled(current_item->cancel, kInUseRetryMs[in_use_retries++])) break;
                continue;
            }
            if (SUCCEEDED(result.hr) || result.mutated || current_item->cancel.load() || !authorized) break;
            authorization_error = DeleteError(result);
            const auto choice = WaitForAuthorization(task_id, authorization_error, source);
            if (choice == AuthorizationChoice::Retry) { retrying = true; continue; }
            if (choice == AuthorizationChoice::Skip) {
                ++skipped;
                defer_authorization = true;
                result = ShellTransferResult{};
            }
            break;
        }
        const bool item_skipped = item_control_.Finish(current_item);
        SetStatus([](OpStatus& status) { status.current_item_token = 0; });
        diagnostics::runtime::Event("operation_item_end", {{"task", task_id}, {"token", current_item->token},
            {"hr", static_cast<uint32_t>(result.hr)}, {"skip", item_skipped}, {"cancel", transfer_cancel_.load()},
            {"mutated", result.mutated || native_mutated}});
        if (native_mutated) result.mutated = true;
        diagnostics::deletion::Item(task_id, index, source, result.hr,
            std::any_of(result.sources.begin(), result.sources.end(), [&](const auto& actual) {
                return diagnostics::deletion::Key(actual) == diagnostics::deletion::Key(source);
            }), result.cancelled, result.mutated);
        completed.insert(completed.end(), result.sources.begin(), result.sources.end());
        if (permanent) completed_roots.insert(result.sources.begin(), result.sources.end());
        const auto finish_item = [&](OpStatus& status) {
            // A retried attempt on a reused elevated session never invokes the
            // authorization callback, so leave the Requesting view explicitly.
            status.authorization = AuthorizationState::None;
            status.authorization_retrying = false;
            status.completed_items = completed.size();
            update_rate(status);
        };
        if (!authorization_shown && !authorized) SetProgressStatus(finish_item);
        else { authorization_shown = false; SetStatus(finish_item); }
        // Also when a partly deleted item was then skipped.
        if (result.mutated && (FAILED(result.hr) || result.cancelled || result.sources.empty())) {
        CompletedOperation refresh;
        refresh.task_id = task_id;
            refresh.type = req.type;
            refresh.sources = {source};
            refresh.refresh_only = true;
            std::lock_guard lock(mutex_);
            completions_.push_back(std::move(refresh));
        }
        if (item_skipped && !transfer_cancel_.load()) {
            if (result.sources.empty()) ++skipped;
            continue;
        }
        if (result.cancelled && !PermissionFailure(result.hr)) transfer_cancel_.store(true);
        if (transfer_cancel_.load()) break;
        if (SUCCEEDED(result.hr)) {
            failures_in_a_row = 0;
            continue;
        }
        if (!permanent && !result.mutated) {
            if (const RecycleRefusal why = RecycleRefusalOf(result.hr, source); why != RecycleRefusal::None) {
                refused.push_back(source);
                // One reason covers them all, as DeletePaths asks it.
                if (why == RecycleRefusal::Location || refusal == RecycleRefusal::None ||
                    (why == RecycleRefusal::Disabled && refusal == RecycleRefusal::TooLarge))
                    refusal = why;
                continue;
            }
        }
        if (IsStopTransferError(result.hr) || ++failures_in_a_row >= kStopAfterFailuresInARow) {
            failure = result.hr;
            error = DeleteError(result);
            break;
        }
        if (item_failures.size() < kMaxReportedFailures)
            item_failures.push_back({source, {}, DeleteError(result), result.hr});
        ++failed_items;
    }
    if (!completed.empty()) {
        OpRequest finished = req;
        finished.sources = completed;
        PushUndo(finished, task_id);
    }
    const bool cancelled = transfer_cancel_.load();
    if (req.sources.size() > diagnostics::deletion::kItemLimit)
        diagnostics::runtime::Event("file_delete_diagnostics_limit", {{"task", task_id},
            {"sources", req.sources.size()}, {"item_limit", diagnostics::deletion::kItemLimit}});
    // Items held open by another program say by which (a bounded number:
    // each probe asks Restart Manager).
    if (!cancelled) {
        size_t probed = 0;
        for (auto& failed : item_failures) {
            if (probed >= 16) break;
            if (!IsLockLikeError(failed.hr)) continue;
            ++probed;
            const auto owners = FindLockOwners(LockProbeFiles(failed.source, 16), CurrentModuleDirectory());
            if (owners.empty()) continue;
            const LockOwner& owner = owners.front();
            const std::wstring name = owner.app_name.empty() ? owner.image_name : owner.app_name;
            if (name.empty()) continue;
            const std::wstring format = l10n::Get(l10n::StringId::TransferInUseBy).c_str();
            if (format.find(L"%s") == std::wstring::npos) continue;
            wchar_t text[512];
            swprintf_s(text, format.c_str(), name.c_str());
            failed.reason = text;
        }
    }
    // One failed item and it is in use: the file-in-use dialog, as when the
    // task stopped there; its retry covers just that item.
    LockReport lock_report;
    if (FAILED(failure) && !cancelled && !request_replay_unsafe) {
        lock_report = ProbeLock(req, task_id, failure, error);
    } else if (!cancelled && !request_replay_unsafe && failed_items == 1 && item_failures.size() == 1 &&
               IsLockLikeError(item_failures.front().hr)) {
        OpRequest narrowed = req;
        narrowed.sources = {item_failures.front().source};
        lock_report = ProbeLock(narrowed, task_id, item_failures.front().hr,
                                item_failures.front().reason + L" | " + item_failures.front().source);
    }
    if (failed_items > 0 && !request_replay_unsafe) {
        std::lock_guard<std::mutex> lock(mutex_);
        failed_retries_.push_back(FailedItemsRetry{task_id, req, item_failures});
        while (failed_retries_.size() > 8) failed_retries_.pop_front();
    }
    // The worker publishes them with the finished task.
    recycle_refused_ = refused;
    recycle_refusal_ = refusal;
    skipped += refused.size();
    diagnostics::runtime::Event("file_delete_result", {{"task", task_id}, {"permanent", permanent},
        {"hresult", static_cast<uint32_t>(failure)}, {"cancelled", cancelled},
        {"completed", completed.size()}, {"skipped", skipped}, {"failed", failed_items},
        {"refused", refused.size()}, {"elapsed_ms", GetTickCount64() - started}});
    SetStatus([&](OpStatus& status) {
        status.active = false;
        status.authorization = AuthorizationState::None;
        status.can_skip_authorization = false;
        status.can_pause = false;
        ++status.completed_ops;
        status.completed_items = completed.size();
        status.bytes_per_second = 0;
        status.items_per_second = 0;
        status.eta_seconds = 0;
        status.locked_path = lock_report.path;
        status.lock_owners = lock_report.owners;
        status.failures = item_failures;
        status.failed_items = failed_items;
        if (cancelled || FAILED(failure)) {
            status.phase = OpPhase::Failed;
            status.last_error = cancelled ? l10n::Get(l10n::StringId::Canceled).c_str() : error;
            status.summary = status.last_error;
        } else if (failed_items > 0) {
            // The rest went through; the dialog lists what did not.
            status.phase = OpPhase::Failed;
            status.percent = 100;
            status.last_error = item_failures.front().reason + L" | " + item_failures.front().source;
            wchar_t text[128];
            swprintf_s(text, l10n::Get(l10n::StringId::TransferItemsFailed).c_str(),
                       static_cast<int>((std::min<uint64_t>)(failed_items, INT_MAX)));
            status.summary = text;
        } else {
            status.phase = OpPhase::Completed;
            status.percent = 100;
            status.last_error.clear();
            status.summary = skipped ? l10n::Get(l10n::StringId::DeletionFinishedSkipped).c_str() + std::to_wstring(skipped)
                                     : l10n::Get(l10n::StringId::DeletionCompleted).c_str();
        }
    });
    transfer_active_.store(false);
}
}
