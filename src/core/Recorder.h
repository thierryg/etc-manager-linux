/// @file Recorder.h
/// Turns the current state of a directory into revisions.
#pragma once

#include "core/Attribution.h"
#include "core/GitRepository.h"

namespace etcmgr {

/// Circumstances of a recording.
struct RecordRequest
{
    RevisionSource source{RevisionSource::Monitor};
    std::optional<Actor> actor{}; ///< Known author. Otherwise the journal is used.
    QString subject{};            ///< Replaces the generated summary.
    QString note{};
    QString target{};
    QDateTime time{QDateTime::currentDateTime()};
};

class Recorder
{
public:
    Recorder(const GitRepository& repository, std::shared_ptr<AttributionJournal> journal)
        : m_repository(repository), m_journal(std::move(journal))
    {
    }

    /// Records every pending change, with one revision per author. The list is
    /// empty when nothing changed. The first call records the initial snapshot.
    [[nodiscard]] Result<QList<Revision>> record(const RecordRequest& request,
                                                 const Settings& settings) const;

    /// Adds a revision without any change, to mark a moment with a note.
    [[nodiscard]] Result<Revision> mark(const RecordRequest& request) const;

private:
    [[nodiscard]] Result<Revision> commit(Revision revision, const QList<ChangedPath>& changes,
                                          const Manifest& manifest) const;

    const GitRepository& m_repository;
    std::shared_ptr<AttributionJournal> m_journal;
};

} // namespace etcmgr
