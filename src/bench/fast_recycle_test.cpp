#include "../ops/fast_recycle.h"
#include "../common/recycle_index.h"
#include <cstdio>
#include <string>

namespace {
int g_failed = 0;
void Check(bool ok, const char* name) {
    std::printf("%s %s\n", ok ? "[PASS]" : "[FAIL]", name);
    if (!ok) ++g_failed;
}
keel::ops::FastRecycleFacts Ready() {
    keel::ops::FastRecycleFacts facts;
    facts.local_fixed = true;
    facts.bin_ready = true;
    facts.size = 100;
    facts.max_bytes = 1000;
    return facts;
}
}

int main() {
    using keel::ops::DecideFastRecycle;
    using keel::ops::FastRecycleDecision;
    Check(DecideFastRecycle(Ready()) == FastRecycleDecision::Take, "eligible item is taken");
    auto off = Ready();
    off.enabled = false;
    Check(DecideFastRecycle(off) == FastRecycleDecision::Engine, "setting off uses the engine");
    for (auto tweak : {&keel::ops::FastRecycleFacts::subst, &keel::ops::FastRecycleFacts::onedrive,
                       &keel::ops::FastRecycleFacts::reparse_or_cloud, &keel::ops::FastRecycleFacts::policy_or_disabled}) {
        auto facts = Ready();
        facts.*tweak = true;
        Check(DecideFastRecycle(facts) == FastRecycleDecision::Engine, "unsafe item uses the engine");
    }
    auto remote = Ready();
    remote.local_fixed = false;
    Check(DecideFastRecycle(remote) == FastRecycleDecision::Engine, "a non-fixed drive uses the engine");
    auto missing = Ready();
    missing.bin_ready = false;
    Check(DecideFastRecycle(missing) == FastRecycleDecision::Engine, "a bin that is not ready uses the engine");
    auto unknown = Ready();
    unknown.max_bytes = 0;
    Check(DecideFastRecycle(unknown) == FastRecycleDecision::Engine, "an unknown bin size uses the engine");
    auto huge = Ready();
    huge.size = 1001;
    Check(DecideFastRecycle(huge) == FastRecycleDecision::TooBig, "an item larger than the bin is not deleted");

    Check(keel::ops::DeviceIsSubst(L"\\??\\C:\\Users\\me"), "a SUBST target is recognized");
    Check(!keel::ops::DeviceIsSubst(L"\\Device\\HarddiskVolume3"), "a real volume is not SUBST");
    Check(keel::ops::PathUnderFolder(L"C:\\OneDrive\\Docs\\a.txt", L"C:\\OneDrive"), "a file inside OneDrive");
    Check(keel::ops::PathUnderFolder(L"c:\\onedrive", L"C:\\OneDrive\\"), "the OneDrive folder itself");
    Check(!keel::ops::PathUnderFolder(L"C:\\OneDriveBackup\\a.txt", L"C:\\OneDrive"), "a different folder");

    FILETIME when{0x11223344, 0x55667788};
    const auto bytes = keel::ops::BuildRecycleIndexV2(L"C:\\Work\\note.txt", 42, when);
    keel::recycle::IndexRecord record;
    Check(keel::recycle::ParseIndex(bytes.data(), bytes.size(), record), "a version-2 record parses");
    Check(record.original_path == L"C:\\Work\\note.txt" && record.size == 42, "the record keeps the path and size");
    Check(record.deleted.dwLowDateTime == when.dwLowDateTime &&
          record.deleted.dwHighDateTime == when.dwHighDateTime, "the record keeps the deletion time");
    if (!g_failed) std::printf("ALL PASS\n");
    return g_failed ? 1 : 0;
}
