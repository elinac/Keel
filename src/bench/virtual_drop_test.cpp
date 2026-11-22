#include "../ui/virtual_drop.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <vector>

namespace {
int g_failed = 0;
void Check(bool ok, const char* name) {
    std::printf("%s %s\n", ok ? "[PASS]" : "[FAIL]", name);
    if (!ok) ++g_failed;
}
std::vector<std::wstring> Names(std::initializer_list<const wchar_t*> files) {
    std::vector<BYTE> bytes(sizeof(UINT) + files.size() * sizeof(FILEDESCRIPTORW));
    const UINT count = static_cast<UINT>(files.size());
    memcpy(bytes.data(), &count, sizeof(count));
    auto* items = reinterpret_cast<FILEDESCRIPTORW*>(bytes.data() + sizeof(UINT));
    int index = 0;
    for (const wchar_t* file : files) {
        wcscpy_s(items[index].cFileName, file);
        ++index;
    }
    return keel::ui::VirtualDescriptorNames(bytes.data(), bytes.size());
}
}

int main() {
    std::wstring relative;
    Check(keel::ui::VirtualRelativePath(L"notes/a.txt", relative) && relative == L"notes\\a.txt",
          "a nested name stays inside the drop folder");
    Check(!keel::ui::VirtualRelativePath(L"..\\secret.txt", relative), "a parent segment is refused");
    Check(!keel::ui::VirtualRelativePath(L"C:\\outside.txt", relative), "an absolute name is refused");
    Check(!keel::ui::VirtualRelativePath(L"file:stream", relative), "an alternate stream is refused");

    const auto names = Names({L"letter.txt", L"photos\\a.jpg"});
    Check(names.size() == 2 && names[0] == L"letter.txt" && names[1] == L"photos\\a.jpg",
          "a descriptor lists its files");
    Check(Names({L"ok.txt", L"..\\no.txt"}).empty(), "one unsafe name refuses the descriptor");
    const auto placeholders = keel::ui::VirtualDragPlaceholders(names);
    Check(placeholders.size() == 2 && placeholders[0] == L"C:\\KeelVirtualPending\\letter.txt",
          "a drag can point at the names before the bytes are saved");
    struct BytesDrop : IDataObject {
        std::vector<BYTE> descriptor;
        std::string contents = "hello";
        ULONG refs = 1;
        HRESULT QueryInterface(REFIID id, void** out) override {
            if (!out) return E_POINTER;
            if (id == IID_IUnknown || id == IID_IDataObject) { *out = this; AddRef(); return S_OK; }
            *out = nullptr;
            return E_NOINTERFACE;
        }
        ULONG AddRef() override { return ++refs; }
        ULONG Release() override { if (--refs == 0) { delete this; return 0; } return refs; }
        HRESULT GetData(FORMATETC* format, STGMEDIUM* medium) override {
            if (!format || !medium) return E_INVALIDARG;
            const CLIPFORMAT descriptor_format = static_cast<CLIPFORMAT>(RegisterClipboardFormatW(CFSTR_FILEDESCRIPTORW));
            const CLIPFORMAT contents_format = static_cast<CLIPFORMAT>(RegisterClipboardFormatW(CFSTR_FILECONTENTS));
            const void* data = nullptr;
            SIZE_T bytes = 0;
            if (format->cfFormat == descriptor_format) { data = descriptor.data(); bytes = descriptor.size(); }
            else if (format->cfFormat == contents_format && format->lindex == 0) { data = contents.data(); bytes = contents.size(); }
            else return DV_E_FORMATETC;
            HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
            if (!memory) return E_OUTOFMEMORY;
            void* locked = GlobalLock(memory);
            memcpy(locked, data, bytes);
            GlobalUnlock(memory);
            *medium = {};
            medium->tymed = TYMED_HGLOBAL;
            medium->hGlobal = memory;
            return S_OK;
        }
        HRESULT GetDataHere(FORMATETC*, STGMEDIUM*) override { return E_NOTIMPL; }
        HRESULT QueryGetData(FORMATETC*) override { return E_NOTIMPL; }
        HRESULT GetCanonicalFormatEtc(FORMATETC*, FORMATETC*) override { return E_NOTIMPL; }
        HRESULT SetData(FORMATETC*, STGMEDIUM*, BOOL) override { return E_NOTIMPL; }
        HRESULT EnumFormatEtc(DWORD, IEnumFORMATETC**) override { return E_NOTIMPL; }
        HRESULT DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override { return E_NOTIMPL; }
        HRESULT DUnadvise(DWORD) override { return E_NOTIMPL; }
        HRESULT EnumDAdvise(IEnumSTATDATA**) override { return E_NOTIMPL; }
    };
    const auto root = std::filesystem::temp_directory_path() /
        (L"keel_virtual_" + std::to_wstring(GetCurrentProcessId()));
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root);
    auto* drop = new BytesDrop;
    drop->descriptor.resize(sizeof(UINT) + sizeof(FILEDESCRIPTORW));
    const UINT count = 1;
    memcpy(drop->descriptor.data(), &count, sizeof(count));
    wcscpy_s(reinterpret_cast<FILEDESCRIPTORW*>(drop->descriptor.data() + sizeof(UINT))->cFileName, L"notes\\hello.txt");
    keel::ui::VirtualMaterialized saved;
    DWORD saved_error = ERROR_SUCCESS;
    const bool wrote = keel::ui::MaterializeVirtualDrop(drop, root.wstring(), saved, &saved_error);
    drop->Release();
    Check(wrote && saved.sources.size() == 1, "virtual bytes are saved for a copy");
    std::ifstream file(std::filesystem::path(saved.stage + L"\\notes\\hello.txt"), std::ios::binary);
    const std::string body(std::istreambuf_iterator<char>(file), {});
    Check(wrote && body == "hello", "the saved file keeps the dragged bytes");
    Check(wrote && saved.sources[0].ends_with(L"\\notes"), "the copy source is the top-level folder");
    keel::ui::RemoveVirtualTree(root.wstring());
    if (!g_failed) std::printf("ALL PASS\n");
    return g_failed ? 1 : 0;
}
