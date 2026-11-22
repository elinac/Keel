#pragma once
#include "../../app/extensions/native/ui_model.h"
#include <array>
#include <cstring>
namespace native_ui_fixture {
// Independent frozen v1 expectations: never derive these from the private UiNodeType order.
inline constexpr const char *kExpectedTypeNames[] = {"stack", "grid", "group", "scrollView", "text", "button", "textInput", "checkbox", "select", "progress", "divider", "tabs", "tab", "", "switch", "radio", "slider", "segmented", "badge", "tag", "infoBar", "splitButton", "menuButton", "", "", "emptyState", "virtualList", "tree", "dataTable", "", "", "splitPane", "", "", "", "", "", "", "", "", ""};
static_assert(sizeof(kExpectedTypeNames) / sizeof(kExpectedTypeNames[0]) == KEEL_UI_MODEL_COUNT);
inline constexpr std::array<uint32_t, 27> kSupportedTypes{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 14, 15, 16, 17, 18, 19, 20, 21, 22, 25, 26, 27, 28, 31};
inline constexpr std::array<uint32_t, 14> kRemovedTypes{13, 23, 24, 29, 30, 32, 33, 34, 35, 36, 37, 38, 39, 40};
inline uint32_t NextType(uint32_t type) {
    for (size_t i = 0; i < kSupportedTypes.size(); ++i)
        if (kSupportedTypes[i] == type) return kSupportedTypes[(i + 1) % kSupportedTypes.size()];
    return kSupportedTypes.front();
}
inline KeelStringView S(const char *text) { return {text, static_cast<uint32_t>(std::strlen(text))}; }
inline KeelUiModelString T(const char *text) { return {1, S(text)}; }
inline KeelUiModelNode Node(uint32_t type, const char *id) {
    KeelUiModelNode node{};
    node.size = sizeof(node);
    node.type = type;
    node.id = S(id);
    return node;
}
// Owned borrowed-data fixture shared by model and actual renderer tests.
struct Model {
    KeelUiModelNode root{}, wrapper{};
    std::array<KeelUiModelNode, 2> children{};
    std::array<KeelStringView, 3> options{S("First"), S("Second"), S("Third")};
    std::array<KeelStringView, 6> commands{S("run"), S("menu"), S("close"), S("filter"), S("sort"), S("row")};
    std::array<KeelUiState, 5> states{{{S("text"), S("Native input")},
                                        {S("flag"), S("true")},
                                        {S("index"), S("0")},
                                        {S("ratio"), S("50")},
                                        {S("row"), S("first")}}};
    KeelUiModelMenuItem menu{};
    std::array<KeelUiModelRow, 2> rows{};
    std::array<KeelStringView, 2> cells{S("First native row"), S("Second native row")};
    KeelUiModelColumn column{};
    KeelUiModelTree tree{};
    explicit Model(uint32_t type) {
        root = Node(type, "sample");
        children = {Node(KEEL_UI_MODEL_TEXT, "left"), Node(KEEL_UI_MODEL_TEXT, "right")};
        children[0].text = T("Existing Keel controls, created from C++");
        children[1].text = T("Second pane content");
        const bool container = type == KEEL_UI_MODEL_STACK || type == KEEL_UI_MODEL_GRID ||
                               type == KEEL_UI_MODEL_GROUP || type == KEEL_UI_MODEL_SCROLL_VIEW ||
                               type == KEEL_UI_MODEL_TABS || type == KEEL_UI_MODEL_TAB ||
                               type == KEEL_UI_MODEL_SPLIT_PANE;
        if ((!container && type != KEEL_UI_MODEL_DIVIDER) || type == KEEL_UI_MODEL_GROUP ||
            type == KEEL_UI_MODEL_TAB)
            root.text = T("Native model sample");
        if (container)
            root.children = {1, children.data(), 1};
        if (type == KEEL_UI_MODEL_GRID)
            root.columns = {1, 2};
        if (type == KEEL_UI_MODEL_BUTTON || type == KEEL_UI_MODEL_SPLIT_BUTTON)
            root.command = T("run");
        if (type == KEEL_UI_MODEL_BUTTON)
            root.kind = T("primary");
        if (type == KEEL_UI_MODEL_TEXT_INPUT) {
            root.state = T("text");
            root.placeholder = T("Type a value");
        }
        if (type == KEEL_UI_MODEL_CHECKBOX || type == KEEL_UI_MODEL_SWITCH || type == KEEL_UI_MODEL_RADIO)
            root.state = T("flag");
        if (type == KEEL_UI_MODEL_SELECT || type == KEEL_UI_MODEL_SEGMENTED) {
            root.options = {1, options.data(), 3};
            root.state = T("index");
        }
        if (type == KEEL_UI_MODEL_SLIDER) {
            root.state = T("index");
            root.stops = {1, 4};
        }
        if (type == KEEL_UI_MODEL_PROGRESS) {
            root.value = {1, 75};
            root.kind = T("bar");
        }
        if (type == KEEL_UI_MODEL_BADGE) {
            root.kind = T("success");
            root.dot = {1, 1};
        }
        if (type == KEEL_UI_MODEL_TAG)
            root.color = T("#4488CC");
        if (type == KEEL_UI_MODEL_INFO_BAR || type == KEEL_UI_MODEL_EMPTY_STATE)
            root.message = T("Native typed model uses the existing Fluent painter.");
        if (type == KEEL_UI_MODEL_INFO_BAR) {
            root.close_command = T("close");
            root.kind = T("informational");
        }
        menu.size = sizeof(menu);
        menu.id = T("entry");
        menu.text = T("Native menu callback");
        menu.command = T("menu");
        if (type == KEEL_UI_MODEL_MENU_BUTTON || type == KEEL_UI_MODEL_SPLIT_BUTTON)
            root.menu = {1, &menu, 1};
        if (type == KEEL_UI_MODEL_TABS) {
            children[0] = Node(KEEL_UI_MODEL_TAB, "tab");
            children[0].text = T("Native tab");
            children[0].close_command = T("close");
            children[0].children = {1, &children[1], 1};
            root.state = T("index");
        }
        if (type == KEEL_UI_MODEL_SPLIT_PANE) {
            root.children.count = 2;
            root.state = T("ratio");
        }






        for (size_t i = 0; i < rows.size(); ++i) {
            rows[i].size = sizeof(rows[i]);
            rows[i].id = S(i ? "second" : "first");
            rows[i].text = {1, cells[i]};
            rows[i].command = T("row");
        }
        column.size = sizeof(column);
        column.id = S("name");
        column.text = S("Name");
        column.width = {1, 300};
        if (type == KEEL_UI_MODEL_VIRTUAL_LIST || type == KEEL_UI_MODEL_TREE || type == KEEL_UI_MODEL_DATA_TABLE) {
            root.rows = {1, rows.data(), 2};
            root.state = T("row");
        }
        if (type == KEEL_UI_MODEL_DATA_TABLE) {
            root.data_columns = {1, &column, 1};
            for (size_t i = 0; i < rows.size(); ++i)
                rows[i].cells = {1, &cells[i], 1};
        }
        tree.size = sizeof(tree);
        tree.root = &root;
        tree.states = states.data();
        tree.state_count = static_cast<uint32_t>(states.size());
        tree.commands = commands.data();
        tree.command_count = static_cast<uint32_t>(commands.size());
        if (type == KEEL_UI_MODEL_TAB) {
            wrapper = Node(KEEL_UI_MODEL_TABS, "tabs");
            wrapper.children = {1, &root, 1};
            tree.root = &wrapper;
        }
    }
    Model(const Model &) = delete;
    Model &operator=(const Model &) = delete;
};
} // namespace native_ui_fixture
