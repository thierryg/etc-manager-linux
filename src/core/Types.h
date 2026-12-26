/// @file Types.h
/// Data exchanged between the service, the bus and the user interfaces.
#pragma once

#include "core/Result.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QMetaType>
#include <QStringList>

namespace etcmgr {

/// Process and accounts behind a change. A default object means "unknown".
struct Actor
{
    qint64 pid{0};
    QString process{};     ///< Short name of the process, for example "vim".
    QString executable{};  ///< Path of its program.
    QString commandLine{}; ///< Arguments, with passwords masked.
    qint64 uid{-1};        ///< Effective account.
    QString user{};
    qint64 loginUid{-1}; ///< Account that opened the session, kept across sudo.
    QString loginUser{};
    QStringList ancestry{}; ///< Names of the parent processes, closest first.

    [[nodiscard]] bool isKnown() const { return pid > 0; }

    /// Person to show first: the session owner rather than root behind sudo.
    [[nodiscard]] QString displayUser() const { return loginUser.isEmpty() ? user : loginUser; }

    /// Changes made at the same time with the same key share one revision.
    [[nodiscard]] QString groupKey() const
    {
        return QStringLiteral("%1\n%2\n%3").arg(displayUser(), process, executable);
    }

    bool operator==(const Actor&) const = default;
};

/// Reason why a revision exists.
enum class RevisionSource {
    Monitor,       ///< Detected while the service was running.
    Baseline,      ///< First snapshot of a directory.
    Offline,       ///< Found at startup: the change happened while the service was stopped.
    Revert,        ///< A revision was undone from Etc Manager.
    Restore,       ///< Files were put back to an earlier state from Etc Manager.
    Manual,        ///< Snapshot requested by the user.
    Configuration, ///< The exclusions changed, so some files are no longer tracked.
    External,      ///< Created by another program, directly with Git.
};

[[nodiscard]] QString sourceName(RevisionSource source);
[[nodiscard]] RevisionSource sourceFromName(const QString& name);

/// One entry of the timeline.
struct Revision
{
    QString id;
    QStringList parents{};
    QString subject{};
    QString note{}; ///< Text typed by the user for a manual snapshot.
    QDateTime time{};
    RevisionSource source{RevisionSource::External};
    Actor actor{};
    int fileCount{0};
    QStringList tags{};
    QString target{}; ///< Revision that was undone or restored.

    /// First parent, or an empty string for the first revision.
    [[nodiscard]] QString parent() const { return parents.value(0); }
};

enum class ChangeKind { Added, Modified, Deleted, Permissions };

[[nodiscard]] QString changeKindName(ChangeKind kind);

/// One file of a revision or of a comparison.
struct FileChange
{
    QString path; ///< Relative to the monitored directory.
    ChangeKind kind{ChangeKind::Modified};
    int added{0};               ///< Number of lines, or -1 for a binary file.
    int removed{0};             ///< Number of lines, or -1 for a binary file.
    QString attributesBefore{}; ///< Mode and owner, for example "0644 root:root".
    QString attributesAfter{};
    bool sensitive{false}; ///< Not readable by every user of the computer.
};

/// Content of a file on both sides of a comparison, for an external tool.
struct FileVersions
{
    QString path;
    QByteArray before{}; ///< Empty when the file did not exist.
    QByteArray after{};  ///< Empty when the file does not exist anymore.
};

/// Criteria of the timeline. Empty fields are ignored.
struct RevisionFilter
{
    QString text{}; ///< Searched in the paths, the command, the user and the notes.
    QString user{};
    QString process{};
    QString path{}; ///< History of one file or directory.
    QDateTime since{};
    QDateTime until{};
    int skip{0};
    int limit{100};
};

/// Directory under monitoring.
struct Directory
{
    QString id;
    QString name{};
    QString path{};   ///< Canonical absolute path.
    QString gitDir{}; ///< Location of its history.

    bool operator==(const Directory&) const = default;
};

/// Live state of a directory.
struct DirectoryStatus
{
    Directory directory;
    bool watching{false};
    int watchedDirectories{0};
    int trackedFiles{0};
    int revisions{0};
    QDateTime lastChange{};
    QString problem{}; ///< Reason why the monitoring is degraded.
};

/// Options of the service.
struct Settings
{
    int quietSeconds{2}; ///< Silence expected after a change before it is recorded.
    int maximumFileMegabytes{10};
    QStringList exclusions{defaultExclusions()}; ///< Patterns with the .gitignore syntax.

    [[nodiscard]] static QStringList defaultExclusions();
    [[nodiscard]] Status validate() const;
    bool operator==(const Settings&) const = default;
};

/// State of the whole service.
struct ServiceStatus
{
    QString version;
    bool attribution{false};     ///< True when processes can be identified.
    QString attributionDetail{}; ///< Explanation when they cannot.
    Settings settings{};
    QList<DirectoryStatus> directories{};
};

/// Aggregated activity over a period.
struct Statistics
{
    using Counter = QList<QPair<QString, int>>; ///< Sorted by decreasing count.

    int total{0};
    Counter days{}; ///< ISO dates in chronological order, including empty days.
    Counter users{};
    Counter processes{};
    Counter files{};
};

QJsonObject toJson(const Actor& value);
QJsonObject toJson(const Revision& value);
QJsonObject toJson(const FileChange& value);
QJsonObject toJson(const FileVersions& value);
QJsonObject toJson(const RevisionFilter& value);
QJsonObject toJson(const Directory& value);
QJsonObject toJson(const DirectoryStatus& value);
QJsonObject toJson(const Settings& value);
QJsonObject toJson(const ServiceStatus& value);
QJsonObject toJson(const Statistics& value);

void fromJson(const QJsonObject& json, Actor& value);
void fromJson(const QJsonObject& json, Revision& value);
void fromJson(const QJsonObject& json, FileChange& value);
void fromJson(const QJsonObject& json, FileVersions& value);
void fromJson(const QJsonObject& json, RevisionFilter& value);
void fromJson(const QJsonObject& json, Directory& value);
void fromJson(const QJsonObject& json, DirectoryStatus& value);
void fromJson(const QJsonObject& json, Settings& value);
void fromJson(const QJsonObject& json, ServiceStatus& value);
void fromJson(const QJsonObject& json, Statistics& value);

/// Reads an object, for example `fromJson<Revision>(json)`.
template <typename T> [[nodiscard]] T fromJson(const QJsonValue& json)
{
    T value{};
    fromJson(json.toObject(), value);
    return value;
}

template <typename T> [[nodiscard]] QJsonArray toJsonArray(const QList<T>& values)
{
    QJsonArray array;
    for (const auto& value : values) {
        array.append(toJson(value));
    }
    return array;
}

template <typename T> [[nodiscard]] QList<T> listFromJson(const QJsonValue& json)
{
    QList<T> values;
    for (const auto& item : json.toArray()) {
        values.append(fromJson<T>(item));
    }
    return values;
}

} // namespace etcmgr

Q_DECLARE_METATYPE(etcmgr::Revision)
Q_DECLARE_METATYPE(etcmgr::FileChange)
