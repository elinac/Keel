#pragma once
#include "sdk.hpp"
#include "ui.h"
#include "ui_model.h"
#include "model_builder.hpp"
#include "ui_events.h"
#include "dispatch.h"
#include "commands.h"
#include "tasks.h"
#include <algorithm>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>
namespace keel::sdk {
// All RAII destruction is UI-thread-only. Functors and their allocations never
// cross the DLL boundary; only the static C trampolines and user pointers do.
class Subscription {
    struct Callback : std::enable_shared_from_this<Callback> {
        std::function<void(uint64_t, KeelStringView)> command;
        std::function<void(uint64_t, const KeelUiStateBatch&)> state;
        static void KEEL_CALL Command(void* user, uint64_t panel, KeelStringView id) noexcept {
            try { auto self = static_cast<Callback*>(user)->shared_from_this(); auto fn = self->command; fn(panel, id); } catch (...) {}
        }
        static void KEEL_CALL State(void* user, uint64_t panel, const KeelUiStateBatch* batch) noexcept {
            try { auto self = static_cast<Callback*>(user)->shared_from_this(); auto fn = self->state; if (batch) fn(panel, *batch); } catch (...) {}
        }
    };
    KeelUiModelV1 ui_{};
    uint64_t token_ = 0;
    std::shared_ptr<Callback> callback_;
public:
    Subscription() = default;
    ~Subscription() { Reset(); }
    Subscription(const Subscription&) = delete;
    Subscription& operator=(const Subscription&) = delete;
    Subscription(Subscription&& other) noexcept { *this = std::move(other); }
    Subscription& operator=(Subscription&& other) noexcept {
        if (this != &other) { Reset(); ui_ = other.ui_; token_ = std::exchange(other.token_, 0); callback_ = std::move(other.callback_); }
        return *this;
    }
    void Reset() noexcept { if (token_) ui_.unsubscribe(ui_.context, std::exchange(token_, 0)); callback_.reset(); }
    KeelStatus Command(const KeelUiModelV1& model, uint64_t panel, std::string_view id,
                        std::function<void(uint64_t, KeelStringView)> fn) {
        Reset(); auto callback = std::make_shared<Callback>(); callback->command = std::move(fn);
        ui_ = model; const auto result = model.subscribe_command(model.context, panel, View(id), Callback::Command, callback.get(), &token_);
        if (result == KEEL_OK) callback_ = std::move(callback); return result;
    }
    KeelStatus State(const KeelUiModelV1& ui, const KeelUiEventsV1& events, uint64_t panel, std::string_view key, uint32_t sources,
                      std::function<void(uint64_t, const KeelUiStateBatch&)> fn) {
        Reset(); auto callback = std::make_shared<Callback>(); callback->state = std::move(fn);
        ui_ = ui; const auto result = events.subscribe_state(events.context, panel, View(key), sources, Callback::State, callback.get(), &token_);
        if (result == KEEL_OK) callback_ = std::move(callback); return result;
    }
};
class CommandRegistration {
    struct Callback : std::enable_shared_from_this<Callback> {
        std::function<void(KeelCommandId, const KeelContextSelectionSnapshot&)> fn;
        static void KEEL_CALL Invoke(void* user, KeelCommandId id, const KeelContextSelectionSnapshot* snapshot) noexcept {
            try { auto self = static_cast<Callback*>(user)->shared_from_this(); if (snapshot) self->fn(id, *snapshot); } catch (...) {}
        }
    };
    KeelCommandsV1 api_{};
    KeelCommandId id_ = 0;
    std::shared_ptr<Callback> callback_;
public:
    CommandRegistration() = default;
    ~CommandRegistration() { Reset(); }
    CommandRegistration(const CommandRegistration&) = delete;
    CommandRegistration& operator=(const CommandRegistration&) = delete;
    CommandRegistration(CommandRegistration&& other) noexcept { *this = std::move(other); }
    CommandRegistration& operator=(CommandRegistration&& other) noexcept {
        if (this != &other) { Reset(); api_ = other.api_; id_ = std::exchange(other.id_, 0); callback_ = std::move(other.callback_); }
        return *this;
    }
    KeelCommandId Id() const noexcept { return id_; }
    void Reset() noexcept {
        if (id_) { const auto id = std::exchange(id_, 0); try { api_.unregister_command(api_.context, id); } catch (...) {} }
        callback_.reset();
    }
    KeelStatus Register(const KeelCommandsV1& api, const KeelCommandDescriptor& descriptor,
                         std::function<void(KeelCommandId, const KeelContextSelectionSnapshot&)> fn) {
        Reset();
        if (!api.register_command || !api.unregister_command || !fn) return KEEL_ERROR_ARGUMENT;
        auto callback = std::make_shared<Callback>(); callback->fn = std::move(fn);
        auto input = descriptor; input.invoke = Callback::Invoke; input.user = callback.get();
        KeelCommandId id = 0; const auto status = api.register_command(api.context, &input, &id);
        if (status == KEEL_OK) { api_ = api; id_ = id; callback_ = std::move(callback); }
        return status;
    }
};
// UI-thread owned, except work runs on a host worker. Keep the group alive until
// Collect empties it or plugin destroy after the host has drained workers AND
// cancellation callbacks. Destruction neither cancels nor waits. Unknown/evicted
// task IDs are conservatively retained until that drained destruction boundary.
// Do not destroy the group from its callbacks. Collect/CancelAll may reenter.
class TaskGroup {
    struct Slot : std::enable_shared_from_this<Slot> {
        std::function<KeelTaskState(const KeelTaskContext&)> work;
        std::function<void(KeelTaskId)> cancel;
        KeelTaskId id = 0;
        bool starting = true, collecting = false;
        static KeelTaskState KEEL_CALL Work(void* user, const KeelTaskContext* context) noexcept {
            try { auto self = static_cast<Slot*>(user)->shared_from_this(); return context ? self->work(*context) : KEEL_TASK_FAILED; }
            catch (...) { return KEEL_TASK_FAILED; }
        }
        static void KEEL_CALL Cancel(void* user, KeelTaskId id) noexcept {
            try { auto self = static_cast<Slot*>(user)->shared_from_this(); if (self->cancel) self->cancel(id); } catch (...) {}
        }
    };
    KeelTasksV1 api_{};
    std::vector<std::shared_ptr<Slot>> slots_;
public:
    explicit TaskGroup(const KeelTasksV1& api) : api_(api) {}
    TaskGroup(const TaskGroup&) = delete;
    TaskGroup& operator=(const TaskGroup&) = delete;
    TaskGroup(TaskGroup&&) = delete;
    TaskGroup& operator=(TaskGroup&&) = delete;
    size_t Pending() const noexcept { return slots_.size(); }
    KeelStatus Start(std::string_view title, std::string_view type,
                      std::function<KeelTaskState(const KeelTaskContext&)> work,
                      std::function<void(KeelTaskId)> on_cancel, KeelTaskId* out) {
        if (out) *out = 0;
        if (!out || !work || !api_.create || !api_.get || !api_.release || !api_.cancel) return KEEL_ERROR_ARGUMENT;
        auto slot = std::make_shared<Slot>(); slot->work = std::move(work); slot->cancel = std::move(on_cancel);
        slots_.push_back(slot);
        const KeelTaskDescriptor descriptor{sizeof(descriptor), View(title), View(type), Slot::Work, slot.get(), Slot::Cancel};
        KeelStatus status = KEEL_ERROR_STATE;
        try { status = api_.create(api_.context, &descriptor, &slot->id); }
        catch (...) { slot->starting = false; throw; }
        slot->starting = false;
        if (status != KEEL_OK) std::erase(slots_, slot);
        else *out = slot->id;
        return status;
    }
    size_t Collect() {
        size_t released = 0; const auto copy = slots_;
        for (const auto& slot : copy) {
            if (slot->starting || slot->collecting || !slot->id) continue;
            slot->collecting = true;
            struct Reset { bool& flag; ~Reset() { flag = false; } } reset{slot->collecting};
            bool terminal = false;
            const auto status = api_.get(api_.context, slot->id, [](void* value, const KeelTaskSnapshot* snapshot) {
                if (snapshot) *static_cast<bool*>(value) = snapshot->state >= KEEL_TASK_COMPLETED && snapshot->state <= KEEL_TASK_CANCELLED;
            }, &terminal);
            if (status == KEEL_OK && terminal && api_.release(api_.context, slot->id) == KEEL_OK) {
                std::erase(slots_, slot); ++released;
            }
        }
        return released;
    }
    void CancelAll() {
        const auto copy = slots_;
        for (const auto& slot : copy) if (!slot->starting && slot->id) api_.cancel(api_.context, slot->id);
    }
};
class Panel {
    KeelUiModelV1 ui_{};
    uint64_t id_ = 0;
public:
    Panel() = default;
    ~Panel() { Close(); }
    Panel(const Panel&) = delete;
    Panel& operator=(const Panel&) = delete;
    void Adopt(const KeelUiModelV1& ui, uint64_t id) noexcept { Close(); ui_ = ui; id_ = id; }
    uint64_t Id() const noexcept { return id_; }
    void Close() noexcept { if (id_) ui_.close(ui_.context, std::exchange(id_, 0)); }
    KeelStatus Set(std::string_view key, std::string_view value) const {
        if (!id_) return KEEL_ERROR_STATE;
        const KeelUiState state{View(key), View(value)}; return ui_.set_states(ui_.context, id_, &state, 1);
    }
    KeelStatus Get(std::string_view key, std::string& value) const {
        if (!id_) return KEEL_ERROR_STATE;
        uint32_t needed = 0;
        auto code = ui_.get_state(ui_.context, id_, View(key), nullptr, 0, &needed);
        if (code != KEEL_OK) return code;
        std::string copy(needed, '\0');
        code = ui_.get_state(ui_.context, id_, View(key), copy.data(), needed, &needed);
        if (code == KEEL_OK) value = std::move(copy); return code;
    }
};
// Post is worker-safe. Close is UI-thread-only and suppresses queued functors.
// Join all producers before destroying this object. Neither Close nor destructor
// joins workers. Slots stay owned until post returns even if callback runs first.
class DispatchQueue {
    struct State;
    struct Slot : std::enable_shared_from_this<Slot> {
        std::weak_ptr<State> owner;
        std::function<void()> fn;
        uint64_t token = 0;
        bool posting = true, finished = false;
    };
    struct State { std::mutex mutex; bool closed = false; std::vector<std::shared_ptr<Slot>> slots; };
    KeelDispatchV1 api_;
    std::shared_ptr<State> state_ = std::make_shared<State>();
    static void KEEL_CALL Invoke(void* user) noexcept {
        try {
            auto slot = static_cast<Slot*>(user)->shared_from_this();
            auto state = slot->owner.lock(); if (!state) return;
            std::function<void()> fn;
            { std::lock_guard lock(state->mutex); if (!state->closed) fn = slot->fn; }
            try { if (fn) fn(); } catch (...) {}
            { std::lock_guard lock(state->mutex); slot->finished = true; }
        } catch (...) {}
    }
public:
    explicit DispatchQueue(const KeelDispatchV1& api) : api_(api) {}
    DispatchQueue(const DispatchQueue&) = delete;
    DispatchQueue& operator=(const DispatchQueue&) = delete;
    ~DispatchQueue() { Close(); }
    KeelStatus Post(std::function<void()> fn) {
        auto state = state_; auto slot = std::make_shared<Slot>(); slot->owner = state; slot->fn = std::move(fn);
        { std::lock_guard lock(state->mutex);
          if (state->closed) return KEEL_ERROR_STATE;
          std::erase_if(state->slots, [](const auto& item) { return item->finished && !item->posting; });
          if (state->slots.size() >= KEEL_DISPATCH_MAX_PENDING) return KEEL_ERROR_STATE;
          state->slots.push_back(slot); }
        uint64_t token = 0; const auto code = api_.post(api_.context, Invoke, slot.get(), &token);
        bool cancel = false;
        { std::lock_guard lock(state->mutex); slot->token = token; slot->posting = false;
          if (code != KEEL_OK) slot->finished = true; cancel = state->closed && code == KEEL_OK; }
        if (cancel && api_.cancel(api_.context, token) == KEEL_OK) { std::lock_guard lock(state->mutex); slot->finished = true; }
        return code;
    }
    void Close() noexcept {
        auto state = state_;
        // Do not hold the mutex across host calls: a callback can close itself.
        size_t count;
        { std::lock_guard lock(state->mutex); state->closed = true; count = state->slots.size(); }
        for (size_t i = 0; i < count; ++i) {
            std::shared_ptr<Slot> slot; uint64_t token;
            { std::lock_guard lock(state->mutex); slot = state->slots[i]; token = slot->token; }
            if (token) api_.cancel(api_.context, token);
        }
        // Retain slots until UI-thread destruction after producers have joined.
        // STATE is never interpreted as permission to free running user data.

    }
};
}
