/// @file Requests.h
/// Requests that the clients send to the service, with their authorization.
#pragma once

#include "core/ManagerService.h"

#include <functional>
#include <map>

namespace etcmgr {

/// Rights that a request needs, by increasing sensitivity.
enum class Permission {
    View,          ///< Timeline and content of the files that everyone can read.
    ViewSensitive, ///< Content of the protected files.
    Modify,        ///< Revert, restore, snapshots and tags.
    Configure,     ///< Monitored directories and settings.
};

/// Origin of a request.
struct Caller
{
    QString busName{};
    qint64 pid{0};
    uint uid{0};
};

/// Decides whether a caller has a permission. The answer can come later, for
/// example after the user typed a password.
class IAuthorizer
{
public:
    using Callback = std::function<void(const Status&)>;

    virtual ~IAuthorizer() = default;
    virtual void authorize(const Caller& caller, Permission permission, Callback callback) = 0;
};

/// Grants everything. Used by the tests and the demonstration mode.
class OpenAuthorizer final : public IAuthorizer
{
public:
    void authorize(const Caller&, Permission, Callback callback) override { callback({}); }
};

/// Executes the requests by name, after the authorization.
class RequestDispatcher
{
public:
    using Reply = std::function<void(const Result<QJsonValue>&)>;

    RequestDispatcher(ManagerService& service, IAuthorizer& authorizer,
                      ProcessInspector inspector = ProcessInspector());

    void dispatch(const QString& name, const QJsonObject& arguments, const Caller& caller,
                  Reply reply);

    [[nodiscard]] QStringList names() const;

private:
    struct Request
    {
        std::function<Permission(const QJsonObject&)> permission;
        std::function<Result<QJsonValue>(const QJsonObject&, const Actor&)> run;
    };

    void registerReadRequests();
    void registerWriteRequests();
    [[nodiscard]] Permission contentPermission(const QJsonObject& arguments) const;
    [[nodiscard]] Permission namesPermission(const QJsonObject& arguments) const;

    ManagerService& m_service;
    IAuthorizer& m_authorizer;
    ProcessInspector m_inspector;
    std::map<QString, Request> m_requests;
};

} // namespace etcmgr
