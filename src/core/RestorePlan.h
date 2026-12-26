/// @file RestorePlan.h
/// Preparation and execution of a return to an earlier state.
#pragma once

#include "core/GitRepository.h"
#include "core/SafeTree.h"

namespace etcmgr {

/// Command pattern: one modification of the disk, prepared but not executed.
struct RestoreStep
{
    enum class Action { Write, Delete, Attributes };

    QString path;
    Action action{Action::Write};
    FileAttributes attributes{}; ///< Final attributes. Unused by Delete.
    QString blobBefore{};        ///< Current content, empty when there is none.
    QString blobAfter{};         ///< Final content, empty when there is none.
    QByteArray mergedContent{};  ///< Used instead of blobAfter after a merge.
    bool merged{false};
};

/// List of steps, previewed by the user before the execution.
class RestorePlan
{
public:
    /// Undoes one revision and keeps the later changes. Fails with Conflict
    /// when the same lines were modified since, without changing anything.
    [[nodiscard]] static Result<RestorePlan> revert(const GitRepository& repository,
                                                    const QString& id, const QStringList& paths);

    /// Puts files back to their state in a revision. Without paths, the whole
    /// directory is restored.
    [[nodiscard]] static Result<RestorePlan> restore(const GitRepository& repository,
                                                     const QString& id, const QStringList& paths);

    [[nodiscard]] const QList<RestoreStep>& steps() const { return m_steps; }

    /// Differences that the execution would produce.
    [[nodiscard]] Result<QByteArray> preview(const GitRepository& repository) const;
    [[nodiscard]] QList<FileChange> changes() const;

    /// Executes every step. After a failure, the steps already done are undone.
    [[nodiscard]] Status execute(const GitRepository& repository) const;

private:
    [[nodiscard]] Status executeSteps(const GitRepository& repository, const SafeTree& tree,
                                      QList<QPair<QString, std::optional<FileState>>>& saved) const;

    QList<RestoreStep> m_steps;
    Manifest m_current; ///< Attributes before the execution.
    Manifest m_target;  ///< Attributes of the directories to create.
};

} // namespace etcmgr
