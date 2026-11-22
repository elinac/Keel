#include <windows.h>
#ifndef KEEL_LUMA_FIXTURE_VALUE
#define KEEL_LUMA_FIXTURE_VALUE 71
#endif
#ifdef _M_IX86
#pragma comment(linker, "/EXPORT:KeelLumaFixtureValue=_KeelLumaFixtureValue")
#endif
extern "C" __declspec(dllexport) int __cdecl KeelLumaFixtureValue() { return KEEL_LUMA_FIXTURE_VALUE; }
