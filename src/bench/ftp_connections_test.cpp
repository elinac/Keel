#include "../app/ftp_connections.h"

#include <cstdio>
#include <string>

namespace {
int g_failures = 0;
int g_passes = 0;

void Check(bool ok, const char* what) {
    if (ok) ++g_passes;
    else { ++g_failures; std::printf("FAIL: %s\n", what); }
}

using pulse::app::FtpConnection;
using pulse::app::FtpConnections;
using pulse::app::FtpSecurity;

void IdForTests() {
    const std::wstring a = FtpConnections::IdFor(L"NAS.Local", 21, FtpSecurity::None, L"alice");
    const std::wstring b = FtpConnections::IdFor(L"nas.local", 21, FtpSecurity::None, L"alice");
    Check(a == b && a.size() == 12, "id for stable match key");
    Check(FtpConnections::IdFor(L"nas.local", 21, FtpSecurity::None, L"bob") != a, "different user");
    Check(FtpConnections::IdFor(L"nas.local", 2121, FtpSecurity::None, L"alice") != a, "different port");
    Check(FtpConnections::IdFor(L"nas.local", 21, FtpSecurity::Explicit, L"alice") != a, "different security");
    Check(FtpConnections::MatchKey(L"NAS", 21, FtpSecurity::None, L"alice") ==
              FtpConnections::MatchKey(L"nas", 21, FtpSecurity::None, L"alice"),
          "match key normalizes host");
}

void EnsureTests() {
    FtpConnections book;
    FtpConnection seed;
    seed.host = L"ftp.example.com";
    seed.port = 21;
    seed.security = FtpSecurity::None;
    seed.user = L"alice";
    seed.name = L"Example";
    FtpConnection& first = book.Ensure(seed);
    const std::wstring id = first.id;
    FtpConnection& second = book.Ensure(seed);
    Check(&first == &second && second.id == id && book.Items().size() == 1, "ensure reuses match key");
    seed.user = L"bob";
    book.Ensure(seed);
    Check(book.Items().size() == 2, "ensure adds distinct user");
}

void JsonTests() {
    FtpConnections book;
    FtpConnection conn;
    conn.id = FtpConnections::IdFor(L"192.168.1.10", 21, FtpSecurity::None, L"alice");
    conn.name = L"NAS";
    conn.host = L"192.168.1.10";
    conn.port = 21;
    conn.security = FtpSecurity::None;
    conn.user = L"alice";
    conn.passive = true;
    conn.encoding = L"utf8";
    conn.start_path = L"/";
    conn.pinned = false;
    book.Upsert(conn);
    const std::wstring json = book.ToJson();
    Check(json.find(L"\"password\"") == std::wstring::npos, "to json omits password");
    FtpConnections loaded;
    const wchar_t* with_password =
        L"{\"connections\":[{\"id\":\"a1b2c3d4e5f6\",\"host\":\"h\",\"port\":21,"
        L"\"security\":\"none\",\"user\":\"u\",\"password\":\"secret\",\"pass\":\"x\"}]}";
    Check(loaded.FromJson(with_password) && loaded.Items().size() == 1 && loaded.Items()[0].host == L"h",
          "from json skips password fields only");
    Check(loaded.ToJson().find(L"password") == std::wstring::npos, "from json does not round-trip password");
    FtpConnections roundtrip;
    Check(roundtrip.FromJson(json) && roundtrip.Items().size() == 1 &&
              roundtrip.Items()[0].id == conn.id && roundtrip.Items()[0].name == conn.name &&
              roundtrip.Items()[0].host == conn.host && roundtrip.Items()[0].user == conn.user,
          "to json from json round trip");
}

void CredentialTests() {
    FtpConnections book;
    const std::wstring id = L"c0ffee000001";
    book.DeletePassword(id);
    Check(book.SavePassword(id, L"alice", L"secret-pass"), "save password");
    std::wstring user;
    std::wstring password;
    Check(book.LoadPassword(id, user, password) && user == L"alice" && password == L"secret-pass",
          "load password");
    Check(book.DeletePassword(id), "delete password");
    Check(!book.LoadPassword(id, user, password), "password removed");
}

void RemoveTests() {
    FtpConnections book;
    const std::wstring id = FtpConnections::IdFor(L"remove.example", 21, FtpSecurity::None, L"x");
    FtpConnection conn;
    conn.id = id;
    conn.host = L"remove.example";
    conn.user = L"x";
    book.Upsert(conn);
    book.SavePassword(id, L"x", L"p");
    Check(book.Remove(id) && book.FindById(id) == nullptr, "remove drops connection");
    Check(!book.LoadPassword(id, conn.user, conn.name), "remove deletes credential");
}
} // namespace

int main() {
    IdForTests();
    EnsureTests();
    JsonTests();
    CredentialTests();
    RemoveTests();
    std::printf("ftp_connections_test: %d passed, %d failed\n", g_passes, g_failures);
    return g_failures ? 1 : 0;
}