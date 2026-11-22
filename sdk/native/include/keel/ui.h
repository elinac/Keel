#ifndef KEEL_NATIVE_UI_H
#define KEEL_NATIVE_UI_H
#include "abi.h"
#ifdef __cplusplus
extern "C" {
#endif
#pragma pack(push, 8)
/* Common UI types. All calls and callbacks use the owner UI thread. */
typedef struct KeelUiState { KeelStringView key; KeelStringView value; } KeelUiState;
typedef void (KEEL_CALL *KeelUiClickFn)(void* user, uint64_t panel, KeelStringView command);
#pragma pack(pop)
#ifdef __cplusplus
}
#endif
#endif
