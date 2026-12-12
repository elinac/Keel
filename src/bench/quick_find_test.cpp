#include "../app/app_model.h"
#include "../app/entry_group.h"
#include "../app/folder_alias.h"
#include <cstdio>

// No session persistence or connection registry in this model-only target.
namespace keel::app { std::wstring GetKeelDataDir() { return {}; } }
namespace keel { std::wstring FtpAddressBarText(const std::wstring& path) { return path; } }

using namespace keel;
namespace {
using Rows = std::vector<int>;
int failures = 0;

void Check(bool ok, const char* label) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", label);
    failures += !ok;
}

auto Listing(std::initializer_list<const wchar_t*> names) {
    auto entries = std::make_shared<std::vector<fs::DirEntry>>();
    for (const auto* name : names) {
        auto& e = entries->emplace_back();
        e.name = name;
        e.full_path = L"C:\\isolated\\" + e.name;
        e.size = entries->size();
    }
    return entries;
}

void TestOrderingAndSelection() {
    app::Pane pane;
    auto& tab = pane.view;
    tab.current_path = L"C:\\isolated";
    tab.SetShowHiddenFiles(true);
    tab.SetShowProtectedOsFiles(true);
    tab.SetSnapshot(Listing({L"one", L"xAa.jpg", L"AA2.jpg", L"three", L"four",
                             L"aA1.txt", L"six", L"seven", L"eight", L"nine"}));
    tab.SelectAll();
    tab.quick_find = {L"aa", tab.current_path, false};
    ui::PaneViewModel vm;
    app::FillPaneViewModel(vm, pane);
    Check(vm.quick_find_text == L"aa" && vm.quick_find_matches && *vm.quick_find_matches == Rows{2,5,1}
          && vm.EntryCount() == 10 && tab.SelectedCount() == 10, "locate: stable prefixes first, no rows hidden");
    tab.quick_find.filtering = true;
    app::FillPaneViewModel(vm, pane);
    const Rows visible{1,2,5};
    Check(vm.filter_map && *vm.filter_map == visible && vm.quick_find_matches &&
          *vm.quick_find_matches == Rows{2,5,1}, "filter: listing order independent of navigation order");
    Check(!tab.all_selected && tab.SelectedIndices() == visible && vm.selected_count == 3 &&
          tab.IsSelected(tab.selected_index) && tab.IsSelected(tab.selection_anchor), "10 selected -> 3 visible");
    const auto cached = vm.filter_map;
    const auto revision = tab.selection_revision;
    app::FillPaneViewModel(vm, pane);
    Check(vm.filter_map == cached && tab.selection_revision == revision, "paint reuses mapping and selection");
    tab.ClearSelection();
    Rows bulk;
    app::CollectFilterMatches(tab, nullptr, bulk);
    tab.SelectIndices(bulk);
    Check(bulk == visible && tab.SelectedIndices() == visible, "Ctrl+A and header check use visible rows");
    tab.InvertIndices(bulk);
    Check(tab.SelectedCount() == 0, "invert only visible rows");
    tab.SelectAll();
    Check(tab.SelectedIndices() == visible, "SelectAll cannot widen a filtered selection");
    tab.SelectIndices({0,1,5,6});
    tab.ToggleSelect(7);
    Check(tab.SelectedIndices() == Rows{1,5}, "explicit selection rejects filtered sources");
    tab.SelectRange(1, 5, &vm);
    Check(tab.SelectedIndices() == visible, "Shift range uses displayed sources");
    tab.SelectOnly(2);
    tab.SetSnapshot(Listing({L"new", L"xAa.jpg", L"renamed", L"aA1.txt"}));
    app::FillPaneViewModel(vm, pane);
    Check(tab.SelectedIndices().empty() && vm.filter_map && *vm.filter_map == Rows{1,3} &&
          vm.quick_find_matches && *vm.quick_find_matches == Rows{3,1}, "refresh drops newly hidden selection");
    tab.SelectAll();
    tab.quick_find.text = L"absent";
    app::FillPaneViewModel(vm, pane);
    Check(vm.quick_find_matches && vm.quick_find_matches->empty() && !vm.EntryCount() &&
          !tab.SelectedCount() && tab.selected_index == -1, "zero results clear hidden selection");
    tab.quick_find.path = L"C:\\other";
    app::FillPaneViewModel(vm, pane);
    Check(vm.EntryCount() == 4 && vm.quick_find_text.empty() && !vm.quick_find_matches, "path mismatch disables query");
}

void TestCombinedFilters() {
    app::Pane pane;
    auto& tab = pane.view;
    tab.current_path = L"C:\\isolated";
    auto entries = Listing({L"2026.txt", L"2025.jpg", L"x2026.jpg", L"2026.JPG", L"2026-hidden.jpg"});
    entries->back().attrs = FILE_ATTRIBUTE_HIDDEN;
    tab.SetSnapshot(entries);
    tab.filter_text = L".jpg";
    tab.quick_find = {L"2026", tab.current_path, true};
    ui::PaneViewModel vm;
    app::FillPaneViewModel(vm, pane);
    Check(vm.filter_map && *vm.filter_map == Rows{2,3} && vm.quick_find_matches &&
          *vm.quick_find_matches == Rows{3,2} && vm.filter_text == L".jpg", "Ctrl+F and hidden attributes applied first");
    tab.quick_find.text.clear();
    app::FillPaneViewModel(vm, pane);
    Check(vm.filter_map && *vm.filter_map == Rows{1,2,3} && !vm.quick_find_matches, "clear restores original filter");
    tab.quick_find.text = L"*26.jp?";
    tab.compare_marks = std::make_shared<const std::vector<uint8_t>>(std::initializer_list<uint8_t>{1,1,0,1,1});
    tab.compare_diff_only = true;
    app::FillPaneViewModel(vm, pane);
    Check(vm.filter_map && *vm.filter_map == Rows{3}, "wildcards intersect compare-only view");
    tab.compare_marks.reset();
    tab.filter_text.clear();
    tab.SetSnapshot(Listing({L"中文.txt", L"other.txt"}));
    tab.quick_find.text = L"zhongwen";
    app::FillPaneViewModel(vm, pane);
    Check(vm.filter_map && *vm.filter_map == Rows{0}, "pinyin after snapshot replacement");
    app::PlacesCatalog places;
    places.persist = false;
    auto& tag = places.tags.emplace_back();
    tag.name = L"review";
    tag.paths = {L"C:\\isolated\\other.txt"};
    places.TagsReordered();
    tab.quick_find.text = L"draft #review";
    app::FillPaneViewModel(vm, pane, &places);
    const auto& path = tag.paths.front();
    app::AliasStore::Instance().Set(path, L"Draft");
    app::FillPaneViewModel(vm, pane, &places);
    Check(vm.filter_map && *vm.filter_map == Rows{1}, "alias revision and tag terms");
    app::AliasStore::Instance().Set(path, L"");
}

void TestGroupsAndTree() {
    app::Pane pane;
    auto& tab = pane.view;
    tab.current_path = L"C:\\isolated";
    tab.SetSnapshot(Listing({L"a-hit", L"z-hit", L"z-other", L"z-xhit"}));
    tab.group_by = static_cast<int>(app::GroupBy::Name);
    ui::PaneViewModel vm;
    app::FillPaneViewModel(vm, pane);
    Check(vm.Groups() && vm.Groups()->size() == 2, "fixture spans two name groups");
    if (vm.Groups()) tab.collapsed_groups[tab.current_path].insert(vm.Groups()->front().key);
    ++tab.group_collapse_rev;
    tab.quick_find = {L"hit", tab.current_path, true};
    app::FillPaneViewModel(vm, pane);
    Check(vm.filter_map && *vm.filter_map == Rows{1,3} && vm.Groups() && vm.Groups()->size() == 1 &&
          vm.Groups()->front().bytes == 6 && vm.Groups()->front().count == 2, "collapsed rows excluded, group spans rebuilt");
    tab.quick_find.filtering = false;
    app::FillPaneViewModel(vm, pane);
    Rows shown;
    app::CollectFilterMatches(tab, nullptr, shown);
    Check(shown == Rows{1,2,3} && vm.quick_find_matches && *vm.quick_find_matches == Rows{1,3},
          "locate Ctrl+A includes visible non-matches but no collapsed rows");
    tab.quick_find.filtering = true;
    tab.group_by = 0;
    tab.SetSnapshot(Listing({L"parent", L"hit-root"}));
    auto tree = tab.tree = std::make_shared<app::DetailsTree>();
    tree->base = tab.snapshot;
    tree->base_size = 2;
    tree->combined = Listing({L"parent", L"hit-root", L"hit-child", L"hit-placeholder"});
    tree->map = std::make_shared<const Rows>(Rows{0,2,3,1});
    auto rows = std::make_shared<ui::DetailsTreeRows>();
    rows->rows.resize(4);
    rows->rows[1].depth = 1;
    rows->rows[2].kind = ui::TreeRowKind::More;
    rows->view_of_source = {0,3,1,2};
    tree->rows = rows;
    tree->placeholder = {0,2};
    app::FillPaneViewModel(vm, pane);
    Check(vm.filter_map && *vm.filter_map == Rows{2,1} && vm.ViewIndex(2) == 0 &&
          vm.ViewIndex(1) == 1 && vm.ViewIndex(0) == -1 && !vm.Groups(), "tree order and inverse map, no placeholder");
}

void TestCachedContent() {
    using Store = index::ContentResultStore;
    app::Pane pane;
    auto& tab = pane.view;
    tab.current_path = L"keel:search:test";
    auto store = tab.content_results = std::make_shared<Store>(nullptr, 0);
    std::vector<index::ContentHit> hits(Store::kPageSize + 2);
    for (size_t i = 0; i < hits.size(); ++i) {
        hits[i].name = L"hit-" + std::to_wstring(i);
        hits[i].path = L"C:\\isolated\\" + hits[i].name;
    }
    Check(store->Append(hits), "content fixture");
    tab.content_order_revision = store->OrderRevision();
    tab.quick_find = {L"hit", tab.current_path, true};
    ui::PaneViewModel vm;
    app::FillPaneViewModel(vm, pane);
    Check(vm.EntryCount() == 0, "uncached pages skipped");
    store->Prefetch(Store::kPageSize);
    const auto deadline = GetTickCount64() + 3000;
    while (!store->Ready(Store::kPageSize) && GetTickCount64() < deadline) Sleep(2);
    app::FillPaneViewModel(vm, pane);
    Rows bulk;
    app::CollectFilterMatches(tab, nullptr, bulk);
    Check(!store->Ready(0) && bulk == Rows{256,257} && vm.EntryCount() == 2 && vm.SourceIndex(1) == 257 &&
          vm.ViewIndex(256) == 0 && vm.ViewIndex(0) == -1, "cached page only, no prefetch of earlier pages");
}

void TestEvictedContent() {
    using Store = index::ContentResultStore;
    app::Pane pane;
    auto& tab = pane.view;
    tab.content_results = std::make_shared<Store>(nullptr, 0);
    auto& store = *tab.content_results;
    std::vector<index::ContentHit> hits((Store::kCachePages + 1) * Store::kPageSize + 1);
    for (size_t i = 0; i < hits.size(); ++i) {
        hits[i].name = L"item-" + std::to_wstring(i);
        hits[i].path = L"C:\\isolated\\" + hits[i].name;
    }
    Check(store.Append(hits), "eviction fixture");
    const auto wait_for = [&](size_t index) {
        const auto deadline = GetTickCount64() + 3000;
        while (!store.Ready(index) && GetTickCount64() < deadline) Sleep(2);
        return store.Ready(index);
    };
    // Force eviction after a successful lookup, without relying on thread timing.
    Store::Row row;
    for (size_t page = 0; page <= Store::kCachePages; ++page) {
        const size_t index = page * Store::kPageSize;
        store.Prefetch(index);
        if (!wait_for(index) || !store.TryGetCached(index, row) || row.entry.name != hits[index].name) {
            Check(false, "cached content lookup returns the requested entry");
            return;
        }
    }
    Check(!store.Ready(0) && !store.TryGetCached(0, row), "evicted row is a cache miss");
    tab.content_order_revision = store.OrderRevision();
    tab.SelectOnly(0);
    Check(tab.selected_index == 0 && tab.content_selected_paths.empty(),
          "selection capture does not reuse the identity of an evicted row");
    // This request drains any earlier work on the store's FIFO worker.
    const size_t last = hits.size() - 1;
    store.Prefetch(last);
    Check(wait_for(last) && !store.Ready(0), "cache miss does not enqueue a reload of the evicted page");
    Check(!store.Get(0, row) && wait_for(0), "regular display lookup still prefetches on a miss");
}
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    TestOrderingAndSelection();
    TestCombinedFilters();
    TestGroupsAndTree();
    TestCachedContent();
    TestEvictedContent();
    return failures ? 1 : 0;
}
