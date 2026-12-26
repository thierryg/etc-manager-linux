/// @file ConfigStore.h
/// Persistent configuration of the service.
#pragma once

#include "core/Types.h"

namespace etcmgr {

/// Locations used by the service. The tests replace them.
struct ServiceLayout
{
    QString primaryDirectory{QStringLiteral("/etc")};
    QString configFile{QStringLiteral("/etc/etc-manager-linux/config.json")};
    QString stateDirectory{QStringLiteral("/var/lib/etc-manager-linux")};

    [[nodiscard]] QString repositoriesDirectory() const
    {
        return stateDirectory + QStringLiteral("/repositories");
    }
};

struct ServiceConfig
{
    Settings settings{};
    QList<Directory> directories{};

    bool operator==(const ServiceConfig&) const = default;
};

class ConfigStore
{
public:
    explicit ConfigStore(QString path) : m_path(std::move(path)) {}

    [[nodiscard]] bool exists() const;
    [[nodiscard]] Result<ServiceConfig> load() const;
    [[nodiscard]] Status save(const ServiceConfig& config) const;

private:
    QString m_path;
};

} // namespace etcmgr
