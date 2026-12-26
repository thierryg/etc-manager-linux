/// @file Attribution.h
/// Association of the changes with the processes that made them.
#pragma once

#include "core/ProcessInspector.h"
#include "core/Types.h"

#include <QHash>
#include <QMutex>

#include <memory>
#include <optional>
#include <thread>

namespace etcmgr {

/// Remembers which process touched each path last. Thread-safe.
class AttributionJournal
{
public:
    void record(const QString& absolutePath, const Actor& actor);

    /// Returns the author of a change. A file without its own entry inherits
    /// the one of the closest directory, for example after "cp -r" or "mv".
    [[nodiscard]] std::optional<Actor> find(const QString& absolutePath) const;

    /// Forgets the entries located in a directory.
    void clear(const QString& directory);

    [[nodiscard]] qsizetype size() const;

private:
    /// Protects the memory if a directory changes without ever being quiet.
    static constexpr qsizetype kMaximumEntries = 100000;

    mutable QMutex m_mutex;
    QHash<QString, Actor> m_actors;
};

/// Strategy that feeds the journal. inotify reports what changed but not who
/// changed it, so another kernel interface is necessary.
class IAttributionSource
{
public:
    virtual ~IAttributionSource() = default;

    [[nodiscard]] virtual Status start() = 0;
    virtual void stop() = 0;

    /// Observes these directories in addition to the current ones. Known
    /// directories are refreshed, because they may have been renamed.
    virtual void watch(const QStringList& directories) = 0;
};

/// Used when the kernel cannot identify the processes.
class NullAttributionSource final : public IAttributionSource
{
public:
    Status start() override
    {
        return fail(ErrorCode::Unavailable, QStringLiteral("Processes are not identified."));
    }
    void stop() override {}
    void watch(const QStringList&) override {}
};

/// Implementation based on fanotify, which reports process identifiers. It
/// needs CAP_SYS_ADMIN and Linux 5.9 or later.
///
/// A dedicated thread reads the events at once, because a process can exit
/// right after its last write.
class FanotifyAttributionSource final : public IAttributionSource
{
public:
    explicit FanotifyAttributionSource(std::shared_ptr<AttributionJournal> journal,
                                       ProcessInspector inspector = ProcessInspector());
    ~FanotifyAttributionSource() override;

    Status start() override;
    void stop() override;
    void watch(const QStringList& directories) override;

private:
    /// Describes a directory in the events: file system and file handle.
    [[nodiscard]] static QByteArray directoryKey(const QByteArray& path);

    void readEvents();
    void handle(const char* data, std::size_t size);
    [[nodiscard]] std::optional<Actor> identify(qint64 pid);

    std::shared_ptr<AttributionJournal> m_journal;
    ProcessInspector m_inspector;
    int m_descriptor{-1};
    int m_wakeUp{-1};
    std::jthread m_thread;
    QMutex m_mutex; ///< Protects m_directories.
    QHash<QByteArray, QString> m_directories;

    struct RecentActor
    {
        Actor actor;
        qint64 time;
    };
    QHash<qint64, RecentActor> m_recent; ///< Only used by the thread.
};

} // namespace etcmgr
