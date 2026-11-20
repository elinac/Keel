// connect_server_dialog.h - 连接服务器: one
// address field with a live "将被理解为" line, server suggestions, 连接后固定
// and 同时映射为驱动器 with a drive letter. When the address is ftp:// or ftps:// the
// same window grows the FTP fields (display name, host, port, encryption, user, password,
// anonymous, passive, remember password, start folder) and a 测试连接 button; 连接 then
// signs in first and shows the server's answer or the certificate to trust in the dialog.
// The same window, in rename mode, renames a network pin (one field and a note).
#pragma once
#include <windows.h>
#include <d2d1.h>
#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace pulse::ui {

struct ConnectServerSuggestion {
    std::wstring path;  // what the row fills in (\\host or \\host\share)
    std::wstring hint;  // where it came from: 已固定 / 局域网设备 / 最近访问
};

struct ConnectServerPreview {
    bool ok = false;       // 连接 is allowed
    bool can_map = false;  // a share root: 映射为驱动器 is offered
    bool ftp = false;      // an ftp:// or ftps:// address: the FTP fields are shown
    std::wstring text;     // the line under the field (empty: nothing to say)
};

// The FTP fields. security: 0 none, 1 explicit TLS, 2 implicit TLS (app::FtpSecurity).
struct ConnectServerFtpForm {
    std::wstring name;
    std::wstring host;
    uint16_t port = 21;
    uint8_t security = 0;
    std::wstring user;
    std::wstring password;  // empty: keep the saved / session one
    bool anonymous = false;
    bool passive = true;
    bool remember_password = false;
    std::wstring start_path = L"/";
    std::wstring pin_sha256;   // trusted public key (base64), empty = system validation
    std::wstring record_id;    // editing: the saved connection being changed
};

// Answer of the sign-in check, produced off the UI thread.
struct ConnectServerFtpProbe {
    enum class State : uint8_t { Ok, Failed, CertUntrusted };
    State state = State::Failed;
    std::wstring text;         // Ok: the line to show; Failed: the reason (server reply)
    std::wstring cert_pin;     // CertUntrusted: public-key SHA-256 (base64) to show and pin
    bool cert_mismatch = false;  // the saved pin no longer matches this server
};

struct ConnectServerDialogSpec {
    bool rename = false;  // rename mode: label, field, note, 取消 / confirm
    std::wstring title;
    std::wstring label;
    std::wstring note;  // rename mode only
    std::wstring initial_text;
    std::wstring confirm_text;
    // Called on every edit; both run on the UI thread and must not block.
    std::function<std::vector<ConnectServerSuggestion>(const std::wstring&)> suggestions;
    std::function<ConnectServerPreview(const std::wstring&)> preview;
    std::vector<wchar_t> free_letters;  // offered drive letters, Z: first
    bool pin = true;
    // FTP. ftp_initial opens the dialog already in FTP mode with these values (initial_text is
    // the address shown). ftp_edit: confirm saves without signing in first.
    std::optional<ConnectServerFtpForm> ftp_initial;
    bool ftp_edit = false;
    // Runs on a worker thread (never the UI thread); must not touch UI state.
    std::function<ConnectServerFtpProbe(const ConnectServerFtpForm&, const std::atomic_bool& cancel)> ftp_probe;
};

struct ConnectServerDialogResult {
    bool accepted = false;
    std::wstring text;
    bool pin = false;
    bool map = false;
    wchar_t letter = 0;
    bool ftp = false;  // accepted as an FTP connection: ftp_form holds the values
    ConnectServerFtpForm ftp_form;
};

ConnectServerDialogResult ShowConnectServerDialog(HWND owner, const ConnectServerDialogSpec& spec,
                                                  bool dark, D2D1_COLOR_F accent);

} // namespace pulse::ui
