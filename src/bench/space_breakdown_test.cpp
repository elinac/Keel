#include "../app/space_breakdown.h"
#include <cstdio>
#include <filesystem>
#include <fstream>

namespace {
int g_failed = 0;
void Check(bool ok, const char* name) {
    std::printf("%s %s\n", ok ? "[PASS]" : "[FAIL]", name);
    if (!ok) ++g_failed;
}
keel::SpaceFacts Local() {
    keel::SpaceFacts facts;
    facts.drive_letter = true;
    facts.drive_type = DRIVE_FIXED;
    return facts;
}
}

int main() {
    Check(keel::SpaceBreakdownAllowed(Local()), "a fixed disk is allowed");
    auto removable = Local();
    removable.drive_type = DRIVE_REMOVABLE;
    Check(keel::SpaceBreakdownAllowed(removable), "a removable disk is allowed");
    auto unc = Local();
    unc.drive_letter = false;
    unc.unc = true;
    Check(keel::SpaceBreakdownAllowed(unc), "a UNC folder is allowed");
    for (auto tweak : {&keel::SpaceFacts::empty, &keel::SpaceFacts::searching, &keel::SpaceFacts::ftp,
                       &keel::SpaceFacts::device, &keel::SpaceFacts::recycle, &keel::SpaceFacts::virtual_place,
                       &keel::SpaceFacts::remote_like}) {
        auto facts = Local();
        facts.*tweak = true;
        Check(!keel::SpaceBreakdownAllowed(facts), "an excluded place is refused");
    }
    auto network = Local();
    network.drive_type = DRIVE_REMOTE;
    Check(!keel::SpaceBreakdownAllowed(network), "a remote drive is refused");

    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() /
        (L"keel_space_" + std::to_wstring(GetCurrentProcessId()));
    std::error_code error;
    fs::remove_all(root, error);
    fs::create_directories(root / L"sub");
    {
        std::ofstream(root / L"note.txt", std::ios::binary) << "abcd";
        std::ofstream(root / L"sub" / L"data.bin", std::ios::binary) << "12345678";
    }
    const auto children = keel::MeasureImmediateChildren(root.wstring());
    const keel::SpaceChild* file = nullptr;
    const keel::SpaceChild* folder = nullptr;
    for (const auto& child : children) {
        if (child.name == L"note.txt") file = &child;
        if (child.name == L"sub") folder = &child;
    }
    Check(file && !file->unknown && file->bytes == 4, "a file reports its size");
    Check(folder && !folder->unknown && folder->bytes == 8, "a folder sums its children");
    Check(!children.empty() && children.front().name == L"sub", "larger children come first");
    fs::remove_all(root, error);
    if (!g_failed) std::printf("ALL PASS\n");
    return g_failed ? 1 : 0;
}
