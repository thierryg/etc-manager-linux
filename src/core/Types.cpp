#include "core/Types.h"

#include <array>
#include <utility>

namespace etcmgr {
namespace {

constexpr std::array<std::pair<RevisionSource, const char*>, 8> kSources{{
    {RevisionSource::Monitor, "monitor"},
    {RevisionSource::Baseline, "baseline"},
    {RevisionSource::Offline, "offline"},
    {RevisionSource::Revert, "revert"},
    {RevisionSource::Restore, "restore"},
    {RevisionSource::Manual, "manual"},
    {RevisionSource::Configuration, "configuration"},
    {RevisionSource::External, "external"},
}};

constexpr std::array<std::pair<ChangeKind, const char*>, 4> kKinds{{
    {ChangeKind::Added, "added"},
    {ChangeKind::Modified, "modified"},
    {ChangeKind::Deleted, "deleted"},
    {ChangeKind::Permissions, "permissions"},
}};

QStringList strings(const QJsonValue& json)
{
    QStringList list;
    for (const auto& item : json.toArray()) {
        list.append(item.toString());
    }
    return list;
}

QString timeText(const QDateTime& time)
{
    return time.isValid() ? time.toUTC().toString(Qt::ISODate) : QString();
}

QDateTime timeValue(const QJsonValue& json)
{
    // Transported in UTC, but always displayed and compared by day in local time.
    return QDateTime::fromString(json.toString(), Qt::ISODate).toLocalTime();
}

QJsonArray counterJson(const Statistics::Counter& counter)
{
    QJsonArray array;
    for (const auto& [name, count] : counter) {
        array.append(QJsonObject{{"name", name}, {"count", count}});
    }
    return array;
}

Statistics::Counter counterValue(const QJsonValue& json)
{
    Statistics::Counter counter;
    for (const auto& item : json.toArray()) {
        counter.append(
            {item[QLatin1String("name")].toString(), item[QLatin1String("count")].toInt()});
    }
    return counter;
}

} // namespace

QString sourceName(RevisionSource source)
{
    for (const auto& [value, name] : kSources) {
        if (value == source) {
            return QString::fromLatin1(name);
        }
    }
    return {};
}

RevisionSource sourceFromName(const QString& text)
{
    for (const auto& [value, name] : kSources) {
        if (text == QLatin1String(name)) {
            return value;
        }
    }
    return RevisionSource::External;
}

QString changeKindName(ChangeKind kind)
{
    for (const auto& [value, name] : kKinds) {
        if (value == kind) {
            return QString::fromLatin1(name);
        }
    }
    return {};
}

QStringList Settings::defaultExclusions()
{
    // Editor files, package manager leftovers and files rewritten by the system.
    return {QStringLiteral("*.swp"),
            QStringLiteral("*.swx"),
            QStringLiteral("*~"),
            QStringLiteral("4913"),
            QStringLiteral(".#*"),
            QStringLiteral("*.lock"),
            QStringLiteral("/.pwd.lock"),
            QStringLiteral("*.dpkg-new"),
            QStringLiteral("*.dpkg-tmp"),
            QStringLiteral("/ld.so.cache"),
            QStringLiteral("/ld.so.cache~"),
            QStringLiteral("/mtab"),
            QStringLiteral("/adjtime"),
            QStringLiteral("/passwd-"),
            QStringLiteral("/group-"),
            QStringLiteral("/shadow-"),
            QStringLiteral("/gshadow-"),
            QStringLiteral("/subuid-"),
            QStringLiteral("/subgid-"),
            QStringLiteral("/cups/subscriptions.conf*"),
            QStringLiteral("/cups/printers.conf.O")};
}

Status Settings::validate() const
{
    if (quietSeconds < 1 || quietSeconds > 300) {
        return fail(ErrorCode::InvalidArgument,
                    QStringLiteral("The delay must be between 1 and 300 seconds."));
    }
    if (maximumFileMegabytes < 1 || maximumFileMegabytes > 1024) {
        return fail(ErrorCode::InvalidArgument,
                    QStringLiteral("The maximum file size must be between 1 and 1024 MB."));
    }
    for (const auto& pattern : exclusions) {
        if (pattern.contains(QLatin1Char('\n')) || pattern.contains(QLatin1Char('\r'))) {
            return fail(ErrorCode::InvalidArgument,
                        QStringLiteral("An exclusion must fit on one line."));
        }
    }
    return {};
}

QJsonObject toJson(const Actor& v)
{
    return {{"pid", v.pid},
            {"process", v.process},
            {"executable", v.executable},
            {"commandLine", v.commandLine},
            {"uid", v.uid},
            {"user", v.user},
            {"loginUid", v.loginUid},
            {"loginUser", v.loginUser},
            {"ancestry", QJsonArray::fromStringList(v.ancestry)}};
}

void fromJson(const QJsonObject& j, Actor& v)
{
    v.pid = j["pid"].toInteger();
    v.process = j["process"].toString();
    v.executable = j["executable"].toString();
    v.commandLine = j["commandLine"].toString();
    v.uid = j["uid"].toInteger(-1);
    v.user = j["user"].toString();
    v.loginUid = j["loginUid"].toInteger(-1);
    v.loginUser = j["loginUser"].toString();
    v.ancestry = strings(j["ancestry"]);
}

QJsonObject toJson(const Revision& v)
{
    return {{"id", v.id},
            {"parents", QJsonArray::fromStringList(v.parents)},
            {"subject", v.subject},
            {"note", v.note},
            {"time", timeText(v.time)},
            {"source", sourceName(v.source)},
            {"actor", toJson(v.actor)},
            {"fileCount", v.fileCount},
            {"tags", QJsonArray::fromStringList(v.tags)},
            {"target", v.target}};
}

void fromJson(const QJsonObject& j, Revision& v)
{
    v.id = j["id"].toString();
    v.parents = strings(j["parents"]);
    v.subject = j["subject"].toString();
    v.note = j["note"].toString();
    v.time = timeValue(j["time"]);
    v.source = sourceFromName(j["source"].toString());
    v.actor = fromJson<Actor>(j["actor"]);
    v.fileCount = j["fileCount"].toInt();
    v.tags = strings(j["tags"]);
    v.target = j["target"].toString();
}

QJsonObject toJson(const FileChange& v)
{
    return {{"path", v.path},
            {"kind", changeKindName(v.kind)},
            {"added", v.added},
            {"removed", v.removed},
            {"attributesBefore", v.attributesBefore},
            {"attributesAfter", v.attributesAfter},
            {"sensitive", v.sensitive}};
}

void fromJson(const QJsonObject& j, FileChange& v)
{
    v.path = j["path"].toString();
    for (const auto& [kind, name] : kKinds) {
        if (j["kind"].toString() == QLatin1String(name)) {
            v.kind = kind;
        }
    }
    v.added = j["added"].toInt();
    v.removed = j["removed"].toInt();
    v.attributesBefore = j["attributesBefore"].toString();
    v.attributesAfter = j["attributesAfter"].toString();
    v.sensitive = j["sensitive"].toBool(true);
}

QJsonObject toJson(const FileVersions& v)
{
    // Files can use any encoding, which JSON cannot represent.
    return {{"path", v.path},
            {"before", QString::fromLatin1(v.before.toBase64())},
            {"after", QString::fromLatin1(v.after.toBase64())}};
}

void fromJson(const QJsonObject& j, FileVersions& v)
{
    v.path = j["path"].toString();
    v.before = QByteArray::fromBase64(j["before"].toString().toLatin1());
    v.after = QByteArray::fromBase64(j["after"].toString().toLatin1());
}

QJsonObject toJson(const RevisionFilter& v)
{
    return {{"text", v.text},
            {"user", v.user},
            {"process", v.process},
            {"path", v.path},
            {"since", timeText(v.since)},
            {"until", timeText(v.until)},
            {"skip", v.skip},
            {"limit", v.limit}};
}

void fromJson(const QJsonObject& j, RevisionFilter& v)
{
    v.text = j["text"].toString();
    v.user = j["user"].toString();
    v.process = j["process"].toString();
    v.path = j["path"].toString();
    v.since = timeValue(j["since"]);
    v.until = timeValue(j["until"]);
    v.skip = j["skip"].toInt();
    v.limit = j["limit"].toInt(100);
}

QJsonObject toJson(const Directory& v)
{
    return {{"id", v.id}, {"name", v.name}, {"path", v.path}, {"gitDir", v.gitDir}};
}

void fromJson(const QJsonObject& j, Directory& v)
{
    v.id = j["id"].toString();
    v.name = j["name"].toString();
    v.path = j["path"].toString();
    v.gitDir = j["gitDir"].toString();
}

QJsonObject toJson(const DirectoryStatus& v)
{
    return {{"directory", toJson(v.directory)},
            {"watching", v.watching},
            {"watchedDirectories", v.watchedDirectories},
            {"trackedFiles", v.trackedFiles},
            {"revisions", v.revisions},
            {"lastChange", timeText(v.lastChange)},
            {"problem", v.problem}};
}

void fromJson(const QJsonObject& j, DirectoryStatus& v)
{
    v.directory = fromJson<Directory>(j["directory"]);
    v.watching = j["watching"].toBool();
    v.watchedDirectories = j["watchedDirectories"].toInt();
    v.trackedFiles = j["trackedFiles"].toInt();
    v.revisions = j["revisions"].toInt();
    v.lastChange = timeValue(j["lastChange"]);
    v.problem = j["problem"].toString();
}

QJsonObject toJson(const Settings& v)
{
    return {{"quietSeconds", v.quietSeconds},
            {"maximumFileMegabytes", v.maximumFileMegabytes},
            {"exclusions", QJsonArray::fromStringList(v.exclusions)}};
}

void fromJson(const QJsonObject& j, Settings& v)
{
    v.quietSeconds = j["quietSeconds"].toInt(v.quietSeconds);
    v.maximumFileMegabytes = j["maximumFileMegabytes"].toInt(v.maximumFileMegabytes);
    if (j["exclusions"].isArray()) {
        v.exclusions = strings(j["exclusions"]);
    }
}

QJsonObject toJson(const ServiceStatus& v)
{
    return {{"version", v.version},
            {"attribution", v.attribution},
            {"attributionDetail", v.attributionDetail},
            {"settings", toJson(v.settings)},
            {"directories", toJsonArray(v.directories)}};
}

void fromJson(const QJsonObject& j, ServiceStatus& v)
{
    v.version = j["version"].toString();
    v.attribution = j["attribution"].toBool();
    v.attributionDetail = j["attributionDetail"].toString();
    v.settings = fromJson<Settings>(j["settings"]);
    v.directories = listFromJson<DirectoryStatus>(j["directories"]);
}

QJsonObject toJson(const Statistics& v)
{
    return {{"total", v.total},
            {"days", counterJson(v.days)},
            {"users", counterJson(v.users)},
            {"processes", counterJson(v.processes)},
            {"files", counterJson(v.files)}};
}

void fromJson(const QJsonObject& j, Statistics& v)
{
    v.total = j["total"].toInt();
    v.days = counterValue(j["days"]);
    v.users = counterValue(j["users"]);
    v.processes = counterValue(j["processes"]);
    v.files = counterValue(j["files"]);
}

} // namespace etcmgr
