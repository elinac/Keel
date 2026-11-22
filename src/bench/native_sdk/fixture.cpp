#include <keel/abi.h>
#include <new>
#ifndef FIXTURE_MODE
#define FIXTURE_MODE 0
#endif
#if FIXTURE_MODE == 4
extern "C" __declspec(dllimport) int KeelNativePrivateDependencyValue();
#endif
// Mode 5 is a plugin that never declared its SDK preview.
#if FIXTURE_MODE == 6
extern "C" __declspec(dllexport) uint32_t KEEL_CALL KeelPluginSdkPreview() { return KEEL_SDK_PREVIEW - 1; }
#elif FIXTURE_MODE != 5
KEEL_PLUGIN_SDK_PREVIEW()
#endif
#if FIXTURE_MODE != 2
namespace {
struct Counters { uint32_t size, version; int32_t* values; };
struct Instance { int32_t* counters; };
KeelStatus KEEL_CALL Activate(void* p) { ++static_cast<Instance*>(p)->counters[0]; return KEEL_OK; }
void KEEL_CALL Deactivate(void* p) { ++static_cast<Instance*>(p)->counters[1]; }
void KEEL_CALL Destroy(void* p) { auto* state = static_cast<Instance*>(p); ++state->counters[2]; delete state; }
}
#endif
#if FIXTURE_MODE == 2
extern "C" __declspec(dllexport) int MissingEntry() { return 0; }
#else
extern "C" __declspec(dllexport) KeelStatus KEEL_CALL KeelPluginEntryV1(const KeelHostV1* host, KeelPluginV1* out) {
#if FIXTURE_MODE == 4
    if (KeelNativePrivateDependencyValue() != 42) return KEEL_ERROR_INITIALIZATION;
#endif
    Counters counters{};
    if (host->query_interface(host->context, {"test.counters", 13}, 1, &counters, sizeof(counters)) != KEEL_OK) return KEEL_ERROR_INITIALIZATION;
    auto* p = new (std::nothrow) Instance{counters.values};
    if (!p) return KEEL_ERROR_INITIALIZATION;
    *out = {sizeof(*out), FIXTURE_MODE == 1 ? 999u : 1u, p, Activate, Deactivate, Destroy};
    return FIXTURE_MODE == 3 ? KEEL_ERROR_INITIALIZATION : KEEL_OK;
}
#endif
