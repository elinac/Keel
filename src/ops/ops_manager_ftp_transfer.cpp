// ops_manager_ftp_transfer.cpp - FTP channel for OpsManager (worker thread).
#include "ops_manager.h"
#include "ftp_transfer.h"

#include "../common/localization.h"
#include "../fs/ftp_path.h"

#include <unordered_set>

namespace pulse::ops {
namespace {

std::wstring ItemName(const std::wstring& path) {
    std::wstring p = path;
    while (p.size() > 1 && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
    const auto pos = p.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return p;
    return p.substr(pos + 1);
}

std::wstring FtpParent(const std::wstring& path) {
    if (!fs::IsFtpPath(path)) {
        std::wstring p = path;
        while (p.size() > 1 && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
        const auto pos = p.find_last_of(L"\\/");
        if (pos == std::wstring::npos) return L"";
        p.resize(pos);
        if (p.size() == 2 && p[1] == L':') p += L'\\';
        return p;
    }
    const auto parsed = fs::ParseFtpPath(path);
    if (!parsed) return L"";
    if (parsed->parts.empty()) return fs::FormatFtpPath(*parsed);
    fs::FtpPath parent = *parsed;
    parent.parts.pop_back();
    return fs::FormatFtpPath(parent);
}

} // namespace

void OpsManager::CompleteFtpRequest(const OpRequest& req, uint64_t task_id,
                                    std::vector<std::wstring> destinations) {
    CompletedOperation completed;
    completed.task_id = task_id;
    completed.type = req.type;
    completed.refresh_only = destinations.empty();
    if (!completed.refresh_only) {
        completed.sources = req.sources;
        completed.destinations = std::move(destinations);
    }
    std::unordered_set<std::wstring> refresh;
    const auto add_refresh = [&](const std::wstring& path) {
        if (path.empty()) return;
        if (fs::IsFtpPath(path)) refresh.insert(path);
        else if (!IsShellItemId(path)) refresh.insert(path);
    };
    for (const auto& directory : req.refresh_directories) add_refresh(directory);
    if (IsFtpPath(req.dest_dir)) add_refresh(req.dest_dir);
    for (const auto& source : req.sources) add_refresh(FtpParent(source));
    add_refresh(FtpParent(req.dest_dir));
    completed.refresh_directories.assign(refresh.begin(), refresh.end());
    {
        std::lock_guard<std::mutex> lock(mutex_);
        completions_.push_back(std::move(completed));
    }
    ctx_invoke_done_.fetch_add(1, std::memory_order_acq_rel);
}

void OpsManager::RunFtpTransfer(const OpRequest& req, uint64_t task_id) {
    {
        std::scoped_lock lock(mutex_, transfer_control_mutex_);
        const auto* item = active_item_ && active_item_->seq == task_id ? &*active_item_ : nullptr;
        transfer_cancel_.store(item && item->transfer_cancelled);
        transfer_pause_.store(false);
        pending_conflict_.reset();
        resolved_conflict_token_ = 0;
        transfer_active_.store(true);
    }

    SetStatus([&](OpStatus& st) {
        st.active = true;
        st.can_pause = false;
        st.pause_requested = false;
        st.authorization = AuthorizationState::None;
        st.can_skip_authorization = false;
        st.type = req.type;
        st.task_id = task_id;
        st.phase = OpPhase::Running;
        st.percent = 0.0f;
        st.failures.clear();
        st.failed_items = 0;
        st.summary = OpDescribe(req);
        st.last_error.clear();
        st.locked_path.clear();
        st.lock_owners.clear();
        st.source_label = req.sources.empty() ? L"" : ItemName(req.sources.front());
        st.destination_label = ItemName(req.dest_dir);
        st.destination_dir = req.dest_dir;
        st.current_item = st.source_label;
        st.total_bytes = st.transferred_bytes = 0;
        st.total_items = req.sources.size();
        st.completed_items = 0;
        st.bytes_per_second = st.peak_bytes_per_second = 0.0;
        st.items_per_second = st.peak_items_per_second = 0.0;
        st.speed_basis = OpSpeedBasis::Bytes;
        st.eta_seconds = 0;
    });

    std::atomic_bool cancel{transfer_cancel_.load() || stopping_.load()};
    std::vector<std::wstring> destinations;
    std::wstring failure;
    DWORD last_error = ERROR_SUCCESS;
    const bool move = req.type == OpType::Move;

    for (size_t index = 0; index < req.sources.size(); ++index) {
        if (cancel.load() || transfer_cancel_.load() || stopping_.load()) break;
        const auto& source = req.sources[index];
        SetStatus([&](OpStatus& st) {
            st.current_item = ItemName(source);
            st.source_label = st.current_item;
        });
        std::wstring dest_path;
        const DWORD code = FtpCopyOne(
            source, req.dest_dir, move, req.collision_policy, cancel,
            [this, task_id](const FtpTransferProgress& progress) {
                SetProgressStatus([&](OpStatus& st) {
                    if (st.task_id != task_id) return;
                    st.transferred_bytes = progress.done;
                    if (progress.total) st.total_bytes = progress.total;
                    if (progress.total)
                        st.percent = 100.0f * static_cast<float>(progress.done) / static_cast<float>(progress.total);
                });
            },
            &dest_path);
        last_error = code;
        if (code == ERROR_CANCELLED) break;
        if (code != ERROR_SUCCESS) {
            wchar_t* message = nullptr;
            failure = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                         FORMAT_MESSAGE_IGNORE_INSERTS,
                                     nullptr, code, 0, reinterpret_cast<LPWSTR>(&message), 0, nullptr) && message
                ? std::wstring(message)
                : l10n::Get(l10n::StringId::OpFailed).c_str();
            if (message) LocalFree(message);
            break;
        }
        if (!dest_path.empty()) destinations.push_back(dest_path);
        SetStatus([&](OpStatus& st) {
            st.completed_items = index + 1;
            st.percent = st.total_items ? 100.0f * static_cast<float>(st.completed_items) / static_cast<float>(st.total_items)
                                        : 100.0f;
        });
    }

    const bool cancelled = cancel.load() || transfer_cancel_.load() || stopping_.load();
    // Cancelled upload may leave a remote partial; FtpCopyOne puts that path in destinations.
    std::wstring residual;
    if (cancelled && !destinations.empty() && IsFtpPath(destinations.back())) {
        residual = destinations.back();
        destinations.clear();
    }
    if (!destinations.empty()) {
        OpRequest completed = req;
        completed.sources = req.sources;
        PushUndo(completed, task_id, &destinations);
    }
    CompleteFtpRequest(req, task_id, std::move(destinations));

    SetStatus([&](OpStatus& st) {
        st.active = false;
        st.bytes_per_second = 0;
        st.eta_seconds = 0;
        ++st.completed_ops;
        if (cancelled) {
            st.phase = OpPhase::Failed;
            st.last_error = l10n::Get(l10n::StringId::Canceled).c_str();
            if (!residual.empty()) st.last_error += L"\n" + residual;
            st.summary = st.last_error;
        } else if (!failure.empty()) {
            st.phase = OpPhase::Failed;
            st.last_error = failure;
            st.summary = std::wstring(OpVerbText(req.type)) + l10n::Get(l10n::StringId::Failed).c_str();
        } else {
            st.phase = OpPhase::Completed;
            st.percent = 100.0f;
            st.completed_items = st.total_items;
            st.summary = OpDescribe(req) + l10n::Get(l10n::StringId::Completed).c_str();
        }
    });
    transfer_active_.store(false);
    (void)last_error;
}

void OpsManager::RunFtpItemOp(const OpRequest& req, uint64_t task_id) {
    std::atomic_bool cancel{false};
    {
        std::lock_guard lock(mutex_);
        cancel.store(active_item_ && active_item_->seq == task_id && active_item_->cancel_requested);
    }

    OpRequest shown = req;
    if (req.type == OpType::CreateFolder || req.type == OpType::CreateTextFile) shown.sources = {req.new_name};

    SetStatus([&](OpStatus& st) {
        st.active = true;
        st.can_pause = false;
        st.authorization = AuthorizationState::None;
        st.type = req.type;
        st.task_id = task_id;
        st.phase = OpPhase::Running;
        st.percent = 0.0f;
        st.summary = OpDescribe(shown);
        st.total_items = req.type == OpType::CreateFolder || req.type == OpType::CreateTextFile ? 1 : req.sources.size();
        st.completed_items = 0;
        st.speed_basis = OpSpeedBasis::Items;
    });

    std::wstring failure;
    std::vector<std::wstring> destinations;
    DWORD code = ERROR_SUCCESS;

    if (req.type == OpType::CreateFolder) {
        std::wstring created;
        code = FtpCreateFolder(req.dest_dir, req.new_name, cancel, &created);
        if (code == ERROR_SUCCESS && !created.empty()) destinations.push_back(created);
    } else if (req.type == OpType::CreateTextFile) {
        std::wstring created;
        code = FtpCreateEmptyFile(req.dest_dir, req.new_name, cancel, &created);
        if (code == ERROR_SUCCESS && !created.empty()) destinations.push_back(created);
    } else if (req.type == OpType::Rename && req.sources.size() == 1) {
        std::wstring renamed;
        code = FtpRenameOne(req.sources.front(), req.new_name, cancel, &renamed);
        if (code == ERROR_SUCCESS && !renamed.empty()) destinations.push_back(renamed);
    } else if (req.type == OpType::RealDelete) {
        std::vector<std::pair<std::wstring, std::wstring>> undo_payloads;
        // Undo of create uses RealDelete with is_undo: no second payload round-trip.
        const bool undoable = !req.is_undo;
        for (const auto& source : req.sources) {
            if (cancel.load()) {
                code = ERROR_CANCELLED;
                break;
            }
            code = FtpDeleteOne(source, undoable, cancel, &undo_payloads);
            if (code != ERROR_SUCCESS) break;
        }
        if (code == ERROR_SUCCESS && !undo_payloads.empty()) {
            OpRequest completed = req;
            completed.sources.clear();
            destinations.clear();
            for (const auto& [remote, payload] : undo_payloads) {
                completed.sources.push_back(remote);
                destinations.push_back(payload);
            }
            PushUndo(completed, task_id, &destinations);
            destinations.clear();  // refresh-only completion; undo already recorded
        }
    } else {
        code = ERROR_INVALID_FUNCTION;
    }

    const bool cancelled = cancel.load() || stopping_.load() || code == ERROR_CANCELLED;
    if (code != ERROR_SUCCESS && code != ERROR_CANCELLED) {
        wchar_t* message = nullptr;
        failure = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                     FORMAT_MESSAGE_IGNORE_INSERTS,
                                 nullptr, code, 0, reinterpret_cast<LPWSTR>(&message), 0, nullptr) && message
            ? std::wstring(message)
            : l10n::Get(l10n::StringId::OpFailed).c_str();
        if (message) LocalFree(message);
    }

    if (code == ERROR_SUCCESS && !destinations.empty()) {
        OpRequest completed = req;
        if (req.type == OpType::CreateFolder || req.type == OpType::CreateTextFile)
            completed.sources = destinations;
        PushUndo(completed, task_id, &destinations);
    }
    CompleteFtpRequest(req, task_id, std::move(destinations));

    SetStatus([&](OpStatus& st) {
        st.active = false;
        st.percent = -1.0f;
        ++st.completed_ops;
        if (cancelled || code == ERROR_CANCELLED) {
            st.phase = OpPhase::Failed;
            st.last_error = l10n::Get(l10n::StringId::Canceled).c_str();
        } else if (!failure.empty()) {
            st.phase = OpPhase::Failed;
            st.last_error = failure;
        } else {
            st.phase = OpPhase::Completed;
            st.completed_items = st.total_items;
            st.summary = OpDescribe(shown) + l10n::Get(l10n::StringId::Completed).c_str();
        }
    });
}

} // namespace pulse::ops