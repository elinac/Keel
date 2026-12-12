// ftp_session_curl.cpp - libcurl FTP/FTPS listing (ftp_session.h).
//
// Each operation (list / RETR / STOR / quote) is its own control connection and
// login. Operations run through a private curl multi so cancel is
// curl_multi_remove_handle, and at most two operations per host:port run at once
// across all sessions; further ones wait for a slot (cancel-aware).
#include "ftp_session.h"

#include "ftp_cert.h"
#include "ftp_encoding.h"
#include "../fs/ftp_path.h"

#include <cstdio>

#include <curl/curl.h>

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace keel::net {
namespace {

constexpr size_t kFtpBatchSize = 200;
constexpr long kConnectTimeoutMs = 15'000;
constexpr long kTransferTimeoutMs = 120'000;
constexpr int kMaxOpsPerHost = 2;

std::once_flag g_curl_init_once;

class HostSlots {
public:
    static HostSlots& Instance() {
        static HostSlots* slots = new HostSlots();
        return *slots;
    }

    bool Acquire(const std::string& key, const std::atomic_bool& cancel) {
        std::unique_lock<std::mutex> lock(mutex_);
        for (;;) {
            if (cancel.load()) return false;
            int& active = active_[key];
            if (active < kMaxOpsPerHost) {
                ++active;
                return true;
            }
            cv_.wait_for(lock, std::chrono::milliseconds(25));
        }
    }

    void Release(const std::string& key) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto it = active_.find(key);
            if (it != active_.end() && --it->second <= 0) active_.erase(it);
        }
        cv_.notify_all();
    }

private:
    std::mutex mutex_;
    std::condition_variable cv_;
    std::unordered_map<std::string, int> active_;
};

class SlotGuard {
public:
    SlotGuard(std::string key, const std::atomic_bool& cancel)
        : key_(std::move(key)), held_(HostSlots::Instance().Acquire(key_, cancel)) {}
    ~SlotGuard() {
        if (held_) HostSlots::Instance().Release(key_);
    }
    SlotGuard(const SlotGuard&) = delete;
    SlotGuard& operator=(const SlotGuard&) = delete;
    bool held() const { return held_; }

private:
    std::string key_;
    bool held_;
};

std::string WideToUtf8(std::wstring_view wide) {
    if (wide.empty()) return {};
    const int bytes =
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (bytes <= 0) return {};
    std::string out(static_cast<size_t>(bytes), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), bytes, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(std::string_view utf8) {
    if (utf8.empty()) return {};
    const int chars = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int>(utf8.size()),
                                          nullptr, 0);
    if (chars <= 0) return {};
    std::wstring out(static_cast<size_t>(chars), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int>(utf8.size()), out.data(), chars);
    return out;
}

std::wstring DecodeFtpName(std::string_view raw, std::wstring_view preferred, bool* used_ansi = nullptr) {
    return DecodeFtpBytes(raw, preferred, used_ansi);
}

std::string UrlPathEscape(std::string_view segment) {
    char* encoded = curl_easy_escape(nullptr, segment.data(), static_cast<int>(segment.size()));
    if (!encoded) return std::string(segment);
    std::string out(encoded);
    curl_free(encoded);
    return out;
}

std::string BuildBaseUrl(const keel::app::FtpConnection& conn) {
    const bool implicit = conn.security == keel::app::FtpSecurity::Implicit;
    const char* scheme = implicit ? "ftps" : "ftp";
    std::string host = WideToUtf8(conn.host);
    std::string url = scheme;
    url += "://";
    url += host;
    const uint16_t default_port = implicit ? 990 : 21;
    if (conn.port != 0 && conn.port != default_port) {
        url += ':';
        url += std::to_string(conn.port);
    }
    url += '/';
    return url;
}

// Append "/a/b" (absolute FTP path) onto a base URL that already ends with '/'.
// Escapes each segment; keeps '/' separators (the previous loop skipped them after i=next).
void AppendRemotePath(std::string& url, std::string_view absolute) {
    if (absolute.empty() || absolute == "/") return;
    size_t i = absolute.front() == '/' ? 1 : 0;
    while (i < absolute.size()) {
        const size_t next = absolute.find('/', i);
        const std::string_view part = absolute.substr(i, (next == std::string::npos ? absolute.size() : next) - i);
        if (!part.empty()) {
            if (url.back() != '/') url += '/';
            url += UrlPathEscape(part);
        }
        if (next == std::string::npos) break;
        i = next + 1;
    }
}

std::string HostSlotKey(const keel::app::FtpConnection& conn) {
    std::string key = WideToUtf8(conn.host);
    std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const uint16_t default_port = conn.security == keel::app::FtpSecurity::Implicit ? 990 : 21;
    key += ':';
    key += std::to_string(conn.port ? conn.port : default_port);
    return key;
}

std::string PinnedPublicKeyOption(const std::wstring& pin_sha256) {
    if (pin_sha256.empty()) return {};
    const std::string pin = WideToUtf8(pin_sha256);
    if (pin.rfind("sha256//", 0) == 0) return pin;
    return "sha256//" + pin;
}

FILETIME FileTimeFromMlsdModify(std::string_view value) {
    FILETIME ft{};
    if (value.size() < 14) return ft;
    auto take = [&](size_t offset, size_t digits, WORD& dest) {
        if (offset + digits > value.size()) return false;
        int v = 0;
        for (size_t i = 0; i < digits; ++i) {
            const char c = value[offset + i];
            if (c < '0' || c > '9') return false;
            v = v * 10 + (c - '0');
        }
        dest = static_cast<WORD>(v);
        return true;
    };
    SYSTEMTIME st{};
    if (!take(0, 4, st.wYear) || !take(4, 2, st.wMonth) || !take(6, 2, st.wDay) || !take(8, 2, st.wHour) ||
        !take(10, 2, st.wMinute) || !take(12, 2, st.wSecond))
        return ft;
    st.wMilliseconds = 0;
    FILETIME local{};
    if (!SystemTimeToFileTime(&st, &local)) return ft;
    LocalFileTimeToFileTime(&local, &ft);
    return ft;
}

FILETIME FileTimeFromListToken(std::string_view mon, std::string_view day, std::string_view time_or_year) {
    static const char* kMonths = "JanFebMarAprMayJunJulAugSepOctNovDec";
    int month = 0;
    for (int i = 0; i < 12; ++i) {
        if (mon.size() >= 3 && mon.substr(0, 3) == std::string_view(kMonths + i * 3, 3)) {
            month = i + 1;
            break;
        }
    }
  int day_n = 0;
    std::from_chars(day.data(), day.data() + day.size(), day_n);
    SYSTEMTIME st{};
    st.wDay = static_cast<WORD>(day_n);
    st.wMonth = static_cast<WORD>(month);
    if (time_or_year.find(':') != std::string_view::npos) {
        int hour = 0, minute = 0;
        const auto colon = time_or_year.find(':');
        std::from_chars(time_or_year.data(), time_or_year.data() + colon, hour);
        std::from_chars(time_or_year.data() + colon + 1, time_or_year.data() + time_or_year.size(), minute);
        st.wHour = static_cast<WORD>(hour);
        st.wMinute = static_cast<WORD>(minute);
        SYSTEMTIME now{};
        GetLocalTime(&now);
        st.wYear = now.wYear;
    } else {
        int year = 0;
        std::from_chars(time_or_year.data(), time_or_year.data() + time_or_year.size(), year);
        st.wYear = static_cast<WORD>(year);
        st.wHour = 0;
        st.wMinute = 0;
    }
    st.wSecond = 0;
    st.wMilliseconds = 0;
    FILETIME local{};
    if (!SystemTimeToFileTime(&st, &local)) return {};
    FILETIME ft{};
    LocalFileTimeToFileTime(&local, &ft);
    return ft;
}

struct ListBuffer {
    std::string bytes;
};

size_t CurlListWrite(char* ptr, size_t size, size_t nmemb, void* userdata) {
    const size_t total = size * nmemb;
    auto* buf = static_cast<ListBuffer*>(userdata);
    buf->bytes.append(ptr, total);
    return total;
}

struct XferContext {
    const std::atomic_bool* cancel = nullptr;
    const FtpProgressSink* progress = nullptr;
};

int CurlXferInfo(void* userdata, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow) {
    const auto* ctx = static_cast<const XferContext*>(userdata);
    if (!ctx) return 0;
    if (ctx->cancel && ctx->cancel->load()) return 1;
    if (ctx->progress && *ctx->progress) {
        const bool upload = ultotal > 0 || ulnow > 0;
        (*ctx->progress)(static_cast<uint64_t>(upload ? ulnow : dlnow), static_cast<uint64_t>(upload ? ultotal : dltotal));
    }
    return 0;
}

// Owns one curl multi per operation; cancel is curl_multi_remove_handle. Keeping the
// multi for the whole operation lets a LIST fallback reuse the same login.
class MultiRunner {
public:
    MultiRunner() : multi_(curl_multi_init()) {}
    ~MultiRunner() {
        if (multi_) curl_multi_cleanup(multi_);
    }
    MultiRunner(const MultiRunner&) = delete;
    MultiRunner& operator=(const MultiRunner&) = delete;

    CURLcode Run(CURL* easy, const std::atomic_bool& cancel) {
        if (!multi_) return CURLE_FAILED_INIT;
        if (curl_multi_add_handle(multi_, easy) != CURLM_OK) return CURLE_FAILED_INIT;
        CURLcode result = CURLE_FAILED_INIT;
        bool finished = false;
        int running = 1;
        while (!finished) {
            if (cancel.load()) {
                result = CURLE_ABORTED_BY_CALLBACK;
                break;
            }
            if (curl_multi_perform(multi_, &running) != CURLM_OK) break;
            int queued = 0;
            while (CURLMsg* msg = curl_multi_info_read(multi_, &queued)) {
                if (msg->msg == CURLMSG_DONE && msg->easy_handle == easy) {
                    result = msg->data.result;
                    finished = true;
                }
            }
            if (finished || running == 0) break;
            curl_multi_poll(multi_, nullptr, 0, 25, nullptr);
        }
        curl_multi_remove_handle(multi_, easy);
        return result;
    }

private:
    CURLM* multi_;
};

class QuoteList {
public:
    ~QuoteList() {
        if (list_) curl_slist_free_all(list_);
    }
    void Add(const std::string& command) { list_ = curl_slist_append(list_, command.c_str()); }
    curl_slist* get() const { return list_; }

private:
    curl_slist* list_ = nullptr;
};

FtpError MapCurlCode(CURLcode code) {
    switch (code) {
    case CURLE_OK:
        return FtpError::None;
    case CURLE_LOGIN_DENIED:
        return FtpError::AuthFailed;
    case CURLE_OPERATION_TIMEDOUT:
    case CURLE_COULDNT_CONNECT:
    case CURLE_COULDNT_RESOLVE_HOST:
        return FtpError::TimedOut;
    case CURLE_ABORTED_BY_CALLBACK:
        return FtpError::Cancelled;
    case CURLE_REMOTE_FILE_NOT_FOUND:
    case CURLE_FTP_COULDNT_RETR_FILE:
        return FtpError::NotFound;
    default:
        return FtpError::Failed;
    }
}

void ApplyCommonOptions(CURL* easy, const keel::app::FtpConnection& conn, const std::wstring& password,
                        const std::string& url, XferContext& xfer, ListBuffer& buffer) {
    const std::string user = WideToUtf8(conn.user);
    const std::string pass = WideToUtf8(password);
    curl_easy_setopt(easy, CURLOPT_URL, url.c_str());
    curl_easy_setopt(easy, CURLOPT_USERNAME, user.c_str());
    curl_easy_setopt(easy, CURLOPT_PASSWORD, pass.c_str());
    curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT_MS, kConnectTimeoutMs);
    curl_easy_setopt(easy, CURLOPT_TIMEOUT_MS, kTransferTimeoutMs);
    curl_easy_setopt(easy, CURLOPT_NOBODY, 0L);
    curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, CurlListWrite);
    curl_easy_setopt(easy, CURLOPT_WRITEDATA, &buffer);
    curl_easy_setopt(easy, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(easy, CURLOPT_XFERINFOFUNCTION, CurlXferInfo);
    curl_easy_setopt(easy, CURLOPT_XFERINFODATA, &xfer);
    const std::string pinned = PinnedPublicKeyOption(conn.pin_sha256);
    // Schannel verifies the chain by default. A key the user pinned replaces the chain check for
    // this one connection only (a self-signed server has no chain Windows trusts); the exact key
    // must still match. Every other connection keeps full verification.
    curl_easy_setopt(easy, CURLOPT_SSL_VERIFYPEER, pinned.empty() ? 1L : 0L);
    curl_easy_setopt(easy, CURLOPT_SSL_VERIFYHOST, pinned.empty() ? 2L : 0L);
    if (conn.security == keel::app::FtpSecurity::Explicit)
        curl_easy_setopt(easy, CURLOPT_USE_SSL, static_cast<long>(CURLUSESSL_ALL));
    if (!conn.passive) curl_easy_setopt(easy, CURLOPT_FTPPORT, "-");
    if (!pinned.empty()) curl_easy_setopt(easy, CURLOPT_PINNEDPUBLICKEY, pinned.c_str());
}

size_t CurlHeaderCollect(char* ptr, size_t size, size_t nmemb, void* userdata) {
    static_cast<std::string*>(userdata)->append(ptr, size * nmemb);
    return size * nmemb;
}

std::string_view CertInfoValue(const curl_slist* item, std::string_view key) {
    if (!item || !item->data) return {};
    const std::string_view text(item->data);
    return text.size() > key.size() && text.substr(0, key.size()) == key ? text.substr(key.size()) : std::string_view();
}

// The server's own certificate (the one CURLOPT_PINNEDPUBLICKEY compares): the entry that no
// other entry names as its issuer. Empty when libcurl returned no certificates.
std::string LeafPinFromCertInfo(CURL* easy) {
    curl_certinfo* info = nullptr;
    if (curl_easy_getinfo(easy, CURLINFO_CERTINFO, &info) != CURLE_OK || !info || info->num_of_certs <= 0) return {};
    struct Entry {
        std::string subject, issuer, pin;
    };
    std::vector<Entry> certs;
    for (int i = 0; i < info->num_of_certs; ++i) {
        Entry entry;
        for (const curl_slist* item = info->certinfo[i]; item; item = item->next) {
            if (const auto v = CertInfoValue(item, "Subject:"); !v.empty()) entry.subject = std::string(v);
            else if (const auto v2 = CertInfoValue(item, "Issuer:"); !v2.empty()) entry.issuer = std::string(v2);
            else if (const auto v3 = CertInfoValue(item, "Cert:"); !v3.empty()) entry.pin = PublicKeyPinFromPem(v3);
        }
        certs.push_back(std::move(entry));
    }
    for (const auto& candidate : certs) {
        if (candidate.pin.empty()) continue;
        const bool issues_another = std::any_of(certs.begin(), certs.end(), [&](const Entry& other) {
            return &other != &candidate && !candidate.subject.empty() && other.issuer == candidate.subject &&
                   other.subject != candidate.subject;
        });
        if (!issues_another) return candidate.pin;
    }
    return certs.front().pin;
}

std::wstring TrimReply(std::string_view text, std::wstring_view encoding) {
    while (!text.empty() && (text.back() == '\r' || text.back() == '\n' || text.back() == ' ')) text.remove_suffix(1);
    return DecodeFtpName(text, encoding);
}

// Last 4xx/5xx control reply in the header log libcurl hands over for FTP.
std::string LastErrorReply(const std::string& headers) {
    std::string last;
    size_t start = 0;
    while (start < headers.size()) {
        size_t end = headers.find('\n', start);
        if (end == std::string::npos) end = headers.size();
        std::string_view line(headers.data() + start, end - start);
        if (line.size() > 3 && (line[0] == '4' || line[0] == '5') && std::isdigit(static_cast<unsigned char>(line[1])) &&
            std::isdigit(static_cast<unsigned char>(line[2])) && (line[3] == ' ' || line[3] == '-'))
            last.assign(line);
        start = end + 1;
    }
    return last;
}

std::wstring PwdFromReplies(const std::string& headers, std::wstring_view encoding) {
    size_t start = 0;
    std::string found;
    while (start < headers.size()) {
        size_t end = headers.find('\n', start);
        if (end == std::string::npos) end = headers.size();
        const std::string_view line(headers.data() + start, end - start);
        if (line.size() > 4 && line.substr(0, 4) == "257 ") {
            const size_t open = line.find('"');
            const size_t close = line.rfind('"');
            if (open != std::string_view::npos && close != std::string_view::npos && close > open)
                found.assign(line.substr(open + 1, close - open - 1));
        }
        start = end + 1;
    }
    return DecodeFtpName(found, encoding);
}

bool ParseMlsdLine(std::string_view line, fs::DirEntry& entry, std::wstring_view encoding, bool* used_ansi) {
    if (line.empty()) return false;
    // Facts contain no spaces; everything after the first space is the (possibly spaced) name.
    const size_t sp = line.find(' ');
    if (sp == std::string_view::npos || sp + 1 >= line.size()) return false;
    const std::string_view facts = line.substr(0, sp);
    const std::string_view name = line.substr(sp + 1);
    if (name == "." || name == "..") return false;
    bool is_dir = false;
    uint64_t size = 0;
    FILETIME mtime{};
    for (size_t pos = 0; pos < facts.size();) {
        const size_t semi = facts.find(';', pos);
        const std::string_view token = facts.substr(pos, semi == std::string_view::npos ? std::string_view::npos : semi - pos);
        const size_t eq = token.find('=');
        if (eq != std::string_view::npos) {
            const std::string_view key = token.substr(0, eq);
            const std::string_view val = token.substr(eq + 1);
            if (key == "type")
                is_dir = val == "dir" || val == "cdir" || val == "pdir";
            else if (key == "size") {
                uint64_t parsed = 0;
                std::from_chars(val.data(), val.data() + val.size(), parsed);
                size = parsed;
            } else if (key == "modify") {
                mtime = FileTimeFromMlsdModify(val);
            }
        }
        if (semi == std::string_view::npos) break;
        pos = semi + 1;
    }
    entry.name = DecodeFtpName(name, encoding, used_ansi);
    if (entry.name.empty()) return false;
    entry.is_dir = is_dir;
    entry.attrs = is_dir ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
    entry.size = is_dir ? 0 : size;
    entry.mtime = mtime;
    entry.ctime = mtime;
    return true;
}

// Windows FTP Service / IIS LIST: "MM-DD-YY  HH:MMAM       <DIR>          name"
// or "MM-DD-YY  HH:MMPM                1234 name" (size right-padded).
bool ParseDosListLine(std::string_view line, fs::DirEntry& entry, std::wstring_view encoding, bool* used_ansi) {
    auto is_digit = [](unsigned char c) { return c >= '0' && c <= '9'; };
    size_t i = 0;
    while (i < line.size() && line[i] == ' ') ++i;
    auto consume_digits = [&](size_t min_n, size_t max_n) {
        size_t n = 0;
        while (i < line.size() && is_digit(static_cast<unsigned char>(line[i])) && n < max_n) {
            ++i;
            ++n;
        }
        return n >= min_n;
    };
    if (!consume_digits(1, 2) || i >= line.size() || line[i++] != '-') return false;
    if (!consume_digits(1, 2) || i >= line.size() || line[i++] != '-') return false;
    if (!consume_digits(2, 4)) return false;
    if (i >= line.size() || line[i++] != ' ') return false;
    while (i < line.size() && line[i] == ' ') ++i;
    if (!consume_digits(1, 2) || i >= line.size() || line[i++] != ':') return false;
    if (!consume_digits(2, 2)) return false;
    if (i < line.size() && line[i] == ' ') ++i;
    if (i + 1 >= line.size()) return false;
    const char ampm = static_cast<char>(std::toupper(static_cast<unsigned char>(line[i])));
    const char marker = static_cast<char>(std::toupper(static_cast<unsigned char>(line[i + 1])));
    if ((ampm != 'A' && ampm != 'P') || marker != 'M') return false;
    i += 2;
    while (i < line.size() && line[i] == ' ') ++i;
    bool is_dir = false;
    uint64_t size = 0;
    constexpr std::string_view kDir = "<DIR>";
    if (line.substr(i).starts_with(kDir)) {
        is_dir = true;
        i += kDir.size();
    } else {
        const size_t start = i;
        while (i < line.size() && is_digit(static_cast<unsigned char>(line[i]))) ++i;
        if (i == start) return false;
        std::from_chars(line.data() + start, line.data() + i, size);
    }
    while (i < line.size() && line[i] == ' ') ++i;
    if (i >= line.size()) return false;
    const std::string_view name = line.substr(i);
    if (name == "." || name == "..") return false;
    entry.name = DecodeFtpName(name, encoding, used_ansi);
    if (entry.name.empty()) return false;
    entry.is_dir = is_dir;
    entry.attrs = is_dir ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
    entry.size = is_dir ? 0 : size;
    entry.mtime = {};
    entry.ctime = {};
    return true;
}

bool LooksLikeUnixMonth(std::string_view tok) {
    if (tok.size() != 3) return false;
    for (char c : tok) {
        if (!std::isalpha(static_cast<unsigned char>(c))) return false;
    }
    return true;
}

bool LooksLikeUnixDay(std::string_view tok) {
    if (tok.empty() || tok.size() > 2) return false;
    for (char c : tok) {
        if (c < '0' || c > '9') return false;
    }
    return true;
}

bool LooksLikeUnixTimeOrYear(std::string_view tok) {
    if (tok.size() == 4) {
        for (char c : tok) {
            if (c < '0' || c > '9') return false;
        }
        return true;
    }
    if (tok.size() == 5 && tok[2] == ':') {
        return (tok[0] >= '0' && tok[0] <= '9') && (tok[1] >= '0' && tok[1] <= '9') &&
               (tok[3] >= '0' && tok[3] <= '9') && (tok[4] >= '0' && tok[4] <= '9');
    }
    return false;
}

// UNIX ls -l (and IIS StyleUnix): name may contain spaces; symlinks use 'l' and " -> ".
bool ParseUnixListLine(std::string_view line, fs::DirEntry& entry, std::wstring_view encoding, bool* used_ansi) {
    if (line.size() < 10) return false;
    const char kind = line[0];
    if (kind != 'd' && kind != '-' && kind != 'l') return false;
    const bool is_dir = kind == 'd';

    std::vector<std::string_view> tokens;
    tokens.reserve(16);
    size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && line[i] == ' ') ++i;
        if (i >= line.size()) break;
        const size_t start = i;
        while (i < line.size() && line[i] != ' ') ++i;
        tokens.emplace_back(line.substr(start, i - start));
    }
    // perms links owner [group] size month day time name...
    if (tokens.size() < 8) return false;
    size_t month_i = 0;
    for (size_t t = 4; t + 2 < tokens.size(); ++t) {
        if (LooksLikeUnixMonth(tokens[t]) && LooksLikeUnixDay(tokens[t + 1]) &&
            LooksLikeUnixTimeOrYear(tokens[t + 2])) {
            month_i = t;
            break;
        }
    }
    if (month_i == 0 || month_i < 4) return false;
    const size_t name_i = month_i + 3;
    if (name_i >= tokens.size()) return false;
    const size_t name_byte = static_cast<size_t>(tokens[name_i].data() - line.data());
    std::string_view name = line.substr(name_byte);
    while (!name.empty() && (name.back() == '\r' || name.back() == ' ')) name.remove_suffix(1);
    if (kind == 'l') {
        const size_t arrow = name.find(" -> ");
        if (arrow != std::string_view::npos) name = name.substr(0, arrow);
    }
    if (name.empty() || name == "." || name == "..") return false;

    uint64_t size = 0;
    if (!is_dir && month_i >= 1) {
        const auto sz = tokens[month_i - 1];
        std::from_chars(sz.data(), sz.data() + sz.size(), size);
    }

    entry.name = DecodeFtpName(name, encoding, used_ansi);
    if (entry.name.empty()) return false;
    entry.is_dir = is_dir;
    entry.attrs = is_dir ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
    entry.size = is_dir ? 0 : size;
    entry.mtime = FileTimeFromListToken(tokens[month_i], tokens[month_i + 1], tokens[month_i + 2]);
    entry.ctime = entry.mtime;
    return true;
}

std::vector<fs::DirEntry> ParseListingText(const std::string& text, bool mlsd, std::wstring_view encoding,
                                           bool* used_ansi) {
    std::vector<fs::DirEntry> out;
    size_t line_start = 0;
    while (line_start < text.size()) {
        size_t line_end = text.find('\n', line_start);
        if (line_end == std::string::npos) line_end = text.size();
        std::string_view line(text.data() + line_start, line_end - line_start);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        line_start = line_end + 1;
        fs::DirEntry entry;
        const bool ok = mlsd ? ParseMlsdLine(line, entry, encoding, used_ansi)
                             : (ParseUnixListLine(line, entry, encoding, used_ansi) ||
                                ParseDosListLine(line, entry, encoding, used_ansi));
        if (ok) out.push_back(std::move(entry));
    }
    return out;
}

class CurlFtpSession final : public FtpSession {
public:
    CurlFtpSession(keel::app::FtpConnection conn, std::wstring password)
        : conn_(std::move(conn)), password_(std::move(password)) {}

    std::wstring WireEncoding() const override { return conn_.encoding; }

    std::string EncodeRemoteAbsolute(std::wstring_view abs) const override {
        return EncodeFtpAbsolutePath(abs, conn_.encoding);
    }

    bool TakeEncodingLearned(std::wstring& out_encoding) override {
        if (!encoding_learned_) return false;
        encoding_learned_ = false;
        out_encoding = conn_.encoding;
        return true;
    }

    FtpError Enumerate(const std::wstring& folder, const FtpBatchSink& sink,
                       const std::atomic_bool& cancel) override {
        if (cancel.load()) return FtpError::Cancelled;
        const auto parsed = fs::ParseFtpPath(folder);
        if (!parsed) return FtpError::NotFound;

        std::string url = BuildBaseUrl(conn_);
        AppendRemotePath(url, EncodeFtpAbsolutePath(fs::FtpRemoteAbsolute(*parsed), conn_.encoding));

        // 没有结尾斜杠时 libcurl 把最后一段当文件名，会列出上级目录。
        if (url.back() != '/') url += '/';

        SlotGuard slot(HostSlotKey(conn_), cancel);
        if (!slot.held()) return FtpError::Cancelled;

        CURL* easy = curl_easy_init();
        if (!easy) return FtpError::Failed;

        ListBuffer buffer;
        XferContext xfer{&cancel, nullptr};
        ApplyCommonOptions(easy, conn_, password_, url, xfer, buffer);
        QuoteList utf8_opts;
        if (!FtpUsesAnsiEncoding(conn_.encoding)) utf8_opts.Add("*OPTS UTF8 ON");
        if (utf8_opts.get()) curl_easy_setopt(easy, CURLOPT_QUOTE, utf8_opts.get());
        curl_easy_setopt(easy, CURLOPT_CUSTOMREQUEST, "MLSD");

        MultiRunner runner;
        FtpError result = FtpError::Failed;
        CURLcode code = runner.Run(easy, cancel);
        // Prefer MLSD only when at least one row parses. An OK body that yields
        // zero rows (banner / wrong dialect) falls through to LIST — IIS never
        // speaks MLSD, and empty folders still list as empty via LIST.
        bool mlsd_usable = false;
        bool used_ansi = false;
        if (code == CURLE_OK && !buffer.bytes.empty()) {
            auto mlsd_rows = ParseListingText(buffer.bytes, true, conn_.encoding, &used_ansi);
            if (!mlsd_rows.empty()) {
                result = EmitRows(*parsed, std::move(mlsd_rows), sink, cancel);
                mlsd_usable = result == FtpError::None || result == FtpError::Cancelled;
            }
        }
        if (!mlsd_usable) {
            if (cancel.load()) {
                curl_easy_cleanup(easy);
                return FtpError::Cancelled;
            }
            buffer.bytes.clear();
            used_ansi = false;
            curl_easy_setopt(easy, CURLOPT_CUSTOMREQUEST, nullptr);
            curl_easy_setopt(easy, CURLOPT_DIRLISTONLY, 0L);
            curl_easy_setopt(easy, CURLOPT_FTP_FILEMETHOD, CURLFTPMETHOD_SINGLECWD);
            code = runner.Run(easy, cancel);
            if (code == CURLE_OK) {
                result = EmitRows(*parsed, ParseListingText(buffer.bytes, false, conn_.encoding, &used_ansi),
                                  sink, cancel);
            } else if (cancel.load()) {
                result = FtpError::Cancelled;
            } else {
                result = MapCurlCode(code);
            }
        }
        if (used_ansi) NoteAnsiEncoding();

        curl_easy_cleanup(easy);
        if (cancel.load() && result == FtpError::None) return FtpError::Cancelled;
        return result;
    }

    FtpError Download(const std::wstring& remote_file, const std::wstring& local_path,
                      const std::atomic_bool& cancel) override {
        return TransferFile(remote_file, local_path, cancel, /*upload=*/false, nullptr);
    }

    FtpError Upload(const std::wstring& local_file, const std::wstring& remote_file,
                    const std::atomic_bool& cancel) override {
        return TransferFile(remote_file, local_file, cancel, /*upload=*/true, nullptr);
    }

    FtpError DownloadWithProgress(const std::wstring& remote_file, const std::wstring& local_path,
                                  const std::atomic_bool& cancel, const FtpProgressSink& progress) override {
        return TransferFile(remote_file, local_path, cancel, /*upload=*/false, &progress);
    }

    FtpError UploadWithProgress(const std::wstring& local_file, const std::wstring& remote_file,
                                const std::atomic_bool& cancel, const FtpProgressSink& progress) override {
        return TransferFile(remote_file, local_file, cancel, /*upload=*/true, &progress);
    }

    FtpError Quote(const std::vector<std::string>& commands, std::string& server_reply,
                   const std::atomic_bool& cancel) override {
        if (cancel.load()) return FtpError::Cancelled;
        if (commands.empty()) return FtpError::Failed;

        std::string url = BuildBaseUrl(conn_);
        SlotGuard slot(HostSlotKey(conn_), cancel);
        if (!slot.held()) return FtpError::Cancelled;

        CURL* easy = curl_easy_init();
        if (!easy) return FtpError::Failed;

        ListBuffer buffer;
        XferContext xfer{&cancel, nullptr};
        ApplyCommonOptions(easy, conn_, password_, url, xfer, buffer);
        curl_easy_setopt(easy, CURLOPT_NOBODY, 1L);
        curl_easy_setopt(easy, CURLOPT_CUSTOMREQUEST, nullptr);
        curl_easy_setopt(easy, CURLOPT_UPLOAD, 0L);

        QuoteList quote;
        if (!FtpUsesAnsiEncoding(conn_.encoding)) quote.Add("*OPTS UTF8 ON");
        for (const auto& command : commands) quote.Add(command);
        curl_easy_setopt(easy, CURLOPT_QUOTE, quote.get());

        CURLcode code = CURLE_FAILED_INIT;
        {
            MultiRunner runner;
            code = runner.Run(easy, cancel);
        }
        server_reply = buffer.bytes;
        curl_easy_cleanup(easy);
        if (cancel.load()) return FtpError::Cancelled;
        return code == CURLE_OK ? FtpError::None : MapCurlCode(code);
    }

private:
    FtpError TransferFile(const std::wstring& remote_keel_path, const std::wstring& local_path,
                          const std::atomic_bool& cancel, bool upload, const FtpProgressSink* progress) {
        if (cancel.load()) return FtpError::Cancelled;
        const auto parsed = fs::ParseFtpPath(remote_keel_path);
        if (!parsed || parsed->IsRoot()) return FtpError::NotFound;

        std::string url = BuildBaseUrl(conn_);
        AppendRemotePath(url, EncodeFtpAbsolutePath(fs::FtpRemoteAbsolute(*parsed), conn_.encoding));

        SlotGuard slot(HostSlotKey(conn_), cancel);
        if (!slot.held()) return FtpError::Cancelled;

        CURL* easy = curl_easy_init();
        if (!easy) return FtpError::Failed;
        ListBuffer unused;
        XferContext xfer{&cancel, progress};
        ApplyCommonOptions(easy, conn_, password_, url, xfer, unused);
        curl_easy_setopt(easy, CURLOPT_CUSTOMREQUEST, nullptr);
        QuoteList utf8_opts;
        if (!FtpUsesAnsiEncoding(conn_.encoding)) utf8_opts.Add("*OPTS UTF8 ON");
        if (utf8_opts.get()) curl_easy_setopt(easy, CURLOPT_QUOTE, utf8_opts.get());

        FILE* file = nullptr;
        if (upload) {
            if (_wfopen_s(&file, local_path.c_str(), L"rb") != 0 || !file) {
                curl_easy_cleanup(easy);
                return FtpError::NotFound;
            }
            curl_easy_setopt(easy, CURLOPT_UPLOAD, 1L);
            if (_fseeki64(file, 0, SEEK_END) == 0) {
                const long long size = _ftelli64(file);
                if (size >= 0) curl_easy_setopt(easy, CURLOPT_INFILESIZE_LARGE, static_cast<curl_off_t>(size));
                _fseeki64(file, 0, SEEK_SET);
            }
            curl_easy_setopt(easy, CURLOPT_READDATA, file);
            curl_easy_setopt(easy, CURLOPT_READFUNCTION,
                             +[](char* ptr, size_t size, size_t nmemb, void* userdata) -> size_t {
                                 return fread(ptr, size, nmemb, static_cast<FILE*>(userdata));
                             });
        } else {
            if (_wfopen_s(&file, local_path.c_str(), L"wb") != 0 || !file) {
                curl_easy_cleanup(easy);
                return FtpError::Failed;
            }
            curl_easy_setopt(easy, CURLOPT_WRITEDATA, file);
            curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION,
                             +[](char* ptr, size_t size, size_t nmemb, void* userdata) -> size_t {
                                 return fwrite(ptr, size, nmemb, static_cast<FILE*>(userdata));
                             });
        }

        CURLcode code = CURLE_FAILED_INIT;
        {
            MultiRunner runner;
            code = runner.Run(easy, cancel);
        }
        _fseeki64(file, 0, SEEK_CUR);
        const long long final_bytes = _ftelli64(file);
        fclose(file);
        curl_easy_cleanup(easy);
        if (cancel.load()) {
            if (!upload) DeleteFileW(local_path.c_str());
            return FtpError::Cancelled;
        }
        if (code == CURLE_OK) {
            if (progress && *progress && final_bytes >= 0)
                (*progress)(static_cast<uint64_t>(final_bytes), static_cast<uint64_t>(final_bytes));
            return FtpError::None;
        }
        if (!upload) DeleteFileW(local_path.c_str());
        return MapCurlCode(code);
    }

    static FtpError EmitRows(const fs::FtpPath& folder, std::vector<fs::DirEntry> rows, const FtpBatchSink& sink,
                             const std::atomic_bool& cancel) {
        std::vector<fs::DirEntry> batch;
        batch.reserve(kFtpBatchSize);
        for (auto& row : rows) {
            if (cancel.load()) return FtpError::Cancelled;
            row.full_path = fs::FormatFtpPath(fs::FtpChild(folder, row.name));
            batch.push_back(std::move(row));
            if (batch.size() >= kFtpBatchSize) {
                if (!sink(std::move(batch))) return cancel.load() ? FtpError::Cancelled : FtpError::None;
                batch.clear();
                batch.reserve(kFtpBatchSize);
            }
        }
        if (!batch.empty() && !sink(std::move(batch))) return cancel.load() ? FtpError::Cancelled : FtpError::None;
        return cancel.load() ? FtpError::Cancelled : FtpError::None;
    }

    void NoteAnsiEncoding() {
        if (FtpUsesAnsiEncoding(conn_.encoding)) return;
        conn_.encoding = kFtpEncodingAnsi;
        encoding_learned_ = true;
    }

    keel::app::FtpConnection conn_;
    std::wstring password_;
    bool encoding_learned_ = false;
};

} // namespace

FtpProbeResult ProbeFtpConnection(const keel::app::FtpConnection& conn, const std::wstring& password,
                                  const std::atomic_bool& cancel) {
    FtpProbeResult out;
    if (cancel.load()) {
        out.error = FtpError::Cancelled;
        return out;
    }
    std::call_once(g_curl_init_once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
    SlotGuard slot(HostSlotKey(conn), cancel);
    if (!slot.held()) {
        out.error = FtpError::Cancelled;
        return out;
    }

    const std::string url = BuildBaseUrl(conn);
    // inspect: read the server certificate only. Verification is off and only the anonymous
    // account is offered, so no saved credential reaches a server we could not verify.
    const auto run = [&](bool inspect, std::string& headers, std::string& error_text, std::string& pin) {
        CURL* easy = curl_easy_init();
        if (!easy) return CURLE_FAILED_INIT;
        ListBuffer buffer;
        XferContext xfer{&cancel, nullptr};
        ApplyCommonOptions(easy, conn, password, url, xfer, buffer);
        char error_buffer[CURL_ERROR_SIZE]{};
        curl_easy_setopt(easy, CURLOPT_ERRORBUFFER, error_buffer);
        curl_easy_setopt(easy, CURLOPT_HEADERFUNCTION, CurlHeaderCollect);
        curl_easy_setopt(easy, CURLOPT_HEADERDATA, &headers);
        curl_easy_setopt(easy, CURLOPT_TIMEOUT_MS, 20'000L);
        curl_easy_setopt(easy, CURLOPT_NOBODY, 1L);
        curl_easy_setopt(easy, CURLOPT_CERTINFO, 1L);
        QuoteList quote;
        if (inspect) {
            curl_easy_setopt(easy, CURLOPT_USERNAME, "anonymous");
            curl_easy_setopt(easy, CURLOPT_PASSWORD, "keel@localhost");
            curl_easy_setopt(easy, CURLOPT_SSL_VERIFYPEER, 0L);
            curl_easy_setopt(easy, CURLOPT_SSL_VERIFYHOST, 0L);
            curl_easy_setopt(easy, CURLOPT_PINNEDPUBLICKEY, nullptr);
        } else {
            quote.Add("PWD");
            curl_easy_setopt(easy, CURLOPT_QUOTE, quote.get());
        }
        CURLcode code = CURLE_FAILED_INIT;
        {
            MultiRunner runner;
            code = runner.Run(easy, cancel);
        }
        pin = LeafPinFromCertInfo(easy);
        error_text = error_buffer;
        curl_easy_cleanup(easy);
        return code;
    };

    std::string headers, error_text, pin;
    const CURLcode code = run(false, headers, error_text, pin);
    if (cancel.load()) {
        out.error = FtpError::Cancelled;
        return out;
    }
    if (code == CURLE_OK) {
        out.error = FtpError::None;
        out.current_dir = PwdFromReplies(headers, conn.encoding);
        return out;
    }
    out.error = MapCurlCode(code);
    const std::string reply = LastErrorReply(headers);
    out.server_reply = TrimReply(reply.empty() ? error_text : reply, conn.encoding);

    const bool tls_verify_failure = code == CURLE_PEER_FAILED_VERIFICATION || code == CURLE_SSL_PINNEDPUBKEYNOTMATCH ||
                                    code == CURLE_SSL_INVALIDCERTSTATUS || code == CURLE_SSL_CERTPROBLEM;
    if (tls_verify_failure) {
        out.cert_untrusted = true;
        out.cert_pin_mismatch = code == CURLE_SSL_PINNEDPUBKEYNOTMATCH;
        if (pin.empty()) {
            // Schannel rejects before it hands over CERTINFO: look at the certificate without trusting it.
            std::string inspect_headers, inspect_error;
            run(true, inspect_headers, inspect_error, pin);
        }
        out.cert_pin_sha256 = Utf8ToWide(pin);
        if (out.cert_pin_sha256.empty()) out.cert_untrusted = false;  // nothing to show: report the plain error
    }
    return out;
}

std::unique_ptr<FtpSession> MakeCurlFtpSession(const keel::app::FtpConnection& conn,
                                               const std::wstring& password) {
    std::call_once(g_curl_init_once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
    return std::make_unique<CurlFtpSession>(conn, password);
}

} // namespace keel::net