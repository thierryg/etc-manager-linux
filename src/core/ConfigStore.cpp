#include "core/ConfigStore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>

namespace etcmgr {

bool ConfigStore::exists() const
{
    return QFile::exists(m_path);
}

Result<ServiceConfig> ConfigStore::load() const
{
    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly)) {
        return fail(ErrorCode::Io, QStringLiteral("Cannot read %1.").arg(m_path),
                    file.errorString());
    }
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (!document.isObject()) {
        return fail(ErrorCode::Format, QStringLiteral("%1 is not valid.").arg(m_path),
                    parseError.errorString());
    }
    ServiceConfig config;
    config.settings = fromJson<Settings>(document.object()[QLatin1String("settings")]);
    config.directories = listFromJson<Directory>(document.object()[QLatin1String("directories")]);
    if (const auto status = config.settings.validate(); !status) {
        return std::unexpected(status.error());
    }
    for (const auto& directory : config.directories) {
        if (directory.id.isEmpty() || !QDir::isAbsolutePath(directory.path) ||
            !QDir::isAbsolutePath(directory.gitDir)) {
            return fail(ErrorCode::Format,
                        QStringLiteral("%1 contains an incomplete directory.").arg(m_path));
        }
    }
    return config;
}

Status ConfigStore::save(const ServiceConfig& config) const
{
    const QString directory = QFileInfo(m_path).absolutePath();
    QSaveFile file(m_path);
    const auto content =
        QJsonDocument(QJsonObject{{"settings", toJson(config.settings)},
                                  {"directories", toJsonArray(config.directories)}})
            .toJson();
    if (!QDir().mkpath(directory) || !file.open(QIODevice::WriteOnly) ||
        !file.setPermissions(QFile::ReadOwner | QFile::WriteOwner) ||
        file.write(content) != content.size() || !file.commit()) {
        return fail(ErrorCode::Io, QStringLiteral("Cannot write %1.").arg(m_path),
                    file.errorString());
    }
    return {};
}

} // namespace etcmgr
