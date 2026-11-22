#include <keel/context.h>
#include <keel/directories.h>
#include <keel/ui_data.h>
#include <algorithm>
#include <cstring>
#include <deque>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <vector>

extern "C" KeelStatus KEEL_CALL KeelPluginEntryV1(const KeelHostV1*, KeelPluginV1*) noexcept;
namespace {
constexpr uint32_t kEnd = (std::numeric_limits<uint32_t>::max)();
KeelStringView View(std::string_view value) { return {value.data(), static_cast<uint32_t>(value.size())}; }
std::string Copy(KeelStringView value) { return value.length ? std::string(value.data, value.length) : std::string(); }
struct Pending {
    uint32_t kind = 0, offset = 0, limit = 0;
    uint64_t directory = 0, snapshot = 0, entry = 0;
    std::string path;
    KeelDirectoryCompletionFn callback = nullptr;
    void* user = nullptr;
    bool fail = false;
};
struct Directory { std::string path; uint64_t snapshot = 0; uint32_t count = 0; };
struct Watch { uint64_t directory; KeelDirectoryChangeFn callback; void* user; };
struct Row { std::string id, name; };
struct Host {
    std::map<std::string, std::string> states;
    std::map<std::string, std::pair<KeelUiClickFn, void*>> commands;
    std::map<uint64_t, Pending> pending;
    std::map<uint64_t, Directory> directories;
    std::map<uint64_t, Watch> watches;
    std::deque<std::function<void()>> events;
    std::vector<Row> displayed;
    std::set<std::string> nodes;
    KeelUiDataRequestFn requested = nullptr;
    KeelUiDataCancelFn canceled = nullptr;
    void* provider_user = nullptr;
    KeelContextChangeFn context_callback = nullptr;
    void* context_user = nullptr;
    uint64_t serial = 10, directory_serial = 100, snapshot_serial = 1000, watch_serial = 10000;
    uint64_t ui_serial = 20000, ui_request = 0;
    uint64_t selection_revision = 1, navigation_revision = 1;
    std::string context_path = "C:\\A", context_selection = "initial.txt", revision, cursor;
    uint64_t context_selection_count = 1;
    uint32_t refreshes = 0, list_calls = 0, entry_calls = 0, canceled_calls = 0, callbacks = 0, peak_pending = 0, publish_errors = 0, reentered = 0;
    uint64_t last_entry_directory = 0, last_entry_snapshot = 0, last_entry = 0;
    bool in_provider = false, is_next = false, registered = false, bound = false, panel_closed = false, fail_next_refresh = false, fail_next_list = false;
    bool empty_table = false;
    uint32_t page_size = 0, column_width = 0;
    static Host& Self(void* context) { return *static_cast<Host*>(context); }
    static KeelStatus KEEL_CALL Query(void* context, KeelStringView name, uint32_t version, void* out, uint32_t size) {
        if (version != 1) return KEEL_ERROR_ABI;
        const auto key = Copy(name);
        if (key == KEEL_UI_MODEL_INTERFACE && size == sizeof(KeelUiModelV1)) {
            const KeelUiModelV1 table{sizeof(table), 1, context, Create, nullptr, SubscribeCommand, SetStates, GetState, UnsubscribeClick, ClosePanel};
            std::memcpy(out, &table, sizeof(table)); return KEEL_OK;
        }
        if (key == KEEL_UI_DATA_INTERFACE && size == sizeof(KeelUiDataV1)) {
            const KeelUiDataV1 table{sizeof(table), 1, context, Register, Unregister, Bind, Unbind, DataRequest, Publish};
            std::memcpy(out, &table, sizeof(table)); return KEEL_OK;
        }
        if (key == KEEL_DIRECTORIES_INTERFACE_NAME && size == sizeof(KeelDirectoriesV1)) {
            const KeelDirectoriesV1 table{sizeof(table), 1, context, Open, Refresh, List, OpenEntry, WatchDirectory, Unwatch, CloseDirectory, Cancel};
            std::memcpy(out, &table, sizeof(table)); return KEEL_OK;
        }
        if (key == KEEL_CONTEXT_INTERFACE_NAME && size == sizeof(KeelContextV1)) {
            const KeelContextV1 table{sizeof(table), 1, context, ContextGet, ContextSubscribe, ContextUnsubscribe};
            std::memcpy(out, &table, sizeof(table)); return KEEL_OK;
        }
        return KEEL_ERROR_UNAVAILABLE;
    }
    void Inspect(const KeelUiModelNode& node) {
        nodes.insert(Copy(node.id));
        if (node.type == KEEL_UI_MODEL_DATA_TABLE) {
            empty_table = node.rows.present && node.rows.count == 0;
            for (uint32_t i = 0; i < node.data_columns.count; ++i) column_width += static_cast<uint32_t>(node.data_columns.data[i].width.value);
        }
        for (uint32_t i = 0; i < node.children.count; ++i) Inspect(node.children.data[i]);
    }
    static KeelStatus KEEL_CALL Create(void* context, KeelStringView, const KeelUiModelTree* tree, uint64_t* panel) {
        auto& self = Self(context); self.Inspect(*tree->root);
        for (uint32_t i = 0; i < tree->state_count; ++i) self.states[Copy(tree->states[i].key)] = Copy(tree->states[i].value);
        *panel = 1; return KEEL_OK;
    }
    static KeelStatus KEEL_CALL SetStates(void* context, uint64_t, const KeelUiState* states, uint32_t count) {
        auto& self = Self(context);
        for (uint32_t i = 0; i < count; ++i) self.states[Copy(states[i].key)] = Copy(states[i].value);
        return KEEL_OK;
    }
    static KeelStatus KEEL_CALL GetState(void* context, uint64_t, KeelStringView key, char* buffer, uint32_t capacity, uint32_t* needed) {
        auto& self = Self(context); const auto found = self.states.find(Copy(key)); if (found == self.states.end()) return KEEL_ERROR_ARGUMENT;
        *needed = static_cast<uint32_t>(found->second.size());
        if (!buffer && !capacity) return KEEL_OK;
        if (capacity <= found->second.size()) return KEEL_ERROR_ARGUMENT;
        std::memcpy(buffer, found->second.data(), found->second.size()); buffer[found->second.size()] = 0; return KEEL_OK;
    }
    static KeelStatus KEEL_CALL SubscribeCommand(void* context, uint64_t, KeelStringView id, KeelUiClickFn callback, void* user, uint64_t* subscription) {
        auto& self = Self(context); self.commands[Copy(id)] = {callback, user}; *subscription = self.commands.size(); return KEEL_OK;
    }
    static KeelStatus KEEL_CALL UnsubscribeClick(void*, uint64_t) { return KEEL_OK; }
    static KeelStatus KEEL_CALL ClosePanel(void* context, uint64_t) { Self(context).panel_closed = true; return KEEL_OK; }
    static KeelStatus KEEL_CALL Register(void* context, KeelUiDataRequestFn requested, KeelUiDataCancelFn canceled, void* user, uint64_t* provider) {
        auto& self = Self(context); self.requested = requested; self.canceled = canceled; self.provider_user = user; self.registered = true; *provider = 1; return KEEL_OK;
    }
    static KeelStatus KEEL_CALL Unregister(void* context, uint64_t) { auto& self = Self(context); DataRequest(context, 1, View("items"), KEEL_UI_DATA_CANCEL); self.registered = false; return KEEL_OK; }
    static KeelStatus KEEL_CALL Bind(void* context, uint64_t, KeelStringView, uint64_t, const KeelUiDataBinding* binding) {
        auto& self = Self(context); self.bound = true; self.page_size = binding->page_size; return KEEL_OK;
    }
    static KeelStatus KEEL_CALL Unbind(void* context, uint64_t, KeelStringView) { auto& self = Self(context); DataRequest(context, 1, View("items"), KEEL_UI_DATA_CANCEL); self.bound = false; self.displayed.clear(); return KEEL_OK; }
    static KeelStatus KEEL_CALL DataRequest(void* context, uint64_t, KeelStringView, uint32_t operation) {
        auto& self = Self(context);
        if (self.in_provider) { ++self.reentered; return KEEL_ERROR_STATE; }
        if (operation == KEEL_UI_DATA_NEXT_PAGE && self.cursor.empty()) return KEEL_ERROR_STATE;
        const auto old = self.ui_request; self.ui_request = 0;
        if (old) { self.in_provider = true; self.canceled(self.provider_user, old); self.in_provider = false; }
        if (operation == KEEL_UI_DATA_CANCEL) return KEEL_OK;
        self.ui_request = ++self.ui_serial; self.is_next = operation == KEEL_UI_DATA_NEXT_PAGE;
        const std::string cursor = self.is_next ? self.cursor : "";
        const KeelUiDataRequest request{sizeof(request), 256, self.ui_request, 1, 1, View("items"), View(""), View("nameAsc"), View(cursor)};
        self.in_provider = true; self.requested(self.provider_user, &request); self.in_provider = false; return KEEL_OK;
    }
    static KeelStatus KEEL_CALL Publish(void* context, uint64_t request, const KeelUiDataPage* page) {
        auto& self = Self(context);
        if (!self.registered || request != self.ui_request) return KEEL_ERROR_STATE;
        if (page->row_count > 256 || (page->status == KEEL_UI_DATA_READY && page->revision.length == 0)) { ++self.publish_errors; return KEEL_ERROR_ARGUMENT; }
        self.states["status"] = page->status == KEEL_UI_DATA_LOADING ? "loading" : page->status == KEEL_UI_DATA_READY ? "ready" : "error";
        self.states["error"] = Copy(page->error);
        if (page->status == KEEL_UI_DATA_READY) {
            if (self.is_next && self.revision != Copy(page->revision)) { ++self.publish_errors; return KEEL_ERROR_STATE; }
            if (!self.is_next) self.displayed.clear();
            for (uint32_t i = 0; i < page->row_count; ++i) self.displayed.push_back({Copy(page->rows[i].id), Copy(page->rows[i].text.value)});
            if (self.displayed.size() > 4096) { ++self.publish_errors; return KEEL_ERROR_ARGUMENT; }
            self.revision = Copy(page->revision); self.cursor = Copy(page->next_cursor);
        }
        return KEEL_OK;
    }
    KeelStatus Add(Pending request, KeelDirectoryRequestId* id) {
        *id = ++serial; pending.emplace(*id, std::move(request)); peak_pending = (std::max)(peak_pending, static_cast<uint32_t>(pending.size()));
        const auto request_id = *id; events.push_back([this, request_id] { Deliver(request_id); }); return KEEL_OK;
    }
    static KeelStatus KEEL_CALL Open(void* context, KeelStringView path, KeelDirectoryCompletionFn callback, void* user, KeelDirectoryRequestId* id) {
        Pending request{}; request.kind = KEEL_DIRECTORY_OPEN; request.path = Copy(path); request.callback = callback; request.user = user;
        return Self(context).Add(std::move(request), id);
    }
    static KeelStatus KEEL_CALL Refresh(void* context, uint64_t directory, KeelDirectoryCompletionFn callback, void* user, KeelDirectoryRequestId* id) {
        auto& self = Self(context); if (!self.directories.contains(directory)) return KEEL_ERROR_STATE;
        ++self.refreshes; Pending request{}; request.kind = KEEL_DIRECTORY_REFRESH; request.directory = directory; request.callback = callback; request.user = user;
        request.fail = self.fail_next_refresh; self.fail_next_refresh = false; return self.Add(std::move(request), id);
    }
    static KeelStatus KEEL_CALL List(void* context, uint64_t directory, uint64_t snapshot, uint32_t offset, uint32_t limit, KeelDirectoryCompletionFn callback, void* user, KeelDirectoryRequestId* id) {
        auto& self = Self(context); if (!self.directories.contains(directory) || limit == 0 || limit > 256) return KEEL_ERROR_ARGUMENT;
        ++self.list_calls; Pending request{}; request.kind = KEEL_DIRECTORY_LIST; request.directory = directory; request.snapshot = snapshot; request.offset = offset; request.limit = limit; request.callback = callback; request.user = user;
        request.fail = self.fail_next_list; self.fail_next_list = false; return self.Add(std::move(request), id);
    }
    static KeelStatus KEEL_CALL OpenEntry(void* context, uint64_t directory, uint64_t snapshot, uint64_t entry, KeelDirectoryCompletionFn callback, void* user, KeelDirectoryRequestId* id) {
        auto& self = Self(context); ++self.entry_calls; self.last_entry_directory = directory; self.last_entry_snapshot = snapshot; self.last_entry = entry;
        Pending request{}; request.kind = KEEL_DIRECTORY_OPEN_ENTRY; request.directory = directory; request.snapshot = snapshot; request.entry = entry; request.callback = callback; request.user = user;
        return self.Add(std::move(request), id);
    }
    static KeelStatus KEEL_CALL WatchDirectory(void* context, uint64_t directory, KeelDirectoryChangeFn callback, void* user, KeelDirectoryWatchId* watch) {
        auto& self = Self(context); *watch = ++self.watch_serial; self.watches.emplace(*watch, Watch{directory, callback, user});
        const auto id = *watch; self.events.push_back([&self, id] { self.Change(id, KEEL_DIRECTORY_WATCH_READY); }); return KEEL_OK;
    }
    static KeelStatus KEEL_CALL Unwatch(void* context, uint64_t watch) { Self(context).watches.erase(watch); return KEEL_OK; }
    static KeelStatus KEEL_CALL Cancel(void* context, uint64_t request) { auto& self = Self(context); ++self.canceled_calls; self.pending.erase(request); return KEEL_OK; }
    static KeelStatus KEEL_CALL CloseDirectory(void* context, uint64_t directory) {
        auto& self = Self(context); self.directories.erase(directory);
        std::erase_if(self.pending, [&](const auto& value) { return value.second.directory == directory; });
        std::erase_if(self.watches, [&](const auto& value) { return value.second.directory == directory; }); return KEEL_OK;
    }
    void Context(KeelContextChangeFn callback, void* user, uint32_t changes) {
        const KeelContextSnapshot value{sizeof(value), changes, navigation_revision + selection_revision, navigation_revision, selection_revision, View(context_path), View(context_selection), View("details"), context_selection_count, 0, 0};
        ++callbacks; callback(user, &value);
    }
    static KeelStatus KEEL_CALL ContextGet(void* context, KeelContextChangeFn callback, void* user) { auto& self = Self(context); self.Context(callback, user, KEEL_CONTEXT_INITIAL); return KEEL_OK; }
    static KeelStatus KEEL_CALL ContextSubscribe(void* context, KeelContextChangeFn callback, void* user, KeelContextSubscriptionId* id) {
        auto& self = Self(context); self.context_callback = callback; self.context_user = user; *id = 1;
        self.events.push_back([&self] { if (self.context_callback) self.Context(self.context_callback, self.context_user, KEEL_CONTEXT_INITIAL); }); return KEEL_OK;
    }
    static KeelStatus KEEL_CALL ContextUnsubscribe(void* context, uint64_t) { Self(context).context_callback = nullptr; Self(context).context_user = nullptr; return KEEL_OK; }
    void Deliver(uint64_t request_id) {
        const auto found = pending.find(request_id); if (found == pending.end()) return;
        const Pending request = found->second; pending.erase(found);
        KeelDirectoryReply reply{}; reply.size = sizeof(reply); reply.operation = request.kind; reply.request_id = request_id; reply.directory_id = request.directory;
        reply.status = KEEL_OK; reply.next_offset = kEnd;
        std::string path, error; std::vector<std::string> names; std::vector<KeelDirectoryRow> rows;
        if (request.kind == KEEL_DIRECTORY_OPEN) {
            if (request.path == "C:\\missing") { reply.status = KEEL_ERROR_STATE; error = "fixture missing"; }
            else {
                reply.directory_id = ++directory_serial;
                const uint32_t count = request.path == "C:\\empty" ? 0 : request.path == "C:\\B" ? 3 : request.path == "C:\\large" ? 5000 : 600;
                directories.emplace(reply.directory_id, Directory{request.path, ++snapshot_serial, count});
            }
        }
        if (reply.status == KEEL_OK) {
            const auto directory = directories.find(reply.directory_id);
            if (directory == directories.end()) { reply.status = KEEL_ERROR_STATE; error = "closed directory"; }
            else {
                auto& value = directory->second; path = value.path;
                if (request.kind == KEEL_DIRECTORY_REFRESH) {
                    if (request.fail) { reply.status = KEEL_ERROR_STATE; error = "fixture refresh failure"; }
                    else value.snapshot = ++snapshot_serial;
                }
                reply.snapshot_id = value.snapshot; reply.total = value.count;
                if (request.kind == KEEL_DIRECTORY_LIST && request.fail) { reply.status = KEEL_ERROR_STATE; error = "fixture list failure"; }
                if ((request.kind == KEEL_DIRECTORY_LIST || request.kind == KEEL_DIRECTORY_OPEN_ENTRY) && request.snapshot != value.snapshot) { reply.status = KEEL_ERROR_STATE; error = "stale snapshot"; }
                if (reply.status == KEEL_OK && request.kind == KEEL_DIRECTORY_LIST) {
                    const auto end = (std::min)(request.offset + request.limit, value.count);
                    for (uint32_t i = request.offset; i < end; ++i) names.push_back("entry-" + std::to_string(i + 1) + ".txt");
                    for (uint32_t i = 0; i < names.size(); ++i) rows.push_back({value.snapshot * 100000 + request.offset + i + 1, View(names[i]), 1024 + request.offset + i, 0, 0, request.offset + i == 0 ? KEEL_DIRECTORY_ENTRY_FOLDER : 0u});
                    reply.rows = rows.data(); reply.count = static_cast<uint32_t>(rows.size()); reply.next_offset = end < value.count ? end : kEnd;
                }
                if (request.kind == KEEL_DIRECTORY_OPEN_ENTRY && (request.entry <= value.snapshot * 100000 || request.entry > value.snapshot * 100000 + value.count)) { reply.status = KEEL_ERROR_STATE; error = "stale entry"; }
            }
        }
        reply.path = View(path); reply.error = View(error); ++callbacks; request.callback(request.user, &reply);
    }
    void Change(uint64_t id, uint32_t kind, uint32_t overflow = 0) {
        const auto found = watches.find(id); if (found == watches.end()) return;
        const auto watch = found->second; const KeelDirectoryChange change{sizeof(change), kind, id, watch.directory, 1, KEEL_OK, overflow, View("")};
        ++callbacks; watch.callback(watch.user, &change);
    }
    void Pump() { unsigned budget = 10000; while (!events.empty() && budget--) { auto event = std::move(events.front()); events.pop_front(); event(); } }
    void Click(std::string_view command) { const auto found = commands.find(std::string(command)); if (found != commands.end()) found->second.first(found->second.second, 1, View(command)); }
    void OpenPath(std::string path) { states["directory"] = std::move(path); Click("open-directory"); }
    uint64_t WatchId() const { return watches.empty() ? 0 : watches.begin()->first; }
};
bool Check(bool result, const char* name) { std::cout << (result ? "[PASS] " : "[FAIL] ") << name << '\n'; return result; }
}
int main() {
    Host fake; const KeelHostV1 host{sizeof(host), 1, &fake, Host::Query}; KeelPluginV1 plugin{}; plugin.size = sizeof(plugin); plugin.version = 1;
    bool ok = Check(KeelPluginEntryV1(&host, &plugin) == KEEL_OK && plugin.activate(plugin.instance) == KEEL_OK && fake.states["directory"] == "C:\\A" && fake.directories.empty() && fake.pending.size() == 1 && fake.empty_table && fake.page_size == 256 && fake.column_width <= 370 && fake.nodes.contains("selection-label"), "public-only activation uses current context and deferred directory open");
    fake.Pump();
    ok &= Check(fake.states["status"] == "ready" && fake.displayed.size() == 256 && fake.refreshes == 2 && fake.watches.size() == 1 && !fake.cursor.empty(), "watch READY causes a second refresh after the arming window");
    const auto first_revision = fake.revision; fake.Click("next"); fake.Pump();
    ok &= Check(fake.displayed.size() == 512 && fake.revision == first_revision && fake.displayed[256].name == "entry-257.txt", "next appends 256 entries from the same immutable snapshot");
    fake.Click("next"); fake.Pump();
    ok &= Check(fake.displayed.size() == 600 && fake.cursor.empty() && fake.displayed.back().name == "entry-600.txt", "final page is complete and exhausts its cursor");
    const auto selected = fake.displayed.front().id; fake.states["selected"] = selected; fake.Click("open-item"); fake.Pump();
    ok &= Check(fake.entry_calls == 1 && fake.last_entry_directory == fake.directories.begin()->first && fake.last_entry_snapshot == fake.directories.begin()->second.snapshot && fake.last_entry == fake.last_entry_snapshot * 100000 + 1 && fake.states["message"].find("dispatch accepted") != std::string::npos, "selected UI row resolves directory/snapshot/entry before open_entry");
    fake.Click("refresh"); fake.Pump(); fake.states["selected"] = selected; fake.Click("open-item");
    ok &= Check(fake.entry_calls == 1 && fake.states["message"].find("current snapshot") != std::string::npos, "obsolete row ID never reuses an entry token after refresh");
    const auto before_burst = fake.refreshes;
    for (unsigned i = 0; i < 100; ++i) fake.Change(fake.WatchId(), KEEL_DIRECTORY_INVALIDATED, i == 99 ? 1u : 0u);
    fake.Pump();
    ok &= Check(fake.refreshes == before_burst + 2 && fake.peak_pending <= 2 && fake.displayed.size() == 256, "100 invalidations and overflow coalesce into at most one queued refresh");
    const auto old_watch_id = fake.WatchId(); const auto old_watch = fake.watches.begin()->second;
    fake.Click("refresh"); fake.OpenPath("C:\\B");
    const KeelDirectoryChange stale{sizeof(stale), KEEL_DIRECTORY_INVALIDATED, old_watch_id, old_watch.directory, 2, KEEL_OK, 0, View("")};
    old_watch.callback(old_watch.user, &stale); fake.Pump();
    ok &= Check(fake.directories.size() == 1 && fake.directories.begin()->second.path == "C:\\B" && fake.displayed.size() == 3 && fake.watches.size() == 1 && fake.canceled_calls > 0, "A-to-B switching cancels old work and ignores stale watch tokens");
    fake.OpenPath("C:\\missing"); fake.Pump();
    ok &= Check(fake.states["status"] == "error" && fake.states["error"].find("fixture missing") != std::string::npos && fake.directories.empty() && fake.watches.empty() && fake.states["message"] == "Directory open failed. Check the path and choose Open directory to retry.", "asynchronous open failure closes the previous directory with retry guidance");
    fake.OpenPath("C:\\empty"); fake.Pump(); const bool empty = fake.states["status"] == "ready" && fake.displayed.empty() && fake.cursor.empty();
    fake.OpenPath("C:\\B"); fake.Pump();
    ok &= Check(empty && fake.displayed.size() == 3 && fake.states["status"] == "ready", "empty snapshot and reopening recover after a failed open");
    const auto preserved_snapshot = fake.directories.begin()->second.snapshot; fake.fail_next_refresh = true; fake.Click("refresh"); fake.Pump();
    const bool preserved = fake.states["status"] == "error" && fake.directories.begin()->second.snapshot == preserved_snapshot && fake.displayed.size() == 3 && fake.states["message"] == "Directory request failed. Choose Refresh to retry.";
    fake.Click("refresh"); fake.Pump();
    const bool recovered_refresh = fake.states["status"] == "ready" && fake.displayed.size() == 3;
    fake.fail_next_list = true; fake.Click("refresh"); fake.Pump();
    const bool failed_list = fake.states["status"] == "error" && fake.states["error"].find("fixture list failure") != std::string::npos && fake.states["message"] == "Directory request failed. Choose Refresh to retry.";
    fake.Click("refresh"); fake.Pump();
    ok &= Check(preserved && recovered_refresh && failed_list && fake.states["status"] == "ready" && fake.displayed.size() == 3, "refresh/list failures show retry guidance and manual retry recovers");
    fake.context_path = "C:\\other"; fake.context_selection = "selected.txt"; fake.context_selection_count = 2; ++fake.navigation_revision; ++fake.selection_revision;
    fake.Context(fake.context_callback, fake.context_user, KEEL_CONTEXT_NAVIGATION | KEEL_CONTEXT_SELECTION);
    const auto old_selection = fake.states["selection"]; ++fake.selection_revision; fake.Context(fake.context_callback, fake.context_user, KEEL_CONTEXT_SELECTION);
    ok &= Check(fake.states["context"].find("C:\\other") != std::string::npos && fake.states["selection"].find("selected.txt") != std::string::npos && fake.states["selection"] != old_selection && fake.states["directory"] == "C:\\B", "context navigation and selection revisions update without overwriting typed path");
    fake.OpenPath("C:\\large"); fake.Pump(); unsigned pages = 0;
    while (!fake.cursor.empty() && pages++ < 20) { fake.Click("next"); fake.Pump(); }
    ok &= Check(fake.displayed.size() == 4096 && fake.cursor.empty() && fake.states["message"].find("snapshot is complete") != std::string::npos, "UI row budget is explicit while directory service snapshot stays complete");
    fake.states["selected"] = fake.displayed.front().id; fake.Click("open-item"); fake.Click("refresh"); fake.Click("close-directory"); fake.Pump();
    ok &= Check(fake.pending.empty() && fake.directories.empty() && fake.watches.empty() && fake.displayed.empty() && fake.states["path"] == "Directory: closed" && fake.states["status"] == "cancelled", "close cancels entry/list work and watch before releasing the directory");
    fake.OpenPath("C:\\A");
    plugin.deactivate(plugin.instance); plugin.destroy(plugin.instance);
    const auto completed_callbacks = fake.callbacks; fake.Pump();
    ok &= Check(fake.callbacks == completed_callbacks && fake.pending.empty() && fake.watches.empty() && fake.directories.empty() && !fake.context_callback && !fake.registered && fake.panel_closed && fake.reentered == 0 && fake.publish_errors == 0, "destroy suppresses deferred directory/context callbacks without UI-data reentry");
    return ok ? 0 : 1;
}
