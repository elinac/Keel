#ifndef KEEL_NATIVE_FILEOPS_H
#define KEEL_NATIVE_FILEOPS_H
#include "abi.h"
#include "directories.h"
#ifdef __cplusplus
extern "C" {
#endif
#define KEEL_FILEOPS_INTERFACE_NAME "keel.fileops"
#define KEEL_FILEOPS_VERSION_1 1u
#define KEEL_FILEOPS_VERSION_2 2u
#define KEEL_FILEOPS_VERSION_3 3u
#define KEEL_FILEOPS_VERSION_4 4u
/* V1 controlled transfer actions use the current UI selection and the other
   visible pane as destination. Recycle-delete uses the current file selection
   and rejects sources that cannot be recycled. No plugin paths are accepted. Submit
   starts asynchronous host preparation and always presents Keel's native
   confirmation before mutation. Query/cancel address only this attachment's
   requests. All calls are owner-UI-thread only; no exception crosses the ABI.
   Stop cancels this attachment's pending/running requests without waiting. */
#pragma pack(push, 8)
typedef uint64_t KeelFileOperationRequestId;
enum {
    KEEL_FILEOPS_COPY_SELECTION_TO_OTHER_PANE = 1u,
    KEEL_FILEOPS_MOVE_SELECTION_TO_OTHER_PANE = 2u,
    KEEL_FILEOPS_DELETE_SELECTION_TO_RECYCLE_BIN = 3u,
    KEEL_FILEOPS_COPY_SELECTION_TO_DIRECTORY = 4u,
    KEEL_FILEOPS_MOVE_SELECTION_TO_DIRECTORY = 5u,
    KEEL_FILEOPS_COPY_ENTRIES_TO_DIRECTORY = 6u,
    KEEL_FILEOPS_MOVE_ENTRIES_TO_DIRECTORY = 7u,
    KEEL_FILEOPS_COPY_DIRECTORY_TREE_TO_DIRECTORY = 8u
};
enum {
    KEEL_FILEOPS_PREPARING = 1u,
    KEEL_FILEOPS_WAITING_CONFIRMATION = 2u,
    KEEL_FILEOPS_QUEUED = 3u,
    KEEL_FILEOPS_RUNNING = 4u,
    KEEL_FILEOPS_CANCELLING = 5u,
    KEEL_FILEOPS_COMPLETED = 6u,
    KEEL_FILEOPS_PARTIAL = 7u,
    KEEL_FILEOPS_CANCELLED = 8u,
    KEEL_FILEOPS_FAILED = 9u
};
typedef struct KeelFileOperation {
    uint32_t size;
    uint32_t state;
    KeelFileOperationRequestId request_id;
    uint64_t task_id; /* Zero until Keel has accepted the confirmed task. */
    uint64_t transferred_bytes;
    uint64_t total_bytes;
    uint64_t completed_items;
    uint64_t total_items;
    uint32_t percent; /* 0..100; zero while no determinate progress exists. */
    uint32_t cancel_requested;
    uint32_t terminal;
    uint32_t succeeded;
    uint32_t system_error;
    uint32_t reserved;
} KeelFileOperation;
typedef struct KeelFileOpsV1 {
    uint32_t size;
    uint32_t version;
    void *context;
    /* Copy/move require files.transferCurrentSelection and operations.own;
       delete requires files.deleteCurrentSelection and operations.own. All
       operations use the current selection and Keel's native confirmation. */
    KeelStatus(KEEL_CALL *submit)(void *, uint32_t operation, KeelFileOperationRequestId *request_id);
    /* Synchronous owner-thread snapshot. Requires operations.own. */
    KeelStatus(KEEL_CALL *get)(void *, KeelFileOperationRequestId request_id, KeelFileOperation *out);
    /* Cancels preparation/confirmation or the accepted controlled task. */
    KeelStatus(KEEL_CALL *cancel)(void *, KeelFileOperationRequestId request_id);
} KeelFileOpsV1;
/* V2 preserves V1 unchanged. Query version 2 with sizeof(KeelFileOpsV2).
   submit retains the V1 actions; use submit_to_directory for the two new actions.
   Requires files.transferToDirectory, files.readDirectory and operations.own.
   destination must be a successfully opened keel.directories handle belonging
   to this attachment. No source/destination paths or confirmation are accepted.
   Closing the handle before task submission cancels preparation/confirmation;
   after task submission, use cancel(request_id) to cancel execution.
   Directory handles resolve paths at worker preparation; object identity is
   checked by the controlled engine after preparation. Existing destinations
   fail without replacement. The request is not an atomic multi-file transaction;
   external changes during execution can still produce partial results.
   File-only limits and engine exclusions still apply. */
typedef struct KeelFileOpsV2 {
    uint32_t size;
    uint32_t version;
    void *context;
    KeelStatus(KEEL_CALL *submit)(void *, uint32_t operation, KeelFileOperationRequestId *request_id);
    KeelStatus(KEEL_CALL *get)(void *, KeelFileOperationRequestId request_id, KeelFileOperation *out);
    KeelStatus(KEEL_CALL *cancel)(void *, KeelFileOperationRequestId request_id);
    KeelStatus(KEEL_CALL *submit_to_directory)(void *, uint32_t operation, KeelDirectoryId destination,
        KeelFileOperationRequestId *request_id);
} KeelFileOpsV2;
/* V3 preserves V2 unchanged. Explicit source and destination handles and every
   entry ID must belong to this attachment; the snapshot must still be current.
   Only 1..64 ordinary, non-reparse files are accepted. Snapshot metadata is
   rechecked during worker preparation. Native confirmation remains mandatory.
   Closing either directory or replacing the source snapshot cancels preparation
   and confirmation. After submission, request cancellation uses cancel(). */
typedef struct KeelFileOpsV3 {
    uint32_t size;
    uint32_t version;
    void *context;
    KeelStatus(KEEL_CALL *submit)(void *, uint32_t operation, KeelFileOperationRequestId *request_id);
    KeelStatus(KEEL_CALL *get)(void *, KeelFileOperationRequestId request_id, KeelFileOperation *out);
    KeelStatus(KEEL_CALL *cancel)(void *, KeelFileOperationRequestId request_id);
    KeelStatus(KEEL_CALL *submit_to_directory)(void *, uint32_t operation, KeelDirectoryId destination,
        KeelFileOperationRequestId *request_id);
    KeelStatus(KEEL_CALL *submit_entries)(void *, uint32_t operation, KeelDirectoryId source,
        uint64_t snapshot_id, const uint64_t *entry_ids, uint32_t entry_count, KeelDirectoryId destination,
        KeelFileOperationRequestId *request_id);
} KeelFileOpsV3;
/* V4 adds copy-only recursive transfer of one ordinary directory entry from
   the exact current source snapshot. It creates a new destination directory
   named after the source leaf and never replaces or merges. get_item reports
   terminal per-file outcomes; path_utf8 is caller-owned output storage and
   path_bytes includes the trailing NUL. */
typedef struct KeelFileOperationItem {
    uint32_t size;
    uint32_t index;
    uint32_t state;
    uint32_t system_error;
    uint64_t transferred_bytes;
    uint32_t path_bytes;
    uint32_t reserved;
} KeelFileOperationItem;
enum {
    KEEL_FILEOPS_ITEM_PENDING = 1u,
    KEEL_FILEOPS_ITEM_COMPLETED = 2u,
    KEEL_FILEOPS_ITEM_CANCELLED = 3u,
    KEEL_FILEOPS_ITEM_FAILED = 4u
};
typedef struct KeelFileOpsV4 {
    uint32_t size;
    uint32_t version;
    void *context;
    KeelStatus(KEEL_CALL *submit)(void *, uint32_t operation, KeelFileOperationRequestId *request_id);
    KeelStatus(KEEL_CALL *get)(void *, KeelFileOperationRequestId request_id, KeelFileOperation *out);
    KeelStatus(KEEL_CALL *cancel)(void *, KeelFileOperationRequestId request_id);
    KeelStatus(KEEL_CALL *submit_to_directory)(void *, uint32_t operation, KeelDirectoryId destination,
        KeelFileOperationRequestId *request_id);
    KeelStatus(KEEL_CALL *submit_entries)(void *, uint32_t operation, KeelDirectoryId source,
        uint64_t snapshot_id, const uint64_t *entry_ids, uint32_t entry_count, KeelDirectoryId destination,
        KeelFileOperationRequestId *request_id);
    KeelStatus(KEEL_CALL *submit_directory_tree)(void *, KeelDirectoryId source, uint64_t snapshot_id,
        uint64_t entry_id, KeelDirectoryId destination, KeelFileOperationRequestId *request_id);
    KeelStatus(KEEL_CALL *get_item)(void *, KeelFileOperationRequestId request_id, uint32_t item_index,
        char *path_utf8, uint32_t path_capacity, KeelFileOperationItem *out);
} KeelFileOpsV4;
#pragma pack(pop)
#ifdef __cplusplus
}
#endif
#endif
