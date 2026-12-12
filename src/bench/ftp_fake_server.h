// ftp_fake_server.h - Minimal loopback TCP FTP server for protocol tests (no network).
//
// In-memory tree, passive data connections only, USER/PASS login, MLSD/LIST/RETR/STOR/
// DELE/MKD/RMD/RNFR/RNTO/SIZE/MDTM/OPTS. Knobs: MLSD on/off, UTF-8 on/off, and a gate that
// parks RETR/STOR/LIST/MLSD data phases after the first chunk so tests can observe
// concurrency, progress and cancellation.
#pragma once
#include <winsock2.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace keel::test {

struct FtpLogLine {
    int conn = 0;
    std::string text; // client command, PASS redacted
};

class FakeFtpServer {
public:
    FakeFtpServer() = default;
    ~FakeFtpServer() { Stop(); }
    FakeFtpServer(const FakeFtpServer&) = delete;
    FakeFtpServer& operator=(const FakeFtpServer&) = delete;

    bool Start();
    void Stop();
    uint16_t port() const { return port_; }

    void SetCredentials(std::string user, std::string pass);
    void SetMlsdEnabled(bool enabled) { mlsd_enabled_ = enabled; }
    // When true, LIST uses Windows FTP Service / IIS DOS lines instead of UNIX.
    void SetDosListEnabled(bool enabled) { dos_list_enabled_ = enabled; }
    void SetUtf8Enabled(bool enabled) { utf8_enabled_ = enabled; }
    // While held, data phases stop after the first chunk (up to kGateChunk bytes).
    void HoldTransfers(bool hold);

    // Paths are absolute with '/', bytes are sent verbatim (UTF-8 unless the test says otherwise).
    void AddDir(const std::string& path);
    void AddFile(const std::string& path, std::string data);
    // UNIX LIST only: emits an `l` line with "name -> target".
    void AddSymlink(const std::string& path, std::string target);
    bool GetFile(const std::string& path, std::string& data);
    bool Exists(const std::string& path);

    std::vector<FtpLogLine> Log();
    // Index of the first log line starting with prefix at or after from, or -1.
    int FindCommand(const std::string& prefix, int from = 0);
    int Logins() const { return logins_.load(); }
    int FailedLogins() const { return failed_logins_.load(); }
    int ActiveTransfers() const { return active_transfers_.load(); }
    int MaxActiveTransfers() const { return max_active_transfers_.load(); }
    int HeldAtGate() const { return held_.load(); }
    int CompletedTransfers() const { return completed_transfers_.load(); }

    static constexpr size_t kGateChunk = 32 * 1024;

private:
    struct Node {
        bool is_dir = false;
        std::string data;
        std::string link_target; // non-empty => UNIX symlink listing row
    };

    void AcceptLoop();
    void Session(SOCKET control, int conn);
    SOCKET OpenPassive(SOCKET& listener, uint16_t& data_port);
    SOCKET AcceptData(SOCKET listener);
    void WaitGate();
    void AddLog(int conn, const std::string& text);
    static std::string Normalize(const std::string& cwd, const std::string& arg);
    bool Running() const { return running_.load(); }

    std::atomic_bool running_{false};
    SOCKET listener_ = INVALID_SOCKET;
    uint16_t port_ = 0;
    std::thread accept_thread_;
    std::mutex threads_mutex_;
    std::vector<std::thread> session_threads_;

    std::mutex tree_mutex_;
    std::map<std::string, Node> nodes_;

    std::mutex log_mutex_;
    std::vector<FtpLogLine> log_;

    std::mutex gate_mutex_;
    std::condition_variable gate_cv_;
    bool hold_ = false;

    std::mutex cred_mutex_;
    std::string user_ = "keel";
    std::string pass_ = "secret";

    std::atomic_bool mlsd_enabled_{true};
    std::atomic_bool dos_list_enabled_{false};
    std::atomic_bool utf8_enabled_{true};
    std::atomic_int next_conn_{1};
    std::atomic_int logins_{0};
    std::atomic_int failed_logins_{0};
    std::atomic_int active_transfers_{0};
    std::atomic_int max_active_transfers_{0};
    std::atomic_int held_{0};
    std::atomic_int completed_transfers_{0};
};

} // namespace keel::test
