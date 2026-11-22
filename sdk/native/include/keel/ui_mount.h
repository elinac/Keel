#ifndef KEEL_NATIVE_UI_MOUNT_H
#define KEEL_NATIVE_UI_MOUNT_H
#include "abi.h"
#ifdef __cplusplus
extern "C" {
#endif
#define KEEL_UI_MOUNT_INTERFACE "keel.ui.mount"
#define KEEL_UI_MOUNT_INTERFACE_NAME KEEL_UI_MOUNT_INTERFACE
#define KEEL_UI_MOUNT_VERSION_1 1u
/* UI-thread attachment API. A mount moves the existing panel and preserves its
   controls, state and subscriptions. SIDEBAR is the host right sidebar;
   WORKSPACE is the host content area, not a tab or desktop. Host-owned slots
   have one occupant; a busy slot returns STATE without replacing its occupant.
   A narrow host may fall back to WINDOW; get/events report actual placement.
   subscribe schedules an initial snapshot for a later host turn. Changes to
   placement, client dimensions, DPI, theme and focus are coalesced per turn.
   At most 16 subscriptions exist per attachment. unsubscribe/close/stop cancel
   queued delivery. Callbacks may unsubscribe, move or close their panel and
   never nest. Info is borrowed until callback return. size must equal sizeof
   KeelUiMountInfo. No exception may cross this ABI. */
#pragma pack(push, 8)
enum { KEEL_UI_MOUNT_WINDOW = 0u, KEEL_UI_MOUNT_SIDEBAR = 1u, KEEL_UI_MOUNT_WORKSPACE = 2u };
typedef struct KeelUiMountInfo {
    uint32_t size;
    uint32_t placement;
    uint32_t width_dip;
    uint32_t height_dip;
    uint32_t dpi;
    uint32_t dark;
    uint32_t focused;
    uint32_t reserved;
    uint64_t revision;
} KeelUiMountInfo;
typedef void(KEEL_CALL *KeelUiMountChangedFn)(void *user, uint64_t panel, const KeelUiMountInfo *info);
typedef struct KeelUiMountV1 {
    uint32_t size;
    uint32_t version;
    void *context;
    KeelStatus(KEEL_CALL *set)(void *context, uint64_t panel, uint32_t placement);
    KeelStatus(KEEL_CALL *get)(void *context, uint64_t panel, KeelUiMountInfo *info);
    KeelStatus(KEEL_CALL *subscribe)(void *context, uint64_t panel, KeelUiMountChangedFn callback,
                                       void *user, uint64_t *token);
    KeelStatus(KEEL_CALL *unsubscribe)(void *context, uint64_t token);
} KeelUiMountV1;
#pragma pack(pop)
#ifdef __cplusplus
}
#endif
#endif
