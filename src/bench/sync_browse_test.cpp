#include "../app/sync_browse.h"
#include <cstdio>
#include <string>
#include <vector>

int main() {
    using namespace keel::app;
    int failures = 0;
    auto check = [&](bool ok, const char* name) {
        std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", name);
        failures += !ok;
    };
    const std::vector<std::wstring> docs = {L"Docs", L"Pictures"};

    const SyncRelation down = RelateSyncPaths(L"C:\\Work", L"C:\\Work\\docs");
    check(down.child == L"docs" && down.up_levels == 0, "down one child");
    check(ApplySyncPath(L"D:\\Mirror", down, docs) == L"D:\\Mirror\\Docs",
          "other side keeps its own spelling");
    check(ApplySyncPath(L"D:\\Mirror", down, {L"Pictures"}).empty(), "missing child stays");

    const SyncRelation up1 = RelateSyncPaths(L"C:\\Work\\docs", L"C:\\Work");
    check(up1.up_levels == 1 && up1.child.empty(), "up one level");
    check(ApplySyncPath(L"D:\\Mirror\\Docs", up1, {}) == L"D:\\Mirror", "other side goes up one");

    const SyncRelation up2 = RelateSyncPaths(LR"(\\?\C:\Work\docs\a)", L"C:\\Work");
    check(up2.up_levels == 2, "up two levels from an extended path");
    const SyncRelation up3 = RelateSyncPaths(L"C:\\Work\\docs\\a", L"C:\\");
    check(up3.up_levels == 3 && ApplySyncPath(L"D:\\Mirror\\Docs", up3, {}).empty(),
          "not enough parents stays");

    check(!RelateSyncPaths(L"C:\\Work\\a", L"C:\\Work\\b").follows(), "sibling stays");
    check(!RelateSyncPaths(L"C:\\Work", L"D:\\Work").follows(), "other drive stays");
    check(!RelateSyncPaths(L"C:\\Work", L"C:\\Work").follows(), "refresh stays");
    check(!RelateSyncPaths(L"", L"C:\\").follows(), "This PC does not relate");

    const SyncRelation unc = RelateSyncPaths(L"\\\\server\\share\\a", L"\\\\server\\share\\a\\b");
    check(unc.child == L"b", "UNC descent");
    check(ApplySyncPath(L"\\\\server\\other\\a", unc, {L"B"}) == L"\\\\server\\other\\a\\B",
          "UNC child uses the other spelling");
    const SyncRelation unc_up = RelateSyncPaths(L"\\\\server\\share\\a\\b", L"\\\\server\\share");
    check(unc_up.up_levels == 2, "UNC ascent of two");
    check(ApplySyncPath(L"\\\\server\\share\\a", unc_up, {}).empty(),
          "ascent that would land on the server stays");

    check(ApplySyncPath(L"C:\\Docs", RelateSyncPaths(L"D:\\docs", L"D:\\"), {}) == L"C:\\",
          "ascent to the other drive root");
    return failures ? 1 : 0;
}
