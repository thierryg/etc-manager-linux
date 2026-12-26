#include "core/Requests.h"

#include <algorithm>

namespace etcmgr {
namespace {

/// Larger differences are cut: no one reads them, and they would freeze the
/// interface. Patches are always complete.
constexpr qsizetype kMaximumDiffBytes = 2 * 1024 * 1024;

QString text(const QJsonObject& arguments, const char* name)
{
    return arguments[QLatin1String(name)].toString();
}

QStringList paths(const QJsonObject& arguments)
{
    QStringList result;
    for (const auto& item : arguments[QLatin1String("paths")].toArray()) {
        result.append(item.toString());
    }
    return result;
}

QJsonObject diffJson(const QByteArray& diff)
{
    return {{"text", QString::fromUtf8(diff.left(kMaximumDiffBytes))},
            {"truncated", diff.size() > kMaximumDiffBytes}};
}

/// Converts a Status into the reply of a request without result.
Result<QJsonValue> done(const Status& status)
{
    return status ? Result<QJsonValue>(QJsonValue(true)) : std::unexpected(status.error());
}

} // namespace

RequestDispatcher::RequestDispatcher(ManagerService& service, IAuthorizer& authorizer,
                                     ProcessInspector inspector)
    : m_service(service), m_authorizer(authorizer), m_inspector(std::move(inspector))
{
    registerReadRequests();
    registerWriteRequests();
}

QStringList RequestDispatcher::names() const
{
    QStringList result;
    for (const auto& [name, request] : m_requests) {
        result.append(name);
    }
    return result;
}

void RequestDispatcher::dispatch(const QString& name, const QJsonObject& arguments,
                                 const Caller& caller, Reply reply)
{
    const auto found = m_requests.find(name);
    if (found == m_requests.end()) {
        reply(fail(ErrorCode::InvalidArgument, QStringLiteral("Unknown request: %1").arg(name)));
        return;
    }
    const auto& request = found->second;
    // The identity is read now: the client can exit while a password is typed.
    Actor actor = m_inspector.inspect(caller.pid).value_or(Actor{});
    if (!actor.isKnown()) {
        actor.pid = caller.pid;
        actor.uid = caller.uid;
        actor.user = userName(caller.uid);
    }
    m_authorizer.authorize(caller, request.permission(arguments),
                           [&request, arguments, actor, reply](const Status& status) {
                               reply(status ? request.run(arguments, actor)
                                            : std::unexpected(status.error()));
                           });
}

Permission RequestDispatcher::namesPermission(const QJsonObject& arguments) const
{
    return m_service.isPrivate(text(arguments, "directory")) ? Permission::ViewSensitive
                                                             : Permission::View;
}

Permission RequestDispatcher::contentPermission(const QJsonObject& arguments) const
{
    const auto changes = m_service.changes(text(arguments, "directory"), text(arguments, "from"),
                                           text(arguments, "to"));
    QStringList selection = paths(arguments);
    if (arguments.contains(QLatin1String("path"))) {
        selection.append(text(arguments, "path"));
    }
    if (!changes) {
        return Permission::View; // The request fails with the same error.
    }
    const bool sensitive = std::ranges::any_of(*changes, [&](const FileChange& change) {
        return change.sensitive &&
               (selection.isEmpty() || std::ranges::any_of(selection, [&](const QString& path) {
                    return path.isEmpty() || change.path == path ||
                           change.path.startsWith(path + QLatin1Char('/'));
                }));
    });
    return sensitive ? Permission::ViewSensitive : Permission::View;
}

void RequestDispatcher::registerReadRequests()
{
    const auto view = [](const QJsonObject&) { return Permission::View; };
    const auto viewNames = [this](const QJsonObject& a) { return namesPermission(a); };
    const auto viewContent = [this](const QJsonObject& a) { return contentPermission(a); };

    m_requests[QStringLiteral("status")] = {
        view, [this](const QJsonObject&, const Actor&) -> Result<QJsonValue> {
            return toJson(m_service.status());
        }};
    m_requests[QStringLiteral("log")] = {
        viewNames, [this](const QJsonObject& a, const Actor&) -> Result<QJsonValue> {
            const auto log = m_service.log(text(a, "directory"),
                                           fromJson<RevisionFilter>(a[QLatin1String("filter")]));
            return mapResult(log, [](const auto& list) -> QJsonValue { return toJsonArray(list); });
        }};
    m_requests[QStringLiteral("revision")] = {
        viewNames, [this](const QJsonObject& a, const Actor&) -> Result<QJsonValue> {
            const auto revision = m_service.revision(text(a, "directory"), text(a, "id"));
            if (!revision) {
                return std::unexpected(revision.error());
            }
            const auto changes =
                m_service.changes(text(a, "directory"), revision->parent(), revision->id);
            return mapResult(changes, [&](const auto& list) -> QJsonValue {
                return QJsonObject{{"revision", toJson(*revision)}, {"files", toJsonArray(list)}};
            });
        }};
    m_requests[QStringLiteral("compare")] = {
        viewNames, [this](const QJsonObject& a, const Actor&) -> Result<QJsonValue> {
            const auto changes =
                m_service.changes(text(a, "directory"), text(a, "from"), text(a, "to"));
            return mapResult(changes,
                             [](const auto& list) -> QJsonValue { return toJsonArray(list); });
        }};
    m_requests[QStringLiteral("diff")] = {
        viewContent, [this](const QJsonObject& a, const Actor&) -> Result<QJsonValue> {
            const auto diff = m_service.diff(text(a, "directory"), text(a, "from"), text(a, "to"),
                                             text(a, "path"));
            return mapResult(diff,
                             [](const QByteArray& value) -> QJsonValue { return diffJson(value); });
        }};
    m_requests[QStringLiteral("versions")] = {
        viewContent, [this](const QJsonObject& a, const Actor&) -> Result<QJsonValue> {
            const auto versions =
                m_service.versions(text(a, "directory"), text(a, "from"), text(a, "to"), paths(a));
            return mapResult(versions,
                             [](const auto& list) -> QJsonValue { return toJsonArray(list); });
        }};
    m_requests[QStringLiteral("patch")] = {
        viewContent, [this](const QJsonObject& a, const Actor&) -> Result<QJsonValue> {
            const auto patch =
                m_service.patch(text(a, "directory"), text(a, "from"), text(a, "to"), paths(a));
            // Files can use any encoding, which JSON cannot represent.
            return mapResult(patch, [](const QByteArray& value) -> QJsonValue {
                return QString::fromLatin1(value.toBase64());
            });
        }};
    m_requests[QStringLiteral("statistics")] = {
        viewNames, [this](const QJsonObject& a, const Actor&) -> Result<QJsonValue> {
            return mapResult(
                m_service.statistics(text(a, "directory"), a[QLatin1String("days")].toInt(30)),
                [](const Statistics& value) -> QJsonValue { return toJson(value); });
        }};
}

void RequestDispatcher::registerWriteRequests()
{
    const auto modify = [](const QJsonObject&) { return Permission::Modify; };
    const auto configure = [](const QJsonObject&) { return Permission::Configure; };

    m_requests[QStringLiteral("snapshot")] = {
        modify, [this](const QJsonObject& a, const Actor& actor) -> Result<QJsonValue> {
            const auto revisions = m_service.snapshot(text(a, "directory"), text(a, "note"), actor);
            return mapResult(revisions,
                             [](const auto& list) -> QJsonValue { return toJsonArray(list); });
        }};
    for (const bool revert : {true, false}) {
        const QString name = revert ? QStringLiteral("revert") : QStringLiteral("restore");
        // The preview shows contents that can be protected, so it needs the
        // same authorization as the operation that normally follows.
        m_requests[QStringLiteral("preview-") + name] = {
            modify, [this, revert](const QJsonObject& a, const Actor&) -> Result<QJsonValue> {
                const auto plan =
                    m_service.prepare(text(a, "directory"), text(a, "id"), paths(a), revert);
                if (!plan) {
                    return std::unexpected(plan.error());
                }
                const auto diff = m_service.preview(text(a, "directory"), *plan);
                return mapResult(diff, [&](const QByteArray& value) -> QJsonValue {
                    QJsonObject json = diffJson(value);
                    json[QLatin1String("files")] = toJsonArray(plan->changes());
                    return json;
                });
            }};
        m_requests[name] = {
            modify, [this, revert](const QJsonObject& a, const Actor& actor) -> Result<QJsonValue> {
                const auto revision =
                    m_service.execute(text(a, "directory"), text(a, "id"), paths(a), revert, actor);
                return mapResult(revision,
                                 [](const Revision& value) -> QJsonValue { return toJson(value); });
            }};
    }
    m_requests[QStringLiteral("tag")] = {
        modify, [this](const QJsonObject& a, const Actor&) {
            return done(m_service.addTag(text(a, "directory"), text(a, "id"), text(a, "name")));
        }};
    m_requests[QStringLiteral("untag")] = {
        modify, [this](const QJsonObject& a, const Actor&) {
            return done(m_service.removeTag(text(a, "directory"), text(a, "name")));
        }};
    m_requests[QStringLiteral("add-directory")] = {
        configure, [this](const QJsonObject& a, const Actor& actor) -> Result<QJsonValue> {
            const auto directory = m_service.addDirectory(text(a, "path"), text(a, "name"), actor);
            return mapResult(directory,
                             [](const Directory& value) -> QJsonValue { return toJson(value); });
        }};
    m_requests[QStringLiteral("remove-directory")] = {
        configure, [this](const QJsonObject& a, const Actor& actor) {
            return done(m_service.removeDirectory(
                text(a, "directory"), a[QLatin1String("deleteHistory")].toBool(), actor));
        }};
    m_requests[QStringLiteral("configure")] = {
        configure, [this](const QJsonObject& a, const Actor& actor) {
            // Missing fields keep their current value.
            Settings settings = m_service.status().settings;
            fromJson(a[QLatin1String("settings")].toObject(), settings);
            return done(m_service.configure(settings, actor));
        }};
}

} // namespace etcmgr
