/// @file LocalClient.h
/// Client that calls a service of the same process, for tests and demonstrations.
#pragma once

#include "client/ManagerClient.h"
#include "core/Requests.h"

#include <QCoreApplication>

namespace etcmgr {

class LocalClient final : public ManagerClient
{
    Q_OBJECT

public:
    explicit LocalClient(ManagerService& service, QObject* parent = nullptr)
        : ManagerClient(parent), m_dispatcher(service, m_authorizer)
    {
        connect(&service, &ManagerService::revisionRecorded, this,
                &ManagerClient::revisionRecorded);
        connect(&service, &ManagerService::stateChanged, this, &ManagerClient::stateChanged);
    }

    void request(const QString& name, const QJsonObject& arguments, QObject* context,
                 Reply reply) override
    {
        // Answers later, like D-Bus.
        QMetaObject::invokeMethod(
            context,
            [this, name, arguments, reply = std::move(reply)] {
                m_dispatcher.dispatch(name, arguments,
                                      {QString(), QCoreApplication::applicationPid(), 0}, reply);
            },
            Qt::QueuedConnection);
    }

    [[nodiscard]] bool isAvailable() const override { return m_available; }

    /// Simulates a stop or a start of the service.
    void setAvailable(bool available)
    {
        m_available = available;
        emit availabilityChanged(available);
    }

private:
    OpenAuthorizer m_authorizer;
    RequestDispatcher m_dispatcher;
    bool m_available{true};
};

} // namespace etcmgr
