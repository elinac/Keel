// archive_extract.h — double-click extract of zip, 7z, tar, tar.gz, tgz and gz.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace keel::app {

enum class ArchiveKind { None, Zip, SevenZip, Tar, TarGz, Gz };

enum class ExtractError {
    None,
    Cancelled,
    Password,
    Library,
    Path,
    Name,
    Format,
    NameTaken,
    DeleteFailed,
    Io,
};

struct ExtractResult {
    bool ok = false;
    ExtractError error = ExtractError::None;
    std::wstring output_path;
    std::wstring detail; // leftover work folder when delete fails
};

ArchiveKind ClassifyArchive(const std::wstring& filename);
// Empty when the stem is empty or a Windows device name.
std::wstring ArchiveStem(const std::wstring& filename);

// Blocking. Call off the UI thread. `dest_dir` is the folder that will hold the result.
ExtractResult ExtractArchive(const std::wstring& archive, const std::wstring& dest_dir,
                              const std::atomic<bool>* cancel,
                              const std::function<void()>* busy = nullptr);
// Compressed bytes read, as 0–99, on the thread currently inside ExtractArchive.
// 0 before the packed data starts.
int ExtractBusyPercent();

// One window's queue. A path already waiting or running is refused.
struct ExtractQueueItem {
    uint64_t id = 0;
    std::wstring path;
    std::wstring dest_dir;
    void* pane = nullptr;
};

struct ExtractQueue {
    std::vector<ExtractQueueItem> waiting;
    std::vector<uint64_t> cancelled;
    uint64_t running = 0;
    std::wstring running_path;
    std::wstring running_dest;
    void* running_pane = nullptr;
    uint64_t next_id = 1;
};

bool QueueContains(const ExtractQueue& queue, const std::wstring& path);
uint64_t QueueEnqueue(ExtractQueue& queue, const std::wstring& path, const std::wstring& dest_dir = {},
                     void* pane = nullptr);
void QueueCancelOutstanding(ExtractQueue& queue);
bool QueueIsCancelled(const ExtractQueue& queue, uint64_t id);
std::vector<uint64_t> QueueDrainCancelled(ExtractQueue& queue);
uint64_t QueueTake(ExtractQueue& queue);

} // namespace keel::app
