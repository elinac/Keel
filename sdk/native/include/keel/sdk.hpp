#pragma once
#include "abi.h"
#include <limits>
#include <string_view>
namespace keel::sdk {
inline KeelStringView View(std::string_view text) noexcept {
    if (text.size() > (std::numeric_limits<uint32_t>::max)()) return {nullptr, 0};
    return {text.data(), static_cast<uint32_t>(text.size())};
}
class Host {
public:
    explicit Host(const KeelHostV1& value) noexcept : value_(value) {}
    template<class Table> KeelStatus Query(std::string_view name, uint32_t version, Table& out) const noexcept {
        if (!value_.query_interface || name.size() > (std::numeric_limits<uint32_t>::max)()) return KEEL_ERROR_ARGUMENT;
        out = {};
        return value_.query_interface(value_.context, View(name), version, &out, sizeof(Table));
    }
private:
    KeelHostV1 value_;
};
}
