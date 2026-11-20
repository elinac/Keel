#include "ftp_connections.h"

#include "../common/json_utils.h"

#include <algorithm>
#include <cwchar>
#include <windows.h>
#include <wincred.h>

namespace pulse::app {
namespace {

std::wstring LowerHost(std::wstring host) {
    for (wchar_t& c : host) c = static_cast<wchar_t>(towlower(c));
    return host;
}

std::wstring MatchUser(const std::wstring& user) {
    return user.empty() ? L"anonymous" : user;
}

const wchar_t* SecurityToken(FtpSecurity security) {
    switch (security) {
    case FtpSecurity::Explicit: return L"explicit";
    case FtpSecurity::Implicit: return L"implicit";
    case FtpSecurity::None:
    default: return L"none";
    }
}

FtpSecurity SecurityFromToken(const std::wstring& text) {
    if (text == L"explicit") return FtpSecurity::Explicit;
    if (text == L"implicit") return FtpSecurity::Implicit;
    return FtpSecurity::None;
}

bool ValidId(const std::wstring& id) {
    if (id.size() != 12) return false;
    for (const wchar_t c : id) {
        if ((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f')) continue;
        return false;
    }
    return true;
}

std::wstring HashKey(const std::wstring& text) {
    uint64_t hash = 14695981039346656037ull;
    for (const wchar_t raw : text) {
        const wchar_t c = static_cast<wchar_t>(towupper(raw));
        hash ^= static_cast<uint16_t>(c);
        hash *= 1099511628211ull;
    }
    wchar_t out[17]{};
    swprintf_s(out, L"%016llx", static_cast<unsigned long long>(hash));
    return std::wstring(out, 12);
}

std::wstring CredTarget(const std::wstring& id) { return L"Pulse:ftp:" + id; }

std::wstring UserForMatch(bool anonymous, const std::wstring& user) {
    if (anonymous) return L"anonymous";
    return MatchUser(user);
}

void AppendEscapedString(std::wstring& out, const wchar_t* key, const std::wstring& value) {
    out += L'"';
    out += key;
    out += L"\":\"";
    json::Escape(value, out);
    out += L'"';
}

} // namespace

std::wstring FtpConnections::MatchKey(const std::wstring& host, uint16_t port, FtpSecurity security,
                                      const std::wstring& user) {
    std::wstring key = LowerHost(host);
    key += L'|';
    key += std::to_wstring(port);
    key += L'|';
    key += SecurityToken(security);
    key += L'|';
    key += MatchUser(user);
    return key;
}

std::wstring FtpConnections::IdFor(const std::wstring& host, uint16_t port, FtpSecurity security,
                                   const std::wstring& user) {
    return HashKey(MatchKey(host, port, security, user));
}

const FtpConnection* FtpConnections::FindById(const std::wstring& id) const {
    const auto it = std::find_if(items_.begin(), items_.end(),
                                [&](const FtpConnection& item) { return item.id == id; });
    return it == items_.end() ? nullptr : &*it;
}

const FtpConnection* FtpConnections::FindByMatch(const std::wstring& host, uint16_t port,
                                                 FtpSecurity security, const std::wstring& user) const {
    const std::wstring key = MatchKey(host, port, security, user);
    const auto it = std::find_if(items_.begin(), items_.end(), [&](const FtpConnection& item) {
        return MatchKey(item.host, item.port, item.security, UserForMatch(item.anonymous, item.user)) == key;
    });
    return it == items_.end() ? nullptr : &*it;
}

FtpConnection& FtpConnections::Ensure(const FtpConnection& seed) {
    const std::wstring user_key = UserForMatch(seed.anonymous, seed.user);
    const std::wstring key = MatchKey(seed.host, seed.port, seed.security, user_key);
    for (FtpConnection& item : items_) {
        if (MatchKey(item.host, item.port, item.security, UserForMatch(item.anonymous, item.user)) == key)
            return item;
    }
    FtpConnection conn = seed;
    conn.id = IdFor(seed.host, seed.port, seed.security, user_key);
    conn.pinned = false;
    items_.push_back(std::move(conn));
    return items_.back();
}

bool FtpConnections::Upsert(const FtpConnection& conn) {
    if (!ValidId(conn.id)) return false;
    const auto it = std::find_if(items_.begin(), items_.end(),
                                 [&](const FtpConnection& item) { return item.id == conn.id; });
    if (it != items_.end()) {
        *it = conn;
        return true;
    }
    items_.push_back(conn);
    return true;
}

bool FtpConnections::Remove(const std::wstring& id) {
    const auto it = std::find_if(items_.begin(), items_.end(),
                                 [&](const FtpConnection& item) { return item.id == id; });
    if (it == items_.end()) return false;
    DeletePassword(id);
    items_.erase(it);
    return true;
}

std::wstring FtpConnections::ToJson() const {
    std::wstring out = L"{\"connections\":[";
    for (size_t i = 0; i < items_.size(); ++i) {
        if (i) out += L',';
        const FtpConnection& conn = items_[i];
        out += L'{';
        AppendEscapedString(out, L"id", conn.id);
        out += L',';
        AppendEscapedString(out, L"name", conn.name);
        out += L',';
        AppendEscapedString(out, L"host", conn.host);
        out += L",\"port\":";
        out += std::to_wstring(conn.port);
        out += L',';
        AppendEscapedString(out, L"security", SecurityToken(conn.security));
        out += L',';
        AppendEscapedString(out, L"user", conn.user);
        out += conn.anonymous ? L",\"anonymous\":true" : L",\"anonymous\":false";
        out += conn.passive ? L",\"passive\":true" : L",\"passive\":false";
        out += L',';
        AppendEscapedString(out, L"encoding", conn.encoding);
        out += L',';
        AppendEscapedString(out, L"start_path", conn.start_path);
        out += conn.pinned ? L",\"pinned\":true" : L",\"pinned\":false";
        out += L',';
        AppendEscapedString(out, L"pin_sha256", conn.pin_sha256);
        out += L'}';
    }
    out += L"]}";
    return out;
}

bool FtpConnections::FromJson(const std::wstring& text) {
    const std::wstring array = json::ExtractArray(text, L"connections");
    if (array.empty()) return false;
    std::vector<FtpConnection> loaded;
    json::ForEachElement(array, [&](const std::wstring& raw) {
        (void)json::ExtractString(raw, L"pass");
        (void)json::ExtractString(raw, L"password");
        FtpConnection conn;
        conn.host = json::ExtractString(raw, L"host");
        if (conn.host.empty()) return;
        conn.id = json::ExtractString(raw, L"id");
        conn.name = json::ExtractString(raw, L"name");
        conn.port = static_cast<uint16_t>(json::ExtractInt(raw, L"port", 21));
        conn.security = SecurityFromToken(json::ExtractString(raw, L"security"));
        conn.user = json::ExtractString(raw, L"user");
        conn.anonymous = json::ExtractBool(raw, L"anonymous");
        conn.passive = json::ExtractBool(raw, L"passive", true);
        const std::wstring encoding = json::ExtractString(raw, L"encoding");
        conn.encoding = encoding.empty() ? L"utf8" : encoding;
        const std::wstring start_path = json::ExtractString(raw, L"start_path");
        conn.start_path = start_path.empty() ? L"/" : start_path;
        conn.pinned = json::ExtractBool(raw, L"pinned");
        conn.pin_sha256 = json::ExtractString(raw, L"pin_sha256");
        if (!ValidId(conn.id)) {
            conn.id = IdFor(conn.host, conn.port, conn.security,
                            UserForMatch(conn.anonymous, conn.user));
        }
        if (!ValidId(conn.id)) return;
        if (std::any_of(loaded.begin(), loaded.end(),
                        [&](const FtpConnection& item) { return item.id == conn.id; }))
            return;
        loaded.push_back(std::move(conn));
    });
    items_ = std::move(loaded);
    return true;
}

bool FtpConnections::SavePassword(const std::wstring& id, const std::wstring& user,
                                  const std::wstring& password) {
    if (!ValidId(id)) return false;
    const std::wstring target = CredTarget(id);
    std::vector<wchar_t> secret(password.begin(), password.end());
    secret.push_back(L'\0');
    CREDENTIALW cred{};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = const_cast<wchar_t*>(target.c_str());
    cred.UserName = const_cast<wchar_t*>(user.c_str());
    cred.CredentialBlobSize = static_cast<DWORD>(secret.size() * sizeof(wchar_t));
    cred.CredentialBlob = reinterpret_cast<LPBYTE>(secret.data());
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
    return CredWriteW(&cred, 0) == TRUE;
}

bool FtpConnections::LoadPassword(const std::wstring& id, std::wstring& user,
                                  std::wstring& password) const {
    if (!ValidId(id)) return false;
    PCREDENTIALW cred = nullptr;
    if (CredReadW(CredTarget(id).c_str(), CRED_TYPE_GENERIC, 0, &cred) != TRUE || !cred) return false;
    if (cred->UserName) user = cred->UserName;
    else user.clear();
    password.clear();
    if (cred->CredentialBlob && cred->CredentialBlobSize >= sizeof(wchar_t)) {
        password.assign(reinterpret_cast<wchar_t*>(cred->CredentialBlob),
                        cred->CredentialBlobSize / sizeof(wchar_t));
        while (!password.empty() && password.back() == L'\0') password.pop_back();
    }
    CredFree(cred);
    return !password.empty() || !user.empty();
}

bool FtpConnections::DeletePassword(const std::wstring& id) {
    if (!ValidId(id)) return false;
    return CredDeleteW(CredTarget(id).c_str(), CRED_TYPE_GENERIC, 0) == TRUE;
}

} // namespace pulse::app