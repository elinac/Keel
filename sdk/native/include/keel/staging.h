#ifndef KEEL_NATIVE_STAGING_H
#define KEEL_NATIVE_STAGING_H
#include "abi.h"
#ifdef __cplusplus
extern "C" {
#endif
#define KEEL_STAGING_INTERFACE_NAME "keel.staging"
#define KEEL_STAGING_VERSION_1 1u
#pragma pack(push, 8)
typedef uint64_t KeelStageId;
typedef uint32_t KeelStageState;
enum { KEEL_STAGE_PREPARING = 0u, KEEL_STAGE_READY = 1u,
    KEEL_STAGE_COMMITTING = 2u, KEEL_STAGE_RUNNING = 3u,
    KEEL_STAGE_COMPLETED = 4u, KEEL_STAGE_PARTIAL = 5u,
    KEEL_STAGE_FAILED = 6u, KEEL_STAGE_CANCELLED = 7u };
typedef struct KeelStageSnapshot {
    uint32_t size;
    KeelStageId id;
    uint64_t task_id;
    KeelStageState state;
    uint32_t percent;
    uint64_t completed_items, total_items, completed_bytes, total_bytes;
    KeelStringView error;
} KeelStageSnapshot;
typedef void(KEEL_CALL *KeelStageChooseFn)(void*, KeelStatus, KeelStringView);
typedef void(KEEL_CALL *KeelStageCreateFn)(void*, KeelStatus, KeelStageId, KeelStringView);
typedef void(KEEL_CALL *KeelStageSnapshotFn)(void*, const KeelStageSnapshot*);
typedef struct KeelStagingV1 {
    uint32_t size, version;
    void* context;
    KeelStatus(KEEL_CALL *create)(void*, KeelStringView destination, KeelStageCreateFn, void*);
    KeelStatus(KEEL_CALL *commit)(void*, KeelStageId);
    KeelStatus(KEEL_CALL *get)(void*, KeelStageId, KeelStageSnapshotFn, void*);
    KeelStatus(KEEL_CALL *cancel)(void*, KeelStageId);
    KeelStatus(KEEL_CALL *release)(void*, KeelStageId);
    KeelStatus(KEEL_CALL *choose_destination)(void*, KeelStringView initial_path, KeelStageChooseFn, void*);
} KeelStagingV1;
/* All calls except choose_destination may originate on plugin workers.
   choose_destination runs synchronously on the owner UI thread and returns a
   borrowed UTF-8 destination through its callback (empty initial_path allowed). create returns acceptance and later
   calls back on a host worker with a same-volume private staging directory.
   Callback path/error views are borrowed only through callback return. get calls
   back synchronously on the calling thread. create/commit/release disk work runs
   on host workers.
   <=16 stages; destination UTF-8 <=131072 bytes. Only host-created IDs may be
   committed/cleaned. Finish and join all writers before commit/release. commit
   validates the complete ordinary tree then queues normal owner confirmation
   and file operations; acceptance is not completion. Empty stages, reparse
   trees, repeated commit and path replacement are rejected. Commit tree budget:
   <=2,000,000 entries, <=4096 top-level items and <=1 GiB UTF-8 paths.
   release accepts unsubmitted or terminal stages and asynchronously cleans them.
   Stop rejects create/commit but get/cancel/release remain valid through destroy.
   Stop never deletes a directory while plugin writers may still run. Remaining
   cleanup starts only after plugin destroy. Cancellation is not rollback.
   Callbacks must not throw across ABI. Native code is trusted, not sandboxed. */
#pragma pack(pop)
#ifdef __cplusplus
}
#endif
#endif
