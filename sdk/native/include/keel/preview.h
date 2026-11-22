#ifndef KEEL_NATIVE_PREVIEW_H
#define KEEL_NATIVE_PREVIEW_H
#include "abi.h"
#include "ui_model.h"
#ifdef __cplusplus
extern "C" {
#endif
#define KEEL_PREVIEW_INTERFACE_NAME "keel.preview"
#define KEEL_PREVIEW_VERSION_1 1u
#pragma pack(push, 8)
typedef uint64_t KeelPreviewProviderId;
enum { KEEL_PREVIEW_ARCHIVE = 1u, KEEL_PREVIEW_BITMAP = 2u, KEEL_PREVIEW_UI_MODEL = 3u };
enum { KEEL_PREVIEW_ENTRY_DIRECTORY = 1u, KEEL_PREVIEW_ENTRY_ENCRYPTED = 2u };
typedef struct KeelPreviewArchiveEntry {
    KeelStringView path;
    uint64_t size_bytes, packed_bytes, modified_ticks; /* Windows FILETIME ticks. */
    uint32_t flags;
} KeelPreviewArchiveEntry;
typedef struct KeelPreviewResult {
    uint32_t size, kind;
    KeelStringView format;
    uint32_t incomplete;
    const KeelPreviewArchiveEntry* entries;
    uint32_t entry_count;
    uint32_t width, height, stride;
    const uint8_t* pixels;
    uint32_t byte_count;
    const KeelUiModelTree* model;
} KeelPreviewResult;
typedef struct KeelPreviewRequest {
    uint32_t size;
    KeelStringView path;
    uint64_t modified, size_bytes;
    uint32_t pixels;
    void* context;
    uint32_t(KEEL_CALL *cancelled)(void*);
    KeelStatus(KEEL_CALL *publish)(void*, const KeelPreviewResult*);
} KeelPreviewRequest;
typedef KeelStatus(KEEL_CALL *KeelPreviewFn)(void*, const KeelPreviewRequest*);
typedef struct KeelPreviewProvider {
    uint32_t size;
    KeelStringView extension; /* Lowercase dotted ASCII extension, 2..32 bytes. */
    KeelPreviewFn callback;
    void* user;
} KeelPreviewProvider;
typedef struct KeelPreviewV1 {
    uint32_t size, version;
    void* context;
    KeelStatus(KEEL_CALL *register_provider)(void*, const KeelPreviewProvider*, KeelPreviewProviderId*);
    KeelStatus(KEEL_CALL *unregister_provider)(void*, KeelPreviewProviderId);
} KeelPreviewV1;
/* Register/unregister on owner UI thread during entry, <=16 providers per instance.
   Provider runs on a host worker, <=2 concurrent calls per instance: synchronize
   shared userdata. Poll cancelled and return promptly; never call UI APIs there.
   publish synchronously copies borrowed data on that same worker; at most one
   successful result per call. Callback return is final; do not retain request or
   publish/cancel context. OK without a result fails. Cancellation discards output.
   Archive: <=4096 entries, <=4 MiB UTF-8 paths, format 1..128 bytes with no controls, paths <=32768.
   Bitmap: positive dimensions <=4096, stride >= width*4, byte_count=stride*height
   <=16 MiB; premultiplied BGRA. UI_MODEL synchronously copies and validates model; only
   local state/actions are supported. Declared native callback commands return
   UNAVAILABLE; data sources/context bindings retain model validation rules.
   unregister immediately retires the provider and cancels its work. It returns
   STATE while a provider callback is still running; keep userdata alive and retry
   on the UI thread until OK, or keep it through destroy. Retired providers cannot
   start new requests. Stop cancels but host retains DLL until every provider returns. No exceptions
   cross ABI. All strings are UTF-8; never free memory from the other side. */
#pragma pack(pop)
#ifdef __cplusplus
}
#endif
#endif
