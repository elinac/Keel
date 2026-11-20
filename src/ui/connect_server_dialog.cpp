// connect_server_dialog.cpp - see connect_server_dialog.h. Same window
// pattern as batch_rename_dialog: composed popup, hosted EDITs (the address field, and the
// FTP fields when the address is ftp:// / ftps://), own loop.
#include "edit_host.h"
#include "../common/windows_compat.h"
#include "connect_server_dialog.h"
#include "FluentTokens.h"
#include "fluent_components.h"
#include "typography.h"
#include "ui_compositor.h"
#include "window_helpers.h"
#include "../app/server_address.h"
#include "../common/localization.h"

#include <commctrl.h>
#include <windowsx.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cwchar>
#include <cwctype>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace pulse::ui {
namespace {

constexpr wchar_t kClass[] = L"PulseConnectServerWindow";
constexpr float kDlgW = 520.0f;
constexpr float kConnectH = 372.0f;
constexpr float kFtpH = 500.0f;
constexpr float kRenameH = 212.0f;
constexpr int kMaxSuggestions = 4;
constexpr int kMaxLetters = 5;
constexpr UINT kMsgProbeDone = WM_APP + 41;

// Hit ids.
constexpr int kHitConfirm = 1, kHitCancel = 2, kHitClose = 3, kHitPin = 4, kHitMap = 5, kHitField = 10;
constexpr int kHitFtpField = 11;  // + EditId index (kName..kPass)
constexpr int kHitSuggestion = 20, kHitLetter = 30;
constexpr int kHitFtpAnonymous = 40, kHitFtpPassive = 41, kHitFtpRemember = 42, kHitFtpTest = 43,
              kHitFtpTrust = 44, kHitFtpEncryption = 45;  // + 0..2

// Hosted edits. kAddress is the one every mode has; the rest exist for FTP.
enum EditId { kAddress = 0, kName, kPath, kHost, kPort, kUser, kPass, kFieldCount };
// Tab order follows the picture: name, folder / host, port / user, password.
constexpr std::array<EditId, kFieldCount> kTabOrder = {kAddress, kName, kPath, kHost, kPort, kUser, kPass};

D2D1_RECT_F Rect(float scale, float x, float y, float width, float height) {
    return pulse::ui::DipRect(scale, x, y, width, height);
}

bool StartsWithNoCase(const std::wstring& text, const wchar_t* prefix) {
    size_t i = 0;
    while (std::iswspace(i < text.size() ? text[i] : L'x')) ++i;
    const size_t n = wcslen(prefix);
    return text.size() >= i + n && _wcsnicmp(text.c_str() + i, prefix, n) == 0;
}

bool IsFtpText(const std::wstring& text) {
    return StartsWithNoCase(text, L"ftp://") || StartsWithNoCase(text, L"ftps://");
}

std::wstring Trim(std::wstring text) {
    while (!text.empty() && std::iswspace(text.front())) text.erase(text.begin());
    while (!text.empty() && std::iswspace(text.back())) text.pop_back();
    return text;
}

// Only what would be misread inside ftp://user@host:port/path is escaped; the address parser
// decodes %XX, everything else (中文 ...) stays readable.
std::wstring Escape(const std::wstring& text, const wchar_t* specials) {
    std::wstring out;
    for (const wchar_t c : text) {
        if (c <= L' ' || wcschr(specials, c)) {
            wchar_t hex[8]{};
            swprintf_s(hex, L"%%%02X", static_cast<unsigned>(c));
            out += hex;
        } else {
            out += c;
        }
    }
    return out;
}

uint16_t DefaultPort(uint8_t security) { return security == 2 ? 990 : 21; }

// 0 when the text is not a usable port; an empty field means the default.
uint16_t ParsePort(const std::wstring& text, uint8_t security) {
    const std::wstring value = Trim(text);
    if (value.empty()) return DefaultPort(security);
    if (value.size() > 5) return 0;
    unsigned port = 0;
    for (const wchar_t c : value) {
        if (c < L'0' || c > L'9') return 0;
        port = port * 10 + static_cast<unsigned>(c - L'0');
    }
    return port >= 1 && port <= 65535 ? static_cast<uint16_t>(port) : 0;
}

std::wstring FormatText(l10n::StringId id, const std::wstring& value) {
    wchar_t buffer[1024]{};
    swprintf_s(buffer, l10n::Get(id).c_str(), value.c_str());
    return buffer;
}

// What a worker thread and the window share; the window clears hwnd when it goes away.
struct ProbeJob {
    std::mutex mutex;
    HWND hwnd = nullptr;
    std::atomic_bool cancel{false};
    ConnectServerFtpProbe result;
    uint32_t serial = 0;
};

class ConnectServerWindow {
public:
    ConnectServerDialogResult Show(HWND owner, const ConnectServerDialogSpec& spec, bool dark, D2D1_COLOR_F accent) {
        owner_ = owner;
        spec_ = spec;
        dark_ = dark;
        accent_ = accent;
        pin_ = spec.pin;
        if (spec_.free_letters.size() > static_cast<size_t>(kMaxLetters)) spec_.free_letters.resize(kMaxLetters);
        letter_ = spec_.free_letters.empty() ? 0 : spec_.free_letters.front();
        if (!spec_.rename && spec_.ftp_initial) {
            form_ = *spec_.ftp_initial;
            ftp_mode_ = true;
            name_auto_ = form_.name.empty() || form_.name == form_.host;
            pin_key_ = IdentityKey(form_.host, form_.port, form_.security);
        }
        height_ = spec_.rename ? kRenameH : (ftp_mode_ ? kFtpH : kConnectH);
        scale_ = static_cast<float>(pulse::compat::WindowDpi(owner ? owner : GetDesktopWindow())) / 96.0f;
        result_ = {};
        job_ = std::make_shared<ProbeJob>();

        WNDCLASSEXW wc{ sizeof(wc) };
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpfnWndProc = WndProc;
        wc.lpszClassName = kClass;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        if (!GetClassInfoExW(wc.hInstance, kClass, &wc)) RegisterClassExW(&wc);

        const int width = static_cast<int>(kDlgW * scale_);
        const int height = static_cast<int>(height_ * scale_);
        hwnd_ = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP, kClass, spec_.title.c_str(),
            WS_POPUP | WS_THICKFRAME | WS_SYSMENU,
            CW_USEDEFAULT, CW_USEDEFAULT, width, height, owner, nullptr, wc.hInstance, this);
        if (!hwnd_) return result_;
        pulse::ui::CenterOwnedWindow(hwnd_, owner_, width, height);
        if (owner_) EnableWindow(owner_, FALSE);
        ShowWindow(hwnd_, SW_SHOW);
        LayoutEdits();
        ReapplyEditText();
        SetForegroundWindow(hwnd_);
        if (edits_[kAddress]) {
            focus_edit_ = edits_[kAddress];
            SetFocus(edits_[kAddress]);
            const int n = GetWindowTextLengthW(edits_[kAddress]);
            if (spec_.rename) SendMessageW(edits_[kAddress], EM_SETSEL, 0, n);
            else SendMessageW(edits_[kAddress], EM_SETSEL, n, n);
        }

        MSG message{};
        while (!done_ && GetMessageW(&message, nullptr, 0, 0) > 0) {
            if (!IsOurEdit(message.hwnd) && IsDialogMessageW(hwnd_, &message)) continue;
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        done_ = true;
        ReleaseProbe();
        if (IsWindow(hwnd_)) HideComposedDialog(hwnd_, owner_);
        DestroyEdits();
        if (IsWindow(hwnd_)) DestroyWindow(hwnd_);
        hwnd_ = nullptr;
        if (owner_) EnableWindow(owner_, TRUE);
        return result_;
    }

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
        auto* self = reinterpret_cast<ConnectServerWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            const auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
            self = static_cast<ConnectServerWindow*>(create->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            self->hwnd_ = hwnd;
        }
        return self ? self->Handle(message, wparam, lparam) : DefWindowProcW(hwnd, message, wparam, lparam);
    }

    D2D1_RECT_F CloseRect() const { return Rect(scale_, kDlgW - 46, 0, 46, 36); }
    D2D1_RECT_F LabelRect() const { return Rect(scale_, 20, 50, 480, 20); }
    D2D1_RECT_F Field() const { return Rect(scale_, 20, 72, 480, 34); }
    D2D1_RECT_F PreviewRect() const { return Rect(scale_, 20, 110, 480, 22); }
    D2D1_RECT_F NoteRect() const { return Rect(scale_, 20, 112, 480, 44); }
    D2D1_RECT_F SuggestRow(int i) const { return Rect(scale_, 20, 138 + 28.0f * static_cast<float>(i), 480, 28); }
    D2D1_RECT_F PinRect() const { return ftp_mode_ ? Rect(scale_, 20, 366, 300, 24) : Rect(scale_, 20, 264, 320, 24); }
    D2D1_RECT_F MapRect() const { return Rect(scale_, 20, 296, 200, 24); }
    D2D1_RECT_F LetterRect(int i) const { return Rect(scale_, 230 + 50.0f * static_cast<float>(i), 295, 44, 26); }
    D2D1_RECT_F CancelRect() const { return Rect(scale_, kDlgW - 196, height_ - 48, 80, 32); }
    D2D1_RECT_F ConfirmRect() const { return Rect(scale_, kDlgW - 108, height_ - 48, 88, 32); }

    // FTP form: label above a 30 DIP field, two columns, then encryption, options, test, status.
    D2D1_RECT_F FtpFieldRect(EditId field) const {
        switch (field) {
        case kName: return Rect(scale_, 20, 154, 236, 30);
        case kPath: return Rect(scale_, 264, 154, 236, 30);
        case kHost: return Rect(scale_, 20, 208, 360, 30);
        case kPort: return Rect(scale_, 392, 208, 108, 30);
        case kUser: return Rect(scale_, 20, 262, 236, 30);
        case kPass: return Rect(scale_, 264, 262, 236, 30);
        default: return Field();
        }
    }
    D2D1_RECT_F RectFor(EditId field) const { return field == kAddress ? Field() : FtpFieldRect(field); }
    D2D1_RECT_F FtpLabelRect(EditId field) const {
        const D2D1_RECT_F cell = FtpFieldRect(field);
        return D2D1::RectF(cell.left, cell.top - 18.0f * scale_, cell.right, cell.top - 2.0f * scale_);
    }
    D2D1_RECT_F EncryptionLabelRect() const { return Rect(scale_, 20, 300, 60, 26); }
    D2D1_RECT_F EncryptionRect(int i) const {
        static constexpr float kX[3] = {84, 162, 272};
        static constexpr float kW[3] = {72, 104, 104};
        return Rect(scale_, kX[i], 300, kW[i], 26);
    }
    D2D1_RECT_F AnonymousRect() const { return Rect(scale_, 20, 334, 140, 24); }
    D2D1_RECT_F PassiveRect() const { return Rect(scale_, 170, 334, 150, 24); }
    D2D1_RECT_F RememberRect() const { return Rect(scale_, 330, 334, 170, 24); }
    D2D1_RECT_F TestRect() const { return Rect(scale_, 340, 362, 160, 32); }
    D2D1_RECT_F StatusRect() const { return Rect(scale_, 20, 402, 480, 48); }
    D2D1_RECT_F TrustRect() const { return Rect(scale_, 20, height_ - 48, 150, 32); }

    bool IsOurEdit(HWND hwnd) const {
        if (!hwnd) return false;
        for (const HWND edit : edits_) if (edit == hwnd) return true;
        return false;
    }
    EditId FieldOf(HWND hwnd) const {
        for (int i = 0; i < kFieldCount; ++i) if (edits_[i] == hwnd) return static_cast<EditId>(i);
        return kFieldCount;
    }
    bool FieldVisible(EditId field) const { return field == kAddress || (ftp_mode_ && !spec_.rename); }
    bool FieldEditable(EditId field) const {
        if (field == kUser || field == kPass) return !form_.anonymous;
        return true;
    }

    bool MapEnabled() const { return preview_.can_map && !spec_.free_letters.empty(); }
    bool FtpActive() const { return ftp_mode_ && !spec_.rename; }
    uint16_t CurrentPort() const { return ParsePort(EditText(kPort), form_.security); }
    bool FtpFormValid() const {
        if (Trim(EditText(kHost)).empty() || CurrentPort() == 0) return false;
        return form_.anonymous || !Trim(EditText(kUser)).empty();
    }
    bool CanConfirm() const {
        if (spec_.rename) return true;
        if (FtpActive()) return FtpFormValid() && (!spec_.preview || preview_.ok) && !busy_;
        return preview_.ok;
    }
    D2D1_COLOR_F EditForeground() const { return ColorFromRef(EditTextColor(dark_)); }
    D2D1_COLOR_F EditBackground() const { return ColorFromRef(EditBackColor(dark_)); }

    void CreateEdits() {
        for (int i = 0; i < kFieldCount; ++i) {
            if (spec_.rename && i != kAddress) continue;
            const std::wstring initial = i == kAddress ? spec_.initial_text : std::wstring();
            edits_[i] = CreateChildEdit(hwnd_, initial.c_str(), i == kPass ? ES_PASSWORD : 0);
            if (!edits_[i]) continue;
            SetWindowTheme(edits_[i], L"", L"");
            if (font_) SendMessageW(edits_[i], WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
            SetWindowSubclass(edits_[i], EditProc, 1, reinterpret_cast<DWORD_PTR>(this));
        }
    }

    void LayoutEdits() {
        if (done_ || !hwnd_) return;
        for (int i = 0; i < kFieldCount; ++i) LayoutEdit(static_cast<EditId>(i));
    }

    void LayoutEdit(EditId field) {
        HWND edit = edits_[field];
        if (!edit) return;
        if (!FieldVisible(field)) {
            if (IsWindowVisible(edit)) SetWindowPos(edit, nullptr, 0, 0, 0, 0,
                                                    SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            return;
        }
        const D2D1_RECT_F cell = RectFor(field);
        POINT pt{ static_cast<int>(std::lround(cell.left + 10.0f * scale_)), static_cast<int>(std::lround(cell.top)) };
        const int w = std::max(40, static_cast<int>(std::lround(cell.right - cell.left - 20.0f * scale_)));
        const int cell_h = std::max(18, static_cast<int>(std::lround(cell.bottom - cell.top)));
        const int line_h = EditLineHeight(edit, font_, cell_h);
        pt.y += std::max(0, (cell_h - line_h) / 2);
        RECT previous{};
        GetWindowRect(edit, &previous);
        MapWindowPoints(nullptr, hwnd_, reinterpret_cast<POINT*>(&previous), 2);
        const bool surface_changed = !IsWindowVisible(edit) || previous.left != pt.x || previous.top != pt.y ||
            previous.right - previous.left != w || previous.bottom - previous.top != line_h;
        SetWindowPos(edit, HWND_TOP, pt.x, pt.y, w, line_h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        if (surface_changed)
            PresentChildEdit(compositor_, compositor_.TextFormat(), EditForeground(), EditBackground(), edit);
    }

    // Text put into an edit before the window was first shown is not drawn: set it once more.
    void ReapplyEditText() {
        for (int i = kName; i < kFieldCount; ++i) {
            const HWND edit = edits_[i];
            if (!edit || !FieldVisible(static_cast<EditId>(i)) || GetWindowTextLengthW(edit) == 0) continue;
            const std::wstring text = EditText(static_cast<EditId>(i));
            const bool was = syncing_;
            syncing_ = true;
            SetWindowTextW(edit, text.c_str());
            syncing_ = was;
        }
    }

    void DestroyEdits() {
        for (HWND& edit : edits_) {
            if (edit) { DestroyWindow(edit); edit = nullptr; }
        }
        focus_edit_ = nullptr;
    }

    std::wstring EditText(EditId field) const {
        const HWND edit = edits_[field];
        if (!edit) return {};
        const int n = GetWindowTextLengthW(edit);
        std::wstring text(static_cast<size_t>(n), L'\0');
        if (n > 0) GetWindowTextW(edit, text.data(), n + 1);
        return text;
    }
    std::wstring EditText() const { return EditText(kAddress); }

    // Programmatic text: does not count as the user editing that field.
    void SetFieldText(EditId field, const std::wstring& text) {
        const HWND edit = edits_[field];
        if (!edit || EditText(field) == text) return;
        const bool was = syncing_;
        syncing_ = true;
        SetWindowTextW(edit, text.c_str());
        syncing_ = was;
    }

    void Sync() {
        const std::wstring text = EditText();
        preview_ = spec_.preview && !spec_.rename ? spec_.preview(text) : ConnectServerPreview{};
        suggestions_.clear();
        if (spec_.suggestions && !spec_.rename && !FtpActive()) suggestions_ = spec_.suggestions(text);
        if (suggestions_.size() > static_cast<size_t>(kMaxSuggestions)) suggestions_.resize(kMaxSuggestions);
        selected_ = -1;
    }

    void SetText(const std::wstring& text) {
        if (!edits_[kAddress]) return;
        SetWindowTextW(edits_[kAddress], text.c_str());  // EN_CHANGE syncs
        const int n = static_cast<int>(text.size());
        SendMessageW(edits_[kAddress], EM_SETSEL, n, n);
        SetFocus(edits_[kAddress]);
    }

    void MoveSelection(int delta) {
        const int count = static_cast<int>(suggestions_.size());
        if (count == 0) return;
        selected_ = selected_ < 0 ? (delta > 0 ? 0 : count - 1) : (selected_ + delta + count) % count;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    // ---- FTP form <-> address -------------------------------------------------------------

    static std::wstring IdentityKey(const std::wstring& host, uint16_t port, uint8_t security) {
        std::wstring key = host;
        for (auto& c : key) c = static_cast<wchar_t>(std::towlower(c));
        return key + L"|" + std::to_wstring(port) + L"|" + std::to_wstring(security);
    }

    ConnectServerFtpForm CollectForm() const {
        ConnectServerFtpForm form = form_;
        form.host = Trim(EditText(kHost));
        form.name = Trim(EditText(kName));
        if (form.name.empty()) form.name = form.host;
        form.port = CurrentPort() ? CurrentPort() : DefaultPort(form_.security);
        form.user = form_.anonymous ? std::wstring(L"anonymous") : Trim(EditText(kUser));
        form.password = form_.anonymous ? std::wstring() : EditText(kPass);
        std::wstring path = Trim(EditText(kPath));
        if (path.empty() || path.front() != L'/') path.insert(path.begin(), L'/');
        form.start_path = path;
        // A pin belongs to one server: another host, port or encryption starts without it.
        if (pin_key_ != IdentityKey(form.host, form.port, form.security)) form.pin_sha256.clear();
        return form;
    }

    void LoadFormIntoEdits() {
        SetFieldText(kName, form_.name);
        SetFieldText(kHost, form_.host);
        SetFieldText(kPort, std::to_wstring(form_.port));
        SetFieldText(kUser, form_.anonymous ? std::wstring(L"anonymous") : form_.user);
        SetFieldText(kPass, std::wstring());
        SetFieldText(kPath, form_.start_path);
        ApplyReadOnly();
    }

    void ApplyReadOnly() {
        for (const EditId field : {kUser, kPass})
            if (edits_[field]) SendMessageW(edits_[field], EM_SETREADONLY, form_.anonymous ? TRUE : FALSE, 0);
    }

    // The address that stands for the form (what the address bar will show).
    std::wstring AddressFromForm() const {
        const std::wstring host = Trim(EditText(kHost));
        std::wstring url = form_.security == 0 ? L"ftp://" : L"ftps://";
        if (!form_.anonymous) {
            const std::wstring user = Trim(EditText(kUser));
            if (!user.empty()) url += Escape(user, L"%@:/?#") + L"@";
        }
        url += host;
        const uint16_t port = CurrentPort();
        if (port && port != DefaultPort(form_.security)) url += L":" + std::to_wstring(port);
        std::wstring path = Trim(EditText(kPath));
        while (!path.empty() && (path.front() == L'/' || path.front() == L'\\')) path.erase(path.begin());
        for (auto& c : path) if (c == L'\\') c = L'/';
        if (!path.empty()) url += L"/" + Escape(path, L"%?#");
        return url;
    }

    void ApplyFormToAddress() {
        SetFieldText(kAddress, AddressFromForm());
        Sync();
    }

    // The user typed in the address field: fill the form from it.
    void ApplyAddressToForm() {
        const pulse::app::ServerAddress address = pulse::app::ParseServerAddress(Trim(EditText()), true);
        if (address.kind != pulse::app::ServerAddressKind::Ftp) return;
        const bool tls_scheme = address.security == pulse::app::FtpSecurity::Implicit;
        // ftps:// means implicit unless the user chose explicit; ftp:// means none unless explicit.
        if (tls_scheme && form_.security == 0) form_.security = 2;
        else if (!tls_scheme && form_.security == 2) form_.security = 0;
        SetFieldText(kHost, address.host);
        form_.anonymous = address.user.empty() || _wcsicmp(address.user.c_str(), L"anonymous") == 0;
        if (!form_.anonymous) SetFieldText(kUser, address.user);
        else SetFieldText(kUser, L"anonymous");
        SetFieldText(kPort, std::to_wstring(address.port ? address.port : DefaultPort(form_.security)));
        SetFieldText(kPath, address.remote_path.empty() ? std::wstring(L"/") : L"/" + address.remote_path);
        if (name_auto_) SetFieldText(kName, address.host);
        if (!address.password.empty()) SetFieldText(kPass, address.password);
        ApplyReadOnly();
    }

    void SetFtpMode(bool on) {
        if (ftp_mode_ == on || spec_.rename) return;
        ftp_mode_ = on;
        ClearProbeState();
        if (on) {
            form_.anonymous = true;
            form_.security = 0;
            name_auto_ = true;
            LoadFormIntoEdits();
        }
        height_ = on ? kFtpH : kConnectH;
        if (hwnd_) {
            const int width = static_cast<int>(kDlgW * scale_);
            const int height = static_cast<int>(height_ * scale_);
            pulse::ui::CenterOwnedWindow(hwnd_, owner_, width, height);
        }
        LayoutEdits();
    }

    // The address edit changed (typing, or this window rewriting it from the form).
    void OnAddressChanged() {
        Sync();
        if (syncing_ || spec_.rename) return;
        const bool ftp = IsFtpText(EditText()) || preview_.ftp;
        const bool entering = ftp && !ftp_mode_;
        if (ftp) {
            if (entering) { form_ = ConnectServerFtpForm(); pin_key_.clear(); }
            SetFtpMode(true);
            if (entering) Sync();  // suggestions are off in FTP mode
            ApplyAddressToForm();
        } else if (ftp_mode_) {
            SetFtpMode(false);
            Sync();
        }
        ClearProbeResult();
    }

    void OnFormEdited(EditId field) {
        if (syncing_ || !FtpActive()) return;
        if (field == kName) name_auto_ = false;
        if (field == kHost && name_auto_) SetFieldText(kName, Trim(EditText(kHost)));
        ClearProbeResult();
        ApplyFormToAddress();
    }

    void SetSecurity(uint8_t security) {
        if (form_.security == security) return;
        const uint16_t old_default = DefaultPort(form_.security);
        const uint16_t port = CurrentPort();
        form_.security = security;
        if (port == old_default || Trim(EditText(kPort)).empty()) SetFieldText(kPort, std::to_wstring(DefaultPort(security)));
        ClearProbeResult();
        ApplyFormToAddress();
    }

    void SetAnonymous(bool anonymous) {
        if (form_.anonymous == anonymous) return;
        if (anonymous) saved_user_ = Trim(EditText(kUser));
        form_.anonymous = anonymous;
        SetFieldText(kUser, anonymous ? std::wstring(L"anonymous") : saved_user_);
        if (anonymous) SetFieldText(kPass, std::wstring());
        ApplyReadOnly();
        ClearProbeResult();
        ApplyFormToAddress();
    }

    // ---- Sign-in check ----------------------------------------------------------------------

    void ClearProbeResult() {
        probe_text_.clear();
        probe_failed_ = false;
        cert_pending_ = false;
        cert_pin_.clear();
    }

    void ClearProbeState() {
        ClearProbeResult();
        busy_ = false;
        if (job_) job_->cancel = true;
        job_ = std::make_shared<ProbeJob>();
    }

    void ReleaseProbe() {
        if (!job_) return;
        std::lock_guard<std::mutex> lock(job_->mutex);
        job_->hwnd = nullptr;
        job_->cancel = true;
    }

    void StartProbe(bool then_accept) {
        if (busy_ || !FtpActive() || !spec_.ftp_probe || !FtpFormValid()) return;
        ClearProbeResult();
        busy_ = true;
        then_accept_ = then_accept;
        probe_text_ = l10n::Get(l10n::StringId::FtpProbeBusy);
        auto job = std::make_shared<ProbeJob>();
        job->hwnd = hwnd_;
        job->serial = ++serial_;
        job_ = job;
        const ConnectServerFtpForm form = CollectForm();
        auto probe = spec_.ftp_probe;
        std::thread([job, form, probe] {
            ConnectServerFtpProbe answer = probe(form, job->cancel);
            std::lock_guard<std::mutex> lock(job->mutex);
            job->result = std::move(answer);
            if (job->hwnd) PostMessageW(job->hwnd, kMsgProbeDone, static_cast<WPARAM>(job->serial), 0);
        }).detach();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    void OnProbeDone(uint32_t serial) {
        if (done_ || !job_ || job_->serial != serial || !busy_) return;
        ConnectServerFtpProbe answer;
        {
            std::lock_guard<std::mutex> lock(job_->mutex);
            answer = job_->result;
        }
        busy_ = false;
        probe_text_.clear();
        switch (answer.state) {
        case ConnectServerFtpProbe::State::Ok:
            if (then_accept_) { Finish(); return; }
            probe_text_ = answer.text;
            probe_failed_ = false;
            break;
        case ConnectServerFtpProbe::State::CertUntrusted:
            cert_pending_ = true;
            cert_pin_ = answer.cert_pin;
            cert_mismatch_ = answer.cert_mismatch;
            break;
        case ConnectServerFtpProbe::State::Failed:
            probe_text_ = answer.text;
            probe_failed_ = true;
            break;
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    // 信任并继续: pin the shown key and sign in again, which now verifies against that key only.
    void TrustCertificate() {
        if (!cert_pending_ || busy_) return;
        form_.pin_sha256 = cert_pin_;
        pin_key_ = IdentityKey(Trim(EditText(kHost)), CurrentPort() ? CurrentPort() : DefaultPort(form_.security),
                               form_.security);
        const bool then_accept = then_accept_;
        cert_pending_ = false;
        StartProbe(then_accept);
        if (busy_) probe_text_ = l10n::Get(l10n::StringId::FtpCertTrusted);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    // ---- Completion -------------------------------------------------------------------------

    void Finish() {
        result_.accepted = true;
        result_.text = EditText();
        result_.pin = !spec_.rename && pin_;
        result_.map = !spec_.rename && !FtpActive() && map_ && MapEnabled() && letter_ != 0;
        result_.letter = result_.map ? letter_ : 0;
        if (FtpActive()) {
            result_.ftp = true;
            result_.ftp_form = CollectForm();
        }
        done_ = true;
        if (hwnd_) { HideComposedDialog(hwnd_, owner_); DestroyWindow(hwnd_); }
        PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0);  // wake the loop when a sent message got us here
    }

    void Complete(bool accepted) {
        if (accepted) {
            if (selected_ >= 0 && selected_ < static_cast<int>(suggestions_.size())) {
                const std::wstring path = suggestions_[static_cast<size_t>(selected_)].path;
                SetText(path);
                Sync();
            }
            if (!CanConfirm()) return;
            // 连接 signs in first: a wrong password or an untrusted certificate is answered here.
            if (FtpActive() && spec_.ftp_probe && !spec_.ftp_edit) { StartProbe(true); return; }
            Finish();
            return;
        }
        done_ = true;
        if (hwnd_) { HideComposedDialog(hwnd_, owner_); DestroyWindow(hwnd_); }
        PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0);  // wake the loop when a sent message got us here
    }

    void FocusNext(HWND from, bool backwards) {
        std::array<HWND, kFieldCount> order{};
        int count = 0;
        for (const EditId field : kTabOrder) {
            const HWND edit = edits_[field];
            if (edit && FieldVisible(field) && FieldEditable(field)) order[static_cast<size_t>(count++)] = edit;
        }
        if (count == 0) return;
        int at = -1;
        for (int i = 0; i < count; ++i) if (order[static_cast<size_t>(i)] == from) at = i;
        const int next = at < 0 ? 0 : (at + (backwards ? count - 1 : 1)) % count;
        SetFocus(order[static_cast<size_t>(next)]);
        SendMessageW(order[static_cast<size_t>(next)], EM_SETSEL, 0, -1);
    }

    static LRESULT CALLBACK EditProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, UINT_PTR, DWORD_PTR ref) {
        auto* self = reinterpret_cast<ConnectServerWindow*>(ref);
        if (!self) return DefSubclassProc(hwnd, msg, wparam, lparam);
        const bool address = hwnd == self->edits_[kAddress];
        switch (msg) {
        case WM_SETFOCUS:
            self->focus_edit_ = hwnd;
            break;
        case WM_KEYDOWN:
            if (wparam == VK_ESCAPE) {
                if (address && self->selected_ >= 0) { self->selected_ = -1; InvalidateRect(self->hwnd_, nullptr, FALSE); }
                else self->Complete(false);
                return 0;
            }
            if (wparam == VK_RETURN) { self->Complete(true); return 0; }
            if (address && wparam == VK_DOWN) { self->MoveSelection(1); return 0; }
            if (address && wparam == VK_UP) { self->MoveSelection(-1); return 0; }
            if (wparam == VK_TAB) {
                if (self->FtpActive()) self->FocusNext(hwnd, (GetKeyState(VK_SHIFT) & 0x8000) != 0);
                return 0;
            }
            break;
        case WM_CHAR:
            if (wparam == VK_RETURN || wparam == VK_ESCAPE || wparam == VK_TAB) return 0;
            break;
        }
        const bool focus_ring = msg == WM_SETFOCUS || msg == WM_KILLFOCUS || msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK;
        LRESULT result = 0;
        if (!HandleChildEditMessage(self->compositor_, self->compositor_.TextFormat(), self->EditForeground(),
                                    self->EditBackground(), EditBackBrush(self->edit_brush_), hwnd, msg, wparam,
                                    lparam, result)) {
            result = DefPresentedChildEditProc(self->compositor_, self->compositor_.TextFormat(), self->EditForeground(),
                                               self->EditBackground(), hwnd, msg, wparam, lparam);
        }
        if (focus_ring) InvalidateRect(self->hwnd_, nullptr, FALSE);
        return result;
    }

    int Hit(float x, float y) const {
        using pulse::ui::ContainsRect;
        if (ContainsRect(CloseRect(), x, y)) return kHitClose;
        if (ContainsRect(ConfirmRect(), x, y)) return kHitConfirm;
        if (ContainsRect(CancelRect(), x, y)) return kHitCancel;
        if (ContainsRect(Field(), x, y)) return kHitField;
        if (spec_.rename) return 0;
        if (FtpActive()) {
            if (cert_pending_ && !busy_ && ContainsRect(TrustRect(), x, y)) return kHitFtpTrust;
            for (int i = kName; i < kFieldCount; ++i)
                if (ContainsRect(FtpFieldRect(static_cast<EditId>(i)), x, y)) return kHitFtpField + i;
            for (int i = 0; i < 3; ++i)
                if (ContainsRect(EncryptionRect(i), x, y)) return kHitFtpEncryption + i;
            if (ContainsRect(AnonymousRect(), x, y)) return kHitFtpAnonymous;
            if (ContainsRect(PassiveRect(), x, y)) return kHitFtpPassive;
            if (ContainsRect(RememberRect(), x, y)) return kHitFtpRemember;
            if (ContainsRect(TestRect(), x, y)) return kHitFtpTest;
            if (ContainsRect(PinRect(), x, y)) return kHitPin;
            return 0;
        }
        for (int i = 0; i < static_cast<int>(suggestions_.size()); ++i)
            if (ContainsRect(SuggestRow(i), x, y)) return kHitSuggestion + i;
        if (ContainsRect(PinRect(), x, y)) return kHitPin;
        if (ContainsRect(MapRect(), x, y)) return kHitMap;
        for (int i = 0; i < static_cast<int>(spec_.free_letters.size()); ++i)
            if (ContainsRect(LetterRect(i), x, y)) return kHitLetter + i;
        return 0;
    }

    void DrawFtpField(const Theme& theme, EditId field, l10n::StringId label) {
        painter_.DrawText(l10n::Get(label), FtpLabelRect(field), compositor_.SmallFormat(), theme.text_secondary);
        fluent::ControlState state{};
        state.enabled = FieldEditable(field);
        state.focused = GetFocus() == edits_[field];
        state.hovered = hover_ == kHitFtpField + field;
        painter_.DrawTextFieldFrame(FtpFieldRect(field), state, true);
    }

    void DrawFtpForm(const Theme& theme) {
        DrawFtpField(theme, kName, l10n::StringId::FtpFieldName);
        DrawFtpField(theme, kPath, l10n::StringId::FtpFieldStartPath);
        DrawFtpField(theme, kHost, l10n::StringId::FtpFieldHost);
        DrawFtpField(theme, kPort, l10n::StringId::FtpFieldPort);
        DrawFtpField(theme, kUser, l10n::StringId::FtpFieldUser);
        DrawFtpField(theme, kPass, l10n::StringId::FtpFieldPassword);

        painter_.DrawText(l10n::Get(l10n::StringId::FtpFieldEncryption), EncryptionLabelRect(),
                          compositor_.SmallFormat(), theme.text_secondary);
        static constexpr l10n::StringId kEncryption[3] = {l10n::StringId::FtpEncryptionNone,
                                                          l10n::StringId::FtpEncryptionExplicit,
                                                          l10n::StringId::FtpEncryptionImplicit};
        for (int i = 0; i < 3; ++i) {
            fluent::ControlState chip{};
            chip.checked = form_.security == i;
            chip.hovered = hover_ == kHitFtpEncryption + i;
            chip.pressed = pressed_ == kHitFtpEncryption + i;
            painter_.DrawButton({ EncryptionRect(i), l10n::Get(kEncryption[i]), {},
                                  chip.checked ? fluent::ButtonKind::Primary : fluent::ButtonKind::Standard, chip });
        }

        const auto check = [&](const D2D1_RECT_F& rect, l10n::StringId text, bool checked, int hit) {
            fluent::ControlState state{};
            state.checked = checked;
            state.hovered = hover_ == hit;
            state.pressed = pressed_ == hit;
            painter_.DrawCheckBox(rect, l10n::Get(text), state);
        };
        check(AnonymousRect(), l10n::StringId::FtpAnonymous, form_.anonymous, kHitFtpAnonymous);
        check(PassiveRect(), l10n::StringId::FtpPassiveMode, form_.passive, kHitFtpPassive);
        check(RememberRect(), l10n::StringId::FtpRememberPassword, form_.remember_password && !form_.anonymous,
              kHitFtpRemember);
        check(PinRect(), l10n::StringId::ConnectServerPinAfter, pin_, kHitPin);

        fluent::ControlState test{};
        test.enabled = !busy_ && FtpFormValid() && spec_.ftp_probe;
        test.hovered = test.enabled && hover_ == kHitFtpTest;
        test.pressed = test.enabled && pressed_ == kHitFtpTest;
        painter_.DrawButton({ TestRect(), l10n::Get(l10n::StringId::FtpTestConnection), {},
                              fluent::ButtonKind::Standard, test });

        // Status: what the sign-in check said, or the certificate waiting for a decision.
        const D2D1_RECT_F status = StatusRect();
        const D2D1_POINT_2F origin = D2D1::Point2F(status.left, status.top);
        const float width = status.right - status.left;
        if (cert_pending_) {
            const std::wstring text = l10n::Get(cert_mismatch_ ? l10n::StringId::FtpCertMismatch
                                                               : l10n::StringId::FtpCertUntrusted) + L"\n" + cert_pin_;
            painter_.DrawWrappedCaption(text, origin, width, theme.text);
        } else if (!probe_text_.empty()) {
            painter_.DrawWrappedCaption(probe_text_, origin, width, probe_failed_ ? theme.danger : theme.text_secondary);
        }
    }

    void Render() {
        if (compositor_.NeedsRecovery()) {
            if (!compositor_.Recover()) return;
            compositor_.RecreateTextFormats(scale_);
            painter_.SetCompositor(&compositor_);
            painter_.SetScale(scale_);
        }
        if (!compositor_.Dc()) return;
        const bool high_contrast = IsHighContrast();
        const Theme theme = high_contrast ? MakeHighContrastTheme() : MakeTheme(dark_, accent_);
        pulse::ui::BeginSurface(compositor_, painter_, theme, dark_, high_contrast, backdrop_enabled_, scale_);

        painter_.DrawText(spec_.title, Rect(scale_, 16, 0, 400, 36), compositor_.SmallFormat(), theme.text);
        fluent::ControlState close_state{};
        close_state.hovered = hover_ == kHitClose;
        close_state.pressed = pressed_ == kHitClose;
        painter_.DrawTitleBarButton(CloseRect(), fluent::TitleBarButtonRole::Close, {}, close_state);
        painter_.FillRoundedRect(Rect(scale_, 0, 36, kDlgW, 1), 0, theme.stroke_divider);

        painter_.DrawText(spec_.label, LabelRect(), compositor_.SmallFormat(), theme.text_secondary);
        fluent::ControlState field{};
        field.focused = GetFocus() == edits_[kAddress];
        field.hovered = hover_ == kHitField;
        painter_.DrawTextFieldFrame(Field(), field, true);

        if (spec_.rename) {
            painter_.DrawText(spec_.note, NoteRect(), compositor_.SmallFormat(), theme.text_secondary);
        } else if (FtpActive()) {
            if (!preview_.text.empty())
                painter_.DrawText(preview_.text, PreviewRect(), compositor_.SmallFormat(),
                                  preview_.ok ? theme.text_secondary : theme.danger);
            DrawFtpForm(theme);
        } else {
            if (!preview_.text.empty())
                painter_.DrawText(preview_.text, PreviewRect(), compositor_.SmallFormat(),
                                  preview_.ok ? theme.text_secondary : theme.danger);
            if (suggestions_.empty()) {
                painter_.DrawText(l10n::Get(l10n::StringId::ConnectServerHint), Rect(scale_, 28, 142, 464, 44),
                                  compositor_.SmallFormat(), theme.text_secondary);
            }
            for (int i = 0; i < static_cast<int>(suggestions_.size()); ++i) {
                const auto row = SuggestRow(i);
                const auto& item = suggestions_[static_cast<size_t>(i)];
                if (selected_ == i || hover_ == kHitSuggestion + i)
                    painter_.FillRoundedRect(row, 4.0f * scale_, selected_ == i ? theme.fill_input_hover : theme.fill_hover);
                painter_.DrawText(item.path, D2D1::RectF(row.left + 8 * scale_, row.top, row.right - 150 * scale_, row.bottom),
                                  compositor_.SmallFormat(), theme.text);
                painter_.DrawText(item.hint, D2D1::RectF(row.right - 150 * scale_, row.top, row.right - 8 * scale_, row.bottom),
                                  compositor_.SmallFormat(), theme.text_secondary, fluent::HorizontalAlignment::Right);
            }

            fluent::ControlState pin{};
            pin.checked = pin_;
            pin.hovered = hover_ == kHitPin;
            pin.pressed = pressed_ == kHitPin;
            painter_.DrawCheckBox(PinRect(), l10n::Get(l10n::StringId::ConnectServerPinAfter), pin);

            const bool map_enabled = MapEnabled();
            fluent::ControlState map{};
            map.enabled = map_enabled;
            map.checked = map_ && map_enabled;
            map.hovered = map_enabled && hover_ == kHitMap;
            map.pressed = map_enabled && pressed_ == kHitMap;
            painter_.DrawCheckBox(MapRect(), l10n::Get(l10n::StringId::ConnectServerMapDrive), map);
            if (spec_.free_letters.empty()) {
                painter_.DrawText(l10n::Get(l10n::StringId::ConnectServerNoFreeLetter), Rect(scale_, 230, 296, 270, 24),
                                  compositor_.SmallFormat(), theme.text_secondary);
            }
            for (int i = 0; i < static_cast<int>(spec_.free_letters.size()); ++i) {
                const wchar_t letter = spec_.free_letters[static_cast<size_t>(i)];
                fluent::ControlState chip{};
                chip.enabled = map_enabled && map_;
                chip.checked = letter == letter_;
                chip.hovered = chip.enabled && hover_ == kHitLetter + i;
                chip.pressed = chip.enabled && pressed_ == kHitLetter + i;
                const std::wstring text{letter, L':'};
                painter_.DrawButton({ LetterRect(i), text, {},
                                      chip.checked && chip.enabled ? fluent::ButtonKind::Primary : fluent::ButtonKind::Standard,
                                      chip });
            }
        }

        if (FtpActive() && cert_pending_ && !busy_) {
            fluent::ControlState trust{};
            trust.hovered = hover_ == kHitFtpTrust;
            trust.pressed = pressed_ == kHitFtpTrust;
            painter_.DrawButton({ TrustRect(), l10n::Get(l10n::StringId::FtpCertTrust), {},
                                  fluent::ButtonKind::Standard, trust });
        }

        fluent::ControlState cancel{};
        cancel.hovered = hover_ == kHitCancel;
        cancel.pressed = pressed_ == kHitCancel;
        painter_.DrawButton({ CancelRect(), l10n::Get(l10n::StringId::Cancel), {}, fluent::ButtonKind::Transparent, cancel });
        const bool can = CanConfirm();
        const auto confirm = ConfirmRect();
        const D2D1_COLOR_F fill = !can ? theme.fill_input
            : (hover_ == kHitConfirm || pressed_ == kHitConfirm ? theme.accent_hover : theme.accent);
        painter_.FillRoundedRect(confirm, theme.radius_control * scale_, fill);
        painter_.DrawText(spec_.confirm_text, confirm, compositor_.SmallFormat(),
                          can ? theme.accent_text : theme.text_secondary, fluent::HorizontalAlignment::Center);

        pulse::ui::EndSurface(compositor_);
    }

    void Click(int hit) {
        if (hit == kHitConfirm) Complete(true);
        else if (hit == kHitCancel || hit == kHitClose) Complete(false);
        else if (hit == kHitPin) pin_ = !pin_;
        else if (hit == kHitMap && MapEnabled()) map_ = !map_;
        else if (hit == kHitFtpAnonymous) SetAnonymous(!form_.anonymous);
        else if (hit == kHitFtpPassive) { form_.passive = !form_.passive; ClearProbeResult(); }
        else if (hit == kHitFtpRemember) { if (!form_.anonymous) form_.remember_password = !form_.remember_password; }
        else if (hit >= kHitFtpEncryption && hit < kHitFtpEncryption + 3) SetSecurity(static_cast<uint8_t>(hit - kHitFtpEncryption));
        else if (hit == kHitFtpTest) StartProbe(false);
        else if (hit == kHitFtpTrust) TrustCertificate();
        else if (hit >= kHitLetter && hit < kHitLetter + kMaxLetters && MapEnabled()) {
            map_ = true;
            letter_ = spec_.free_letters[static_cast<size_t>(hit - kHitLetter)];
        } else if (hit >= kHitSuggestion && hit < kHitSuggestion + kMaxSuggestions &&
                   hit - kHitSuggestion < static_cast<int>(suggestions_.size())) {
            SetText(suggestions_[static_cast<size_t>(hit - kHitSuggestion)].path);
        }
        if (done_ || hit == kHitConfirm) return;
        const HWND restore = focus_edit_ && IsWindow(focus_edit_) && IsWindowVisible(focus_edit_) ? focus_edit_
                                                                                                   : edits_[kAddress];
        if (restore) SetFocus(restore);
    }

    LRESULT Handle(UINT message, WPARAM wparam, LPARAM lparam) {
        switch (message) {
        case WM_CREATE:
            scale_ = static_cast<float>(pulse::compat::WindowDpi(hwnd_)) / 96.0f;
            backdrop_enabled_ = pulse::ui::ApplyBackdrop(hwnd_, dark_);
            if (!compositor_.Init(hwnd_)) return -1;
            compositor_.RecreateTextFormats(scale_);
            painter_.SetCompositor(&compositor_);
            painter_.SetScale(scale_);
            font_ = typography::CreateEditFont(scale_);
            edit_brush_ = CreateSolidBrush(dark_ ? RGB(30, 30, 30) : RGB(255, 255, 255));
            CreateEdits();
            if (ftp_mode_) {
                LoadFormIntoEdits();
                if (spec_.initial_text.empty()) SetFieldText(kAddress, AddressFromForm());
            }
            Sync();
            return 0;
        case WM_NCCALCSIZE:
            return 0;
        case WM_NCHITTEST:
            return pulse::ui::BorderlessHitTest(hwnd_, lparam, 36 * scale_, CloseRect());
        case WM_SIZE:
            if (compositor_.Dc()) compositor_.Resize(LOWORD(lparam), HIWORD(lparam));
            LayoutEdits();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        case WM_MOVE:
            compositor_.UpdateTextRenderingParams(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST));
            LayoutEdits();
            return 0;
        case WM_CTLCOLOREDIT: {
            const HDC hdc = reinterpret_cast<HDC>(wparam);
            SetTextColor(hdc, EditTextColor(dark_));
            SetBkColor(hdc, EditBackColor(dark_));
            return reinterpret_cast<LRESULT>(EditBackBrush(edit_brush_));
        }
        case WM_COMMAND:
            if (HIWORD(wparam) == EN_CHANGE) {
                const EditId field = FieldOf(reinterpret_cast<HWND>(lparam));
                if (field == kAddress) OnAddressChanged();
                else if (field != kFieldCount) OnFormEdited(field);
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        case kMsgProbeDone:
            OnProbeDone(static_cast<uint32_t>(wparam));
            return 0;
        case WM_MOUSEMOVE: {
            const int next = Hit(static_cast<float>(GET_X_LPARAM(lparam)), static_cast<float>(GET_Y_LPARAM(lparam)));
            if (next != hover_) { hover_ = next; InvalidateRect(hwnd_, nullptr, FALSE); }
            TRACKMOUSEEVENT track{ sizeof(track), TME_LEAVE, hwnd_, 0 };
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            hover_ = 0;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        case WM_LBUTTONDOWN: {
            const int hit = Hit(static_cast<float>(GET_X_LPARAM(lparam)), static_cast<float>(GET_Y_LPARAM(lparam)));
            if (hit == kHitField || (hit >= kHitFtpField && hit < kHitFtpField + kFieldCount)) {
                const EditId field = hit == kHitField ? kAddress : static_cast<EditId>(hit - kHitFtpField);
                if (edits_[field] && FieldEditable(field)) SetFocus(edits_[field]);
                pressed_ = 0;
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            pressed_ = hit;
            SetCapture(hwnd_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        case WM_LBUTTONUP: {
            const int hit = Hit(static_cast<float>(GET_X_LPARAM(lparam)), static_cast<float>(GET_Y_LPARAM(lparam)));
            const int pressed = pressed_;
            pressed_ = 0;
            ReleaseCapture();
            if (hit == pressed && hit != 0) Click(hit);
            if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        case WM_KEYDOWN:
            if (wparam == VK_ESCAPE) { Complete(false); return 0; }
            if (wparam == VK_RETURN) { Complete(true); return 0; }
            break;
        case WM_CLOSE:
            Complete(false);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            BeginPaint(hwnd_, &paint);
            Render();
            EndPaint(hwnd_, &paint);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_DESTROY:
            ReleaseProbe();
            DestroyEdits();
            if (font_) { DeleteObject(font_); font_ = nullptr; }
            if (edit_brush_) { DeleteObject(edit_brush_); edit_brush_ = nullptr; }
            compositor_.Shutdown();
            hwnd_ = nullptr;
            return 0;
        }
        return DefWindowProcW(hwnd_, message, wparam, lparam);
    }

    HWND hwnd_ = nullptr;
    HWND owner_ = nullptr;
    std::array<HWND, kFieldCount> edits_{};
    HWND focus_edit_ = nullptr;
    HFONT font_ = nullptr;
    HBRUSH edit_brush_ = nullptr;
    Compositor compositor_;
    fluent::Painter painter_;
    ConnectServerDialogSpec spec_;
    ConnectServerPreview preview_;
    std::vector<ConnectServerSuggestion> suggestions_;
    ConnectServerDialogResult result_;
    bool dark_ = false;
    bool backdrop_enabled_ = false;
    bool done_ = false;
    bool pin_ = true;
    bool map_ = false;
    wchar_t letter_ = 0;
    float scale_ = 1.0f;
    float height_ = kConnectH;
    D2D1_COLOR_F accent_ = HexColor(0x0078D4);
    int hover_ = 0;
    int pressed_ = 0;
    int selected_ = -1;

    // FTP mode.
    bool ftp_mode_ = false;
    bool syncing_ = false;       // this window is setting an edit: not the user typing
    bool name_auto_ = true;      // display name follows the host until the user types one
    ConnectServerFtpForm form_;  // flags, encryption and pin; the text fields live in the edits
    std::wstring saved_user_;
    std::wstring pin_key_;       // host|port|encryption the pin was trusted for
    // Sign-in check.
    std::shared_ptr<ProbeJob> job_;
    uint32_t serial_ = 0;
    bool busy_ = false;
    bool then_accept_ = false;   // 连接 (sign in, then close) versus 测试连接
    std::wstring probe_text_;
    bool probe_failed_ = false;
    bool cert_pending_ = false;
    bool cert_mismatch_ = false;
    std::wstring cert_pin_;
};

} // namespace

ConnectServerDialogResult ShowConnectServerDialog(HWND owner, const ConnectServerDialogSpec& spec,
                                                  bool dark, D2D1_COLOR_F accent) {
    ConnectServerWindow window;
    return window.Show(owner, spec, dark, accent);
}

} // namespace pulse::ui
