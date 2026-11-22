#include "../ui/optional_lumatext.h"
extern "C" __declspec(dllimport) int __cdecl KeelLumaFixtureValue();
#ifdef _M_IX86
#pragma comment(linker, "/EXPORT:KeelLumaBindingProbe=_KeelLumaBindingProbe")
#pragma comment(linker, "/EXPORT:KeelLumaBindingTouch=_KeelLumaBindingTouch")
#endif
extern "C" __declspec(dllexport) BOOL __cdecl KeelLumaBindingProbe(int* value) {
    if (!value) return FALSE;
    *value = 0;
    GetDesktopWindow(); // Ensure user32 availability, without creating a window.
    const bool available = keel::ui::LoadOptionalLumaText();
    if (available) *value = KeelLumaFixtureValue();
    return available;
}
extern "C" __declspec(dllexport) int __cdecl KeelLumaBindingTouch() { return KeelLumaFixtureValue(); }
