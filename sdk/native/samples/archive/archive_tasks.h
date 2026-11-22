#pragma once
#include <keel/client.hpp>
#include <keel/staging.h>
#include <memory>
#include <string>
#include <vector>
#include "archive_writer.h"

class ArchiveTasks {
public:
    ArchiveTasks(KeelTasksV1 api, KeelStagingV1 staging);
    ~ArchiveTasks();
    KeelStatus Verify(const std::wstring& path);
    KeelStatus Extract(const std::wstring& path, const std::string& destination);
    KeelStatus Compress(const std::vector<std::wstring>& paths, const std::string& destination,
        const std::wstring& name, archive_writer::Format format, unsigned level);
private:
    struct Job;
    KeelStatus Start(const std::wstring& path, const std::string& destination);
    keel::sdk::TaskGroup tasks_;
    KeelStagingV1 staging_;
};
