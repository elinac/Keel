#ifndef KEEL_NATIVE_UI_MODEL_H
#define KEEL_NATIVE_UI_MODEL_H
#include "ui.h"
#ifdef __cplusplus
extern "C" {
#endif
#pragma pack(push, 8)
#define KEEL_UI_MODEL_INTERFACE "keel.ui.model"
#define KEEL_UI_MODEL_VERSION 1u
/* General-purpose controls backed by the existing renderer. All borrowed arrays/strings are
   copied synchronously. Optional fields use present=0/1; absent preserves host defaults.
   UTF-8 byte budget 65536; nodes 128/depth8; menus128/depth4; total data rows4096/depth8.
   This C ABI uses the same property semantics as the existing UiTree contract.
   Structure submission uses a temporary in-memory DOM for shared validation, never
   JSON text serialization/parsing. High-frequency set_states remains typed directly. */
typedef struct KeelUiModelString { uint32_t present; KeelStringView value; } KeelUiModelString;
typedef struct KeelUiModelBool { uint32_t present; uint32_t value; } KeelUiModelBool;
typedef struct KeelUiModelInt { uint32_t present; int64_t value; } KeelUiModelInt;
typedef struct KeelUiModelStrings { uint32_t present; const KeelStringView* data; uint32_t count; } KeelUiModelStrings;
enum {
    KEEL_UI_MODEL_STACK = 0,
    KEEL_UI_MODEL_GRID = 1,
    KEEL_UI_MODEL_GROUP = 2,
    KEEL_UI_MODEL_SCROLL_VIEW = 3,
    KEEL_UI_MODEL_TEXT = 4,
    KEEL_UI_MODEL_BUTTON = 5,
    KEEL_UI_MODEL_TEXT_INPUT = 6,
    KEEL_UI_MODEL_CHECKBOX = 7,
    KEEL_UI_MODEL_SELECT = 8,
    KEEL_UI_MODEL_PROGRESS = 9,
    KEEL_UI_MODEL_DIVIDER = 10,
    KEEL_UI_MODEL_TABS = 11,
    KEEL_UI_MODEL_TAB = 12,
    KEEL_UI_MODEL_SWITCH = 14,
    KEEL_UI_MODEL_RADIO = 15,
    KEEL_UI_MODEL_SLIDER = 16,
    KEEL_UI_MODEL_SEGMENTED = 17,
    KEEL_UI_MODEL_BADGE = 18,
    KEEL_UI_MODEL_TAG = 19,
    KEEL_UI_MODEL_INFO_BAR = 20,
    KEEL_UI_MODEL_SPLIT_BUTTON = 21,
    KEEL_UI_MODEL_MENU_BUTTON = 22,
    KEEL_UI_MODEL_EMPTY_STATE = 25,
    KEEL_UI_MODEL_VIRTUAL_LIST = 26,
    KEEL_UI_MODEL_TREE = 27,
    KEEL_UI_MODEL_DATA_TABLE = 28,
    KEEL_UI_MODEL_SPLIT_PANE = 31,
    /* Reserved holes are invalid types; COUNT is the numeric range upper bound. */
    KEEL_UI_MODEL_COUNT = 41
};
typedef struct KeelUiModelMenuItem KeelUiModelMenuItem;
typedef struct KeelUiModelMenus { uint32_t present; const KeelUiModelMenuItem* data; uint32_t count; } KeelUiModelMenus;
struct KeelUiModelMenuItem {
    uint32_t size;
    KeelUiModelString id, text, command, glyph, shortcut;
    KeelUiModelBool enabled, checked, separator;
    KeelUiModelMenus children;
};
typedef struct KeelUiModelRow KeelUiModelRow;
typedef struct KeelUiModelRows { uint32_t present; const KeelUiModelRow* data; uint32_t count; } KeelUiModelRows;
struct KeelUiModelRow {
    uint32_t size;
    KeelStringView id;
    KeelUiModelString text, glyph, command;
    KeelUiModelStrings cells;
    KeelUiModelRows children;
    KeelUiModelBool expanded, enabled;
};
typedef struct KeelUiModelColumn { uint32_t size; KeelStringView id, text; KeelUiModelInt width; } KeelUiModelColumn;
typedef struct KeelUiModelColumns { uint32_t present; const KeelUiModelColumn* data; uint32_t count; } KeelUiModelColumns;
typedef struct KeelUiModelValidation {
    uint32_t size;
    KeelUiModelBool required;
    KeelUiModelInt min_length, max_length;
    KeelStringView message;
} KeelUiModelValidation;
/* Reserved actual UiTree provider shape. Non-null data_source is UNAVAILABLE until
   owner-scoped provider/resolver integration is implemented; no fake static fallback. */
typedef struct KeelUiModelDataSource {
    uint32_t size;
    KeelStringView source;
    KeelUiModelInt page_size;
    KeelUiModelString filter_state, sort_state, status_state, error_state, progress_state;
} KeelUiModelDataSource;
typedef struct KeelUiModelNode KeelUiModelNode;
typedef struct KeelUiModelNodes { uint32_t present; const KeelUiModelNode* data; uint32_t count; } KeelUiModelNodes;
struct KeelUiModelNode {
    uint32_t size, type;
    KeelStringView id;
    KeelUiModelString text;
    KeelUiModelString command;
    KeelUiModelString binding;
    KeelUiModelString state;
    KeelUiModelString orientation;
    KeelUiModelString placeholder;
    KeelUiModelString glyph;
    KeelUiModelString keycap;
    KeelUiModelString detail;
    KeelUiModelString message;
    KeelUiModelString color;
    KeelUiModelString close_command;
    KeelUiModelString enabled_binding;
    KeelUiModelString visible_binding;
    KeelUiModelString role;
    KeelUiModelString alignment;
    KeelUiModelString badge_text;
    KeelUiModelString status;
    KeelUiModelString trailing_glyph;
    KeelUiModelString summary;
    KeelUiModelString filter_text;
    KeelUiModelString filter_command;
    KeelUiModelString sort_command;
    KeelUiModelString modified;
    KeelUiModelString file_type;
    KeelUiModelString file_size;
    KeelUiModelString helper;
    KeelUiModelString count_label;
    KeelUiModelString action_text;
    KeelUiModelString center_text;
    KeelUiModelString right_text;
    KeelUiModelString kind;
    KeelUiModelBool checked;
    KeelUiModelBool enabled;
    KeelUiModelBool visible;
    KeelUiModelBool icon_only;
    KeelUiModelBool bordered;
    KeelUiModelBool selected;
    KeelUiModelBool current;
    KeelUiModelBool separator;
    KeelUiModelBool dot;
    KeelUiModelBool move_intent;
    KeelUiModelBool expanded;
    KeelUiModelBool cut;
    KeelUiModelBool missing;
    KeelUiModelBool ready;
    KeelUiModelInt value;
    KeelUiModelInt columns;
    KeelUiModelInt gap;
    KeelUiModelInt min_height;
    KeelUiModelInt min_width;
    KeelUiModelInt max_width;
    KeelUiModelInt max_height;
    KeelUiModelInt flex;
    KeelUiModelInt stops;
    KeelUiModelInt item_count;
    KeelUiModelInt capacity;
    KeelUiModelInt free_bytes;
    KeelUiModelInt total_bytes;
    KeelUiModelNodes children;
    KeelUiModelStrings options, tag_colors;
    KeelUiModelMenus menu, actions;
    KeelUiModelRows rows;
    KeelUiModelColumns data_columns; /* DataTable columns; integer columns belongs to Grid. */
    const KeelUiModelValidation* validation;
    const KeelUiModelDataSource* data_source;
};
typedef struct KeelUiModelDataOperation { uint32_t size; KeelStringView target, operation; } KeelUiModelDataOperation;
typedef struct KeelUiModelAction {
    uint32_t size;
    KeelStringView id;
    const KeelUiState* updates;
    uint32_t update_count;
    KeelUiModelStrings validate;
    const KeelUiModelDataOperation* data_operation; /* Non-null returns UNAVAILABLE. */
} KeelUiModelAction;
typedef struct KeelUiModelTree {
    uint32_t size;
    const KeelUiModelNode* root;
    const KeelUiState* states;
    uint32_t state_count;
    const KeelUiModelAction* actions;
    uint32_t action_count;
    const KeelStringView* commands; /* Declared native callback IDs, <=128; separate from local actions. */
    uint32_t command_count;
} KeelUiModelTree;
typedef struct KeelUiModelV1 {
    uint32_t size, version;
    void* context;
    KeelStatus (KEEL_CALL *create)(void*, KeelStringView title, const KeelUiModelTree*, uint64_t* panel);
    KeelStatus (KEEL_CALL *update)(void*, uint64_t panel, const KeelUiModelTree*);
    KeelStatus (KEEL_CALL *subscribe_command)(void*, uint64_t panel, KeelStringView command,
        KeelUiClickFn callback, void* user, uint64_t* subscription);
    KeelStatus (KEEL_CALL *set_states)(void*, uint64_t panel, const KeelUiState*, uint32_t count);
    /* needed excludes terminator. Null buffer/capacity 0 queries size. No partial copy. */
    KeelStatus (KEEL_CALL *get_state)(void*, uint64_t panel, KeelStringView key, char* buffer,
        uint32_t capacity, uint32_t* needed);
    KeelStatus (KEEL_CALL *unsubscribe)(void*, uint64_t subscription);
    KeelStatus (KEEL_CALL *close)(void*, uint64_t panel);
    /* Callback user pointers belong to the plugin; unsubscribe/close invalidate them synchronously.
       Panel/subscription IDs are never reused. No exception may cross this ABI.
       Updates validate atomically, retain existing state keys and registrations by command ID.
       callback's string argument is command ID (including menu/close/filter/sort/row),
       not node ID. Local actions mutate state and never invoke native callbacks.
       context.* bindings are UNAVAILABLE until an owner resolver is connected. */
} KeelUiModelV1;
#pragma pack(pop)
#ifdef __cplusplus
}
#endif
#endif
