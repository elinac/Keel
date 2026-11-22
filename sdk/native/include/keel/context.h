#ifndef KEEL_NATIVE_CONTEXT_H
#define KEEL_NATIVE_CONTEXT_H
#include "abi.h"
#ifdef __cplusplus
extern "C" {
#endif
#define KEEL_CONTEXT_INTERFACE_NAME "keel.context"
#define KEEL_CONTEXT_VERSION_1 1u
/* UI thread only. Declarations do not gate calls.
   Observation uses the owner's already loaded state; get/subscribe never enumerate files or
   selections. Changes are coalesced at the host's 30 ms session tick, not a
   lossless event journal. Loading clears selection summary. Revision fields
   are monotonic per attachment; a multi-selection change is observable even
   when its count/name summary is unchanged. Initial delivery is deferred.
   Strings are borrowed through the callback; copy before returning.
   Unsubscribe/stop suppress future callbacks; on-stack callbacks may finish.
   16 subscriptions per attachment. Context lives through plugin destroy.
   No C++ exception may cross an ABI callback. */
#pragma pack(push, 8)
typedef uint64_t KeelContextSubscriptionId;
enum { KEEL_CONTEXT_INITIAL = 1u, KEEL_CONTEXT_NAVIGATION = 2u,
       KEEL_CONTEXT_SELECTION = 4u, KEEL_CONTEXT_VIEW = 8u };
typedef struct KeelContextSnapshot {
    uint32_t size;
    uint32_t changes;
    uint64_t revision;
    uint64_t navigation_revision;
    uint64_t selection_revision;
    KeelStringView directory;
    KeelStringView selection_name;
    KeelStringView view_mode;
    uint64_t selection_count;
    uint32_t loading;
    uint32_t reserved;
} KeelContextSnapshot;
typedef void(KEEL_CALL *KeelContextChangeFn)(void *, const KeelContextSnapshot *);
enum { KEEL_CONTEXT_ENTRY_DIRECTORY = 1u };
typedef struct KeelContextSelectionEntry {
    uint32_t size;
    uint32_t flags;
    KeelStringView path;
    KeelStringView name;
} KeelContextSelectionEntry;
typedef struct KeelContextSelectionSnapshot {
    uint32_t size;
    uint64_t selection_revision;
    KeelStringView directory;
    const KeelContextSelectionEntry *entries;
    uint32_t entry_count;
} KeelContextSelectionSnapshot;
typedef void(KEEL_CALL *KeelContextSelectionFn)(void *, const KeelContextSelectionSnapshot *);

typedef struct KeelContextV1 {
    uint32_t size;
    uint32_t version;
    void *context;
    /* get calls back synchronously with the latest loaded context. It never
       retains the callback or user pointer; use subscribe for deferred events. */
    KeelStatus(KEEL_CALL *get)(void *, KeelContextChangeFn, void *);
    KeelStatus(KEEL_CALL *subscribe)(void *, KeelContextChangeFn, void *, KeelContextSubscriptionId *);
    KeelStatus(KEEL_CALL *unsubscribe)(void *, KeelContextSubscriptionId);
    /* Synchronous loaded selection, no disk access. Borrowed only during callback.
       Ordinary directories support an empty selection. Loading returns STATE;
       virtual/content views or >4096 entries / >4 MiB UTF-8 return UNAVAILABLE.
       No partial delivery or recursive callback reads. */
    KeelStatus(KEEL_CALL *get_selection)(void *, KeelContextSelectionFn, void *);
} KeelContextV1;
#pragma pack(pop)
#ifdef __cplusplus
}
#endif
#endif
