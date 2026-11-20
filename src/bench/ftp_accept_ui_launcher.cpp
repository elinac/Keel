// ftp_accept_ui_launcher.cpp - launches pulse.exe --test-instance on an isolated
// desktop with PULSE_TEST_FTP_ACCEPT_REPORT (works while the session is locked).
#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

int wmain() {
    wchar_t self[MAX_PATH]{};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    const fs::path build = fs::path(self).parent_path();
    const fs::path pulse = build / L"pulse.exe";
    if (!fs::exists(pulse)) {
        std::printf("[FAIL] pulse.exe missing next to launcher\n");
        return 1;
    }
    const fs::path data = L"D:\\pulse-ftp-accept\\ui_probe_data";
    const fs::path report = L"D:\\pulse-ftp-accept\\ui_probe_report.txt";
    fs::create_directories(data);
    DeleteFileW(report.c_str());

    const std::wstring desk_name = L"PulseFtpAcceptUi_" + std::to_wstring(GetCurrentProcessId());
    HDESK desk = CreateDesktopW(desk_name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desk) {
        std::printf("[FAIL] CreateDesktop %lu\n", GetLastError());
        return 1;
    }

    // Build environment: inherit, override PULSE_TEST_*.
    std::vector<std::wstring> entries;
    if (LPWCH env = GetEnvironmentStringsW()) {
        for (LPCWSTR p = env; *p; p += wcslen(p) + 1) {
            if (_wcsnicmp(p, L"PULSE_TEST_", 11) != 0) entries.emplace_back(p);
        }
        FreeEnvironmentStringsW(env);
    }
    entries.push_back(L"PULSE_TEST_DATA_DIR=" + data.wstring());
    entries.push_back(L"PULSE_TEST_FTP_ACCEPT_REPORT=" + report.wstring());
    std::wstring block;
    for (const auto& e : entries) {
        block += e;
        block.push_back(L'\0');
    }
    block.push_back(L'\0');

    std::wstring desktop = L"winsta0\\" + desk_name;
    std::wstring cmd = L"\"" + pulse.wstring() + L"\" --test-instance";
    STARTUPINFOW si{sizeof(si)};
    si.lpDesktop = desktop.data();
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(pulse.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_UNICODE_ENVIRONMENT,
                        block.data(), data.c_str(), &si, &pi)) {
        std::printf("[FAIL] CreateProcess %lu\n", GetLastError());
        CloseDesktop(desk);
        return 1;
    }
    CloseHandle(pi.hThread);
    const DWORD wait = WaitForSingleObject(pi.hProcess, 120000);
    DWORD code = 1;
    if (wait == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
    else {
        TerminateProcess(pi.hProcess, 9);
        std::printf("[FAIL] pulse timed out\n");
    }
    CloseHandle(pi.hProcess);
    CloseDesktop(desk);

    if (FILE* f = nullptr; _wfopen_s(&f, report.c_str(), L"r") == 0 && f) {
        char line[512]{};
        while (fgets(line, sizeof(line), f)) std::fputs(line, stdout);
        fclose(f);
    } else {
        std::printf("[FAIL] no report at %ls\n", report.c_str());
        return 1;
    }
    std::printf("pulse_ftp_accept_ui_launcher: exit=%lu\n", code);
    return code == 0 ? 0 : 1;
}
