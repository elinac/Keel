#ifndef KEEL_NATIVE_RESOURCES_H
#define KEEL_NATIVE_RESOURCES_H
#include "abi.h"
#ifdef __cplusplus
extern "C" {
#endif
#define KEEL_RESOURCES_INTERFACE_NAME "keel.resources"
#define KEEL_RESOURCES_VERSION_1 1u
/* QueryInterface copies this table into caller-owned memory. Calls and callbacks
   run on the owner UI thread; accepted calls complete after the call returns.
   Input strings are copied before return. All reply strings/arrays are borrowed
   only during the callback; copy with your own allocator, never free host data.
   No exception may cross the ABI. At most 64 requests may be pending.
   cancel_request and attachment Close suppress future callbacks and cancel
   pending work where possible; committed settings are not rolled back.
   Resource declarations files.readCurrentDirectory, settings.own and audit.own
   describe installation capabilities; they do not gate individual calls.
   Opaque entry handles come from keel.files list; paths are never accepted.
   Settings are package-owned; audit entries are limited to this owner/principal.
   Table/context remains valid until attachment destruction. */
#pragma pack(push, 8)
typedef uint64_t KeelResourcesRequestId;
enum {
    KEEL_RESOURCES_STAT = 1,
    KEEL_RESOURCES_SETTINGS_GET = 2,
    KEEL_RESOURCES_SETTINGS_SET = 3,
    KEEL_RESOURCES_AUDIT_LIST = 4
};
enum { KEEL_RESOURCE_FILE_DIRECTORY = 1u, KEEL_RESOURCE_FILE_REPARSE_POINT = 2u };
typedef struct KeelResourceFileStat {
    KeelStringView name;
    uint64_t size_bytes;
    uint64_t modified_filetime;
    uint32_t attributes;
    uint32_t flags;
} KeelResourceFileStat;
typedef struct KeelSetting {
    KeelStringView key;
    KeelStringView value;
} KeelSetting;
typedef struct KeelSettings {
    uint64_t version;
    const KeelSetting *values;
    uint32_t count;
    uint32_t reserved;
} KeelSettings;
typedef struct KeelAuditEntry {
    uint64_t sequence;
    uint64_t monotonic_ms;
    KeelStringView operation;
    KeelStringView outcome;
} KeelAuditEntry;
typedef struct KeelAuditPage {
    const KeelAuditEntry *entries;
    uint32_t count;
    uint32_t reserved;
} KeelAuditPage;
typedef struct KeelResourcesReply {
    uint32_t size;
    uint32_t operation;
    KeelResourcesRequestId request_id;
    KeelStatus status;
    uint32_t reserved;
    KeelStringView error; /* Stable machine code, including version_conflict. */
    KeelResourceFileStat file_stat;
    KeelSettings settings;
    KeelAuditPage audit;
} KeelResourcesReply;
typedef void(KEEL_CALL *KeelResourcesCompletionFn)(void *user, const KeelResourcesReply *reply);
typedef struct KeelResourcesV1 {
    uint32_t size;
    uint32_t version;
    void *context;
    KeelStatus(KEEL_CALL *stat)(void *context, KeelStringView entry, KeelResourcesCompletionFn completion,
                                  void *user, KeelResourcesRequestId *request_id);
    KeelStatus(KEEL_CALL *settings_get)(void *context, KeelResourcesCompletionFn completion, void *user,
                                          KeelResourcesRequestId *request_id);
    /* Keys: 1..64 ASCII letters/digits/._-; values: 0..1024 UTF-8 bytes.
       delete_value=1 deletes key and requires empty value; 0 stores value.
       expected_version is required (0..2^53-1); conflicts never overwrite.
       Success returns the full current settings and incremented version. */
    KeelStatus(KEEL_CALL *settings_set)(void *context, KeelStringView key, KeelStringView value,
                                          uint32_t delete_value, uint64_t expected_version,
                                          KeelResourcesCompletionFn completion, void *user,
                                          KeelResourcesRequestId *request_id);
    KeelStatus(KEEL_CALL *audit_list)(void *context, uint32_t limit, KeelResourcesCompletionFn completion,
                                        void *user, KeelResourcesRequestId *request_id);
    KeelStatus(KEEL_CALL *cancel_request)(void *context, KeelResourcesRequestId request_id);
} KeelResourcesV1;
#pragma pack(pop)
#ifdef __cplusplus
}
#endif
#endif
