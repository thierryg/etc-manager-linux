#include "daemon/PolkitAuthorizer.h"

#include <QDBusArgument>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>

#include <unistd.h>

namespace etcmgr {

/// D-Bus type (sa{sv}).
struct PolkitSubject
{
    QString kind;
    QVariantMap details;
};

/// D-Bus type (bba{ss}).
struct PolkitResult
{
    bool authorized{false};
    bool challenge{false};
    QMap<QString, QString> details;
};

QDBusArgument& operator<<(QDBusArgument& argument, const PolkitSubject& value)
{
    argument.beginStructure();
    argument << value.kind << value.details;
    argument.endStructure();
    return argument;
}

const QDBusArgument& operator>>(const QDBusArgument& argument, PolkitSubject& value)
{
    argument.beginStructure();
    argument >> value.kind >> value.details;
    argument.endStructure();
    return argument;
}

QDBusArgument& operator<<(QDBusArgument& argument, const PolkitResult& value)
{
    argument.beginStructure();
    argument << value.authorized << value.challenge << value.details;
    argument.endStructure();
    return argument;
}

const QDBusArgument& operator>>(const QDBusArgument& argument, PolkitResult& value)
{
    argument.beginStructure();
    argument >> value.authorized >> value.challenge >> value.details;
    argument.endStructure();
    return argument;
}

} // namespace etcmgr

Q_DECLARE_METATYPE(etcmgr::PolkitSubject)
Q_DECLARE_METATYPE(etcmgr::PolkitResult)

namespace etcmgr {
namespace {

using StringMap = QMap<QString, QString>;
constexpr uint kAllowUserInteraction = 1;
constexpr int kTimeoutMilliseconds = 300000;

} // namespace

PolkitAuthorizer::PolkitAuthorizer(const QDBusConnection& connection, QObject* parent)
    : QObject(parent), m_connection(connection)
{
    qDBusRegisterMetaType<PolkitSubject>();
    qDBusRegisterMetaType<PolkitResult>();
    qDBusRegisterMetaType<StringMap>();
}

QString PolkitAuthorizer::actionName(Permission permission)
{
    const QString prefix = QStringLiteral("io.github.thierryg.etcmanager.");
    switch (permission) {
    case Permission::View:
        return prefix + QStringLiteral("view");
    case Permission::ViewSensitive:
        return prefix + QStringLiteral("view-sensitive");
    case Permission::Modify:
        return prefix + QStringLiteral("modify");
    case Permission::Configure:
        return prefix + QStringLiteral("configure");
    }
    return prefix + QStringLiteral("configure");
}

void PolkitAuthorizer::authorize(const Caller& caller, Permission permission, Callback callback)
{
    if (caller.uid == 0) {
        callback({});
        return;
    }
    // The bus name identifies the caller. A process identifier could be reused.
    const PolkitSubject subject{QStringLiteral("system-bus-name"),
                                {{QStringLiteral("name"), caller.busName}}};
    auto message =
        QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.PolicyKit1"),
                                       QStringLiteral("/org/freedesktop/PolicyKit1/Authority"),
                                       QStringLiteral("org.freedesktop.PolicyKit1.Authority"),
                                       QStringLiteral("CheckAuthorization"));
    message << QVariant::fromValue(subject) << actionName(permission)
            << QVariant::fromValue(StringMap{}) << kAllowUserInteraction << QString();
    auto* watcher =
        new QDBusPendingCallWatcher(m_connection.asyncCall(message, kTimeoutMilliseconds), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [watcher, callback = std::move(callback)] {
                watcher->deleteLater();
                const QDBusPendingReply<PolkitResult> reply = *watcher;
                if (reply.isError()) {
                    callback(fail(ErrorCode::Denied,
                                  QStringLiteral("The authorization could not be verified. Use "
                                                 "sudo if polkit is not available."),
                                  reply.error().message()));
                } else if (!reply.value().authorized) {
                    callback(fail(ErrorCode::Denied,
                                  QStringLiteral("Administrator rights are required.")));
                } else {
                    callback({});
                }
            });
}

void SameUserAuthorizer::authorize(const Caller& caller, Permission, Callback callback)
{
    if (caller.uid == ::geteuid()) {
        callback({});
    } else {
        callback(fail(ErrorCode::Denied, QStringLiteral("Another user runs this service.")));
    }
}

} // namespace etcmgr
