#include "fileops_adapter.h"
#include <windows.h>
#include <cstring>
#include <unordered_set>
#include <unordered_set>

namespace keel::extensions::native {
struct FileOpsAdapter::Impl {
    CallerBinding caller;
    FileOpsBackend backend;
    DWORD thread = GetCurrentThreadId();
    bool closed = false;
    std::unordered_set<uint64_t> requests;
    std::unordered_set<uint64_t> tree_requests;
    explicit Impl(CallerBinding value, FileOpsBackend functions) : caller(std::move(value)), backend(std::move(functions)) {}
    KeelStatus Ready() const noexcept {
        if (closed || GetCurrentThreadId() != thread || !backend.live) return KEEL_ERROR_STATE;
        try { return backend.live(caller) ? KEEL_OK : KEEL_ERROR_STATE; }
        catch (...) { return KEEL_ERROR_STATE; }
    }
};

namespace {
KeelStatus Submit(void* context, uint32_t operation, KeelFileOperationRequestId* id) noexcept {
    auto* self = static_cast<FileOpsAdapter::Impl*>(context); if (!self || !id) return KEEL_ERROR_ARGUMENT;
    *id = 0;
    if (self->Ready() != KEEL_OK) return KEEL_ERROR_STATE;
    try {
        if (operation != KEEL_FILEOPS_COPY_SELECTION_TO_OTHER_PANE &&
            operation != KEEL_FILEOPS_MOVE_SELECTION_TO_OTHER_PANE &&
            operation != KEEL_FILEOPS_DELETE_SELECTION_TO_RECYCLE_BIN)
            return KEEL_ERROR_ARGUMENT;
        *id = 0;
        if (self->requests.size() >= 32) return KEEL_ERROR_STATE;
        if (!self->backend.submit) return KEEL_ERROR_UNAVAILABLE;
        const auto status = self->backend.submit(self->caller, operation, id);
        if (status == KEEL_OK) {
            if (!*id || !self->requests.insert(*id).second) { *id = 0; return KEEL_ERROR_STATE; }
        } else *id = 0;
        return status;
    } catch (...) { return KEEL_ERROR_UNAVAILABLE; }
}
KeelStatus Get(void* context, KeelFileOperationRequestId id, KeelFileOperation* out) noexcept {
    auto* self = static_cast<FileOpsAdapter::Impl*>(context); if (!self || !out || out->size < sizeof(KeelFileOperation)) return KEEL_ERROR_ARGUMENT;
    if (self->Ready() != KEEL_OK || !self->backend.get) return KEEL_ERROR_STATE;
    try {
        if (!self->requests.contains(id)) return KEEL_ERROR_STATE;
        const auto status = self->backend.get(self->caller, id, out);
        if (status == KEEL_OK && out->terminal &&
            (!self->tree_requests.contains(id) || out->total_items == 0)) {
            if (self->backend.consume) self->backend.consume(self->caller, id);
            self->requests.erase(id);
        }
        return status;
    } catch (...) { return KEEL_ERROR_UNAVAILABLE; }
}
KeelStatus SubmitToDirectory(void* context, uint32_t operation, KeelDirectoryId directory,
    KeelFileOperationRequestId* id) noexcept {
    auto* self = static_cast<FileOpsAdapter::Impl*>(context);
    if (!self || !id) return KEEL_ERROR_ARGUMENT;
    *id = 0;
    if (self->Ready() != KEEL_OK) return KEEL_ERROR_STATE;
    if (!directory || (operation != KEEL_FILEOPS_COPY_SELECTION_TO_DIRECTORY &&
        operation != KEEL_FILEOPS_MOVE_SELECTION_TO_DIRECTORY)) return KEEL_ERROR_ARGUMENT;
    try {
        if (self->requests.size() >= 32) return KEEL_ERROR_STATE;
        if (!self->backend.submit_to_directory) return KEEL_ERROR_UNAVAILABLE;
        const auto status = self->backend.submit_to_directory(self->caller, operation, directory, id);
        if (status == KEEL_OK) {
            if (!*id || !self->requests.insert(*id).second) { *id = 0; return KEEL_ERROR_STATE; }
        } else *id = 0;
        return status;
    } catch (...) { *id = 0; return KEEL_ERROR_UNAVAILABLE; }
}
KeelStatus SubmitEntries(void* context, uint32_t operation, KeelDirectoryId source, uint64_t snapshot,
    const uint64_t* entries, uint32_t count, KeelDirectoryId destination, KeelFileOperationRequestId* id) noexcept {
    auto* self = static_cast<FileOpsAdapter::Impl*>(context);
    if (!self || !id) return KEEL_ERROR_ARGUMENT;
    *id = 0;
    if (self->Ready() != KEEL_OK) return KEEL_ERROR_STATE;
    if (!source || !snapshot || !destination || !entries || !count || count > 64 ||
        (operation != KEEL_FILEOPS_COPY_ENTRIES_TO_DIRECTORY && operation != KEEL_FILEOPS_MOVE_ENTRIES_TO_DIRECTORY))
        return KEEL_ERROR_ARGUMENT;
    try {
        if (self->requests.size() >= 32) return KEEL_ERROR_STATE;
        if (!self->backend.submit_entries) return KEEL_ERROR_UNAVAILABLE;
        const auto status = self->backend.submit_entries(self->caller, operation, source, snapshot,
            entries, count, destination, id);
        if (status == KEEL_OK) {
            if (!*id || !self->requests.insert(*id).second) { *id = 0; return KEEL_ERROR_STATE; }
        } else *id = 0;
        return status;
    } catch (...) { *id = 0; return KEEL_ERROR_UNAVAILABLE; }
}
KeelStatus SubmitDirectoryTree(void* context, KeelDirectoryId source, uint64_t snapshot, uint64_t entry,
    KeelDirectoryId destination, KeelFileOperationRequestId* id) noexcept {
    auto* self = static_cast<FileOpsAdapter::Impl*>(context);
    if (!self || !id) return KEEL_ERROR_ARGUMENT;
    *id = 0;
    if (self->Ready() != KEEL_OK) return KEEL_ERROR_STATE;
    if (!source || !snapshot || !entry || !destination) return KEEL_ERROR_ARGUMENT;
    try {
        if (self->requests.size() >= 32) return KEEL_ERROR_STATE;
        if (!self->backend.submit_directory_tree) return KEEL_ERROR_UNAVAILABLE;
        const auto status = self->backend.submit_directory_tree(self->caller, source, snapshot, entry, destination, id);
        if (status == KEEL_OK) {
            if (!*id || !self->requests.insert(*id).second) { *id = 0; return KEEL_ERROR_STATE; }
            self->tree_requests.insert(*id);
        } else *id = 0;
        return status;
    } catch (...) { *id = 0; return KEEL_ERROR_UNAVAILABLE; }
}
KeelStatus GetItem(void* context, KeelFileOperationRequestId id, uint32_t index,
    char* path, uint32_t capacity, KeelFileOperationItem* out) noexcept {
    auto* self = static_cast<FileOpsAdapter::Impl*>(context);
    if (!self || !id || !out || out->size < sizeof(KeelFileOperationItem) || (!path && capacity))
        return KEEL_ERROR_ARGUMENT;
    if (self->Ready() != KEEL_OK) return KEEL_ERROR_STATE;
    try {
        if (!self->requests.contains(id)) return KEEL_ERROR_STATE;
        if (!self->backend.get_item) return KEEL_ERROR_UNAVAILABLE;
        const auto status = self->backend.get_item(self->caller, id, index, path, capacity, out);
        if (status == KEEL_OK) {
            KeelFileOperation operation{}; operation.size = sizeof(operation);
            if (self->backend.get && self->backend.get(self->caller, id, &operation) == KEEL_OK &&
                operation.terminal && operation.total_items && index >= operation.total_items - 1) {
                if (self->backend.consume) self->backend.consume(self->caller, id);
                self->tree_requests.erase(id);
                self->requests.erase(id);
            }
        }
        return status;
    } catch (...) { return KEEL_ERROR_UNAVAILABLE; }
}
KeelStatus Cancel(void* context, KeelFileOperationRequestId id) noexcept {
    auto* self = static_cast<FileOpsAdapter::Impl*>(context); if (!self || !id) return KEEL_ERROR_ARGUMENT;
    if (self->Ready() != KEEL_OK || !self->backend.cancel) return KEEL_ERROR_STATE;
    try {
        if (!self->requests.contains(id)) return KEEL_ERROR_STATE;
        return self->backend.cancel(self->caller, id);
    }
    catch (...) { return KEEL_ERROR_UNAVAILABLE; }
}
}
FileOpsAdapter::FileOpsAdapter(CallerBinding caller, FileOpsBackend backend) : impl_(std::make_shared<Impl>(std::move(caller), std::move(backend))) {}
FileOpsAdapter::~FileOpsAdapter() { Close(); }
KeelFileOpsV1 FileOpsAdapter::Table() const noexcept { return {sizeof(KeelFileOpsV1), KEEL_FILEOPS_VERSION_1, impl_.get(), Submit, Get, Cancel}; }
KeelFileOpsV2 FileOpsAdapter::TableV2() const noexcept {
    return {sizeof(KeelFileOpsV2), KEEL_FILEOPS_VERSION_2, impl_.get(), Submit, Get, Cancel, SubmitToDirectory};
}
KeelFileOpsV3 FileOpsAdapter::TableV3() const noexcept {
    return {sizeof(KeelFileOpsV3), KEEL_FILEOPS_VERSION_3, impl_.get(), Submit, Get, Cancel, SubmitToDirectory, SubmitEntries};
}
KeelFileOpsV4 FileOpsAdapter::TableV4() const noexcept {
    return {sizeof(KeelFileOpsV4), KEEL_FILEOPS_VERSION_4, impl_.get(), Submit, Get, Cancel,
        SubmitToDirectory, SubmitEntries, SubmitDirectoryTree, GetItem};
}
KeelStatus FileOpsAdapter::Query(uint32_t version, void* output, uint32_t size) const noexcept {
    if (!output) return KEEL_ERROR_ARGUMENT;
    if (version < KEEL_FILEOPS_VERSION_1 || version > KEEL_FILEOPS_VERSION_4) return KEEL_ERROR_ABI;
    if (size < (version == KEEL_FILEOPS_VERSION_1 ? sizeof(KeelFileOpsV1) :
        version == KEEL_FILEOPS_VERSION_2 ? sizeof(KeelFileOpsV2) :
        version == KEEL_FILEOPS_VERSION_3 ? sizeof(KeelFileOpsV3) : sizeof(KeelFileOpsV4)))
        return KEEL_ERROR_ARGUMENT;
    if (impl_->Ready() != KEEL_OK) return KEEL_ERROR_STATE;
    if (version == KEEL_FILEOPS_VERSION_1) {
        const auto table = Table(); std::memcpy(output, &table, sizeof(table));
    } else if (version == KEEL_FILEOPS_VERSION_2) {
        const auto table = TableV2(); std::memcpy(output, &table, sizeof(table));
    } else if (version == KEEL_FILEOPS_VERSION_3) {
        const auto table = TableV3(); std::memcpy(output, &table, sizeof(table));
    } else {
        const auto table = TableV4(); std::memcpy(output, &table, sizeof(table));
    }
    return KEEL_OK;
}
KeelStatus FileOpsAdapter::Close() noexcept {
    if (!impl_) return KEEL_OK;
    if (GetCurrentThreadId() != impl_->thread) return KEEL_ERROR_STATE;
    if (!impl_->closed) {
        impl_->closed = true;
        for (const auto id : impl_->requests) {
            try { if (impl_->backend.cancel) impl_->backend.cancel(impl_->caller, id); } catch (...) {}
        }
        impl_->requests.clear();
        impl_->tree_requests.clear();
        try { if (impl_->backend.release) impl_->backend.release(impl_->caller); } catch (...) {}
    }
    return KEEL_OK;
}
} // namespace keel::extensions::native
