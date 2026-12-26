/// @file GitRepository.h
/// Access to one history through the git program.
#pragma once

#include "core/Manifest.h"
#include "core/ProcessRunner.h"
#include "core/RevisionMessage.h"
#include "core/Types.h"

#include <QHash>

#include <memory>
#include <optional>

namespace etcmgr {

/// Object of a tree: a file or a symbolic link.
struct TreeEntry
{
    QString mode; ///< "100644", "100755" or "120000".
    QString blob; ///< Identifier of the content.

    [[nodiscard]] bool isLink() const { return mode == QLatin1String("120000"); }
    bool operator==(const TreeEntry&) const = default;
};

/// Repository pattern: the only class that knows the git command line.
///
/// Commits are written with plumbing commands. Hooks, filters, signatures and
/// the configuration of the users are never involved, because this code runs
/// as root on files that other users may control.
class GitRepository
{
public:
    /// Identifier of the empty tree, the "parent" of the first revision.
    static constexpr auto kEmptyTree = "4b825dc642cb6eb9a060e54bf8d69288fbee4904";
    /// Key of the local configuration that marks the repositories created here.
    static constexpr auto kMarker = "etcmanager.managed";

    GitRepository(std::shared_ptr<const IProcessRunner> runner, QString gitDir, QString workTree);

    [[nodiscard]] const QString& gitDir() const { return m_gitDir; }
    [[nodiscard]] const QString& workTree() const { return m_workTree; }

    /// True when the directory contains a repository created by Etc Manager.
    [[nodiscard]] bool isManaged() const;

    /// Creates the repository, readable only by its owner.
    [[nodiscard]] Status initialize() const;

    /// Replaces the ignored patterns. `oversized` contains literal paths.
    [[nodiscard]] Status setExclusions(const QStringList& patterns,
                                       const QStringList& oversized) const;

    // ---- Recording ----

    /// Identifier of the latest revision, or an empty string.
    [[nodiscard]] Result<QString> head() const;
    [[nodiscard]] Result<QStringList> trackedFiles() const;
    /// Files whose content differs from the index, including new files.
    [[nodiscard]] Result<QList<ChangedPath>> pendingChanges() const;
    /// Tracked files that match an exclusion.
    [[nodiscard]] Result<QStringList> trackedButExcluded() const;
    [[nodiscard]] Status stage(const QStringList& paths) const;
    [[nodiscard]] Status unstage(const QStringList& paths) const;
    /// Adds a file that exists only in the history.
    [[nodiscard]] Status stageVirtualFile(const QString& path, const QByteArray& content) const;
    /// Writes the index as a new revision and returns its identifier.
    [[nodiscard]] Result<QString> commit(const QByteArray& message, const QString& author,
                                         const QDateTime& time) const;
    [[nodiscard]] Status collectGarbage() const;

    // ---- Reading ----

    /// Converts user input (abbreviated identifier or tag) into an identifier.
    [[nodiscard]] Result<QString> resolve(const QString& name) const;
    [[nodiscard]] Result<QList<Revision>> log(const RevisionFilter& filter) const;
    [[nodiscard]] Result<Revision> revision(const QString& id) const;
    [[nodiscard]] Result<int> revisionCount() const;
    /// Number of revisions per file since a date, without the first snapshot.
    [[nodiscard]] Result<QHash<QString, int>> fileActivity(const QDateTime& since) const;
    /// Compares two revisions. The virtual files are left out.
    [[nodiscard]] Result<QList<FileChange>> changes(const QString& from, const QString& to) const;
    [[nodiscard]] Result<QByteArray> diff(const QString& from, const QString& to,
                                          const QStringList& paths = {},
                                          bool includeBinary = false) const;
    /// Patch of one revision with its author and message, as read by "git am".
    [[nodiscard]] Result<QByteArray> formatPatch(const QString& id) const;
    [[nodiscard]] Result<QByteArray> diffBlobs(const QString& before, const QString& after) const;
    /// Files of a revision, by path.
    [[nodiscard]] Result<QMap<QString, TreeEntry>> tree(const QString& id) const;
    [[nodiscard]] Result<Manifest> manifest(const QString& id) const;
    [[nodiscard]] Result<QByteArray> blob(const QString& id) const;
    [[nodiscard]] Result<QString> storeBlob(const QByteArray& content) const;

    /// Applies to `current` the difference between `base` and `other`. The value
    /// is empty when the same lines were changed on both sides.
    [[nodiscard]] Result<std::optional<QByteArray>>
    merge(const QString& current, const QString& base, const QString& other) const;

    // ---- Tags ----

    [[nodiscard]] Status addTag(const QString& name, const QString& id) const;
    [[nodiscard]] Status removeTag(const QString& name) const;

private:
    [[nodiscard]] ProcessRequest request(const QStringList& arguments,
                                         const QByteArray& input = {}) const;
    [[nodiscard]] Result<QByteArray> git(const QStringList& arguments,
                                         const QByteArray& input = {}) const;

    std::shared_ptr<const IProcessRunner> m_runner;
    QString m_gitDir;
    QString m_workTree;
};

} // namespace etcmgr
