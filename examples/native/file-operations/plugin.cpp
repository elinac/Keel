#include <keel/sdk.hpp>
#include <keel/model_builder.hpp>
#include <keel/fileops.h>
#include <new>
#include <string>
#include <vector>

namespace {
using keel::sdk::View;
const char* StateName(uint32_t state) {
    switch (state) {
    case KEEL_FILEOPS_PREPARING: return "preparing";
    case KEEL_FILEOPS_WAITING_CONFIRMATION: return "waiting";
    case KEEL_FILEOPS_QUEUED: return "queued";
    case KEEL_FILEOPS_RUNNING: return "running";
    case KEEL_FILEOPS_CANCELLING: return "cancelling";
    case KEEL_FILEOPS_COMPLETED: return "completed";
    case KEEL_FILEOPS_PARTIAL: return "partial";
    case KEEL_FILEOPS_CANCELLED: return "cancelled";
    case KEEL_FILEOPS_FAILED: return "failed";
    default: return "unknown";
    }
}
struct Plugin {
    keel::sdk::Host host;
    KeelUiModelV1 ui{};
    KeelFileOpsV1 fileops{};
    uint64_t panel = 0;
    uint64_t subscriptions[5]{};
    KeelFileOperationRequestId request = 0;
    bool active = false;
    std::string status = "idle", task = "0", progress = "Select files in the Keel window, then choose an operation.";
    explicit Plugin(const KeelHostV1& value) : host(value) {}

    KeelStatus Render(bool create) {
        using keel::sdk::ModelNode;
        using N = KeelUiModelNode;
        std::vector<ModelNode> content;
        content.push_back(ModelNode(KEEL_UI_MODEL_TEXT, "description").String(&N::text, "Keel owns confirmation and file execution. This DLL chooses actions and displays its own request status."));
        content.push_back(ModelNode(KEEL_UI_MODEL_BUTTON, "copy-selection").String(&N::text, "Copy selection to other pane").String(&N::command, "copy-selection").Bool(&N::enabled, !(request != 0)));
        content.push_back(ModelNode(KEEL_UI_MODEL_BUTTON, "move-selection").String(&N::text, "Move selection to other pane").String(&N::command, "move-selection").Bool(&N::enabled, !(request != 0)));
        content.push_back(ModelNode(KEEL_UI_MODEL_BUTTON, "recycle-selection").String(&N::text, "Move selection to Recycle Bin").String(&N::command, "recycle-selection").Bool(&N::enabled, !(request != 0)));
        content.push_back(ModelNode(KEEL_UI_MODEL_BUTTON, "refresh-status").String(&N::text, "Refresh own request status").String(&N::command, "refresh-status").Bool(&N::enabled, !(request == 0)));
        content.push_back(ModelNode(KEEL_UI_MODEL_BUTTON, "cancel-request").String(&N::text, "Cancel own request").String(&N::command, "cancel-request").Bool(&N::enabled, !(request == 0)));
        content.push_back(ModelNode(KEEL_UI_MODEL_TEXT, "status-label").String(&N::binding, "state.status"));
        content.push_back(ModelNode(KEEL_UI_MODEL_TEXT, "task-label").String(&N::binding, "state.task"));
        content.push_back(ModelNode(KEEL_UI_MODEL_TEXT, "progress-label").String(&N::binding, "state.progress"));
        keel::sdk::ModelTree tree(ModelNode(KEEL_UI_MODEL_SCROLL_VIEW, "fileops-root").Children({ModelNode(KEEL_UI_MODEL_STACK, "fileops-content").Int(&N::gap, 12).Children(std::move(content))}));
        tree.Command("copy-selection");
        tree.Command("move-selection");
        tree.Command("recycle-selection");
        tree.Command("refresh-status");
        tree.Command("cancel-request");
        KeelUiState states[] = {{View("status"), View(status)}, {View("task"), View(task)}, {View("progress"), View(progress)}};
        for (const auto& state : states) tree.State(std::string(state.key.data, state.key.length), std::string(state.value.data, state.value.length));
        const auto result = create ? ui.create(ui.context, View("Native file operations"), &tree.Build(), &panel)
                                   : ui.update(ui.context, panel, &tree.Build());
        if (result != KEEL_OK || create) return result;
        return ui.set_states(ui.context, panel, states, 3);
    }
    void Submit(uint32_t operation) {
        if (request) return;
        const auto result = fileops.submit(fileops.context, operation, &request);
        status = result == KEEL_OK ? "preparing" : "rejected";
        task = "0";
        progress = result == KEEL_OK ? "Accepted for host preparation; no file completion is implied."
                                    : "Check selection, permissions and operation availability.";
        Render(false);
    }
    void Refresh() {
        if (!request) return;
        KeelFileOperation snapshot{}; snapshot.size = sizeof(snapshot);
        const auto result = fileops.get(fileops.context, request, &snapshot);
        if (result != KEEL_OK) { status = "unavailable"; progress = "Host no longer has this request."; request = 0; }
        else {
            status = StateName(snapshot.state);
            task = std::to_string(snapshot.task_id);
            progress = std::to_string(snapshot.completed_items) + " / " + std::to_string(snapshot.total_items) + " items";
            if (snapshot.terminal) request = 0;
        }
        Render(false);
    }
    static void KEEL_CALL Click(void* user, uint64_t owner_panel, KeelStringView id) noexcept {
        auto* self = static_cast<Plugin*>(user);
        if (!self->active || owner_panel != self->panel) return;
        try {
            const std::string name(id.data, id.length);
            if (name == "copy-selection") self->Submit(KEEL_FILEOPS_COPY_SELECTION_TO_OTHER_PANE);
            else if (name == "move-selection") self->Submit(KEEL_FILEOPS_MOVE_SELECTION_TO_OTHER_PANE);
            else if (name == "recycle-selection") self->Submit(KEEL_FILEOPS_DELETE_SELECTION_TO_RECYCLE_BIN);
            else if (name == "refresh-status") self->Refresh();
            else if (name == "cancel-request" && self->request) {
                const auto result = self->fileops.cancel(self->fileops.context, self->request);
                self->progress = result == KEEL_OK ? "Cancellation requested; refresh for the terminal result."
                                                   : "Request already ended or cancellation is unavailable.";
                self->Render(false);
            }
        } catch (...) {
            const KeelUiState failure{View("status"), View("error")};
            self->ui.set_states(self->ui.context, self->panel, &failure, 1);
        }
    }
    KeelStatus Start() {
        auto result = host.Query(KEEL_UI_MODEL_INTERFACE, KEEL_UI_MODEL_VERSION, ui);
        if (result != KEEL_OK) return result;
        result = host.Query(KEEL_FILEOPS_INTERFACE_NAME, KEEL_FILEOPS_VERSION_1, fileops);
        if (result != KEEL_OK) return result;
        active = true;
        result = Render(true);
        if (result != KEEL_OK) return result;
        const char* ids[] = {"copy-selection", "move-selection", "recycle-selection", "refresh-status", "cancel-request"};
        for (size_t index = 0; index < 5; ++index) {
            result = ui.subscribe_command(ui.context, panel, View(ids[index]), Click, this, &subscriptions[index]);
            if (result != KEEL_OK) return result;
        }
        return KEEL_OK;
    }
    void Stop() noexcept {
        active = false;
        if (request) { fileops.cancel(fileops.context, request); request = 0; }
        for (auto& subscription : subscriptions) if (subscription) { ui.unsubscribe(ui.context, subscription); subscription = 0; }
        if (panel) { ui.close(ui.context, panel); panel = 0; }
    }
};
KeelStatus KEEL_CALL Activate(void* value) noexcept { try { return static_cast<Plugin*>(value)->Start(); } catch (...) { return KEEL_ERROR_INITIALIZATION; } }
void KEEL_CALL Deactivate(void* value) noexcept { static_cast<Plugin*>(value)->Stop(); }
void KEEL_CALL Destroy(void* value) noexcept { auto* plugin = static_cast<Plugin*>(value); plugin->Stop(); delete plugin; }
}
KEEL_PLUGIN_SDK_PREVIEW()
extern "C" __declspec(dllexport) KeelStatus KEEL_CALL KeelPluginEntryV1(const KeelHostV1* host, KeelPluginV1* out) noexcept {
    if (!host || !out || host->size < sizeof(*host) || out->size < sizeof(*out) ||
        host->version != KEEL_ABI_VERSION_1 || out->version != KEEL_ABI_VERSION_1) return KEEL_ERROR_ABI;
    try {
        auto* plugin = new Plugin(*host);
        *out = {sizeof(*out), KEEL_ABI_VERSION_1, plugin, Activate, Deactivate, Destroy};
        return KEEL_OK;
    } catch (...) { return KEEL_ERROR_INITIALIZATION; }
}
