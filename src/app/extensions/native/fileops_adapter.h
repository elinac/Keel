#pragma once
#include "../../../../sdk/native/include/keel/fileops.h"
#include "../runtime.h"
#include <functional>
#include <memory>

namespace keel { struct AppState; }
namespace keel::extensions::native {
class DirectoriesAdapter;
struct FileOpsBackend {
    std::function<bool(const CallerBinding&)> live;
    std::function<KeelStatus(const CallerBinding&, uint32_t, KeelFileOperationRequestId*)> submit;
    std::function<KeelStatus(const CallerBinding&, KeelFileOperationRequestId, KeelFileOperation*)> get;
    std::function<KeelStatus(const CallerBinding&, KeelFileOperationRequestId)> cancel;
    std::function<void(const CallerBinding&)> release;
    std::function<KeelStatus(const CallerBinding&, uint32_t, KeelDirectoryId, KeelFileOperationRequestId*)> submit_to_directory;
    std::function<void(const CallerBinding&, KeelFileOperationRequestId)> consume;
    std::function<KeelStatus(const CallerBinding&, uint32_t, KeelDirectoryId, uint64_t,
        const uint64_t*, uint32_t, KeelDirectoryId, KeelFileOperationRequestId*)> submit_entries;
    std::function<KeelStatus(const CallerBinding&, KeelDirectoryId, uint64_t, uint64_t,
        KeelDirectoryId, KeelFileOperationRequestId*)> submit_directory_tree;
    std::function<KeelStatus(const CallerBinding&, KeelFileOperationRequestId, uint32_t,
        char*, uint32_t, KeelFileOperationItem*)> get_item;
};
class FileOpsAdapter final {
public:
    FileOpsAdapter(AppState& owner, CallerBinding caller);
    FileOpsAdapter(AppState& owner, CallerBinding caller, DirectoriesAdapter& directories);
    FileOpsAdapter(CallerBinding caller, FileOpsBackend backend);
    ~FileOpsAdapter();
    FileOpsAdapter(const FileOpsAdapter&) = delete;
    FileOpsAdapter& operator=(const FileOpsAdapter&) = delete;
    KeelFileOpsV1 Table() const noexcept;
    KeelFileOpsV2 TableV2() const noexcept;
    KeelFileOpsV3 TableV3() const noexcept;
    KeelFileOpsV4 TableV4() const noexcept;
    KeelStatus Query(uint32_t version, void* out_table, uint32_t out_size) const noexcept;
    KeelStatus Close() noexcept;
    struct Impl;
private:
    std::shared_ptr<Impl> impl_;
};
} // namespace keel::extensions::native
