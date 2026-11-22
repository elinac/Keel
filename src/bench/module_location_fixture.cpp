#include "../common/module_location.h"
#ifdef _M_IX86
#pragma comment(linker, "/EXPORT:KeelModuleDirectory=_KeelModuleDirectory@8")
#endif
extern "C" __declspec(dllexport) DWORD WINAPI KeelModuleDirectory(wchar_t* directory, DWORD capacity) {
    const auto address = +[] {};
    return keel::module_location::DirectoryFromAddress(reinterpret_cast<const void*>(address), directory, capacity);
}
