#include "gui/AppContext.h"

#include <algorithm>

namespace etcmgr {

AppContext::AppContext(ManagerClient& client, QObject* parent) : QObject(parent), m_client(client)
{
    connect(&client, &ManagerClient::availabilityChanged, this, [this](bool available) {
        emit availabilityChanged(available);
        refresh();
    });
    connect(&client, &ManagerClient::stateChanged, this, &AppContext::refresh);
    connect(&client, &ManagerClient::revisionRecorded, this,
            [this](const QString& directory, const Revision& revision) {
                emit revisionRecorded(directory, revision);
                refresh();
            });
}

Directory AppContext::directory() const
{
    for (const auto& entry : m_status.directories) {
        if (entry.directory.id == m_directory) {
            return entry.directory;
        }
    }
    return {};
}

void AppContext::selectDirectory(const QString& id)
{
    if (id != m_directory) {
        m_directory = id;
        emit directorySelected();
    }
}

void AppContext::request(const QString& name, QJsonObject arguments, QObject* context, Reply reply)
{
    if (!arguments.contains(QLatin1String("directory"))) {
        arguments[QLatin1String("directory")] = m_directory;
    }
    m_client.request(name, arguments, context, std::move(reply));
}

void AppContext::refresh()
{
    if (!isAvailable()) {
        return;
    }
    request(QStringLiteral("status"), {}, this, [this](const Result<QJsonValue>& reply) {
        if (!reply) {
            qWarning("%s", qPrintable(reply.error().fullText()));
            return;
        }
        m_status = fromJson<ServiceStatus>(*reply);
        const bool known = std::ranges::any_of(m_status.directories, [this](const auto& entry) {
            return entry.directory.id == m_directory;
        });
        emit statusChanged();
        if (!known) {
            selectDirectory(m_status.directories.value(0).directory.id);
        }
    });
}

} // namespace etcmgr
