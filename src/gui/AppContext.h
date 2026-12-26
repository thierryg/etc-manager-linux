/// @file AppContext.h
/// State shared by the windows of the application.
#pragma once

#include "client/ManagerClient.h"
#include "gui/ExternalDiff.h"

namespace etcmgr {

/// Mediator between the service and the pages. It keeps the latest status and
/// the directory that the user selected.
class AppContext final : public QObject
{
    Q_OBJECT

public:
    using Reply = ManagerClient::Reply;

    explicit AppContext(ManagerClient& client, QObject* parent = nullptr);

    [[nodiscard]] bool isAvailable() const { return m_client.isAvailable(); }
    [[nodiscard]] const ServiceStatus& status() const { return m_status; }

    /// Selected directory. Its identifier is empty before the first status.
    [[nodiscard]] Directory directory() const;
    [[nodiscard]] QString directoryId() const { return m_directory; }
    void selectDirectory(const QString& id);

    /// Sends a request about the selected directory, unless the arguments
    /// contain another one.
    void request(const QString& name, QJsonObject arguments, QObject* context, Reply reply);

    void refresh();

    ExternalDiff externalDiff;

signals:
    void statusChanged();
    void directorySelected();
    void availabilityChanged(bool available);
    void revisionRecorded(const QString& directory, const etcmgr::Revision& revision);

private:
    ManagerClient& m_client;
    ServiceStatus m_status;
    QString m_directory;
};

} // namespace etcmgr
