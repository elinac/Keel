#include <keel/abi.h>
#include <windows.h>

KEEL_PLUGIN_SDK_PREVIEW()

extern "C" __declspec(dllexport) __declspec(noinline) void KEEL_CALL KeelCrashClick() {
    *static_cast<volatile int*>(nullptr) = 42;
}

namespace {
int instance = 0;
KeelStatus KEEL_CALL Activate(void*) {
#if CRASH_ON_ACTIVATE
    KeelCrashClick();
#endif
    return KEEL_OK;
}
void KEEL_CALL Finish(void*) {}
}

extern "C" __declspec(dllexport) KeelStatus KEEL_CALL KeelPluginEntryV1(
    const KeelHostV1*, KeelPluginV1* out) {
    *out = {sizeof(*out), KEEL_ABI_VERSION_1, &instance, Activate, Finish, Finish};
    return KEEL_OK;
}
