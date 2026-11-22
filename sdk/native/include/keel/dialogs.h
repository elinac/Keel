#ifndef KEEL_NATIVE_DIALOGS_H
#define KEEL_NATIVE_DIALOGS_H
#include "ui_model.h"
#ifdef __cplusplus
extern "C" {
#endif
#define KEEL_DIALOGS_INTERFACE_NAME "keel.dialogs"
#define KEEL_DIALOGS_VERSION_1 1u
#define KEEL_DIALOG_NO_BUTTON 0xFFFFFFFFu
#pragma pack(push, 8)
enum { KEEL_DIALOG_BUTTON_STANDARD = 0, KEEL_DIALOG_BUTTON_PRIMARY = 1, KEEL_DIALOG_BUTTON_DANGER = 2 };
typedef struct KeelDialogButton {
    uint32_t size;
    uint32_t kind;
    KeelStringView id;
    KeelStringView text;
} KeelDialogButton;
typedef struct KeelDialogRequest {
    uint32_t size;
    uint32_t width;
    uint32_t height;
    uint32_t default_button;
    uint32_t cancel_button;
    uint32_t button_count;
    KeelStringView title;
    KeelStringView message;
    const KeelDialogButton* buttons;
    const KeelUiModelTree* model;
} KeelDialogRequest;
typedef void (KEEL_CALL *KeelDialogStateChanged)(void* user, uint64_t dialog, const KeelUiState* changes, uint32_t count);
typedef void (KEEL_CALL *KeelDialogClosed)(void* user, uint64_t dialog, KeelStatus status, KeelStringView button,
    const KeelUiState* states, uint32_t count);
typedef struct KeelDialogsV1 {
    uint32_t size, version;
    void* context;
    KeelStatus(KEEL_CALL *show)(void*, const KeelDialogRequest*, KeelDialogStateChanged, KeelDialogClosed,
        void* user, uint64_t* dialog);
    KeelStatus(KEEL_CALL *set_states)(void*, uint64_t dialog, const KeelUiState* states, uint32_t count);
    KeelStatus(KEEL_CALL *close)(void*, uint64_t dialog);
} KeelDialogsV1;
/* A host-drawn modal dialog over the owner window: title, optional message, an
   optional UI-model form and 1-3 footer buttons. UI thread only; show returns
   at once and the owner window stays disabled until the dialog closes. One
   dialog per package session; a second show returns STATE.
   width: DIP, 0 = 480, clamped 360-720. height: form area DIP, 0 = 240 with a
   model and 0 without; clamped to 640. Title 1-128 UTF-8 bytes, message up to
   2048, button ids 1-64 and texts 1-32. default_button answers Enter;
   cancel_button answers Esc and the close button (KEEL_DIALOG_NO_BUTTON: they
   close with status STATE and an empty button id). The model is copied and
   validated like keel.ui.model; text inputs with kind "password" mask their
   text. Model commands are unavailable: use states and the footer buttons.
   state_changed (optional) reports form edits; set_states may update the form
   from it or later. closed runs exactly once with every declared state, status
   OK and the pressed button id, unless the session stops first: then no callback
   runs. All borrowed values are valid only during the callback. Keep userdata
   until closed returns or the session stops. close(dialog) answers like the
   cancel button. */
#pragma pack(pop)
#ifdef __cplusplus
}
#endif
#endif
