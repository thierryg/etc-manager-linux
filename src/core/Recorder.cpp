#include "core/Recorder.h"

#include "core/TreeScanner.h"

namespace etcmgr {

Result<QList<Revision>> Recorder::record(const RecordRequest& request,
                                         const Settings& settings) const
{
    const auto snapshot = TreeScanner::scan(m_repository.workTree(),
                                            qint64{settings.maximumFileMegabytes} * 1024 * 1024);
    if (!snapshot) {
        return std::unexpected(snapshot.error());
    }
    if (const auto status = m_repository.setExclusions(settings.exclusions, snapshot->oversized);
        !status) {
        return std::unexpected(status.error());
    }
    const auto head = m_repository.head();
    const auto excluded = m_repository.trackedButExcluded();
    const auto pending = m_repository.pendingChanges();
    const auto tracked = m_repository.trackedFiles();
    if (!head || !excluded || !pending || !tracked) {
        return std::unexpected(!head       ? head.error()
                               : !excluded ? excluded.error()
                               : !pending  ? pending.error()
                                           : tracked.error());
    }
    Manifest manifest;
    if (!head->isEmpty()) {
        auto previous = m_repository.manifest(*head);
        if (!previous) {
            return std::unexpected(previous.error());
        }
        manifest = std::move(*previous);
    }

    // Complete list of the files that this recording will contain.
    const QSet<QString> ignored(excluded->cbegin(), excluded->cend());
    QSet<QString> files(tracked->cbegin(), tracked->cend());
    files.subtract(ignored);
    QList<ChangedPath> changes;
    QSet<QString> changedPaths;
    for (const auto& change : *pending) {
        if (ignored.contains(change.path)) {
            continue;
        }
        changes.append(change);
        changedPaths.insert(change.path);
        if (change.kind == ChangeKind::Deleted) {
            files.remove(change.path);
        } else {
            files.insert(change.path);
        }
    }
    const Manifest current = snapshot->manifest.restrictedTo(files);
    for (const auto& path : manifest.differences(current)) {
        if (!changedPaths.contains(path)) {
            changes.append({path, ChangeKind::Permissions});
        }
    }

    Revision revision;
    revision.time = request.time;
    revision.source = request.source;
    revision.note = request.note;
    revision.target = request.target;
    QList<Revision> revisions;

    if (head->isEmpty()) {
        revision.source = RevisionSource::Baseline;
        revision.subject = QStringLiteral("Initial snapshot of %1").arg(m_repository.workTree());
        revision.actor = request.actor.value_or(Actor{});
        const auto created = commit(revision, changes, current);
        m_journal->clear(m_repository.workTree());
        return mapResult(created, [](const Revision& value) { return QList<Revision>{value}; });
    }

    if (!excluded->isEmpty()) {
        if (const auto status = m_repository.unstage(*excluded); !status) {
            return std::unexpected(status.error());
        }
        Revision stopped = revision;
        stopped.source = RevisionSource::Configuration;
        stopped.subject = excluded->size() == 1
                              ? QStringLiteral("Stop tracking %1").arg(excluded->first())
                              : QStringLiteral("Stop tracking %1 files").arg(excluded->size());
        manifest =
            manifest.restrictedTo(QSet<QString>(tracked->cbegin(), tracked->cend()) - ignored);
        const auto created = commit(stopped, {}, manifest);
        if (!created) {
            return std::unexpected(created.error());
        }
        revisions.append(*created);
    }

    // One group per author, in the order of the first change of each.
    struct Group
    {
        std::optional<Actor> actor;
        QList<ChangedPath> changes;
    };
    QList<Group> groups;
    QHash<QString, qsizetype> positions;
    for (const auto& change : changes) {
        const QString path = change.path == QLatin1String(Manifest::kRoot)
                                 ? m_repository.workTree()
                                 : m_repository.workTree() + QLatin1Char('/') + change.path;
        const auto actor = request.actor ? request.actor : m_journal->find(path);
        const QString key = actor ? actor->groupKey() : QString();
        if (!positions.contains(key)) {
            positions.insert(key, groups.size());
            groups.append({actor, {}});
        }
        groups[positions.value(key)].changes.append(change);
    }

    for (qsizetype i = 0; i < groups.size(); ++i) {
        const auto& group = groups.at(i);
        QStringList contents;
        QStringList paths;
        for (const auto& change : group.changes) {
            paths.append(change.path);
            if (change.kind != ChangeKind::Permissions) {
                contents.append(change.path);
            }
        }
        if (!contents.isEmpty()) {
            if (const auto status = m_repository.stage(contents); !status) {
                return std::unexpected(status.error());
            }
        }
        manifest.adopt(current, paths);
        if (i + 1 == groups.size()) {
            manifest = current;
        }
        Revision next = revision;
        next.actor = group.actor.value_or(Actor{});
        next.subject =
            request.subject.isEmpty() ? RevisionMessage::summarize(group.changes) : request.subject;
        const auto created = commit(next, group.changes, manifest);
        if (!created) {
            return std::unexpected(created.error());
        }
        revisions.append(*created);
    }
    m_journal->clear(m_repository.workTree());
    return revisions;
}

Result<Revision> Recorder::mark(const RecordRequest& request) const
{
    const auto head = m_repository.head();
    if (!head) {
        return std::unexpected(head.error());
    }
    const auto manifest = m_repository.manifest(*head);
    if (!manifest) {
        return std::unexpected(manifest.error());
    }
    Revision revision;
    revision.time = request.time;
    revision.source = request.source;
    revision.subject = request.subject;
    revision.note = request.note;
    revision.actor = request.actor.value_or(Actor{});
    return commit(revision, {}, *manifest);
}

Result<Revision> Recorder::commit(Revision revision, const QList<ChangedPath>& changes,
                                  const Manifest& manifest) const
{
    if (revision.source == RevisionSource::Baseline) {
        QStringList paths;
        for (const auto& change : changes) {
            paths.append(change.path);
        }
        if (const auto status = m_repository.stage(paths); !status) {
            return std::unexpected(status.error());
        }
    }
    if (const auto status =
            m_repository.stageVirtualFile(QLatin1String(Manifest::kFileName), manifest.serialize());
        !status) {
        return std::unexpected(status.error());
    }
    revision.fileCount = static_cast<int>(changes.size());
    const auto parent = m_repository.head();
    if (!parent) {
        return std::unexpected(parent.error());
    }
    if (!parent->isEmpty()) {
        revision.parents = {*parent};
    }
    const auto id = m_repository.commit(RevisionMessage::compose(revision, changes),
                                        revision.actor.displayUser(), revision.time);
    if (!id) {
        return std::unexpected(id.error());
    }
    revision.id = *id;
    return revision;
}

} // namespace etcmgr
