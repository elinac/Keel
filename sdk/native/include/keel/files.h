#ifndef KEEL_NATIVE_FILES_H
#define KEEL_NATIVE_FILES_H
#include "abi.h"
#ifdef __cplusplus
extern "C" {
#endif
#define KEEL_FILES_INTERFACE_NAME "keel.files"
#define KEEL_FILES_VERSION_1 1u
/* QueryInterface copies KeelFilesV1 into caller-owned storage. All functions
   and callbacks use the owning host UI thread. KEEL_OK means accepted, not
   completed. Callbacks are deferred until after the initiating call returns.
   Inputs are copied during the initiating call. Every pointer in a reply is
   borrowed only until that callback returns: copy using the DLL's allocator.
   Never free host pointers. No C++ exception may cross any ABI callback.
   Each attachment admits at most 64 pending requests and tracks at most 256
   submitted tasks not yet observed terminal. Close suppresses callbacks and
   requests cancellation only for its own submitted tasks (operations.own is
   required); cancellation is best effort and never rolls back completed effects.
   A table/context is valid until its host attachment is destroyed. */
#pragma pack(push, 8)
typedef uint64_t KeelFilesRequestId;
enum {
    KEEL_FILES_CONTEXT = 1,
    KEEL_FILES_LIST = 2,
    KEEL_FILES_PREPARE_RENAME = 3,
    KEEL_FILES_COMMIT_RENAME = 4,
    KEEL_FILES_TASK_GET = 5,
    KEEL_FILES_TASK_CANCEL = 6
};
enum { KEEL_FILE_DIRECTORY = 1u, KEEL_FILE_REPARSE_POINT = 2u };
enum { KEEL_RENAME_UNCHANGED = 0u, KEEL_RENAME_READY = 1u };
enum {
    KEEL_FILE_TASK_NOT_STARTED = 0u,
    KEEL_FILE_TASK_COPIED = 1u,
    KEEL_FILE_TASK_MOVED = 2u,
    KEEL_FILE_TASK_FAILED = 3u,
    KEEL_FILE_TASK_CANCELLED = 4u,
    KEEL_FILE_TASK_DESTINATION_COMMITTED_SOURCE_RETAINED = 5u
};
typedef struct KeelDirectoryContext {
    KeelStringView directory;
    KeelStringView selection_name;
    KeelStringView view_mode; /* Manifest machine name; empty means unknown. */
    uint64_t selection_count;
    uint32_t loading;
    uint32_t reserved;
} KeelDirectoryContext;
typedef struct KeelFileEntry {
    KeelStringView entry; /* Opaque, expiring owner/package/snapshot-bound handle. */
    KeelStringView name;
    uint64_t size_bytes;
    uint64_t modified_filetime; /* 100-nanosecond ticks since 1601-01-01 UTC. */
    uint32_t attributes;
    uint32_t flags;
} KeelFileEntry;
typedef struct KeelFilePage {
    const KeelFileEntry *entries;
    uint32_t count;
    uint32_t reserved;
    KeelStringView next_cursor; /* Empty at end; never manufacture a cursor. */
    uint64_t total;
} KeelFilePage;
typedef struct KeelRenameInput {
    KeelStringView entry;
    KeelStringView new_leaf_name; /* UTF-8 Windows leaf only, never a path. */
} KeelRenameInput;
typedef struct KeelRenameRow {
    KeelStringView entry;
    KeelStringView original_name;
    KeelStringView new_leaf_name;
    uint32_t action;
    uint32_t reserved;
} KeelRenameRow;
typedef struct KeelRenamePlan {
    KeelStringView plan_id;
    uint64_t expires_in_ms;
    const KeelRenameRow *rows;
    uint32_t count;
    uint32_t reserved;
} KeelRenamePlan;
typedef struct KeelFileTaskItem {
    KeelStringView source;
    KeelStringView destination;
    uint32_t state;
    uint32_t system_error;
    uint32_t cleanup_error;
    uint32_t reserved;
} KeelFileTaskItem;
typedef struct KeelFileTask {
    uint64_t task_id;
    uint64_t transferred_bytes;
    uint64_t total_bytes;
    const KeelFileTaskItem *items;
    uint32_t count;
    uint32_t cancel_requested;
    uint32_t terminal;
    uint32_t completed;
} KeelFileTask;
typedef struct KeelFilesReply {
    uint32_t size;
    uint32_t operation;
    KeelFilesRequestId request_id;
    KeelStatus status;
    uint32_t cancel_accepted;
    KeelStringView error; /* Stable machine code on failure; not a UI label. */
    KeelDirectoryContext directory;
    KeelFilePage page;
    KeelRenamePlan plan;
    KeelFileTask task;
} KeelFilesReply;
typedef void(KEEL_CALL *KeelFilesCompletionFn)(void *user, const KeelFilesReply *reply);
typedef struct KeelFilesV1 {
    uint32_t size;
    uint32_t version;
    void *context;
    /* Requires context.read. */
    KeelStatus(KEEL_CALL *current_directory)(void *, KeelFilesCompletionFn, void *, KeelFilesRequestId *);
    /* Requires files.readCurrentDirectory. Empty cursor starts; limit 1..256. */
    KeelStatus(KEEL_CALL *list)(void *, KeelStringView cursor, uint32_t limit, KeelFilesCompletionFn, void *,
                                  KeelFilesRequestId *);
    /* Requires files.renameCurrentDirectory. 1..64 mappings. No writes here.
       At most 4 live plans per owner/package, 60-second expiry, one-use commit. */
    KeelStatus(KEEL_CALL *prepare_rename)(void *, const KeelRenameInput *, uint32_t count, KeelFilesCompletionFn,
                                            void *, KeelFilesRequestId *);
    /* Always opens the host's real native review. Never an unattended write.
       Success returns submitted task_id; query task_get for actual completion. */
    KeelStatus(KEEL_CALL *commit_rename)(void *, KeelStringView plan_id, KeelFilesCompletionFn, void *,
                                           KeelFilesRequestId *);
    /* Requires operations.own; caller may only query/cancel its own task. */
    KeelStatus(KEEL_CALL *task_get)(void *, uint64_t task_id, KeelFilesCompletionFn, void *, KeelFilesRequestId *);
    KeelStatus(KEEL_CALL *task_cancel)(void *, uint64_t task_id, KeelFilesCompletionFn, void *,
                                         KeelFilesRequestId *);
    /* Cancels a still-pending request and suppresses its callback. This is not
       task cancellation after commit completes: use task_cancel for that.
       On immediate API failure out_request is zero and no callback is made. */
    KeelStatus(KEEL_CALL *cancel_request)(void *, KeelFilesRequestId);
} KeelFilesV1;
#pragma pack(pop)
#ifdef __cplusplus
}
#endif
#endif
