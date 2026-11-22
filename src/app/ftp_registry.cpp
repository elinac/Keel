// ftp_registry.cpp - keel:ftp: connections and listings (ftp_registry.h).
#include "ftp_registry.h"

#include "../common/utf8_file.h"
#include "../fs/ftp_path.h"

#include <atomic>
#include <chrono>
#include <shlobj.h>
#include <thread>
#include <windows.h>

namespace keel::app {
namespace {

// Session APIs take an atomic_bool; callers often only have a predicate. Mirror the
// predicate onto an atomic while the operation runs so queue waits and curl_multi
// cancel see the caller's cancel promptly.
class CancelBridge {
public:
    explicit CancelBridge(const std::function<bool()>& cancelled) : cancelled_(cancelled) {
        if (!cancelled_) return;
        if (cancelled_()) {
            flag_.store(true);
            return;
        }
        stop_.store(false);
        thread_ = std::thread([this] {
            while (!stop_.load()) {
                if (cancelled_ && cancelled_()) {
                    flag_.store(true);
                    return;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
            }
        });
    }
    ~CancelBridge() {
        stop_.store(true);
        if (thread_.joinable()) thread_.join();
    }
    CancelBridge(const CancelBridge&) = delete;
    CancelBridge& operator=(const CancelBridge&) = delete;
    const std::atomic_bool& Flag() const { return flag_; }

private:
    const std::function<bool()>& cancelled_;
    std::atomic_bool flag_{false};
    std::atomic_bool stop_{true};
    std::thread thread_;
};

std::wstring EnvValue(const wchar_t* name) {
    wchar_t value[1024]{};
    const DWORD n = GetEnvironmentVariableW(name, value, ARRAYSIZE(value));
    return n > 0 && n < ARRAYSIZE(value) ? std::wstring(value, n) : std::wstring();
}

std::vector<std::wstring> SplitRemote(const std::wstring& remote) {
    std::vector<std::wstring> parts;
    std::wstring segment;
    for (wchar_t c : remote) {
        if (c == L'/' || c == L'\\') {
            if (!segment.empty()) {
                parts.push_back(std::move(segment));
                segment.clear();
            }
        } else {
            segment += c;
        }
    }
    if (!segment.empty()) parts.push_back(std::move(segment));
    return parts;
}

FtpConnection SeedFor(const ServerAddress& address) {
    FtpConnection seed;
    seed.host = address.host;
    seed.port = address.port ? address.port
                             : (address.security == FtpSecurity::Implicit ? 990 : 21);
    seed.security = address.security;
    seed.user = address.user.empty() ? L"anonymous" : address.user;
    seed.anonymous = address.user.empty() || _wcsicmp(address.user.c_str(), L"anonymous") == 0;
    seed.name = address.host;
    if (!address.remote_path.empty()) seed.start_path = L"/" + address.remote_path;
    return seed;
}

// Under KEEL_TEST_FAKE_FTP the connect dialog's probe is scripted (no network):
// KEEL_TEST_FAKE_FTP_PROBE = ok (default) | auth | cert (untrusted until kFakePin is pinned).
constexpr wchar_t kFakePin[] = L"AbCdEfGhIjKlMnOpQrStUvWxYz0123456789+/AbCdE=";

net::FtpProbeResult FakeProbe(const FtpConnection& conn) {
    net::FtpProbeResult result;
    const std::wstring mode = EnvValue(L"KEEL_TEST_FAKE_FTP_PROBE");
    if (mode == L"auth") {
        result.error = net::FtpError::AuthFailed;
        result.server_reply = L"530 Login incorrect.";
    } else if (mode == L"cert" && conn.pin_sha256 != kFakePin) {
        result.error = net::FtpError::Failed;
        result.cert_untrusted = true;
        result.cert_pin_mismatch = !conn.pin_sha256.empty();
        result.cert_pin_sha256 = kFakePin;
    } else {
        result.error = net::FtpError::None;
        result.current_dir = L"/";
    }
    return result;
}

std::wstring IdentityUser(const FtpConnection& conn) {
    return conn.anonymous ? std::wstring(L"anonymous") : conn.user;
}

} // namespace

FtpRegistry& FtpRegistry::Instance() {
    static FtpRegistry* registry = new FtpRegistry();
    return *registry;
}

void FtpRegistry::SetConfigPathForTest(const std::wstring& path) {
    std::lock_guard<std::mutex> lock(mutex_);
    config_path_override_ = path;
    loaded_ = false;
    connections_ = FtpConnections();
    curl_sessions_.clear();
    retired_sessions_.clear();
    session_passwords_.clear();
    status_.clear();
}

std::wstring FtpRegistry::ConfigPath() const {
    if (!config_path_override_.empty()) return config_path_override_;
    // Isolated test instances keep every file under their own data folder.
    if (const std::wstring test_dir = EnvValue(L"KEEL_TEST_DATA_DIR"); !test_dir.empty())
        return test_dir + L"\\ftp_connections.json";
    PWSTR local = nullptr;
    std::wstring path;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)) && local) {
        path = local;
        CoTaskMemFree(local);
        path += L"\\Keel\\ftp_connections.json";
    }
    return path;
}

void FtpRegistry::LoadUnlocked() {
    if (loaded_) return;
    loaded_ = true;
    const std::wstring file = ConfigPath();
    if (file.empty()) return;
    std::wstring text;
    if (ReadUtf8File(file, text)) connections_.FromJson(text);
}

void FtpRegistry::SaveUnlocked() {
    const std::wstring file = ConfigPath();
    if (file.empty()) return;
    WriteUtf8FileAtomic(file, connections_.ToJson());
}

void FtpRegistry::Start() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (fake_root_.empty()) fake_root_ = EnvValue(L"KEEL_TEST_FAKE_FTP");
    LoadUnlocked();
}

std::optional<std::wstring> FtpRegistry::OpenAddress(const ServerAddress& address, bool* needs_password) {
    if (needs_password) *needs_password = false;
    if (address.kind != ServerAddressKind::Ftp || address.host.empty()) return std::nullopt;

    FtpConnection seed = SeedFor(address);

    std::wstring id;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        LoadUnlocked();
        const bool existed = connections_.FindByMatch(seed.host, seed.port, seed.security,
                                                      seed.anonymous ? L"anonymous" : seed.user) != nullptr;
        FtpConnection& conn = connections_.Ensure(seed);
        id = conn.id;
        if (!address.password.empty()) {
            // A password typed into the URL is used for this session only (design 7.2).
            session_passwords_[conn.id] = address.password;
        } else if (!seed.anonymous) {
            std::wstring user, password;
            const bool known = session_passwords_.count(conn.id) != 0 || curl_sessions_.count(conn.id) != 0 ||
                               (connections_.LoadPassword(conn.id, user, password) && !password.empty());
            if (!known) {
                // The dialog decides whether this becomes a saved connection.
                if (!existed) connections_.Remove(id);
                if (needs_password) *needs_password = true;
                return std::nullopt;
            }
        }
        SaveUnlocked();
    }

    fs::FtpPath path;
    path.id = id;
    path.parts = SplitRemote(address.remote_path);
    return fs::FormatFtpPath(path);
}

void FtpRegistry::SetSessionForTest(net::FtpSession* session) {
    std::lock_guard<std::mutex> lock(mutex_);
    test_session_ = session;
}

net::FtpSession* FtpRegistry::SessionForPath(const std::wstring& keel_path) {
    if (test_session_) return test_session_;
    if (fake_root_.empty()) fake_root_ = EnvValue(L"KEEL_TEST_FAKE_FTP");
    if (!fake_root_.empty()) {
        if (!fake_session_) fake_session_ = net::MakeFakeFtpSession(fake_root_);
        return fake_session_.get();
    }

    const auto parsed = fs::ParseFtpPath(keel_path);
    if (!parsed) return nullptr;
    LoadUnlocked();

    auto found = curl_sessions_.find(parsed->id);
    if (found != curl_sessions_.end()) return found->second.get();

    const FtpConnection* conn = connections_.FindById(parsed->id);
    if (!conn) return nullptr;

    std::wstring user;
    std::wstring password;
    if (!PasswordFor(*conn, user, password)) return nullptr;

    FtpConnection login = *conn;
    login.user = user;
    auto session = net::MakeCurlFtpSession(login, password);
    if (!session) return nullptr;
    net::FtpSession* raw = session.get();
    curl_sessions_.emplace(parsed->id, std::move(session));
    return raw;
}

// Anonymous: the fixed address. Otherwise this session's password, then the saved credential.
bool FtpRegistry::PasswordFor(const FtpConnection& conn, std::wstring& user, std::wstring& password) {
    if (conn.anonymous) {
        user = conn.user.empty() ? L"anonymous" : conn.user;
        password = L"keel@localhost";
        return true;
    }
    const auto known = session_passwords_.find(conn.id);
    if (known != session_passwords_.end() && !known->second.empty()) {
        user = conn.user;
        password = known->second;
        return true;
    }
    std::wstring saved_user, saved_password;
    if (connections_.LoadPassword(conn.id, saved_user, saved_password) && !saved_password.empty()) {
        user = conn.user.empty() ? saved_user : conn.user;
        password = std::move(saved_password);
        return true;
    }
    return false;
}

void FtpRegistry::RetireSessionUnlocked(const std::wstring& id) {
    const auto it = curl_sessions_.find(id);
    if (it == curl_sessions_.end()) return;
    retired_sessions_.push_back(std::move(it->second));
    curl_sessions_.erase(it);
}

void FtpRegistry::NoteResult(const std::wstring& keel_path, net::FtpError error) {
    if (error == net::FtpError::Cancelled) return;
    const auto parsed = fs::ParseFtpPath(keel_path);
    if (!parsed) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!connections_.FindById(parsed->id)) return;
    status_[parsed->id] = (error == net::FtpError::None || error == net::FtpError::NotFound) ? FtpStatus::Online
                                                                                          : FtpStatus::Failed;
}

std::vector<FtpConnection> FtpRegistry::List() {
    std::lock_guard<std::mutex> lock(mutex_);
    LoadUnlocked();
    return connections_.Items();
}

std::optional<FtpConnection> FtpRegistry::Find(const std::wstring& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    LoadUnlocked();
    if (const FtpConnection* conn = connections_.FindById(id)) return *conn;
    return std::nullopt;
}

std::optional<FtpConnection> FtpRegistry::FindForAddress(const ServerAddress& address) {
    if (address.kind != ServerAddressKind::Ftp || address.host.empty()) return std::nullopt;
    const FtpConnection seed = SeedFor(address);
    std::lock_guard<std::mutex> lock(mutex_);
    LoadUnlocked();
    if (const FtpConnection* conn = connections_.FindByMatch(seed.host, seed.port, seed.security,
                                                             seed.anonymous ? L"anonymous" : seed.user))
        return *conn;
    return std::nullopt;
}

FtpStatus FtpRegistry::Status(const std::wstring& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = status_.find(id);
    return it == status_.end() ? FtpStatus::NotConnected : it->second;
}

bool FtpRegistry::HasSavedPassword(const std::wstring& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::wstring user, password;
    return connections_.LoadPassword(id, user, password) && !password.empty();
}

FtpOpenState FtpRegistry::OpenState(const std::wstring& keel_path, FtpConnection* connection) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (test_session_) return FtpOpenState::Ready;
    if (fake_root_.empty()) fake_root_ = EnvValue(L"KEEL_TEST_FAKE_FTP");
    if (!fake_root_.empty()) return FtpOpenState::Ready;
    const auto parsed = fs::ParseFtpPath(keel_path);
    if (!parsed) return FtpOpenState::Ready;
    LoadUnlocked();
    const FtpConnection* conn = connections_.FindById(parsed->id);
    if (!conn) return FtpOpenState::Missing;
    if (connection) *connection = *conn;
    if (conn->anonymous || curl_sessions_.count(conn->id)) return FtpOpenState::Ready;
    std::wstring user, password;
    return PasswordFor(*conn, user, password) ? FtpOpenState::Ready : FtpOpenState::NeedsConnect;
}

std::wstring FtpRegistry::SaveConnection(const FtpSaveRequest& request) {
    FtpConnection conn = request.connection;
    if (conn.host.empty()) return {};
    if (conn.port == 0) conn.port = conn.security == FtpSecurity::Implicit ? 990 : 21;
    if (conn.anonymous) conn.user = L"anonymous";
    if (conn.name.empty()) conn.name = conn.host;
    if (conn.start_path.empty()) conn.start_path = L"/";
    conn.id = FtpConnections::IdFor(conn.host, conn.port, conn.security, IdentityUser(conn));

    std::lock_guard<std::mutex> lock(mutex_);
    LoadUnlocked();
    std::wstring carried_password;
    if (!request.replace_id.empty()) {
        // Editing: a changed host / port / security / user is a different connection (new id).
        if (request.replace_id != conn.id) {
            const auto known = session_passwords_.find(request.replace_id);
            if (known != session_passwords_.end()) carried_password = known->second;
            connections_.Remove(request.replace_id);  // also deletes the old credential
            session_passwords_.erase(request.replace_id);
            status_.erase(request.replace_id);
            RetireSessionUnlocked(request.replace_id);
        }
    }
    connections_.Upsert(conn);
    RetireSessionUnlocked(conn.id);  // new settings: the next operation builds a fresh session
    status_.erase(conn.id);

    if (conn.anonymous) {
        connections_.DeletePassword(conn.id);
        session_passwords_.erase(conn.id);
    } else {
        std::wstring password = request.password;
        if (password.empty()) password = carried_password;
        if (password.empty()) {
            const auto known = session_passwords_.find(conn.id);
            if (known != session_passwords_.end()) password = known->second;
        }
        if (password.empty()) {
            std::wstring saved_user;
            connections_.LoadPassword(conn.id, saved_user, password);
        }
        if (!password.empty()) session_passwords_[conn.id] = password;
        if (request.remember_password && !password.empty()) connections_.SavePassword(conn.id, conn.user, password);
        else if (!request.remember_password) connections_.DeletePassword(conn.id);
    }
    SaveUnlocked();
    return conn.id;
}

void FtpRegistry::Disconnect(const std::wstring& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    session_passwords_.erase(id);
    status_.erase(id);
    RetireSessionUnlocked(id);
}

bool FtpRegistry::Remove(const std::wstring& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    LoadUnlocked();
    const bool removed = connections_.Remove(id);  // record (with its pin) and saved credential
    session_passwords_.erase(id);
    status_.erase(id);
    RetireSessionUnlocked(id);
    if (removed) SaveUnlocked();
    return removed;
}

net::FtpProbeResult FtpRegistry::TestConnection(const FtpConnection& connection, const std::wstring& password,
                                                const std::atomic_bool& cancel) {
    FtpConnection conn = connection;
    if (conn.anonymous) conn.user = L"anonymous";
    if (conn.port == 0) conn.port = conn.security == FtpSecurity::Implicit ? 990 : 21;
    std::wstring secret = password;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (fake_root_.empty()) fake_root_ = EnvValue(L"KEEL_TEST_FAKE_FTP");
        if (!fake_root_.empty()) return FakeProbe(conn);
        if (conn.anonymous) {
            secret = L"keel@localhost";
        } else if (secret.empty()) {
            conn.id = FtpConnections::IdFor(conn.host, conn.port, conn.security, IdentityUser(conn));
            LoadUnlocked();
            const auto known = session_passwords_.find(conn.id);
            if (known != session_passwords_.end()) secret = known->second;
            if (secret.empty()) {
                std::wstring saved_user;
                connections_.LoadPassword(conn.id, saved_user, secret);
            }
        }
    }
    return net::ProbeFtpConnection(conn, secret, cancel);
}

net::FtpError FtpRegistry::ListFolder(const std::wstring& path, std::vector<fs::DirEntry>& out,
                                      const std::function<bool()>& cancelled) {
    net::FtpSession* session = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        session = SessionForPath(path);
    }
    if (!session) return net::FtpError::Failed;

    CancelBridge bridge(cancelled);
    const net::FtpError error = session->Enumerate(
        path,
        [&](std::vector<fs::DirEntry>&& batch) {
            if (bridge.Flag().load() || (cancelled && cancelled())) return false;
            for (auto& row : batch) out.push_back(std::move(row));
            return true;
        },
        bridge.Flag());
    NoteResult(path, error);
    if (error == net::FtpError::None && bridge.Flag().load()) return net::FtpError::Cancelled;
    return error;
}

net::FtpError FtpRegistry::Download(const std::wstring& remote_file, const std::wstring& local_path,
                                    const std::function<bool()>& cancelled) {
    static const net::FtpProgressSink kNoProgress;
    return Download(remote_file, local_path, cancelled, kNoProgress);
}

net::FtpError FtpRegistry::Download(const std::wstring& remote_file, const std::wstring& local_path,
                                    const std::function<bool()>& cancelled, const net::FtpProgressSink& progress) {
    net::FtpSession* session = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        session = SessionForPath(remote_file);
    }
    if (!session) return net::FtpError::Failed;
    CancelBridge bridge(cancelled);
    if (bridge.Flag().load()) return net::FtpError::Cancelled;
    const net::FtpError error =
        progress ? session->DownloadWithProgress(remote_file, local_path, bridge.Flag(), progress)
                 : session->Download(remote_file, local_path, bridge.Flag());
    NoteResult(remote_file, error);
    if (error == net::FtpError::None && bridge.Flag().load()) return net::FtpError::Cancelled;
    return error;
}

net::FtpError FtpRegistry::Upload(const std::wstring& local_file, const std::wstring& remote_file,
                                  const std::function<bool()>& cancelled) {
    static const net::FtpProgressSink kNoProgress;
    return Upload(local_file, remote_file, cancelled, kNoProgress);
}

net::FtpError FtpRegistry::Upload(const std::wstring& local_file, const std::wstring& remote_file,
                                  const std::function<bool()>& cancelled, const net::FtpProgressSink& progress) {
    net::FtpSession* session = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        session = SessionForPath(remote_file);
    }
    if (!session) return net::FtpError::Failed;
    CancelBridge bridge(cancelled);
    if (bridge.Flag().load()) return net::FtpError::Cancelled;
    const net::FtpError error =
        progress ? session->UploadWithProgress(local_file, remote_file, bridge.Flag(), progress)
                 : session->Upload(local_file, remote_file, bridge.Flag());
    NoteResult(remote_file, error);
    return error;
}

net::FtpError FtpRegistry::Quote(const std::wstring& anchor_path, const std::vector<std::string>& commands,
                                 std::string& server_reply, const std::function<bool()>& cancelled) {
    net::FtpSession* session = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        session = SessionForPath(anchor_path);
    }
    if (!session) return net::FtpError::Failed;
    session->SetQuoteContext(anchor_path);
    CancelBridge bridge(cancelled);
    if (bridge.Flag().load()) return net::FtpError::Cancelled;
    const net::FtpError error = session->Quote(commands, server_reply, bridge.Flag());
    NoteResult(anchor_path, error);
    if (error == net::FtpError::None && bridge.Flag().load()) return net::FtpError::Cancelled;
    return error;
}

net::FtpError FtpRegistry::Rename(const std::wstring& from, const std::wstring& to,
                                  const std::function<bool()>& cancelled) {
    const std::string rnfr = [&] {
        const auto parsed = fs::ParseFtpPath(from);
        if (!parsed) return std::string();
        const std::wstring abs = fs::FtpRemoteAbsolute(*parsed);
        const int bytes = WideCharToMultiByte(CP_UTF8, 0, abs.c_str(), static_cast<int>(abs.size()), nullptr, 0, nullptr,
                                              nullptr);
        if (bytes <= 0) return std::string();
        std::string out(static_cast<size_t>(bytes), '\0');
        WideCharToMultiByte(CP_UTF8, 0, abs.c_str(), static_cast<int>(abs.size()), out.data(), bytes, nullptr,
                            nullptr);
        return out;
    }();
    const std::string rnto = [&] {
        const auto parsed = fs::ParseFtpPath(to);
        if (!parsed) return std::string();
        const std::wstring abs = fs::FtpRemoteAbsolute(*parsed);
        const int bytes = WideCharToMultiByte(CP_UTF8, 0, abs.c_str(), static_cast<int>(abs.size()), nullptr, 0, nullptr,
                                              nullptr);
        if (bytes <= 0) return std::string();
        std::string out(static_cast<size_t>(bytes), '\0');
        WideCharToMultiByte(CP_UTF8, 0, abs.c_str(), static_cast<int>(abs.size()), out.data(), bytes, nullptr,
                            nullptr);
        return out;
    }();
    if (rnfr.empty() || rnto.empty()) return net::FtpError::NotFound;
    std::string reply;
    return Quote(from, {"RNFR " + rnfr, "RNTO " + rnto}, reply, cancelled);
}

net::FtpError FtpRegistry::Delete(const std::wstring& path, const std::function<bool()>& cancelled) {
    const auto parsed = fs::ParseFtpPath(path);
    if (!parsed || parsed->IsRoot()) return net::FtpError::NotFound;
    const std::wstring abs = fs::FtpRemoteAbsolute(*parsed);
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, abs.c_str(), static_cast<int>(abs.size()), nullptr, 0, nullptr,
                                          nullptr);
    if (bytes <= 0) return net::FtpError::Failed;
    std::string utf8(static_cast<size_t>(bytes), '\0');
    WideCharToMultiByte(CP_UTF8, 0, abs.c_str(), static_cast<int>(abs.size()), utf8.data(), bytes, nullptr, nullptr);
    bool is_dir = false;
    {
        const std::wstring parent = [&] {
            fs::FtpPath folder = *parsed;
            if (folder.parts.empty()) return fs::FormatFtpPath(folder);
            folder.parts.pop_back();
            return fs::FormatFtpPath(folder);
        }();
        const std::wstring leaf = parsed->parts.empty() ? std::wstring() : parsed->parts.back();
        std::vector<fs::DirEntry> rows;
        if (ListFolder(parent, rows, cancelled) == net::FtpError::None) {
            for (const auto& row : rows) {
                if (_wcsicmp(row.name.c_str(), leaf.c_str()) == 0) {
                    is_dir = row.is_dir;
                    break;
                }
            }
        }
    }
    std::string reply;
    return Quote(path, {std::string(is_dir ? "RMD " : "DELE ") + utf8}, reply, cancelled);
}

net::FtpError FtpRegistry::MakeDirectory(const std::wstring& path, const std::function<bool()>& cancelled) {
    const auto parsed = fs::ParseFtpPath(path);
    if (!parsed) return net::FtpError::NotFound;
    const std::wstring abs = fs::FtpRemoteAbsolute(*parsed);
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, abs.c_str(), static_cast<int>(abs.size()), nullptr, 0, nullptr,
                                          nullptr);
    if (bytes <= 0) return net::FtpError::Failed;
    std::string utf8(static_cast<size_t>(bytes), '\0');
    WideCharToMultiByte(CP_UTF8, 0, abs.c_str(), static_cast<int>(abs.size()), utf8.data(), bytes, nullptr, nullptr);
    std::string reply;
    return Quote(path, {"MKD " + utf8}, reply, cancelled);
}

} // namespace keel::app

namespace keel {

std::wstring FtpAddressBarText(const std::wstring& keel_path) {
    const auto parsed = fs::ParseFtpPath(keel_path);
    if (!parsed) return {};
    const auto conn = app::FtpRegistry::Instance().Find(parsed->id);
    if (!conn) return {};
    std::wstring url = conn->security == app::FtpSecurity::None ? L"ftp://" : L"ftps://";
    if (!conn->anonymous && !conn->user.empty()) url += conn->user + L"@";
    url += conn->host;
    const uint16_t def = conn->security == app::FtpSecurity::Implicit ? 990 : 21;
    if (conn->port && conn->port != def) url += L":" + std::to_wstring(conn->port);
    if (parsed->parts.empty()) {
        url += L"/";
        return url;
    }
    for (const auto& part : parsed->parts) {
        url += L'/';
        url += part;
    }
    return url;
}

} // namespace keel
