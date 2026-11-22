#pragma once
#include <keel/sdk.hpp>
#include <keel/resources.h>
#include <keel/settings_pages.h>
#include <keel/staging.h>
#include <memory>
#include <string>

class ArchiveSettings {
public:
    ArchiveSettings();
    ~ArchiveSettings();
    KeelStatus Initialize(const keel::sdk::Host&, KeelStagingV1);
    const std::string& Destination() const;
    bool Ready() const;
    bool Zip() const;
    unsigned Level() const;
private:
    struct State;
    std::unique_ptr<State> state_;
};
