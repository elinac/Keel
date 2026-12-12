// ftp_fake_server.cpp - loopback FTP server for protocol tests (ftp_fake_server.h).
#include "ftp_fake_server.h"

#include <ws2tcpip.h>

#include <algorithm>
#include <cstdio>
#include <sstream>

namespace keel::test {
namespace {

constexpr const char* kModify = "20260101120000";

bool SendAll(SOCKET s, const char* data, size_t size) {
    size_t sent = 0;
    while (sent < size) {
        const int n = send(s, data + sent, static_cast<int>(std::min<size_t>(size - sent, 16 * 1024)), 0);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool SendAll(SOCKET s, const std::string& text) { return SendAll(s, text.data(), text.size()); }

// 1 = ready, 0 = timeout, -1 = error
int WaitReadable(SOCKET s, int timeout_ms) {
    fd_set set;
    FD_ZERO(&set);
    FD_SET(s, &set);
    timeval tv{timeout_ms / 1000, (timeout_ms % 1000) * 1000};
    const int r = select(0, &set, nullptr, nullptr, &tv);
    if (r < 0) return -1;
    return r > 0 ? 1 : 0;
}

std::string UpperAscii(std::string text) {
    for (char& c : text) c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
    return text;
}

} // namespace

bool FakeFtpServer::Start() {
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
    listener_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener_ == INVALID_SOCKET) return false;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (bind(listener_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || listen(listener_, 16) != 0) {
        closesocket(listener_);
        listener_ = INVALID_SOCKET;
        return false;
    }
    int len = sizeof(addr);
    getsockname(listener_, reinterpret_cast<sockaddr*>(&addr), &len);
    port_ = ntohs(addr.sin_port);
    {
        std::lock_guard<std::mutex> lock(tree_mutex_);
        nodes_["/"] = Node{true, {}};
    }
    running_ = true;
    accept_thread_ = std::thread([this] { AcceptLoop(); });
    return true;
}

void FakeFtpServer::Stop() {
    if (!running_.exchange(false)) return;
    {
        std::lock_guard<std::mutex> lock(gate_mutex_);
        hold_ = false;
    }
    gate_cv_.notify_all();
    if (accept_thread_.joinable()) accept_thread_.join();
    std::vector<std::thread> threads;
    {
        std::lock_guard<std::mutex> lock(threads_mutex_);
        threads.swap(session_threads_);
    }
    for (auto& t : threads)
        if (t.joinable()) t.join();
    if (listener_ != INVALID_SOCKET) {
        closesocket(listener_);
        listener_ = INVALID_SOCKET;
    }
    WSACleanup();
}

void FakeFtpServer::SetCredentials(std::string user, std::string pass) {
    std::lock_guard<std::mutex> lock(cred_mutex_);
    user_ = std::move(user);
    pass_ = std::move(pass);
}

void FakeFtpServer::HoldTransfers(bool hold) {
    {
        std::lock_guard<std::mutex> lock(gate_mutex_);
        hold_ = hold;
    }
    gate_cv_.notify_all();
}

void FakeFtpServer::WaitGate() {
    std::unique_lock<std::mutex> lock(gate_mutex_);
    if (!hold_) return;
    ++held_;
    gate_cv_.wait(lock, [this] { return !hold_ || !Running(); });
    --held_;
}

void FakeFtpServer::AddDir(const std::string& path) {
    std::lock_guard<std::mutex> lock(tree_mutex_);
    nodes_[path] = Node{true, {}};
}

void FakeFtpServer::AddFile(const std::string& path, std::string data) {
    std::lock_guard<std::mutex> lock(tree_mutex_);
    nodes_[path] = Node{false, std::move(data)};
}

void FakeFtpServer::AddSymlink(const std::string& path, std::string target) {
    std::lock_guard<std::mutex> lock(tree_mutex_);
    nodes_[path] = Node{false, {}, std::move(target)};
}

bool FakeFtpServer::GetFile(const std::string& path, std::string& data) {
    std::lock_guard<std::mutex> lock(tree_mutex_);
    auto it = nodes_.find(path);
    if (it == nodes_.end() || it->second.is_dir) return false;
    data = it->second.data;
    return true;
}

bool FakeFtpServer::Exists(const std::string& path) {
    std::lock_guard<std::mutex> lock(tree_mutex_);
    return nodes_.count(path) != 0;
}

std::vector<FtpLogLine> FakeFtpServer::Log() {
    std::lock_guard<std::mutex> lock(log_mutex_);
    return log_;
}

int FakeFtpServer::FindCommand(const std::string& prefix, int from) {
    std::lock_guard<std::mutex> lock(log_mutex_);
    for (size_t i = static_cast<size_t>(std::max(from, 0)); i < log_.size(); ++i)
        if (log_[i].text.rfind(prefix, 0) == 0) return static_cast<int>(i);
    return -1;
}

void FakeFtpServer::AddLog(int conn, const std::string& text) {
    std::lock_guard<std::mutex> lock(log_mutex_);
    log_.push_back({conn, text});
}

std::string FakeFtpServer::Normalize(const std::string& cwd, const std::string& arg) {
    std::string full = (!arg.empty() && arg.front() == '/') ? arg : cwd + "/" + arg;
    std::vector<std::string> parts;
    size_t pos = 0;
    while (pos <= full.size()) {
        size_t next = full.find('/', pos);
        if (next == std::string::npos) next = full.size();
        const std::string part = full.substr(pos, next - pos);
        if (part == "..") {
            if (!parts.empty()) parts.pop_back();
        } else if (!part.empty() && part != ".") {
            parts.push_back(part);
        }
        pos = next + 1;
    }
    std::string out;
    for (const auto& part : parts) out += "/" + part;
    return out.empty() ? "/" : out;
}

void FakeFtpServer::AcceptLoop() {
    while (Running()) {
        const int ready = WaitReadable(listener_, 100);
        if (ready <= 0) {
            if (ready < 0) break;
            continue;
        }
        SOCKET client = accept(listener_, nullptr, nullptr);
        if (client == INVALID_SOCKET) continue;
        const int conn = next_conn_++;
        std::lock_guard<std::mutex> lock(threads_mutex_);
        session_threads_.emplace_back([this, client, conn] { Session(client, conn); });
    }
}

SOCKET FakeFtpServer::OpenPassive(SOCKET& listener, uint16_t& data_port) {
    if (listener != INVALID_SOCKET) closesocket(listener);
    listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener == INVALID_SOCKET) return INVALID_SOCKET;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || listen(listener, 1) != 0) {
        closesocket(listener);
        listener = INVALID_SOCKET;
        return INVALID_SOCKET;
    }
    int len = sizeof(addr);
    getsockname(listener, reinterpret_cast<sockaddr*>(&addr), &len);
    data_port = ntohs(addr.sin_port);
    return listener;
}

SOCKET FakeFtpServer::AcceptData(SOCKET listener) {
    for (int waited = 0; waited < 10000 && Running(); waited += 100) {
        const int ready = WaitReadable(listener, 100);
        if (ready < 0) return INVALID_SOCKET;
        if (ready > 0) return accept(listener, nullptr, nullptr);
    }
    return INVALID_SOCKET;
}

void FakeFtpServer::Session(SOCKET control, int conn) {
    std::string inbuf;
    std::string cwd = "/";
    std::string user;
    std::string rnfr;
    bool logged_in = false;
    SOCKET pasv = INVALID_SOCKET;
    uint16_t pasv_port = 0;

    auto reply = [&](const std::string& text) { SendAll(control, text + "\r\n"); };
    auto read_line = [&](std::string& line) {
        for (;;) {
            const size_t eol = inbuf.find("\r\n");
            if (eol != std::string::npos) {
                line = inbuf.substr(0, eol);
                inbuf.erase(0, eol + 2);
                return true;
            }
            if (!Running()) return false;
            const int ready = WaitReadable(control, 100);
            if (ready < 0) return false;
            if (ready == 0) continue;
            char buf[2048];
            const int n = recv(control, buf, sizeof(buf), 0);
            if (n <= 0) return false;
            inbuf.append(buf, static_cast<size_t>(n));
        }
    };
    auto begin_transfer = [&](SOCKET& data) {
        data = INVALID_SOCKET;
        if (pasv == INVALID_SOCKET) {
            reply("425 Use PASV first");
            return false;
        }
        reply("150 Opening data connection");
        data = AcceptData(pasv);
        closesocket(pasv);
        pasv = INVALID_SOCKET;
        if (data == INVALID_SOCKET) {
            reply("425 Cannot open data connection");
            return false;
        }
        const int now = ++active_transfers_;
        int seen = max_active_transfers_.load();
        while (now > seen && !max_active_transfers_.compare_exchange_weak(seen, now)) {}
        return true;
    };
    auto end_transfer = [&](SOCKET data, bool ok) {
        closesocket(data);
        --active_transfers_;
        if (ok) {
            ++completed_transfers_;
            reply("226 Transfer complete");
        } else {
            reply("426 Transfer aborted");
        }
    };
    auto send_data = [&](SOCKET data, const std::string& bytes) {
        const size_t first = std::min(bytes.size(), kGateChunk);
        if (!SendAll(data, bytes.data(), first)) return false;
        WaitGate();
        return SendAll(data, bytes.data() + first, bytes.size() - first);
    };
    auto list_text = [&](const std::string& dir, bool mlsd) {
        std::string text;
        std::lock_guard<std::mutex> lock(tree_mutex_);
        const std::string prefix = dir == "/" ? "/" : dir + "/";
        for (const auto& [path, node] : nodes_) {
            if (path == "/" || path.size() <= prefix.size() || path.compare(0, prefix.size(), prefix) != 0) continue;
            const std::string name = path.substr(prefix.size());
            if (name.find('/') != std::string::npos) continue;
            if (mlsd) {
                text += std::string("type=") + (node.is_dir ? "dir" : "file") + ";size=" + std::to_string(node.data.size()) +
                        ";modify=" + kModify + "; " + name + "\r\n";
            } else if (dos_list_enabled_.load()) {
                // Windows FTP Service / IIS: MM-DD-YY  HH:MMAM|PM  <DIR>|size  name
                char size_or_dir[24];
                if (node.is_dir)
                    std::snprintf(size_or_dir, sizeof(size_or_dir), "%12s", "<DIR>");
                else
                    std::snprintf(size_or_dir, sizeof(size_or_dir), "%12llu",
                                  static_cast<unsigned long long>(node.data.size()));
                text += std::string("01-18-26  02:45PM ") + size_or_dir + " " + name + "\r\n";
            } else if (!node.link_target.empty()) {
                text += "lrwxrwxrwx   1 ftp ftp " + std::to_string(node.link_target.size()) +
                        " Jan 01  2026 " + name + " -> " + node.link_target + "\r\n";
            } else {
                text += std::string(node.is_dir ? "drwxr-xr-x" : "-rw-r--r--") + "   1 ftp ftp " +
                        std::to_string(node.data.size()) + " Jan 01  2026 " + name + "\r\n";
            }
        }
        return text;
    };

    reply("220 keel fake ftp");
    std::string line;
    while (read_line(line)) {
        const size_t space = line.find(' ');
        const std::string cmd = UpperAscii(line.substr(0, space));
        const std::string arg = space == std::string::npos ? std::string() : line.substr(space + 1);
        AddLog(conn, cmd == "PASS" ? "PASS ***" : line);

        if (cmd == "QUIT") {
            reply("221 Bye");
            break;
        }
        if (cmd == "USER") {
            user = arg;
            reply("331 Password required");
            continue;
        }
        if (cmd == "PASS") {
            std::string want_user, want_pass;
            {
                std::lock_guard<std::mutex> lock(cred_mutex_);
                want_user = user_;
                want_pass = pass_;
            }
            if (user == want_user && arg == want_pass) {
                logged_in = true;
                ++logins_;
                reply("230 Logged in");
            } else {
                ++failed_logins_;
                reply("530 Login incorrect");
            }
            continue;
        }
        if (!logged_in) {
            reply("530 Please login");
            continue;
        }

        if (cmd == "SYST") {
            reply("215 UNIX Type: L8");
        } else if (cmd == "PWD") {
            reply("257 \"" + cwd + "\" is current directory");
        } else if (cmd == "TYPE" || cmd == "MODE" || cmd == "STRU" || cmd == "NOOP") {
            reply("200 OK");
        } else if (cmd == "FEAT") {
            std::string text = "211-Features\r\n";
            if (utf8_enabled_) text += " UTF8\r\n";
            if (mlsd_enabled_) text += " MLST type*;size*;modify*;\r\n";
            text += "211 End";
            reply(text);
        } else if (cmd == "OPTS") {
            if (UpperAscii(arg) == "UTF8 ON" && utf8_enabled_) reply("200 UTF8 on");
            else reply("501 Option not supported");
        } else if (cmd == "CWD" || cmd == "CDUP") {
            const std::string target = Normalize(cwd, cmd == "CDUP" ? std::string("..") : arg);
            std::lock_guard<std::mutex> lock(tree_mutex_);
            auto it = nodes_.find(target);
            if (it != nodes_.end() && it->second.is_dir) {
                cwd = target;
                reply("250 OK");
            } else {
                reply("550 No such directory");
            }
        } else if (cmd == "PASV" || cmd == "EPSV") {
            if (OpenPassive(pasv, pasv_port) == INVALID_SOCKET) {
                reply("425 Cannot open passive port");
            } else if (cmd == "PASV") {
                reply("227 Entering Passive Mode (127,0,0,1," + std::to_string(pasv_port >> 8) + "," +
                      std::to_string(pasv_port & 0xff) + ")");
            } else {
                reply("229 Entering Extended Passive Mode (|||" + std::to_string(pasv_port) + "|)");
            }
        } else if (cmd == "SIZE") {
            std::string data;
            if (GetFile(Normalize(cwd, arg), data)) reply("213 " + std::to_string(data.size()));
            else reply("550 No such file");
        } else if (cmd == "MDTM") {
            if (Exists(Normalize(cwd, arg))) reply(std::string("213 ") + kModify);
            else reply("550 No such file");
        } else if (cmd == "MLSD" || cmd == "LIST" || cmd == "NLST") {
            if (cmd == "MLSD" && !mlsd_enabled_) {
                reply("500 MLSD not understood");
                continue;
            }
            const bool flags = !arg.empty() && arg.front() == '-';
            const std::string dir = (arg.empty() || flags) ? cwd : Normalize(cwd, arg);
            bool is_dir = false;
            {
                std::lock_guard<std::mutex> lock(tree_mutex_);
                auto it = nodes_.find(dir);
                is_dir = it != nodes_.end() && it->second.is_dir;
            }
            if (!is_dir) {
                reply("550 No such directory");
                continue;
            }
            SOCKET data = INVALID_SOCKET;
            if (!begin_transfer(data)) continue;
            end_transfer(data, send_data(data, list_text(dir, cmd == "MLSD")));
        } else if (cmd == "RETR") {
            std::string bytes;
            if (!GetFile(Normalize(cwd, arg), bytes)) {
                reply("550 No such file");
                continue;
            }
            SOCKET data = INVALID_SOCKET;
            if (!begin_transfer(data)) continue;
            end_transfer(data, send_data(data, bytes));
        } else if (cmd == "STOR") {
            const std::string path = Normalize(cwd, arg);
            const std::string parent = path.substr(0, std::max<size_t>(path.find_last_of('/'), 1));
            if (!Exists(parent)) {
                reply("550 No such directory");
                continue;
            }
            SOCKET data = INVALID_SOCKET;
            if (!begin_transfer(data)) continue;
            std::string received;
            bool gated = false;
            char buf[16 * 1024];
            for (;;) {
                const int ready = WaitReadable(data, 100);
                if (ready < 0 || (!Running() && ready == 0)) break;
                if (ready == 0) continue;
                const int n = recv(data, buf, sizeof(buf), 0);
                if (n > 0) received.append(buf, static_cast<size_t>(n));
                if (!gated && (n <= 0 || received.size() >= kGateChunk)) {
                    gated = true;
                    WaitGate();
                }
                if (n <= 0) break;
            }
            AddFile(path, std::move(received));
            end_transfer(data, true);
        } else if (cmd == "DELE" || cmd == "RMD") {
            const std::string path = Normalize(cwd, arg);
            std::lock_guard<std::mutex> lock(tree_mutex_);
            auto it = nodes_.find(path);
            if (it == nodes_.end() || it->second.is_dir != (cmd == "RMD")) {
                reply("550 Not found");
            } else {
                bool has_child = false;
                if (it->second.is_dir) {
                    const std::string prefix = path + "/";
                    for (const auto& [p, node] : nodes_)
                        if (p.compare(0, prefix.size(), prefix) == 0) has_child = true;
                }
                if (has_child) {
                    reply("550 Directory not empty");
                } else {
                    nodes_.erase(it);
                    reply("250 Deleted");
                }
            }
        } else if (cmd == "MKD") {
            const std::string path = Normalize(cwd, arg);
            std::lock_guard<std::mutex> lock(tree_mutex_);
            if (nodes_.count(path)) {
                reply("550 Exists");
            } else {
                nodes_[path] = Node{true, {}};
                reply("257 \"" + path + "\" created");
            }
        } else if (cmd == "RNFR") {
            const std::string path = Normalize(cwd, arg);
            if (Exists(path)) {
                rnfr = path;
                reply("350 Ready for RNTO");
            } else {
                reply("550 Not found");
            }
        } else if (cmd == "RNTO") {
            const std::string to = Normalize(cwd, arg);
            std::lock_guard<std::mutex> lock(tree_mutex_);
            if (rnfr.empty() || !nodes_.count(rnfr) || nodes_.count(to)) {
                reply("550 Rename failed");
            } else {
                std::vector<std::pair<std::string, Node>> moved;
                for (auto it = nodes_.begin(); it != nodes_.end();) {
                    if (it->first == rnfr || it->first.compare(0, rnfr.size() + 1, rnfr + "/") == 0) {
                        moved.emplace_back(to + it->first.substr(rnfr.size()), std::move(it->second));
                        it = nodes_.erase(it);
                    } else {
                        ++it;
                    }
                }
                for (auto& [p, node] : moved) nodes_[p] = std::move(node);
                reply("250 Renamed");
            }
            rnfr.clear();
        } else {
            reply("500 Unsupported command");
        }
    }

    if (pasv != INVALID_SOCKET) closesocket(pasv);
    closesocket(control);
}

} // namespace keel::test
