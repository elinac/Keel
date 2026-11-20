// server_address.h - What the user typed to reach a server: \\host\share,
// //host/share, smb://user@host/share, a bare IP, or (in the connect flow) a
// bare host name. Pure string work so the address bar and tests share it; no
// name resolution, no network access.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>

namespace pulse::app {

enum class ServerAddressKind {
    Invalid,      // empty, a local path, or a malformed host
    Server,       // \\host (the share list)
    Share,        // \\host\share[\more]
    WebDav,       // http(s)://: unc holds the WebClient form, not opened in P1
    Ftp,          // ftp:// or ftps://: never a UNC; see port / security / remote_path
    Unsupported,  // sftp://, afp://, nfs://, ...
};

// FTP / FTPS encryption chosen by scheme or the connect dialog.
enum class FtpSecurity : uint8_t { None = 0, Explicit = 1, Implicit = 2 };

struct ServerAddress {
    ServerAddressKind kind = ServerAddressKind::Invalid;
    std::wstring unc;     // normalized \\host[\share...] (no trailing separator); empty for Ftp
    std::wstring host;    // host as it appears in unc / URL
    std::wstring scheme;  // lower-case scheme for URL input ("smb", "ftp", ...)
    std::wstring user;    // smb://user@host / ftp://user@host: kept for sign-in
    // Ftp only. 0 = default for security (21 plain/explicit, 990 implicit).
    uint16_t port = 0;
    FtpSecurity security = FtpSecurity::None;
    // Ftp only. Path without a leading slash ("photos/2026"); empty = root.
    std::wstring remote_path;
    // Ephemeral: filled when the URL had user:pass@. Never saved to disk.
    std::wstring password;
};

// `allow_bare_host`: "nas" or "nas\share" count as a server (the connect
// flow). The address bar passes false so folder names and aliases keep
// working there; bare IPv4 addresses ("192.168.1.20\share") are always
// accepted.
ServerAddress ParseServerAddress(std::wstring_view text, bool allow_bare_host = false);

// True when the text is clearly meant as a server address in the address bar:
// a URL scheme Pulse knows (smb, cifs, http(s), ftp, ...), or a bare IPv4 host.
// Plain \\host paths are already handled by navigation and return false.
bool IsServerUrlText(std::wstring_view text);

// "\\host\share\a\b" -> "\\host\share"; "\\host\" -> "\\host"; else empty.
// Accepts the \\?\UNC\ prefix.
std::wstring UncShareRoot(std::wstring_view path);

} // namespace pulse::app
