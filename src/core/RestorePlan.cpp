#include "core/RestorePlan.h"

#include <QFileInfo>
#include <QSet>

namespace etcmgr {
namespace {

/// Trees and attributes of the revisions involved in an operation.
struct State
{
    QMap<QString, TreeEntry> tree;
    Manifest manifest;
};

Result<State> loadState(const GitRepository& repository, const QString& id)
{
    if (id == QLatin1String(GitRepository::kEmptyTree)) {
        return State{};
    }
    auto tree = repository.tree(id);
    if (!tree) {
        return std::unexpected(tree.error());
    }
    auto manifest = repository.manifest(id);
    if (!manifest) {
        return std::unexpected(manifest.error());
    }
    return State{std::move(*tree), std::move(*manifest)};
}

/// Attributes to give to a file that comes from `entry`. Unknown attributes are
/// replaced by private ones, never by public ones.
FileAttributes attributesFor(const QString& path, const TreeEntry& entry, const Manifest& preferred,
                             const Manifest& fallback)
{
    FileAttributes attributes{FileAttributes::Type::File,
                              entry.mode == QLatin1String("100755") ? mode_t{0700} : mode_t{0600},
                              0, 0};
    for (const auto* manifest : {&preferred, &fallback}) {
        const auto found = manifest->entries().constFind(path);
        if (found != manifest->entries().cend()) {
            attributes = *found;
            break;
        }
    }
    attributes.type = entry.isLink() ? FileAttributes::Type::Link : FileAttributes::Type::File;
    return attributes;
}

bool isSelected(const QString& path, const QStringList& selection)
{
    if (selection.isEmpty()) {
        return true;
    }
    for (const auto& item : selection) {
        if (path == item || path.startsWith(item + QLatin1Char('/'))) {
            return true;
        }
    }
    return false;
}

} // namespace

Result<RestorePlan> RestorePlan::revert(const GitRepository& repository, const QString& id,
                                        const QStringList& paths)
{
    const auto revision = repository.revision(id);
    const auto head = repository.head();
    if (!revision || !head) {
        return std::unexpected(revision ? head.error() : revision.error());
    }
    if (revision->parents.isEmpty()) {
        return fail(ErrorCode::InvalidArgument,
                    QStringLiteral("The initial snapshot cannot be reverted."));
    }
    const auto before = loadState(repository, revision->parent());
    const auto after = loadState(repository, revision->id);
    const auto current = loadState(repository, *head);
    const auto changes = repository.changes(revision->parent(), revision->id);
    if (!before || !after || !current || !changes) {
        return std::unexpected(!before    ? before.error()
                               : !after   ? after.error()
                               : !current ? current.error()
                                          : changes.error());
    }

    RestorePlan plan;
    plan.m_current = current->manifest;
    plan.m_target = before->manifest;
    QStringList conflicts;
    for (const auto& change : *changes) {
        const QString& path = change.path;
        if (!isSelected(path, paths)) {
            continue;
        }
        const auto oldEntry = before->tree.value(path);
        const auto newEntry = after->tree.value(path);
        const auto nowEntry = current->tree.value(path);
        const auto oldAttributes = before->manifest.entries().value(path);
        const auto newAttributes = after->manifest.entries().value(path);
        const bool exists = current->manifest.entries().contains(path);
        const auto nowAttributes = current->manifest.entries().value(path);

        if (change.kind == ChangeKind::Permissions) {
            if (exists && nowAttributes == newAttributes) {
                plan.m_steps.append({path, RestoreStep::Action::Attributes, oldAttributes,
                                     nowEntry.blob, nowEntry.blob});
            } else if (!exists || nowAttributes != oldAttributes) {
                conflicts.append(path);
            }
            continue;
        }
        if (nowEntry.blob == oldEntry.blob && nowEntry.isLink() == oldEntry.isLink()) {
            continue; // Already undone.
        }
        RestoreStep step{path};
        step.blobBefore = nowEntry.blob;
        if (nowEntry.blob == newEntry.blob) {
            step.blobAfter = oldEntry.blob;
        } else if (!oldEntry.blob.isEmpty() && !newEntry.blob.isEmpty() &&
                   !nowEntry.blob.isEmpty() && !oldEntry.isLink() && !newEntry.isLink() &&
                   !nowEntry.isLink()) {
            const auto merged = repository.merge(nowEntry.blob, newEntry.blob, oldEntry.blob);
            if (!merged) {
                return std::unexpected(merged.error());
            }
            if (!*merged) {
                conflicts.append(path);
                continue;
            }
            step.merged = true;
            step.mergedContent = **merged;
        } else {
            conflicts.append(path);
            continue;
        }
        if (oldEntry.blob.isEmpty()) {
            step.action = RestoreStep::Action::Delete;
        } else {
            // A later change of the permissions is kept.
            const bool untouched = !exists || nowAttributes == newAttributes;
            step.attributes =
                attributesFor(path, oldEntry, untouched ? before->manifest : current->manifest,
                              current->manifest);
        }
        plan.m_steps.append(step);
    }
    if (!conflicts.isEmpty()) {
        return fail(ErrorCode::Conflict,
                    QStringLiteral("These files were modified again since this revision. Restore "
                                   "an earlier version of each file instead."),
                    conflicts.join(QLatin1Char('\n')));
    }
    if (plan.m_steps.isEmpty()) {
        return fail(ErrorCode::Conflict, QStringLiteral("This change is already undone."));
    }
    return plan;
}

Result<RestorePlan> RestorePlan::restore(const GitRepository& repository, const QString& id,
                                         const QStringList& paths)
{
    const auto head = repository.head();
    if (!head) {
        return std::unexpected(head.error());
    }
    const auto resolved = repository.resolve(id);
    if (!resolved) {
        return std::unexpected(resolved.error());
    }
    const auto target = loadState(repository, *resolved);
    const auto current = loadState(repository, *head);
    if (!target || !current) {
        return std::unexpected(target ? current.error() : target.error());
    }

    RestorePlan plan;
    plan.m_current = current->manifest;
    plan.m_target = target->manifest;
    for (auto it = current->tree.cbegin(); it != current->tree.cend(); ++it) {
        if (!target->tree.contains(it.key()) && isSelected(it.key(), paths)) {
            plan.m_steps.append({it.key(), RestoreStep::Action::Delete, {}, it->blob, QString()});
        }
    }
    QSet<QString> written;
    for (auto it = target->tree.cbegin(); it != target->tree.cend(); ++it) {
        const auto now = current->tree.value(it.key());
        if (!isSelected(it.key(), paths) ||
            (now.blob == it->blob && now.isLink() == it->isLink())) {
            continue;
        }
        const QFileInfo onDisk(repository.workTree() + QLatin1Char('/') + it.key());
        if (now.blob.isEmpty() && paths.isEmpty() && (onDisk.exists() || onDisk.isSymLink())) {
            continue; // Excluded from the monitoring since then: its current version is unknown.
        }
        written.insert(it.key());
        plan.m_steps.append({it.key(), RestoreStep::Action::Write,
                             attributesFor(it.key(), *it, target->manifest, current->manifest),
                             now.blob, it->blob});
    }
    for (const auto& path : current->manifest.differences(target->manifest)) {
        if (isSelected(path, paths) && !written.contains(path)) {
            const QString blob = current->tree.value(path).blob;
            plan.m_steps.append({path, RestoreStep::Action::Attributes,
                                 target->manifest.entries().value(path), blob, blob});
        }
    }
    if (plan.m_steps.isEmpty()) {
        return fail(ErrorCode::Conflict,
                    QStringLiteral("The files are already identical to this revision."));
    }
    return plan;
}

QList<FileChange> RestorePlan::changes() const
{
    QList<FileChange> result;
    for (const auto& step : m_steps) {
        FileChange change;
        change.path = step.path;
        change.kind = step.action == RestoreStep::Action::Delete       ? ChangeKind::Deleted
                      : step.action == RestoreStep::Action::Attributes ? ChangeKind::Permissions
                      : step.blobBefore.isEmpty()                      ? ChangeKind::Added
                                                                       : ChangeKind::Modified;
        const auto now = m_current.entries().constFind(step.path);
        if (now != m_current.entries().cend()) {
            change.attributesBefore = now->describe();
        }
        if (step.action != RestoreStep::Action::Delete) {
            change.attributesAfter = step.attributes.describe();
        }
        const bool nowPublic = step.blobBefore.isEmpty() || m_current.isPublic(step.path);
        const bool targetPublic =
            step.action == RestoreStep::Action::Delete || m_target.isPublic(step.path);
        change.sensitive = !nowPublic || !targetPublic;
        result.append(change);
    }
    return result;
}

Result<QByteArray> RestorePlan::preview(const GitRepository& repository) const
{
    QByteArray text;
    std::optional<QString> empty;
    for (const auto& step : m_steps) {
        const QByteArray path = step.path.toUtf8();
        if (step.action == RestoreStep::Action::Attributes) {
            text += "diff --git a/" + path + " b/" + path + '\n';
            text += "old mode " + m_current.entries().value(step.path).describe().toUtf8() + '\n';
            text += "new mode " + step.attributes.describe().toUtf8() + '\n';
            continue;
        }
        QString before = step.blobBefore;
        QString after = step.blobAfter;
        if ((before.isEmpty() || (after.isEmpty() && !step.merged)) && !empty) {
            const auto id = repository.storeBlob({});
            if (!id) {
                return std::unexpected(id.error());
            }
            empty = *id;
        }
        if (step.merged) {
            const auto id = repository.storeBlob(step.mergedContent);
            if (!id) {
                return std::unexpected(id.error());
            }
            after = *id;
        }
        const auto diff = repository.diffBlobs(before.isEmpty() ? *empty : before,
                                               after.isEmpty() ? *empty : after);
        if (!diff) {
            return diff;
        }
        // Git shows blob identifiers in the header: the path is more useful.
        text += "diff --git a/" + path + " b/" + path + '\n';
        const auto hunks = diff->indexOf("\n@@ ");
        if (hunks >= 0) {
            text += "--- " + (step.blobBefore.isEmpty() ? QByteArray("/dev/null") : "a/" + path);
            text += "\n+++ " + (step.action == RestoreStep::Action::Delete ? QByteArray("/dev/null")
                                                                           : "b/" + path);
            text += diff->mid(hunks);
        } else if (!diff->isEmpty()) {
            text += "Binary files a/" + path + " and b/" + path + " differ\n";
        }
    }
    return text;
}

Status RestorePlan::execute(const GitRepository& repository) const
{
    const auto tree = SafeTree::open(repository.workTree());
    if (!tree) {
        return std::unexpected(tree.error());
    }
    // Memento: the state of each file just before its modification.
    QList<QPair<QString, std::optional<FileState>>> saved;
    auto status = executeSteps(repository, *tree, saved);
    if (!status) {
        QStringList failures;
        for (auto it = saved.crbegin(); it != saved.crend(); ++it) {
            // The step that failed usually left its file intact.
            const auto now = tree->read(it->first);
            if (now && *now == it->second) {
                continue;
            }
            Status undone;
            if (!it->second) {
                undone = tree->remove(it->first);
            } else if (undone = tree->createParents(it->first, m_current); undone) {
                undone = tree->write(it->first, *it->second);
            }
            if (!undone) {
                failures.append(it->first);
            }
        }
        auto error = status.error();
        error.details += failures.isEmpty()
                             ? QStringLiteral("\nNo file was modified.")
                             : QStringLiteral("\nThese files could not be put back: %1")
                                   .arg(failures.join(QStringLiteral(", ")));
        error.details = error.details.trimmed();
        return std::unexpected(error);
    }
    return {};
}

Status RestorePlan::executeSteps(const GitRepository& repository, const SafeTree& tree,
                                 QList<QPair<QString, std::optional<FileState>>>& saved) const
{
    for (const auto& step : m_steps) {
        if (step.attributes.type == FileAttributes::Type::Directory &&
            step.action == RestoreStep::Action::Attributes) {
            if (const auto status = tree.setAttributes(step.path, step.attributes); !status) {
                return status;
            }
            continue;
        }
        auto previous = tree.read(step.path);
        if (!previous) {
            return std::unexpected(previous.error());
        }
        saved.append({step.path, std::move(*previous)});
        Status status;
        switch (step.action) {
        case RestoreStep::Action::Delete: {
            status = tree.remove(step.path);
            QStringList parents = Manifest::parents(step.path);
            parents.removeLast();
            for (const auto& parent : parents) {
                if (!m_target.entries().contains(parent)) {
                    tree.removeEmptyDirectory(parent);
                }
            }
            break;
        }
        case RestoreStep::Action::Attributes:
            status = tree.setAttributes(step.path, step.attributes);
            break;
        case RestoreStep::Action::Write: {
            FileState state{step.mergedContent, step.attributes};
            if (!step.merged) {
                auto content = repository.blob(step.blobAfter);
                if (!content) {
                    return std::unexpected(content.error());
                }
                state.content = std::move(*content);
            }
            status = tree.createParents(step.path, m_target);
            if (status) {
                status = tree.write(step.path, state);
            }
            break;
        }
        }
        if (!status) {
            return status;
        }
    }
    return {};
}

} // namespace etcmgr
