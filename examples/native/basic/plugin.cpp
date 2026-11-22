#include <keel/sdk.hpp>
#include <new>
namespace {
struct Plugin { keel::sdk::Host host; bool active = false; explicit Plugin(const KeelHostV1& h) : host(h) {} };
KeelStatus KEEL_CALL Activate(void* p) { static_cast<Plugin*>(p)->active = true; return KEEL_OK; }
void KEEL_CALL Deactivate(void* p) { static_cast<Plugin*>(p)->active = false; }
void KEEL_CALL Destroy(void* p) { delete static_cast<Plugin*>(p); }
}
KEEL_PLUGIN_SDK_PREVIEW()
extern "C" __declspec(dllexport) KeelStatus KEEL_CALL KeelPluginEntryV1(const KeelHostV1* host, KeelPluginV1* out) {
    if (!host || !out || host->size < sizeof(*host) || out->size < sizeof(*out) ||
        host->version != KEEL_ABI_VERSION_1 || out->version != KEEL_ABI_VERSION_1) return KEEL_ERROR_ABI;
    auto* instance = new (std::nothrow) Plugin(*host);
    if (!instance) return KEEL_ERROR_INITIALIZATION;
    *out = {sizeof(*out), KEEL_ABI_VERSION_1, instance, Activate, Deactivate, Destroy};
    return KEEL_OK;
}
