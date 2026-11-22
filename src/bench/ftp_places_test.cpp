// ftp_places_test.cpp - FTP locations in starred / quick access / cascade remove.
#include "../app/places.h"
#include "../fs/ftp_path.h"

#include <cstdio>
#include <filesystem>
#include <string>

namespace keel::app {
std::wstring fixture;
std::wstring GetKeelDataDir() { return fixture; }
}

namespace {
int g_fail = 0;
int g_pass = 0;
void Check(bool ok, const char* what) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (ok) ++g_pass;
    else ++g_fail;
}
} // namespace

int wmain() {
    namespace fs = std::filesystem;
    using namespace keel::app;

    wchar_t temp[MAX_PATH]{};
    GetTempPathW(ARRAYSIZE(temp), temp);
    fixture = (fs::path(temp) / (L"keel_ftp_places_" + std::to_wstring(GetTickCount64()))).wstring();
    fs::create_directories(fixture);

    PlacesCatalog places;
    places.persist = false;
    const std::wstring id = L"a1b2c3d4e5f6";
    const std::wstring folder = keel::fs::FormatFtpPath({id, {L"photos"}});
    const std::wstring other = keel::fs::FormatFtpPath({L"bbbbbbbbbbbb", {L"x"}});

    Check(places.ToggleStarred(folder, PlaceItemKind::Folder), "star FTP folder");
    Check(places.IsStarred(folder), "FTP folder starred");
    Check(places.SetQuickAccessPinned({folder}, true), "pin FTP to quick access");
    Check(places.IsQuickAccessPinned(folder), "FTP quick-access pinned");
    Check(!places.ToggleStarred(L"keel:networks", PlaceItemKind::Folder), "reject other keel:");

    places.PinWorkspace(folder, L"ftp-ws", 0, {folder, L"C:\\Windows"}, {});
    Check(places.FindWorkspace(folder) >= 0, "workspace with FTP root");

    Check(places.ToggleStarred(other, PlaceItemKind::Folder), "star other connection");
    Check(places.RemoveFtpConnectionPlaces(id), "cascade remove");
    Check(!places.IsStarred(folder) && !places.IsQuickAccessPinned(folder), "FTP places cleared");
    Check(places.FindWorkspace(folder) < 0, "FTP workspace removed");
    Check(places.IsStarred(other), "other connection favorite kept");

    std::error_code ec;
    fs::remove_all(fixture, ec);
    std::printf("keel_ftp_places_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
