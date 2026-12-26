/// @file DbusClient.h
/// Client that talks to the service through D-Bus.
#pragma once

#include "client/ManagerClient.h"

#include <QDBusConnection>
#include <QDBusServiceWatcher>

namespace etcmgr {

class DbusClient final : public ManagerClient
{
    Q_OBJECT

public:
    explicit DbusClient(const QDBusConnection& connection, QObject* parent = nullptr);

    void request(const QString& name, const QJsonObject& arguments, QObject* context,
                 Reply reply) override;
    [[nodiscard]] bool isAvailable() const override { return m_available; }

private slots:
    void onRevisionRecorded(const QString& directory, const QString& revision);

private:
    void setAvailable(bool available);

    QDBusConnection m_connection;
    QDBusServiceWatcher m_watcher;
    bool m_available{false};
};

} // namespace etcmgr
