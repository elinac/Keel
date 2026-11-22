#ifndef KEEL_NATIVE_ABI_H
#define KEEL_NATIVE_ABI_H
#include <stdint.h>
#if defined(_WIN32)
#define KEEL_CALL __cdecl
#else
#define KEEL_CALL
#endif
#ifdef __cplusplus
extern "C" {
#endif
#pragma pack(push, 8)
#define KEEL_ABI_VERSION_1 1u
/* SDK preview. Until SDK 1.0 any interface may change from one preview to the
   next, and the host loads only plugins built against its own preview. Every
   plugin writes KEEL_PLUGIN_SDK_PREVIEW() once at file scope; a plugin
   without it, or built against another preview, is refused before its entry
   point runs (KEEL_ERROR_SDK_PREVIEW). */
#define KEEL_SDK_PREVIEW 3u
typedef int32_t KeelStatus;
enum { KEEL_OK = 0, KEEL_ERROR_ARGUMENT = 1, KEEL_ERROR_ABI = 2,
       KEEL_ERROR_UNAVAILABLE = 3, KEEL_ERROR_INITIALIZATION = 4,
       KEEL_ERROR_STATE = 5, KEEL_ERROR_LOAD = 6, KEEL_ERROR_ENTRY = 7,
       KEEL_ERROR_PERMISSION = 8, KEEL_ERROR_SDK_PREVIEW = 9 };
/* UTF-8, borrowed for the duration of the call; length excludes any terminator. */
typedef struct KeelStringView { const char* data; uint32_t length; } KeelStringView;
typedef KeelStatus (KEEL_CALL *KeelQueryInterfaceFn)(void* context,
    KeelStringView name, uint32_t version, void* out_table, uint32_t out_size);
typedef struct KeelHostV1 {
    uint32_t size;
    uint32_t version;
    void* context;
    KeelQueryInterfaceFn query_interface;
} KeelHostV1;
typedef struct KeelPluginV1 {
    uint32_t size;
    uint32_t version;
    void* instance;
    KeelStatus (KEEL_CALL *activate)(void* instance);
    void (KEEL_CALL *deactivate)(void* instance);
    void (KEEL_CALL *destroy)(void* instance);
} KeelPluginV1;
/* Calls use the host UI thread, except explicitly any-thread interfaces such
   as keel.dispatch post/cancel. deactivate must also undo partial activation
   after activate returns failure. destroy must synchronously stop plugin-owned
   threads and callbacks; arbitrary live DLL unload is not supported. The host
   never frees plugin allocations, and the plugin never frees host allocations.
   Native plugins are trusted code with the host process's OS authority. */
/* Host initializes size/version. On failure, any non-null instance must have a
   valid destroy callback. No exception may cross this boundary. Tables are
   copied by value; pointed-to host context lives through destroy. */
typedef KeelStatus (KEEL_CALL *KeelPluginEntryV1Fn)(const KeelHostV1* host,
    KeelPluginV1* plugin);
/* Exported as KeelPluginSdkPreview by KEEL_PLUGIN_SDK_PREVIEW(). */
typedef uint32_t (KEEL_CALL *KeelPluginSdkPreviewFn)(void);
#pragma pack(pop)
#ifdef __cplusplus
}
#define KEEL_PLUGIN_SDK_PREVIEW() \
    extern "C" __declspec(dllexport) uint32_t KEEL_CALL KeelPluginSdkPreview(void) { return KEEL_SDK_PREVIEW; }
#else
#define KEEL_PLUGIN_SDK_PREVIEW() \
    __declspec(dllexport) uint32_t KEEL_CALL KeelPluginSdkPreview(void) { return KEEL_SDK_PREVIEW; }
#endif
#endif
