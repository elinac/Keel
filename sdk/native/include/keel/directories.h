#ifndef KEEL_NATIVE_DIRECTORIES_H
#define KEEL_NATIVE_DIRECTORIES_H
#include "abi.h"
#ifdef __cplusplus
extern "C" {
#endif
#define KEEL_DIRECTORIES_INTERFACE_NAME "keel.directories"
#define KEEL_DIRECTORIES_VERSION_1 1u
/* Additive native directory service. All calls and callbacks use the owner UI
   thread. Filesystem enumeration and watch I/O run on host workers. KEEL_OK
   accepts work; callbacks are deferred, and borrowed fields expire on return.
   Requires files.readDirectory; watch also requires files.watchDirectory;
   open_entry additionally requires files.open. A trusted DLL is not a sandbox.
   open accepts absolute drive/UNC paths, not device/virtual/relative paths.
   At most 4 directories, 32 pending requests and 8 watches per attachment.
   Snapshots contain at most 65536 rows / 16 MiB UTF-8 names, never truncated.
   Snapshot IDs and entry IDs are owner/directory/snapshot bound, not file IDs.
   Successful refresh replaces the snapshot; failed refresh preserves it.
   list pages use explicit offset (limit 1..256) against an immutable snapshot.
   Watch notifications are coalesced invalidations, not an exact change journal.
   After READY, refresh and repeat on INVALIDATED/overflow to avoid an arm gap.
   close/cancel/unwatch suppress future callbacks immediately; an on-stack
   callback may finish. Stop never waits for filesystem I/O on the UI thread.
   No exception may cross this ABI. Context expires after plugin destroy. */
#pragma pack(push, 8)
typedef uint64_t KeelDirectoryId;
typedef uint64_t KeelDirectoryRequestId;
typedef uint64_t KeelDirectoryWatchId;
enum { KEEL_DIRECTORY_OPEN = 1u, KEEL_DIRECTORY_REFRESH = 2u,
       KEEL_DIRECTORY_LIST = 3u, KEEL_DIRECTORY_OPEN_ENTRY = 4u };
enum { KEEL_DIRECTORY_WATCH_READY = 1u, KEEL_DIRECTORY_INVALIDATED = 2u,
       KEEL_DIRECTORY_WATCH_ERROR = 3u };
enum { KEEL_DIRECTORY_ENTRY_FOLDER = 1u, KEEL_DIRECTORY_ENTRY_REPARSE = 2u };
typedef struct KeelDirectoryRow {
    uint64_t entry_id;
    KeelStringView name;
    uint64_t size_bytes;
    uint64_t modified_filetime;
    uint32_t attributes;
    uint32_t flags;
} KeelDirectoryRow;
typedef struct KeelDirectoryReply {
    uint32_t size;
    uint32_t operation;
    KeelDirectoryRequestId request_id;
    KeelStatus status;
    uint32_t system_error;
    KeelStringView error;
    KeelDirectoryId directory_id;
    uint64_t snapshot_id;
    KeelStringView path;
    uint64_t total;
    const KeelDirectoryRow *rows;
    uint32_t count;
    uint32_t next_offset; /* UINT32_MAX when the immutable snapshot is exhausted. */
} KeelDirectoryReply;
typedef struct KeelDirectoryChange {
    uint32_t size;
    uint32_t kind;
    KeelDirectoryWatchId watch_id;
    KeelDirectoryId directory_id;
    uint64_t sequence;
    KeelStatus status;
    uint32_t overflow;
    KeelStringView error;
} KeelDirectoryChange;
typedef void(KEEL_CALL *KeelDirectoryCompletionFn)(void *, const KeelDirectoryReply *);
typedef void(KEEL_CALL *KeelDirectoryChangeFn)(void *, const KeelDirectoryChange *);
typedef struct KeelDirectoriesV1 {
    uint32_t size;
    uint32_t version;
    void *context;
    KeelStatus(KEEL_CALL *open)(void *, KeelStringView path, KeelDirectoryCompletionFn, void *, KeelDirectoryRequestId *);
    KeelStatus(KEEL_CALL *refresh)(void *, KeelDirectoryId, KeelDirectoryCompletionFn, void *, KeelDirectoryRequestId *);
    KeelStatus(KEEL_CALL *list)(void *, KeelDirectoryId, uint64_t snapshot_id, uint32_t offset, uint32_t limit,
        KeelDirectoryCompletionFn, void *, KeelDirectoryRequestId *);
    /* Resolves an existing snapshot entry, then delegates to Keel's normal
       navigation/open routing. Success means dispatch accepted, not app launch
       or document execution completed. Stale snapshot/entry is rejected. */
    KeelStatus(KEEL_CALL *open_entry)(void *, KeelDirectoryId, uint64_t snapshot_id, uint64_t entry_id,
        KeelDirectoryCompletionFn, void *, KeelDirectoryRequestId *);
    KeelStatus(KEEL_CALL *watch)(void *, KeelDirectoryId, KeelDirectoryChangeFn, void *, KeelDirectoryWatchId *);
    KeelStatus(KEEL_CALL *unwatch)(void *, KeelDirectoryWatchId);
    KeelStatus(KEEL_CALL *close)(void *, KeelDirectoryId);
    KeelStatus(KEEL_CALL *cancel)(void *, KeelDirectoryRequestId);
} KeelDirectoriesV1;
#pragma pack(pop)
#ifdef __cplusplus
}
#endif
#endif
