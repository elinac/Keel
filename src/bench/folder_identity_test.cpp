#include "../app/folder_identity.h"
#include <cstdio>

namespace {
int g_failed = 0;
void Check(bool ok, const char* name) {
    std::printf("%s %s\n", ok ? "[PASS]" : "[FAIL]", name);
    if (!ok) ++g_failed;
}
}

int main() {
    bool decided = false;
    Check(keel::SameSpecialFolder(L"keel:ftp:0123456789ab\\Photos", L"keel:ftp:0123456789AB\\photos", decided) &&
          decided, "FTP uses the same connection and path");
    decided = false;
    Check(!keel::SameSpecialFolder(L"keel:ftp:0123456789ab\\Photos", L"keel:ftp:0123456789ab\\Other", decided) &&
          decided, "a different FTP folder is not the same");
    decided = false;
    Check(!keel::SameSpecialFolder(L"keel:recycle", L"keel:recycle", decided) && decided,
          "a virtual place is not reused");
    decided = false;
    Check(!keel::SameSpecialFolder(L"C:\\Work", L"c:\\work", decided) && !decided,
          "a local path is left to the normal path identity");
    Check(!keel::SameSpecialFolder(L"", L"C:\\Work", decided), "an empty path does not match");
    if (!g_failed) std::printf("ALL PASS\n");
    return g_failed ? 1 : 0;
}
