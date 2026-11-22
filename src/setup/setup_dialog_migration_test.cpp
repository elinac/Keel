#include "setup_dialog_migration.h"
#include "setup_transaction.h"
#include "setup_file_locks.h"
#include "setup_common.h"
#include <filesystem>
#include <algorithm>
#include <iostream>
using namespace keel::setup;
namespace {
unsigned checks = 0, failures = 0;
void Check(bool ok, const char* label) { ++checks; if (!ok) ++failures; std::cout << (ok ? "[PASS] " : "[FAIL] ") << label << '\n'; }
void Write(const std::wstring& path, const std::string& text) { CreateDirs(ParentDir(path)); Check(WriteWholeFile(path, text.data(), text.size()), "write fixture"); }
std::string Read(const std::wstring& path) { std::string text; ReadWholeFile(path, text); return text; }
struct Fixture {
    std::wstring root;
    explicit Fixture(unsigned n) {
        root = std::filesystem::absolute(L"bench_data").wstring() + L"\\dialog-migration-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(n);
        if (!CreateDirectoryW(root.c_str(), nullptr)) throw std::runtime_error("unique fixture directory failed");
        Write(root + L"\\DialogBridge\\keel.exe", "old-dialog");
        Write(root + L"\\DialogBridge\\personal.txt", "user");
        CreateDirectoryW((root + L"\\DialogBridge\\personal-dir").c_str(), nullptr);
        Write(root + L"\\keel.exe", "old-main");
        Write(root + L"\\vcruntime140.dll", "old-runtime");
        Write(root + L"\\.keel-files", "keel.exe\r\nDialogBridge\\keel.exe\r\nDialogBridge\\..\\outside\r\nDialogBridge\\x:ads\r\nDialogBridge\\personal-dir\r\nOther\\unlisted.dll\r\n");
    }
    ~Fixture() {
        for (const auto* rel : {L"DialogBridge\\keel.exe", L"DialogBridge\\personal.txt", L"keel.exe", L".keel-files", L"vcruntime140.dll"}) DeleteFileW((root + L"\\" + rel).c_str());
        RemoveDirectoryW((root + L"\\DialogBridge\\personal-dir").c_str());
        RemoveDirectoryW((root + L"\\DialogBridge").c_str());
        RemoveDirectoryW(root.c_str());
    }
};
}
int main() {
    {
        const std::wstring app = L"C:\\IsolatedKeel";
        const auto old_version = app + L"\\DialogBridge\\" + std::wstring(64,L'a') + L"\\" + keel::dialog_auto::DllName;
        keel::dialog_auto::Status status{true,false,0,old_version};
        unsigned calls = 0; std::wstring disabled;
        auto disable = [&](const std::wstring& path)->DWORD { ++calls; disabled=path; return ERROR_SUCCESS; };
        Check(DisableOwnedDialogRegistration(app,status,disable)==ERROR_SUCCESS && calls==1 && disabled==old_version,
            "uninstall disables registered old hash version even when current pointer targets another version");
        status.dll_path=L"C:\\OtherInstall\\DialogBridge\\"+std::wstring(64,L'a')+L"\\"+keel::dialog_auto::DllName;
        Check(DisableOwnedDialogRegistration(app,status,disable)==ERROR_SUCCESS && calls==1,
            "uninstall preserves foreign dialog registration");
        status.dll_path=app+L"\\DialogBridge\\..\\"+keel::dialog_auto::DllName;
        Check(DisableOwnedDialogRegistration(app,status,disable)==ERROR_SUCCESS && calls==1,
            "uninstall rejects noncanonical traversal as an owned registration");
        status.error=ERROR_ACCESS_DENIED;
        Check(DisableOwnedDialogRegistration(app,status,disable)==ERROR_ACCESS_DENIED && calls==1,
            "uninstall inspection error blocks deletion instead of assuming registration is absent");
    }
    {
        Fixture f(99);
        for (const auto* name : {L"KeelDialogAuto64.dll", L"KeelPickerUiProof.dll", L"KeelDialogLauncher.exe", L"manifest.json", L"unknown.dll"})
            Write(f.root + L"\\" + name, "old-owned-or-user");
        CreateDirectoryW((f.root + L"\\VERIFIED.json").c_str(), nullptr);
        Write(f.root + L"\\.keel-files", "keel.exe\r\nDialogBridge\\keel.exe\r\nKeelDialogAuto64.dll\r\nmanifest.json\r\nKeelDialogLauncher.exe\r\nVERIFIED.json\r\nunknown.dll\r\n");
        const auto obsolete = LegacyDialogFiles(f.root, {L"keel.exe", L"KeelDialogLauncher.exe"});
        Check(obsolete.size() == 3 && std::find(obsolete.begin(), obsolete.end(), L"KeelDialogAuto64.dll") != obsolete.end() &&
            std::find(obsolete.begin(), obsolete.end(), L"manifest.json") != obsolete.end(),
            "flat migration selects only retired known bridge names owned by old file manifest");
        Check(std::find(obsolete.begin(), obsolete.end(), L"KeelPickerUiProof.dll") == obsolete.end() &&
            std::find(obsolete.begin(), obsolete.end(), L"unknown.dll") == obsolete.end() &&
            std::find(obsolete.begin(), obsolete.end(), L"KeelDialogLauncher.exe") == obsolete.end() &&
            std::find(obsolete.begin(), obsolete.end(), L"VERIFIED.json") == obsolete.end(),
            "unlisted same-name user file unknown manifest entry retained shipped file and directory stay untouched");
        HANDLE held = CreateFileW((f.root + L"\\KeelDialogAuto64.dll").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        Check(held != INVALID_HANDLE_VALUE && !InspectReplacementLocks(f.root, obsolete).Ready(),
            "first flat migration still reports a real locked root dialog DLL");
        if (held != INVALID_HANDLE_VALUE) CloseHandle(held);
        FileTransaction tx(f.root); std::wstring error;
        Check(tx.Begin(error), "begin flat retirement rollback test");
        Write(tx.StagingDir() + L"\\keel.exe", "new-main");
        Check(!tx.Commit({L"keel.exe"}, error, obsolete, [](std::wstring& e) { e = L"injected registration failure"; return false; }) &&
            Read(f.root + L"\\KeelDialogAuto64.dll") == "old-owned-or-user" && Read(f.root + L"\\manifest.json") == "old-owned-or-user" &&
            Read(f.root + L"\\keel.exe") == "old-main", "registration failure restores retired flat bridge artifacts and root main");
        for (const auto* name : {L"KeelDialogAuto64.dll", L"KeelPickerUiProof.dll", L"KeelDialogLauncher.exe", L"manifest.json", L"unknown.dll"})
            DeleteFileW((f.root + L"\\" + name).c_str());
        RemoveDirectoryW((f.root + L"\\VERIFIED.json").c_str());
    }
    const auto retired = RetiredRuntimeFiles({L"VCRUNTIME140.DLL", L"msvcp140.dll", L"user.dll"});
    Check(retired.size() == 2 && retired[0] == L"msvcp140_atomic_wait.dll" && retired[1] == L"vcruntime140_1.dll", "only unshipped fixed runtime names are retired, case-insensitively");
    for (unsigned scenario = 0; scenario != 9; ++scenario) {
        Fixture f(scenario);
        const auto old = f.root + L"\\DialogBridge\\" + keel::dialog_auto::DllName;
        const auto next = f.root + L"\\" + keel::dialog_auto::DllName;
        keel::dialog_auto::Status status{true, false, 0, old};
        if (scenario == 3) status.dll_path = L"C:\\OtherInstall\\KeelDialogAuto64.dll";
        if (scenario == 4) status.enabled = false;
        unsigned calls = 0;
        bool restore_fails = scenario == 2;
        DialogMigrationApi api{[&] { return status; }, [&](const std::wstring& path) -> DWORD {
            ++calls;
            if (path == next) Check(GetFileAttributesW((f.root + L"\\vcruntime140.dll").c_str()) == INVALID_FILE_ATTRIBUTES, "obsolete runtime removed before registration validates new bundle");
            if (path == next && scenario == 7) { status.dll_path = L"C:\\Changed\\different.dll"; status.enabled = false; return ERROR_ACCESS_DENIED; }
            if (path == next && (scenario == 1 || scenario == 2)) {
                status.dll_path = next; status.enabled = false; return ERROR_ACCESS_DENIED;
            }
            if (path == old && restore_fails) return ERROR_WRITE_FAULT;
            status.dll_path = path; status.enabled = true; return ERROR_SUCCESS;
        }};
        DialogLayoutMigration migration(f.root, true, api);
        FileTransaction tx(f.root, [&](std::wstring& error) { return migration.Recover(error); });
        std::wstring error;
        Check(tx.Begin(error), "begin isolated transaction");
        Write(tx.StagingDir() + L"\\keel.exe", "new-main");
        const auto old_manifest = Read(f.root + L"\\.keel-files");
        Write(tx.StagingDir() + L"\\.keel-files", "keel.exe\r\n");
        auto obsolete = LegacyDialogFiles(f.root);
        Check(obsolete.size() == 1 && obsolete[0] == L"DialogBridge\\keel.exe", "only safe manifest-owned legacy file selected");
        obsolete.push_back(L"vcruntime140.dll");
        HANDLE held = INVALID_HANDLE_VALUE;
        if (scenario == 5) {
            held = CreateFileW((f.root + L"\\DialogBridge\\keel.exe").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
            Check(!InspectReplacementLocks(f.root, obsolete).Ready(), "obsolete component participates in preflight");
        }
        Check(migration.Prepare(error), "prepare ownership-checked migration");
        const bool committed = tx.Commit({L"keel.exe", L".keel-files"}, error, obsolete, [&](std::wstring& failure) {
            if (scenario == 8) { status.enabled = false; return migration.Apply(failure); }
            if (scenario == 6) { status.dll_path = L"C:\\Changed\\different.dll"; return migration.Apply(failure); }
            return migration.Apply(failure);
        });
        if (held != INVALID_HANDLE_VALUE) CloseHandle(held);
        if (scenario == 0 || scenario == 3 || scenario == 4) {
            Check(committed && Read(f.root + L"\\keel.exe") == "new-main", "successful migration installs main file");
            Check(GetFileAttributesW((f.root + L"\\DialogBridge\\keel.exe").c_str()) == INVALID_FILE_ATTRIBUTES, "registered old duplicate removed");
            Check(calls == (scenario == 0 ? 1u : 0u), "only enabled matching registration migrates");
            Check(Read(f.root + L"\\.keel-files") == "keel.exe\r\n", "installed manifest excludes removed duplicate");
            tx.Finish();
        } else {
            Check(!committed && Read(f.root + L"\\keel.exe") == "old-main" && Read(f.root + L"\\DialogBridge\\keel.exe") == "old-dialog", "failure restores old and removed files");
            if (scenario == 2 || scenario == 7) {
                Check(GetFileAttributesW((f.root + L"\\.keel-setup\\journal.txt").c_str()) != INVALID_FILE_ATTRIBUTES && GetFileAttributesW((f.root + L"\\.keel-setup\\dialog-migration").c_str()) != INVALID_FILE_ATTRIBUTES, "failed recovery retains journal and marker");
                if (scenario == 7) Check(calls == 1, "foreign registration after failed enable never overwritten");
                restore_fails = false;
                if (scenario == 7) { status.dll_path = old; status.enabled = true; }
                DialogLayoutMigration restarted(f.root, true, api);
                Check(FileTransaction::RecoverInterrupted(f.root, error, [&](std::wstring& failure) { return restarted.Recover(failure); }), "fresh migration object recovers from preserved evidence");
            }
            Check(Read(f.root + L"\\vcruntime140.dll") == "old-runtime", "rollback restores obsolete runtime");
            Check(Read(f.root + L"\\.keel-files") == old_manifest, "rollback restores old installed manifest");
            if (scenario == 6) Check(calls == 0 && status.dll_path == L"C:\\Changed\\different.dll", "pre-apply foreign registration preserved without recovery mutation");
            else if (scenario == 8) Check(calls == 0 && !status.enabled && status.dll_path == old, "pre-apply user disable is not re-enabled by rollback");
            else Check(status.dll_path == old && status.enabled, "rollback restores enabled original registration");
        }
        Check(Read(f.root + L"\\DialogBridge\\personal.txt") == "user", "unregistered user file preserved");
        Check(GetFileAttributesW((f.root + L"\\.keel-setup").c_str()) == INVALID_FILE_ATTRIBUTES, "transaction evidence cleaned only after completion");
    }
    std::cout << checks << " checks, " << failures << " failures\n";
    return failures ? 1 : 0;
}
