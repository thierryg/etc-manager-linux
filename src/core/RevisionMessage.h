/// @file RevisionMessage.h
/// Text stored in each Git commit: a readable summary followed by trailers.
#pragma once

#include "core/Types.h"

namespace etcmgr {

/// Path and kind of a change, used to write the summary.
struct ChangedPath
{
    QString path;
    ChangeKind kind{ChangeKind::Modified};

    bool operator==(const ChangedPath&) const = default;
};

/// Builds and reads the messages. The trailers ("Etc-Manager-User: alice")
/// also make the history usable with plain Git commands.
class RevisionMessage
{
public:
    /// One-line summary, for example "Modify ssh/sshd_config".
    [[nodiscard]] static QString summarize(const QList<ChangedPath>& changes);

    /// Full message. `revision` provides the subject, the source and the actor.
    [[nodiscard]] static QByteArray compose(const Revision& revision,
                                            const QList<ChangedPath>& changes);

    /// Fills the source, the actor, the note and the subject of `revision`.
    static void parse(const QString& message, Revision& revision);
};

} // namespace etcmgr
