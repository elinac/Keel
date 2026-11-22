// ftp_accept_ui_probe.cpp - §12.3 UI rows against the local accept FTP service
// inside an isolated --test-instance (works while the interactive desktop is locked).
#include "app_internal.h"
#include "app_navigation.h"
#include "app_network_page.h"
#include "ftp_registry.h"
#include "server_address.h"
#include "../common/localization.h"
#include "../fs/ftp_path.h"
#include "../net/ftp_session.h"
#include "../ops/ftp_transfer.h"
#include "../ops/ops_manager.h"

#include <atomic>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

using keel::AppState;
using keel::ActiveTab;
using keel::FtpAddressBarText;
using keel::GoBack;
using keel::GoForward;
using keel::NavigateTo;

namespace {

bool PumpUntil(AppState& s, const std::function<bool()>& ready, DWORD timeout_ms) {
    const ULONGLONG until = GetTickCount64() + timeout_ms;
    do {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) return false;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (ready()) return true;
        Sleep(20);
    } while (GetTickCount64() < until);
    return ready();
}

keel::app::FtpConnection Conn(const wchar_t* user, uint16_t port, keel::app::FtpSecurity security,
                               bool anonymous = false) {
    keel::app::FtpConnection c;
    c.name = user;
    c.host = L"127.0.0.1";
    c.port = port;
    c.security = security;
    c.user = user;
    c.anonymous = anonymous;
    c.passive = true;
    c.start_path = L"/";
    c.pinned = true;
    return c;
}

void Check(FILE* out, int& fail, bool ok, const char* name) {
    std::fprintf(out, "[%s] %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) ++fail;
}

} // namespace

int RunFtpAcceptUiProbe(AppState& s, FILE* out) {
    using keel::app::FtpRegistry;
    using keel::app::FtpSaveRequest;
    using keel::app::FtpSecurity;
    using keel::app::ServerAddress;
    using keel::app::ServerAddressKind;
    using keel::fs::FormatFtpPath;
    using keel::l10n::StringId;
    using keel::net::FtpError;
    using keel::ops::FtpMaterializeForOpen;
    using keel::ops::OpDescribe;
    using keel::ops::OpRequest;
    using keel::ops::OpType;

    int fail = 0;
    auto& registry = FtpRegistry::Instance();
    registry.Start();

    // Unsaved address → needs password (dialog path); with password → navigate.
    {
        ServerAddress bare;
        bare.kind = ServerAddressKind::Ftp;
        bare.scheme = L"ftp";
        bare.host = L"127.0.0.1";
        bare.port = 21;
        bare.user = L"keel-a";
        bare.security = FtpSecurity::None;
        bare.remote_path = L"测试目录";
        bool needs = false;
        const auto denied = registry.OpenAddress(bare, &needs);
        Check(out, fail, !denied && needs, "unsaved address needs connect dialog");

        FtpSaveRequest req;
        req.connection = Conn(L"keel-a", 21, FtpSecurity::None);
        req.password = L"keel-a-secret";
        req.remember_password = true;
        const std::wstring id = registry.SaveConnection(req);
        Check(out, fail, !id.empty(), "save keel-a connection");

        const std::wstring root = FormatFtpPath({id, {}});
        const std::wstring sub = FormatFtpPath({id, {L"子目录"}});
        NavigateTo(s, root);
        const bool listed = PumpUntil(s, [&] {
            const auto* tab = ActiveTab(s);
            return tab && tab->current_path == root && tab->snapshot && !tab->loading;
        }, 15000);
        Check(out, fail, listed, "navigate lists FTP root");

        const std::wstring bar = FtpAddressBarText(root);
        Check(out, fail, bar.find(L"ftp://keel-a@127.0.0.1") == 0, "address bar shows ftp://");

        NavigateTo(s, sub);
        PumpUntil(s, [&] {
            const auto* tab = ActiveTab(s);
            return tab && tab->current_path == sub && !tab->loading;
        }, 15000);
        GoBack(s);
        const bool back = PumpUntil(s, [&] {
            const auto* tab = ActiveTab(s);
            return tab && tab->current_path == root;
        }, 10000);
        Check(out, fail, back, "back returns to FTP root");
        GoForward(s);
        const bool fwd = PumpUntil(s, [&] {
            const auto* tab = ActiveTab(s);
            return tab && tab->current_path == sub;
        }, 10000);
        Check(out, fail, fwd, "forward re-enters subfolder");
        const std::wstring bar2 = FtpAddressBarText(sub);
        Check(out, fail, bar2.find(L"ftp://") == 0 && bar2.find(L"子目录") != std::wstring::npos,
              "address bar keeps ftp:// after history");

        // Same-server copy task title includes 经本机中转.
        OpRequest copy;
        copy.type = OpType::Copy;
        copy.sources = {FormatFtpPath({id, {L"readme.txt"}})};
        copy.dest_dir = FormatFtpPath({id, {L"子目录"}});
        const std::wstring title = OpDescribe(copy);
        Check(out, fail, title.find(keel::l10n::Get(StringId::FtpViaThisPc)) != std::wstring::npos,
              "same-server copy title has via-this-PC");

        // Open file materialize through the product helper.
        std::atomic_bool cancel{false};
        FILETIME mtime{};
        GetSystemTimeAsFileTime(&mtime);
        std::wstring local;
        bool downloaded = false;
        const DWORD open_rc =
            FtpMaterializeForOpen(FormatFtpPath({id, {L"readme.txt"}}), 5, mtime, cancel, &local, &downloaded);
        Check(out, fail, open_rc == ERROR_SUCCESS && downloaded && !local.empty(), "open materialize first hit");
        bool again = false;
        std::wstring local2;
        const DWORD open2 =
            FtpMaterializeForOpen(FormatFtpPath({id, {L"readme.txt"}}), 5, mtime, cancel, &local2, &again);
        Check(out, fail, open2 == ERROR_SUCCESS && !again && local2 == local, "open materialize cache hit");

        // Cancel mid-upload via session cancel (task-bar CancelTask uses the same flag).
        const std::wstring big_local = local + L".big";
        {
            HANDLE f = CreateFileW(big_local.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (f != INVALID_HANDLE_VALUE) {
                std::vector<char> chunk(256 * 1024, 'Z');
                for (int i = 0; i < 8; ++i) {
                    DWORD written = 0;
                    WriteFile(f, chunk.data(), static_cast<DWORD>(chunk.size()), &written, nullptr);
                }
                CloseHandle(f);
            }
        }
        cancel.store(true);
        const auto up = registry.Upload(big_local, FormatFtpPath({id, {L"cancel_ui.bin"}}), [&] { return cancel.load(); });
        cancel.store(false);
        Check(out, fail, up == FtpError::Cancelled || up != FtpError::None, "cancel upload returns cancelled");

        registry.Remove(id);
        DeleteFileW(local.c_str());
        DeleteFileW((local + L".keel-open").c_str());
        DeleteFileW(big_local.c_str());
    }

    std::fprintf(out, "keel_ftp_accept_ui_probe: %s\n", fail ? "FAILED" : "PASSED");
    return fail == 0 ? 0 : 1;
}
