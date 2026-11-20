// connect_server_dialog_test.cpp - the real 连接服务器 window on an isolated, never activated desktop,
// driven with window messages: FTP fields appear for ftp:// / ftps://, the form and the address stay
// in step, 连接 signs in first, an untrusted certificate is pinned by 信任并继续, a wrong password
// stays in the dialog, edit mode saves without signing in, and SMB behaves as before.
#include "../app/server_address.h"
#include "../common/localization.h"
#include "../ui/connect_server_dialog.h"
#include "../ui/typography.h"

#include <windows.h>
#include <commctrl.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cwctype>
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

int g_failures = 0;
int g_passes = 0;
HDESK g_desktop = nullptr;
std::wstring g_capture_dir;

void Check(bool ok, const char* what) {
    if (ok) ++g_passes;
    else ++g_failures;
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", what);
}

void SleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

BOOL CALLBACK CollectEdits(HWND hwnd, LPARAM param) {
    wchar_t name[16]{};
    GetClassNameW(hwnd, name, ARRAYSIZE(name));
    if (_wcsicmp(name, L"EDIT") == 0) reinterpret_cast<std::vector<HWND>*>(param)->push_back(hwnd);
    return TRUE;
}

// The dialog's EDITs sorted by position: address, name, folder, host, port, user, password. In SMB
// mode the FTP edits are hidden, so only the address field is listed.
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
        for (HWND e : edits) if (IsWindowVisible(e)) visible.push_back(e);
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
        return index < edits.size() && edits.size() == (index == 0 ? edits.size() : 7) ? edits[index] : nullptr;
    }
    HWND address() const { return At(0); }
    HWND name() const { return At(1); }
    HWND path() const { return At(2); }
    HWND host() const { return At(3); }
    HWND port() const { return At(4); }
    HWND user() const { return At(5); }
    HWND pass() const { return At(6); }
    float scale() const {
        RECT r{};
        GetWindowRect(hwnd, &r);
        return static_cast<float>(r.right - r.left) / 520.0f;
    }
    float height_dip() const {
        RECT r{};
        GetWindowRect(hwnd, &r);
        return static_cast<float>(r.bottom - r.top) / scale();
    }
    int visible_edits() const {
        int n = 0;
        for (HWND e : All()) n += IsWindowVisible(e) ? 1 : 0;
        return n;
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
        if (dialog.hwnd && IsWindowVisible(dialog.hwnd) && dialog.All().size() >= 1 && dialog.visible_edits() >= 1) {
            SleepMs(200);
            return true;
        }
        SleepMs(50);
    }
    return false;
}
void SetText(HWND edit, const std::wstring& text) { SendMessageW(edit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(text.c_str())); }

void ClickDip(const Dialog& d, float x, float y) {
    const float s = d.scale();
    const LPARAM lp = MAKELPARAM(static_cast<int>(x * s + 0.5f), static_cast<int>(y * s + 0.5f));
    SendMessageW(d.hwnd, WM_MOUSEMOVE, 0, lp);
    SendMessageW(d.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lp);
    SendMessageW(d.hwnd, WM_LBUTTONUP, 0, lp);
}

void Enter(HWND edit) { SendMessageW(edit, WM_KEYDOWN, VK_RETURN, 0); }

void Capture(const Dialog& d, const wchar_t* name) {
    if (g_capture_dir.empty()) return;
    // PrintWindow asks DWM for the composed surface of this window.
    RECT r{};
    GetWindowRect(d.hwnd, &r);
    const int w = r.right - r.left, h = r.bottom - r.top;
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(mem, bmp);
    const BOOL ok = PrintWindow(d.hwnd, mem, 2 /*PW_RENDERFULLCONTENT*/);
    if (ok && bits) {
        BITMAPFILEHEADER fh{0x4D42, static_cast<DWORD>(sizeof(fh) + sizeof(bi.bmiHeader) + w * h * 4), 0, 0,
                            static_cast<DWORD>(sizeof(fh) + sizeof(bi.bmiHeader))};
        const std::wstring path = g_capture_dir + L"\\" + name + L".bmp";
        FILE* f = nullptr;
        if (_wfopen_s(&f, path.c_str(), L"wb") == 0 && f) {
            BITMAPINFOHEADER header = bi.bmiHeader;
            fwrite(&fh, sizeof(fh), 1, f);
            fwrite(&header, sizeof(header), 1, f);
            fwrite(bits, 4, static_cast<size_t>(w) * h, f);
            fclose(f);
        }
    }
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
}

ConnectServerPreview Preview(const std::wstring& text) {
    ConnectServerPreview preview;
    const auto address = pulse::app::ParseServerAddress(text, true);
    if (address.kind == pulse::app::ServerAddressKind::Ftp) {
        preview.ok = true;
        preview.ftp = true;
        preview.text = L"ftp ok";
    } else if (address.kind == pulse::app::ServerAddressKind::Server || address.kind == pulse::app::ServerAddressKind::Share) {
        preview.ok = true;
        preview.text = address.unc;
        preview.can_map = false;
    }
    return preview;
}

// Scripted sign-in: "cert" is untrusted until the key below is pinned, "auth" refuses, else ok.
const wchar_t kPin[] = L"AbCdEfGhIjKlMnOpQrStUvWxYz0123456789+/AbCdE=";
std::atomic<int> g_probe_calls{0};
std::wstring g_probe_mode = L"ok";
ConnectServerFtpForm g_probe_last;

ConnectServerFtpProbe Probe(const ConnectServerFtpForm& form, const std::atomic_bool&) {
    ++g_probe_calls;
    g_probe_last = form;
    SleepMs(80);
    ConnectServerFtpProbe answer;
    if (g_probe_mode == L"cert" && form.pin_sha256 != kPin) {
        answer.state = ConnectServerFtpProbe::State::CertUntrusted;
        answer.cert_pin = kPin;
    } else if (g_probe_mode == L"auth") {
        answer.state = ConnectServerFtpProbe::State::Failed;
        answer.text = L"Sign-in failed: 530 Login incorrect.";
    } else {
        answer.state = ConnectServerFtpProbe::State::Ok;
        answer.text = L"Connected. Current folder: /";
    }
    return answer;
}

ConnectServerDialogSpec BaseSpec() {
    ConnectServerDialogSpec spec;
    spec.title = L"Connect";
    spec.label = L"Server address";
    spec.confirm_text = L"Connect";
    spec.initial_text = L"\\\\";
    spec.preview = Preview;
    spec.ftp_probe = Probe;
    spec.pin = true;
    return spec;
}

// Runs the dialog on this thread while `script` drives it from another one; both on the isolated desktop.
ConnectServerDialogResult Run(const ConnectServerDialogSpec& spec, const std::function<void(Dialog&)>& script) {
    std::thread driver([&] {
        SetThreadDesktop(g_desktop);
        Dialog dialog;
        if (!WaitDialog(dialog)) {
            Check(false, "dialog window appeared");
            if (HWND stray = FindWindowW(L"PulseConnectServerWindow", nullptr)) PostMessageW(stray, WM_CLOSE, 0, 0);
            return;
        }
        script(dialog);
        if (IsWindow(dialog.hwnd)) PostMessageW(dialog.hwnd, WM_CLOSE, 0, 0);
    });
    const ConnectServerDialogResult result =
        pulse::ui::ShowConnectServerDialog(nullptr, spec, false, D2D1::ColorF(0.0f, 0.47f, 0.83f));
    driver.join();
    return result;
}

bool Near(float a, float b) { return a > b - 2.0f && a < b + 2.0f; }

void TestSmbUnchanged() {
    std::printf("== SMB address keeps the SMB layout\n");
    const auto result = Run(BaseSpec(), [](Dialog& d) {
        Check(Near(d.height_dip(), 372.0f), "SMB window is the original height");
        Check(d.visible_edits() == 1, "only the address field is shown");
        SetText(d.address(), L"\\\\nas\\share");
        SleepMs(100);
        Check(d.visible_edits() == 1 && Near(d.height_dip(), 372.0f), "a UNC address stays in SMB mode");
        Enter(d.address());
    });
    Check(result.accepted && !result.ftp && result.text == L"\\\\nas\\share", "SMB accepts with the typed address and no FTP form");
}

void TestFtpFieldsAndSync() {
    std::printf("== ftp:// opens the FTP fields and keeps form and address in step\n");
    g_probe_mode = L"ok";
    g_probe_calls = 0;
    const auto result = Run(BaseSpec(), [](Dialog& d) {
        SetText(d.address(), L"ftp://alice@127.0.0.1:2121/\u6D4B\u8BD5\u76EE\u5F55");
        SleepMs(150);
        Check(d.visible_edits() == 7, "all seven fields are shown for an ftp:// address");
        Check(Near(d.height_dip(), 500.0f), "window grows to the FTP height");
        Check(TextOf(d.host()) == L"127.0.0.1", "host filled from the address");
        Check(TextOf(d.user()) == L"alice", "user filled from the address");
        Check(TextOf(d.port()) == L"2121", "port filled from the address");
        Check(TextOf(d.path()) == L"/\u6D4B\u8BD5\u76EE\u5F55", "start folder filled from the address");
        Check(TextOf(d.name()) == L"127.0.0.1", "display name follows the host");
        Capture(d, L"ftp_fields");

        // Encryption chips: implicit rewrites the scheme, keeps a custom port.
        ClickDip(d, 324, 313);
        SleepMs(100);
        Check(TextOf(d.address()).rfind(L"ftps://alice@127.0.0.1:2121", 0) == 0, "implicit TLS shows ftps:// in the address");
        ClickDip(d, 198, 313);  // explicit
        SleepMs(100);
        Check(TextOf(d.address()).rfind(L"ftps://alice@127.0.0.1:2121", 0) == 0, "explicit TLS also shows ftps://");
        ClickDip(d, 120, 313);  // none
        SleepMs(100);
        Check(TextOf(d.address()).rfind(L"ftp://alice@127.0.0.1:2121", 0) == 0, "no encryption shows ftp://");
        SetText(d.port(), L"21");
        ClickDip(d, 324, 313);  // implicit: port 21 is the old default, so it follows to 990
        SleepMs(100);
        Check(TextOf(d.port()) == L"990", "port follows the default when it was the default");
        ClickDip(d, 120, 313);
        SleepMs(100);
        Check(TextOf(d.port()) == L"21", "and back to 21");

        // Anonymous locks the account fields and drops the user from the address.
        SetText(d.pass(), L"secret");
        ClickDip(d, 40, 346);
        SleepMs(100);
        Check(TextOf(d.user()) == L"anonymous" && TextOf(d.pass()).empty(), "anonymous fixes the user and clears the password");
        Check(TextOf(d.address()).find(L"alice@") == std::wstring::npos, "anonymous address has no user");
        ClickDip(d, 40, 346);
        SleepMs(100);
        Check(TextOf(d.user()) == L"alice", "unchecking anonymous restores the user");

        // Typing in the form rewrites the address.
        SetText(d.host(), L"files.example.org");
        SleepMs(100);
        Check(TextOf(d.address()).find(L"files.example.org") != std::wstring::npos, "host edit rewrites the address");
        Check(TextOf(d.name()) == L"files.example.org", "display name keeps following the host");

        // Back to SMB hides the form.
        SetText(d.address(), L"\\\\nas\\share");
        SleepMs(150);
        Check(d.visible_edits() == 1 && Near(d.height_dip(), 372.0f), "a UNC address closes the FTP fields");
        SetText(d.address(), L"ftp://bob@10.0.0.5/");
        SleepMs(150);
        Check(d.visible_edits() == 7 && TextOf(d.user()) == L"bob", "and ftp:// opens them again");
        SetText(d.pass(), L"pw");
        Enter(d.host());
        SleepMs(500);  // the sign-in runs on a worker thread
    });
    Check(g_probe_calls == 1, "连接 signs in once before closing");
    Check(result.accepted && result.ftp, "ftp accepted as an FTP connection");
    Check(result.ftp_form.host == L"10.0.0.5" && result.ftp_form.user == L"bob" && result.ftp_form.password == L"pw",
          "form carries host, user and password");
    Check(result.ftp_form.port == 21 && result.ftp_form.security == 0 && !result.ftp_form.anonymous &&
              result.ftp_form.passive && result.ftp_form.start_path == L"/",
          "form carries port, encryption, passive and start folder");
    Check(result.pin, "连接后固定 stays on for FTP");
}

void TestCertificateTrust() {
    std::printf("== an untrusted certificate is shown and pinned on 信任并继续\n");
    g_probe_mode = L"cert";
    g_probe_calls = 0;
    const auto result = Run(BaseSpec(), [](Dialog& d) {
        SetText(d.address(), L"ftps://pulse@127.0.0.1/");
        SleepMs(120);
        SetText(d.pass(), L"pw");
        Enter(d.pass());
        SleepMs(500);
        Check(IsWindow(d.hwnd), "dialog stays open while the certificate waits for a decision");
        Check(g_probe_calls == 1, "one sign-in attempt so far");
        Capture(d, L"ftp_cert");
        // 信任并继续 sits at the left of the footer.
        ClickDip(d, 95, d.height_dip() - 32);
        SleepMs(600);
    });
    Check(g_probe_calls == 2, "trusting retries the sign-in");
    Check(g_probe_last.pin_sha256 == kPin, "the retry carries the pinned public key");
    Check(result.accepted && result.ftp && result.ftp_form.pin_sha256 == kPin, "accepted with pin_sha256 for the saved record");
    Check(result.ftp_form.security == 2, "ftps:// means implicit TLS");
}

void TestCertificateRefusedByCancel() {
    std::printf("== cancel after the certificate prompt pins nothing\n");
    g_probe_mode = L"cert";
    const auto result = Run(BaseSpec(), [](Dialog& d) {
        SetText(d.address(), L"ftps://pulse@127.0.0.1/");
        SleepMs(120);
        Enter(d.host());
        SleepMs(500);
        ClickDip(d, 520 - 156, d.height_dip() - 32);  // 取消
        SleepMs(150);
    });
    Check(!result.accepted && !result.ftp, "cancel returns nothing to save");
}

void TestLoginFailureStaysInDialog() {
    std::printf("== a refused login is answered in the dialog\n");
    g_probe_mode = L"auth";
    g_probe_calls = 0;
    const auto result = Run(BaseSpec(), [](Dialog& d) {
        SetText(d.address(), L"ftp://carol@127.0.0.1/");
        SleepMs(120);
        SetText(d.pass(), L"wrong");
        Enter(d.pass());
        SleepMs(500);
        Check(IsWindow(d.hwnd), "dialog stays open after a 530");
        Check(g_probe_calls == 1, "one attempt");
        Capture(d, L"ftp_auth_failed");
        // Fix the password and try again through the 连接 button.
        g_probe_mode = L"ok";
        SetText(d.pass(), L"right");
        ClickDip(d, 520 - 64, d.height_dip() - 32);
        SleepMs(500);
    });
    Check(g_probe_calls == 2, "the retry signs in again");
    Check(result.accepted && result.ftp && result.ftp_form.password == L"right", "accepted with the corrected password");
}

void TestTestConnectionButton() {
    std::printf("== 测试连接 reports without closing\n");
    g_probe_mode = L"ok";
    g_probe_calls = 0;
    const auto result = Run(BaseSpec(), [](Dialog& d) {
        SetText(d.address(), L"ftp://dave@127.0.0.1/");
        SleepMs(120);
        ClickDip(d, 420, 378);
        SleepMs(500);
        Check(IsWindow(d.hwnd) && g_probe_calls == 1, "测试连接 signs in once and keeps the dialog open");
        Capture(d, L"ftp_test_ok");
    });
    Check(!result.accepted, "closing after a test does not accept");
}

void TestEditMode() {
    std::printf("== edit mode opens in FTP mode and saves without signing in\n");
    g_probe_calls = 0;
    ConnectServerDialogSpec spec = BaseSpec();
    spec.initial_text.clear();
    spec.title = L"Edit FTP connection";
    spec.confirm_text = L"Save";
    ConnectServerFtpForm form;
    form.name = L"Office NAS";
    form.host = L"nas.local";
    form.port = 990;
    form.security = 2;
    form.user = L"erin";
    form.passive = false;
    form.remember_password = true;
    form.start_path = L"/docs";
    form.pin_sha256 = kPin;
    form.record_id = L"a1b2c3d4e5f6";
    spec.ftp_initial = form;
    spec.ftp_edit = true;
    spec.pin = false;
    const auto result = Run(spec, [](Dialog& d) {
        Check(d.visible_edits() == 7 && Near(d.height_dip(), 500.0f), "opens with the FTP fields");
        Check(TextOf(d.address()) == L"ftps://erin@nas.local/docs", "address is built from the saved record (default port omitted)");
        Check(TextOf(d.name()) == L"Office NAS" && TextOf(d.port()) == L"990" && TextOf(d.user()) == L"erin" &&
                  TextOf(d.path()) == L"/docs",
              "fields are filled from the saved record");
        Check(TextOf(d.pass()).empty(), "the saved password is never shown");
        SleepMs(600);
        Capture(d, L"ftp_edit");
        SetText(d.name(), L"Renamed NAS");
        Enter(d.host());
    });
    Check(g_probe_calls == 0, "edit mode does not sign in");
    Check(result.accepted && result.ftp && result.ftp_form.record_id == L"a1b2c3d4e5f6", "keeps the record id for the replace");
    Check(result.ftp_form.name == L"Renamed NAS" && result.ftp_form.pin_sha256 == kPin && !result.ftp_form.passive &&
              result.ftp_form.remember_password && result.ftp_form.security == 2,
          "edited name, kept pin, passive, remember and encryption");
    Check(!result.pin, "pinned flag follows the record");

    std::printf("== changing the host drops the old pin\n");
    const auto moved = Run(spec, [](Dialog& d) {
        SetText(d.host(), L"other.local");
        SleepMs(100);
        Enter(d.host());
    });
    Check(moved.accepted && moved.ftp_form.pin_sha256.empty(), "a different host does not inherit the trusted key");
}

void TestAddressBarPrefill() {
    std::printf("== a typed address with a user but no password pre-fills the dialog\n");
    g_probe_mode = L"ok";
    ConnectServerDialogSpec spec = BaseSpec();
    spec.initial_text.clear();
    ConnectServerFtpForm form;
    form.name = L"127.0.0.1";
    form.host = L"127.0.0.1";
    form.user = L"user";
    form.start_path = L"/\u6D4B\u8BD5\u76EE\u5F55";
    spec.ftp_initial = form;
    const auto result = Run(spec, [](Dialog& d) {
        Check(TextOf(d.address()) == L"ftp://user@127.0.0.1/\u6D4B\u8BD5\u76EE\u5F55", "address pre-filled from what was typed");
        Check(TextOf(d.user()) == L"user" && TextOf(d.pass()).empty(), "user pre-filled, password empty");
        SetText(d.pass(), L"pw");
        Enter(d.pass());
        SleepMs(400);
    });
    Check(result.accepted && result.ftp && result.ftp_form.start_path == L"/\u6D4B\u8BD5\u76EE\u5F55" &&
              result.ftp_form.password == L"pw",
          "accepts with the typed folder and the entered password");
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc > 1) g_capture_dir = argv[1];
    // Never switch the interactive desktop or write fixture/user files.
    HDESK original = GetThreadDesktop(GetCurrentThreadId());
    const std::wstring name = L"PulseConnectDialog_" + std::to_wstring(GetCurrentProcessId());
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

    TestSmbUnchanged();
    TestFtpFieldsAndSync();
    TestCertificateTrust();
    TestCertificateRefusedByCancel();
    TestLoginFailureStaysInDialog();
    TestTestConnectionButton();
    TestEditMode();
    TestAddressBarPrefill();

    CoUninitialize();
    SetThreadDesktop(original);
    CloseDesktop(g_desktop);
    std::printf("pulse_connect_server_dialog_test: %d passed, %d failed\n", g_passes, g_failures);
    return g_failures ? 1 : 0;
}
