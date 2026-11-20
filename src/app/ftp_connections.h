#pragma once

#include "server_address.h"

#include <string>
#include <vector>

namespace pulse::app {

struct FtpConnection {
    std::wstring id;          // 12 位小写 hex
    std::wstring name;
    std::wstring host;
    uint16_t port = 21;
    FtpSecurity security = FtpSecurity::None;
    std::wstring user;
    bool anonymous = false;
    bool passive = true;
    std::wstring encoding = L"utf8";
    std::wstring start_path = L"/";
    bool pinned = false;
    std::wstring pin_sha256;  // 空 = 系统校验
};

class FtpConnections {
public:
    static std::wstring IdFor(const std::wstring& host, uint16_t port, FtpSecurity security,
                              const std::wstring& user);
    static std::wstring MatchKey(const std::wstring& host, uint16_t port, FtpSecurity security,
                                 const std::wstring& user);

    const std::vector<FtpConnection>& Items() const { return items_; }
    const FtpConnection* FindById(const std::wstring& id) const;
    const FtpConnection* FindByMatch(const std::wstring& host, uint16_t port, FtpSecurity security,
                                     const std::wstring& user) const;

    FtpConnection& Ensure(const FtpConnection& seed);
    bool Upsert(const FtpConnection& conn);
    bool Remove(const std::wstring& id);

    std::wstring ToJson() const;
    bool FromJson(const std::wstring& text);

    bool SavePassword(const std::wstring& id, const std::wstring& user, const std::wstring& password);
    bool LoadPassword(const std::wstring& id, std::wstring& user, std::wstring& password) const;
    bool DeletePassword(const std::wstring& id);

private:
    std::vector<FtpConnection> items_;
};

} // namespace pulse::app