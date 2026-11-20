// ftp_accept_dialog_live_test.cpp - §12.3 connect-dialog rows against the local
// accept FTP service on an isolated desktop (works while the interactive session
// is locked). Requires 127.0.0.1:2121 (pulse-a / pulse-a-secret).
#include "../app/ftp_connections.h"
#include "../app/ftp_registry.h"
#include "../common/localization.h"
#include "../net/ftp_session.h"
#include "../ui/connect_server_dialog.h"
#include "../ui/typography.h"

#include <windows.h>
#include <commctrl.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <string>
#include <thread>
#include <vector>

using pulse::ui::ConnectServerDialogResult;
using pulse::ui::ConnectServerDialogSpec;
using pulse::ui::ConnectServerFtpForm;
using pulse::ui::ConnectServerFtpProbe;
using pulse::ui::ConnectServerPreview;

namespace {

int g_pass = 0;
int g_fail = 0;
HDESK g_desktop = nullptr;

void Check(bool ok, const char* what) {
    if (ok) ++g_pass;
    else ++g_fail;
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", what);
}

void SleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

BOOL CALLBACK CollectEdits(HWND hwnd, LPARAM param) {
    wchar_t name[16]{};
    GetClassNameW(hwnd, name, ARRAYSIZE(name));
    if (_wcsicmp(name, L"EDIT") == 0) reinterpret_cast<std::vector<HWND>*>(param)->push_back(hwnd);
    return TRUE;
}

struct Dialog {
    HWND hwnd = nullptr;
    std::vector<HWND> All() const {
        std::vector<HWND> edits;
        EnumChildWindows(hwnd, CollectEdits, reinterpret_cast<LPARAM>(&edits));
        return edits;
    }
    std::vector<HWND> Sorted() const {
        std::vector<HWND> edits = All();
        std::vector<HWND> visible;
        for (HWND e : edits)
            if (IsWindowVisible(e)) visible.push_back(e);
        if (visible.size() != edits.size()) return visible;
        std::sort(edits.begin(), edits.end(), [](HWND a, HWND b) {
            RECT ra{}, rb{};
            GetWindowRect(a, &ra);
            GetWindowRect(b, &rb);
            return ra.top != rb.top ? ra.top < rb.top : ra.left < rb.left;
        });
        return edits;
    }
    HWND At(size_t index) const {
        const auto edits = Sorted();
        return index < edits.size() && edits.size() == 7 ? edits[index] : nullptr;
    }
    HWND address() const { return At(0); }
    HWND pass() const { return At(6); }
    float scale() const {
        RECT r{};
        GetWindowRect(hwnd, &r);
        return static_cast<float>(r.right - r.left) / 520.0f;
    }
};

std::wstring TextOf(HWND edit) {
    if (!edit) return L"<none>";
    const int n = GetWindowTextLengthW(edit);
    std::wstring text(static_cast<size_t>(n), L'\0');
    if (n > 0) GetWindowTextW(edit, text.data(), n + 1);
    return text;
}

bool WaitDialog(Dialog& dialog, int timeout_ms = 8000) {
    for (int waited = 0; waited < timeout_ms; waited += 50) {
        dialog.hwnd = FindWindowW(L"PulseConnectServerWindow", nullptr);
        if (dialog.hwnd && IsWindowVisible(dialog.hwnd) && dialog.All().size() >= 1) {
            SleepMs(200);
            return true;
        }
        SleepMs(50);
    }
    return false;
}

void SetText(HWND edit, const std::wstring& text) {
    SendMessageW(edit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(text.c_str()));
}

void ClickDip(const Dialog& d, float x, float y) {
    const float s = d.scale();
    const LPARAM lp = MAKELPARAM(static_cast<int>(x * s + 0.5f), static_cast<int>(y * s + 0.5f));
    SendMessageW(d.hwnd, WM_MOUSEMOVE, 0, lp);
    SendMessageW(d.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lp);
    SendMessageW(d.hwnd, WM_LBUTTONUP, 0, lp);
}

void Enter(HWND edit) { SendMessageW(edit, WM_KEYDOWN, VK_RETURN, 0); }

ConnectServerPreview Preview(const std::wstring& text) {
    ConnectServerPreview preview;
    preview.ok = text.rfind(L"ftp://", 0) == 0 || text.rfind(L"ftps://", 0) == 0;
    preview.ftp = preview.ok;
    preview.text = preview.ok ? L"ftp ok" : L"";
    return preview;
}

pulse::app::FtpConnection ConnFromForm(const ConnectServerFtpForm& form) {
    pulse::app::FtpConnection conn;
    conn.name = form.name.empty() ? form.host : form.name;
    conn.host = form.host;
    conn.port = form.port ? form.port : 21;
    conn.security = form.security == 2   ? pulse::app::FtpSecurity::Implicit
                    : form.security == 1 ? pulse::app::FtpSecurity::Explicit
                                         : pulse::app::FtpSecurity::None;
    conn.user = form.anonymous ? L"anonymous" : form.user;
    conn.anonymous = form.anonymous;
    conn.passive = form.passive;
    conn.start_path = form.start_path.empty() ? L"/" : form.start_path;
    conn.pin_sha256 = form.pin_sha256;
    return conn;
}

ConnectServerFtpProbe LiveProbe(const ConnectServerFtpForm& form, const std::atomic_bool& cancel) {
    const auto probe =
        pulse::app::FtpRegistry::Instance().TestConnection(ConnFromForm(form), form.password, cancel);
    ConnectServerFtpProbe answer;
    if (probe.error == pulse::net::FtpError::None) {
        answer.state = ConnectServerFtpProbe::State::Ok;
        answer.text = L"Connected. Current folder: " + (probe.current_dir.empty() ? L"/" : probe.current_dir);
    } else if (probe.cert_untrusted) {
        answer.state = ConnectServerFtpProbe::State::CertUntrusted;
        answer.cert_pin = probe.cert_pin_sha256;
        answer.cert_mismatch = probe.cert_pin_mismatch;
    } else if (probe.error == pulse::net::FtpError::AuthFailed) {
        answer.state = ConnectServerFtpProbe::State::Failed;
        answer.text = L"Sign-in failed: " + (probe.server_reply.empty() ? L"530" : probe.server_reply);
    } else {
        answer.state = ConnectServerFtpProbe::State::Failed;
        answer.text = L"Failed: " + (probe.server_reply.empty() ? L"?" : probe.server_reply);
    }
    return answer;
}

ConnectServerDialogSpec LiveSpec() {
    ConnectServerDialogSpec spec;
    spec.title = L"Connect";
    spec.label = L"Server address";
    spec.confirm_text = L"Connect";
    spec.initial_text.clear();
    spec.preview = Preview;
    spec.ftp_probe = LiveProbe;
    spec.pin = true;
    ConnectServerFtpForm form;
    form.name = L"127.0.0.1";
    form.host = L"127.0.0.1";
    form.port = 2121;
    form.user = L"pulse-a";
    form.start_path = L"/\u6D4B\u8BD5\u76EE\u5F55";
    spec.ftp_initial = form;
    return spec;
}

ConnectServerDialogResult Run(const ConnectServerDialogSpec& spec, const std::function<void(Dialog&)>& script) {
    std::thread driver([&] {
        SetThreadDesktop(g_desktop);
        Dialog dialog;
        if (!WaitDialog(dialog)) {
            Check(false, "dialog appeared");
            if (HWND stray = FindWindowW(L"PulseConnectServerWindow", nullptr)) PostMessageW(stray, WM_CLOSE, 0, 0);
            return;
        }
        script(dialog);
        if (IsWindow(dialog.hwnd)) PostMessageW(dialog.hwnd, WM_CLOSE, 0, 0);
    });
    const auto result = pulse::ui::ShowConnectServerDialog(nullptr, spec, false, {0.0f, 0.47f, 0.83f, 1.0f});
    driver.join();
    return result;
}

void TestLiveLogin() {
    std::printf("== live login against accept :2121\n");
    const auto result = Run(LiveSpec(), [](Dialog& d) {
        Check(TextOf(d.address()).find(L"ftp://pulse-a@127.0.0.1:2121/") == 0, "address prefilled for unsaved ftp URL");
        SetText(d.pass(), L"pulse-a-secret");
        Enter(d.pass());
        SleepMs(2500);
    });
    Check(result.accepted && result.ftp, "connect accepted after live login");
    Check(result.ftp_form.user == L"pulse-a" && result.ftp_form.port == 2121, "form carries pulse-a:2121");
    Check(result.ftp_form.start_path.find(L"\u6D4B\u8BD5\u76EE\u5F55") != std::wstring::npos,
          "start path keeps \u6D4B\u8BD5\u76EE\u5F55");
}

void TestLiveAuthFail() {
    std::printf("== live auth failure stays in dialog\n");
    const auto result = Run(LiveSpec(), [](Dialog& d) {
        SetText(d.pass(), L"wrong-password");
        Enter(d.pass());
        SleepMs(2500);
        Check(IsWindow(d.hwnd), "dialog stays open after 530");
        SetText(d.pass(), L"pulse-a-secret");
        Enter(d.pass());
        SleepMs(2500);
    });
    Check(result.accepted && result.ftp && result.ftp_form.password == L"pulse-a-secret",
          "accepted after correcting the password");
}

void TestLiveTestButton() {
    std::printf("== live 测试连接 against :2121\n");
    const auto result = Run(LiveSpec(), [](Dialog& d) {
        SetText(d.pass(), L"pulse-a-secret");
        SleepMs(100);
        ClickDip(d, 420, 378);
        SleepMs(2500);
        Check(IsWindow(d.hwnd), "测试连接 keeps the dialog open");
    });
    Check(!result.accepted, "closing after test does not accept");
}

} // namespace

int wmain() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    const std::wstring data = L"D:\\pulse-ftp-accept\\accept_dialog_live_data";
    CreateDirectoryW(data.c_str(), nullptr);
    pulse::app::FtpRegistry::Instance().SetConfigPathForTest(data + L"\\ftp_connections.json");
    pulse::app::FtpRegistry::Instance().Start();

    HDESK original = GetThreadDesktop(GetCurrentThreadId());
    const std::wstring name = L"PulseFtpAcceptDialog_" + std::to_wstring(GetCurrentProcessId());
    g_desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!g_desktop || !SetThreadDesktop(g_desktop)) {
        std::printf("[FAIL] isolated desktop unavailable: %lu\n", GetLastError());
        if (g_desktop) CloseDesktop(g_desktop);
        return 1;
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    pulse::l10n::Initialize(GetModuleHandleW(nullptr), L"en-US");

    TestLiveLogin();
    TestLiveAuthFail();
    TestLiveTestButton();

    CoUninitialize();
    SetThreadDesktop(original);
    CloseDesktop(g_desktop);
    std::printf("pulse_ftp_accept_dialog_live_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
