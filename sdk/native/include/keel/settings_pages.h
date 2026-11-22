#ifndef KEEL_NATIVE_SETTINGS_PAGES_H
#define KEEL_NATIVE_SETTINGS_PAGES_H
#include "ui_model.h"
#ifdef __cplusplus
extern "C" {
#endif
#define KEEL_SETTINGS_PAGES_INTERFACE_NAME "keel.settings.pages"
#define KEEL_SETTINGS_PAGES_VERSION_1 1u
#pragma pack(push, 8)
typedef struct KeelSettingsPagesV1 {
    uint32_t size, version;
    void* context;
    KeelStatus(KEEL_CALL *create)(void*, KeelStringView title, const KeelUiModelTree*, uint64_t* page);
    KeelStatus(KEEL_CALL *query)(void*, uint64_t page, KeelStringView interface_name, uint32_t version, void* out, uint32_t size);
    KeelStatus(KEEL_CALL *remove)(void*, uint64_t page);
} KeelSettingsPagesV1;
/* UI thread only. One embedded settings page per package session. Title and model
   are copied synchronously. Page IDs are normal panel IDs. query exposes
   keel.ui.model and keel.ui.events on this dedicated page, independent of the
   main plugin panel. Mounting outside the host settings surface is unavailable.
   remove/stop invalidate IDs and subscriptions; callback userdata must remain
   valid until current callbacks return. Tables remain host-owned through destroy.
   Existing resource settings_get/settings_set provide persistence. */
#pragma pack(pop)
#ifdef __cplusplus
}
#endif
#endif
