#ifndef KEEL_NATIVE_TASKS_H
#define KEEL_NATIVE_TASKS_H
#include "abi.h"
#ifdef __cplusplus
extern "C" {
#endif
#define KEEL_TASKS_INTERFACE_NAME "keel.tasks"
#define KEEL_TASKS_VERSION_1 1u
#pragma pack(push, 8)
typedef uint64_t KeelTaskId;
typedef uint32_t KeelTaskState;
enum { KEEL_TASK_RUNNING = 0u, KEEL_TASK_CANCELLING = 1u,
       KEEL_TASK_COMPLETED = 2u, KEEL_TASK_PARTIAL = 3u,
       KEEL_TASK_FAILED = 4u, KEEL_TASK_CANCELLED = 5u };
typedef struct KeelTaskProgress {
    uint32_t size, percent;
    uint64_t completed_items, total_items, completed_bytes, total_bytes;
    KeelStringView error, current_item;
} KeelTaskProgress;
typedef struct KeelTaskContext {
    KeelTaskId id;
    void* context;
    KeelStatus(KEEL_CALL *report)(void*, const KeelTaskProgress*);
    uint32_t(KEEL_CALL *cancelled)(void*);
} KeelTaskContext;
typedef KeelTaskState(KEEL_CALL *KeelTaskWorkFn)(void*, const KeelTaskContext*);
typedef void(KEEL_CALL *KeelTaskCancelFn)(void*, KeelTaskId);
typedef struct KeelTaskDescriptor {
    uint32_t size;
    KeelStringView title, type;
    KeelTaskWorkFn work;
    void* user;
    KeelTaskCancelFn on_cancel;
} KeelTaskDescriptor;
typedef struct KeelTaskSnapshot {
    uint32_t size;
    KeelTaskId id;
    KeelTaskState state;
    KeelTaskProgress progress;
} KeelTaskSnapshot;
typedef void(KEEL_CALL *KeelTaskSnapshotFn)(void*, const KeelTaskSnapshot*);
typedef struct KeelTasksV1 {
    uint32_t size, version;
    void* context;
    KeelStatus(KEEL_CALL *create)(void*, const KeelTaskDescriptor*, KeelTaskId*);
    KeelStatus(KEEL_CALL *cancel)(void*, KeelTaskId);
    KeelStatus(KEEL_CALL *get)(void*, KeelTaskId, KeelTaskSnapshotFn, void*);
    KeelStatus(KEEL_CALL *release)(void*, KeelTaskId);
} KeelTasksV1;
/* create/cancel: owner UI thread. Title/type: 1..128 UTF-8 bytes, copied.
   At most16 retained tasks, two concurrent host-owned workers; others queued.
   work returns COMPLETED/PARTIAL/FAILED/CANCELLED; return is final. report is
   any-thread, synchronously copies error (<=4096 UTF-8 bytes) and progress.
   Current item <=32768 UTF-8 bytes. Percent UINT32_MAX means indeterminate;
   otherwise 0..100, completed <= totals, monotonic completed counters/percent.
   Report/context are valid only until work returns: join own reporting threads.
   get/release are UI-thread only. get borrows strings through its callback.
   Keep userdata until get observes terminal/release succeeds or plugin destroy;
   work must not free it, since on_cancel may still be pending. Oldest terminal
   tasks may be evicted when creating at capacity; IDs are never reused.
   Terminal state is immutable; report remains valid during cancellation cleanup until work returns; the
   cancellation flag is independent of progress. A FAILED return preserves
   cleanup diagnostics rather than being replaced with CANCELLED.
   cancel signals once; optional on_cancel is delivered on owner UI Poll, at
   most once, and must return promptly. Keep userdata through task completion
   and any cancellation callback, or through destroy. No exceptions cross ABI.
   Stop cancels queued/running work; host keeps DLL loaded until work and UI
   cancellation callbacks return. Cancellation is cooperative, not rollback. */
#pragma pack(pop)
#ifdef __cplusplus
}
#endif
#endif
