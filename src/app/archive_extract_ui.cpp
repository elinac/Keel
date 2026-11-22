#include "archive_extract_ui.h"

#include "app_messages.h"
#include "app_navigation.h"
#include "app_state.h"
#include "archive_extract.h"
#include "../common/localization.h"
#include "../fs/device_path.h"
#include "../fs/fs_enum.h"
#include "../fs/ftp_path.h"

#include <condition_variable>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace keel {
namespace {

struct ExtractNote {
    bool busy = false;
    bool idle = false;
    bool cancelled = false;
    int progress = 0;
    app::ExtractError error = app::ExtractError::None;
    std::wstring archive;
    std::wstring output;
    std::wstring detail;
    std::wstring dest;
    void* pane = nullptr;
};

struct Success {
    std::wstring name;
    std::wstring dest;
    void* pane = nullptr;
};

struct SelectWait {
    std::wstring dir;
    app::Pane* pane = nullptr;
    std::vector<std::wstring> names;
    bool active = false;
};

struct WinEx {
    std::mutex mu;
    std::condition_variable cv;
    app::ExtractQueue queue;
    std::thread thread;
    std::shared_ptr<std::atomic<bool>> run_cancel = std::make_shared<std::atomic<bool>>(false);
    bool quit = false;
    HWND hwnd = nullptr;
    int ok_n = 0;
    int fail_n = 0;
    int cancel_n = 0;
    int total = 0;
    std::wstring failures;
    std::vector<Success> successes;
    bool batch = false;
    bool snack = false;
    std::wstring busy_name;
    SelectWait select;
};

std::mutex g_mu;
std::unordered_map<HWND, WinEx*> g_windows;

std::wstring Leaf(const std::wstring& path) {
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

std::wstring Fill(std::wstring text, const wchar_t* key, const std::wstring& value) {
    const size_t at = text.find(key);
    if (at != std::wstring::npos) text.replace(at, wcslen(key), value);
    return text;
}

std::wstring ErrorText(app::ExtractError error) {
    using E = app::ExtractError;
    using I = l10n::StringId;
    switch (error) {
    case E::Password: return l10n::Get(I::ExtractPassword);
    case E::Library: return l10n::Get(I::ExtractLibrary);
    case E::Path: return l10n::Get(I::ExtractPath);
    case E::Name: return l10n::Get(I::ExtractName);
    case E::NameTaken: return l10n::Get(I::ExtractNameTaken);
    case E::DeleteFailed: return l10n::Get(I::ExtractDeleteFailed);
    case E::Format: return l10n::Get(I::ExtractFormat);
    case E::Cancelled: return l10n::Get(I::ExtractCancelled);
    default: return l10n::Get(I::ExtractIo);
    }
}

void Post(HWND hwnd, ExtractNote note) {
    auto* owned = new ExtractNote(std::move(note));
    if (!PostMessageW(hwnd, WM_EXTRACT, 0, reinterpret_cast<LPARAM>(owned))) delete owned;
}

void Worker(WinEx* win) {
    for (;;) {
        std::vector<uint64_t> dropped;
        app::ExtractQueueItem item;
        bool have = false;
        bool stop = false;
        bool pre_cancel = false;
        {
            std::unique_lock lock(win->mu);
            win->cv.wait(lock, [&] { return win->quit || !win->queue.waiting.empty(); });
            dropped = app::QueueDrainCancelled(win->queue);
            if (!win->queue.waiting.empty()) {
                const uint64_t id = app::QueueTake(win->queue);
                if (id) {
                    item.id = id;
                    item.path = win->queue.running_path;
                    item.dest_dir = win->queue.running_dest;
                    item.pane = win->queue.running_pane;
                    have = true;
                    pre_cancel = app::QueueIsCancelled(win->queue, item.id);
                    win->run_cancel->store(pre_cancel);
                }
            } else if (win->quit) {
                stop = true;
            }
        }
        for (size_t i = 0; i < dropped.size(); ++i) {
            ExtractNote note;
            note.cancelled = true;
            note.idle = !have && i + 1 == dropped.size();
            Post(win->hwnd, std::move(note));
        }
        if (stop) break;
        if (!have) continue;
        const std::function<void()> busy = [hwnd = win->hwnd, path = item.path] {
            ExtractNote note;
            note.busy = true;
            note.archive = path;
            note.progress = app::ExtractBusyPercent();
            Post(hwnd, std::move(note));
        };
        const app::ExtractResult result = pre_cancel
            ? app::ExtractResult{}
            : app::ExtractArchive(item.path, item.dest_dir, win->run_cancel.get(), &busy);
        bool idle = false;
        {
            std::lock_guard lock(win->mu);
            if (win->queue.running == item.id) {
                win->queue.running = 0;
                win->queue.running_path.clear();
            }
            idle = (win->queue.waiting.empty() && win->queue.running == 0) || win->quit;
        }
        ExtractNote note;
        note.idle = idle;
        const bool stopped = pre_cancel || result.error == app::ExtractError::Cancelled ||
            (!result.ok && win->run_cancel->load());
        note.cancelled = stopped;
        note.error = result.ok ? app::ExtractError::None
            : (stopped ? app::ExtractError::Cancelled : result.error);
        note.archive = item.path;
        note.output = result.output_path;
        note.detail = result.detail;
        note.dest = item.dest_dir;
        note.pane = item.pane;
        Post(win->hwnd, std::move(note));
        if (win->quit) break;
    }
}

WinEx* WindowOf(HWND hwnd) {
    std::lock_guard lock(g_mu);
    const auto it = g_windows.find(hwnd);
    return it == g_windows.end() ? nullptr : it->second;
}

WinEx* Ensure(HWND hwnd) {
    std::lock_guard lock(g_mu);
    auto& slot = g_windows[hwnd];
    if (!slot) {
        slot = new WinEx();
        slot->hwnd = hwnd;
        slot->thread = std::thread(Worker, slot);
    }
    return slot;
}

bool AllowedHere(const AppState& s, const fs::DirEntry& entry, const std::wstring& full) {
    const app::Tab* tab = nullptr;
    if (s.pane) tab = s.pane->ActiveTab();
    if (!tab || entry.is_dir || !entry.link_target.empty()) return false;
    if (app::ClassifyArchive(full) == app::ArchiveKind::None) return false;
    if (tab->current_path.empty() || tab->net_readonly) return false;
    if (fs::IsVirtualPath(tab->current_path) || fs::IsFtpPath(tab->current_path) || fs::IsDevicePath(tab->current_path))
        return false;
    return _wcsicmp(fs::NormalizePath(fs::ParentPath(full)).c_str(), fs::NormalizePath(tab->current_path).c_str()) == 0;
}

void ShowBusy(AppState& s, WinEx& win, int progress) {
    if (!win.batch) return;
    wchar_t percent[8];
    swprintf_s(percent, L"%d%%", progress);
    const bool inplace = win.snack && s.notification_toast.SetSnackText(
        s.hwnd, l10n::Get(l10n::StringId::Extracting), percent);
    if (!inplace) {
        win.snack = true;
        s.notification_toast.ShowSnack(s.hwnd, ui::SnackIcon::Merge, l10n::Get(l10n::StringId::Extracting),
            percent,
            {ui::SnackAction{l10n::Get(l10n::StringId::Cancel), WM_EXTRACT_CANCEL}}, {}, 10 * 60 * 1000);
    }
}

void ShowSummary(AppState& s, WinEx& win) {
    s.notification_toast.ReplaceNextSnack();
    if (win.total <= 1 && win.fail_n == 0 && win.cancel_n == 0 && win.ok_n == 1) {
        s.notification_toast.ShowSnack(s.hwnd, ui::SnackIcon::Merge,
            Fill(l10n::Get(l10n::StringId::ExtractDone), L"{name}",
                win.successes.empty() ? L"" : win.successes.front().name),
            L"", {});
    } else if (win.total <= 1 && win.cancel_n == 1 && win.ok_n == 0 && win.fail_n == 0) {
        s.notification_toast.ShowSnack(s.hwnd, ui::SnackIcon::Merge, l10n::Get(l10n::StringId::ExtractCancelled), L"", {}, {}, 3000);
    } else if (win.total <= 1 && win.fail_n == 1) {
        s.notification_toast.ShowError(s.hwnd, l10n::Get(l10n::StringId::ExtractFailed), win.failures);
    } else {
        std::wstring line = Fill(l10n::Get(l10n::StringId::ExtractSummary), L"{ok}", std::to_wstring(win.ok_n));
        line = Fill(std::move(line), L"{fail}", std::to_wstring(win.fail_n));
        line = Fill(std::move(line), L"{cancel}", std::to_wstring(win.cancel_n));
        if (win.fail_n) s.notification_toast.ShowError(s.hwnd, line, win.failures);
        else s.notification_toast.ShowSnack(s.hwnd, ui::SnackIcon::Merge, line, L"", {});
    }
    win.batch = false;
    win.snack = false;
    win.ok_n = win.fail_n = win.cancel_n = win.total = 0;
    win.failures.clear();
}

} // namespace

bool ConsumeExtractOpen(AppState& s, const std::wstring& full, const fs::DirEntry& entry) {
    if (!AllowedHere(s, entry, full)) return false;
    WinEx* win = Ensure(s.hwnd);
    std::lock_guard lock(win->mu);
    if (app::QueueContains(win->queue, full)) return true;
    if (!win->batch) {
        win->batch = true;
        win->snack = false;
        win->ok_n = win->fail_n = win->cancel_n = win->total = 0;
        win->failures.clear();
        win->successes.clear();
        win->select = {};
    }
    const uint64_t id = app::QueueEnqueue(win->queue, full, s.pane->ActiveTab()->current_path, s.pane);
    if (!id) return true;
    ++win->total;
    win->cv.notify_one();
    return true;
}

void ApplyExtractSelection(AppState& s, app::Pane& pane) {
    WinEx* win = WindowOf(s.hwnd);
    if (!win || !win->select.active) return;
    if (win->select.pane != &pane || s.pane != &pane) {
        if (s.pane != &pane && win->select.pane == &pane) win->select.active = false;
        return;
    }
    app::Tab* tab = pane.ActiveTab();
    if (!tab || !tab->snapshot) return;
    if (_wcsicmp(fs::NormalizePath(tab->current_path).c_str(), fs::NormalizePath(win->select.dir).c_str()) != 0) {
        win->select.active = false;
        return;
    }
    std::vector<int> indices;
    for (const auto& name : win->select.names) {
        int found = -1;
        for (size_t i = 0; i < tab->EntryCount(); ++i) {
            if (_wcsicmp(tab->EntryAt(i).name.c_str(), name.c_str()) == 0) { found = static_cast<int>(i); break; }
        }
        if (found < 0) return;
        indices.push_back(found);
    }
    if (indices.empty()) return;
    tab->SelectIndices(indices);
    win->select.active = false;
}

void HandleExtractMessage(AppState& s, UINT message, WPARAM, LPARAM lparam) {
    if (message == WM_EXTRACT_CANCEL) {
        WinEx* win = WindowOf(s.hwnd);
        if (!win) return;
        std::lock_guard lock(win->mu);
        app::QueueCancelOutstanding(win->queue);
        win->run_cancel->store(true);
        win->cv.notify_one();
        return;
    }
    std::unique_ptr<ExtractNote> note(reinterpret_cast<ExtractNote*>(lparam));
    WinEx* win = WindowOf(s.hwnd);
    if (!note || !win) return;
    if (note->busy) {
        win->busy_name = Leaf(note->archive);
        ShowBusy(s, *win, note->progress);
        return;
    }
    if (note->cancelled) ++win->cancel_n;
    else if (note->error == app::ExtractError::None && !note->output.empty()) {
        ++win->ok_n;
        win->successes.push_back({Leaf(note->output), note->dest, note->pane});
    } else {
        ++win->fail_n;
        if (!win->failures.empty()) win->failures += L"\n";
        win->failures += Leaf(note->archive);
        win->failures += L"：";
        std::wstring why = ErrorText(note->error);
        if (note->error == app::ExtractError::DeleteFailed && !note->detail.empty())
            why = Fill(why, L"{path}", note->detail);
        win->failures += why;
    }
    if (!note->idle) return;
    {
        std::lock_guard lock(win->mu);
        if (win->queue.running != 0 || !win->queue.waiting.empty()) return;
    }
    win->select = {};
    if (s.pane) {
        if (app::Tab* tab = s.pane->ActiveTab()) {
            const std::wstring here = fs::NormalizePath(tab->current_path);
            for (const auto& item : win->successes) {
                if (item.pane == s.pane && _wcsicmp(fs::NormalizePath(item.dest).c_str(), here.c_str()) == 0)
                    win->select.names.push_back(item.name);
            }
            if (!win->select.names.empty()) {
                win->select.dir = tab->current_path;
                win->select.pane = s.pane;
                win->select.active = true;
                RefreshPath(s, win->select.dir, RefreshReason::OperationCompleted);
            }
        }
    }
    ShowSummary(s, *win);
}

void ShutdownExtractQueue(AppState& s) {
    WinEx* win = nullptr;
    {
        std::lock_guard lock(g_mu);
        const auto it = g_windows.find(s.hwnd);
        if (it == g_windows.end()) return;
        win = it->second;
        g_windows.erase(it);
    }
    {
        std::lock_guard lock(win->mu);
        win->quit = true;
        app::QueueCancelOutstanding(win->queue);
        win->run_cancel->store(true);
    }
    win->cv.notify_one();
    if (win->thread.joinable()) win->thread.join();
    delete win;
}

} // namespace keel
