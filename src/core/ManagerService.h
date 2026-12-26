/// @file ManagerService.h
/// Facade of the service: every operation offered to the clients.
#pragma once

#include "core/Attribution.h"
#include "core/ConfigStore.h"
#include "core/DirectoryMonitor.h"
#include "core/GitRepository.h"
#include "core/Recorder.h"
#include "core/RestorePlan.h"

#include <QObject>

#include <memory>
#include <vector>

namespace etcmgr {

/// Owns the monitored directories, and the only object that modifies them.
/// All calls take place in one thread, so operations never overlap.
class ManagerService final : public QObject
{
    Q_OBJECT

public:
    ManagerService(ServiceLayout layout, std::shared_ptr<const IProcessRunner> runner,
                   std::unique_ptr<IAttributionSource> source,
                   std::shared_ptr<AttributionJournal> journal, QObject* parent = nullptr);
    ~ManagerService() override;

    /// Loads or creates the configuration, creates the missing histories and
    /// records what changed while the service was stopped.
    [[nodiscard]] Status initialize();

    /// Starts the monitoring. Requires initialize().
    void startMonitoring();

    // ---- Reading ----

    [[nodiscard]] ServiceStatus status() const;
    [[nodiscard]] Result<QList<Revision>> log(const QString& directory,
                                              const RevisionFilter& filter) const;
    [[nodiscard]] Result<Revision> revision(const QString& directory, const QString& id) const;
    /// Files changed between two revisions. An empty `from` is the state
    /// before the first revision.
    [[nodiscard]] Result<QList<FileChange>> changes(const QString& directory, const QString& from,
                                                    const QString& to) const;
    [[nodiscard]] Result<QByteArray> diff(const QString& directory, const QString& from,
                                          const QString& to, const QString& path) const;
    /// Both versions of the changed files, for an external comparison tool.
    /// Without paths, every changed file is returned.
    [[nodiscard]] Result<QList<FileVersions>> versions(const QString& directory,
                                                       const QString& from, const QString& to,
                                                       const QStringList& paths) const;
    /// Patch of one revision when `from` is its parent, or of a range.
    [[nodiscard]] Result<QByteArray> patch(const QString& directory, const QString& from,
                                           const QString& to, const QStringList& paths) const;
    [[nodiscard]] Result<Statistics> statistics(const QString& directory, int days) const;
    /// True when the names of the files of a directory are not public.
    [[nodiscard]] bool isPrivate(const QString& directory) const;

    // ---- Modification ----

    [[nodiscard]] Result<QList<Revision>> snapshot(const QString& directory, const QString& note,
                                                   const Actor& actor);
    [[nodiscard]] Result<RestorePlan> prepare(const QString& directory, const QString& id,
                                              const QStringList& paths, bool revert);
    [[nodiscard]] Result<QByteArray> preview(const QString& directory,
                                             const RestorePlan& plan) const;
    [[nodiscard]] Result<Revision> execute(const QString& directory, const QString& id,
                                           const QStringList& paths, bool revert,
                                           const Actor& actor);
    [[nodiscard]] Status addTag(const QString& directory, const QString& id, const QString& name);
    [[nodiscard]] Status removeTag(const QString& directory, const QString& name);

    // ---- Configuration ----

    [[nodiscard]] Result<Directory> addDirectory(const QString& path, const QString& name,
                                                 const Actor& actor);
    [[nodiscard]] Status removeDirectory(const QString& id, bool deleteHistory, const Actor& actor);
    [[nodiscard]] Status configure(const Settings& settings, const Actor& actor);

signals:
    void revisionRecorded(const QString& directory, const etcmgr::Revision& revision);
    void stateChanged();

private:
    struct Runtime;

    [[nodiscard]] Result<Runtime*> find(const QString& id) const;
    [[nodiscard]] Status open(const Directory& directory);
    void watch(Runtime& runtime);
    Result<QList<Revision>> record(Runtime& runtime, const RecordRequest& request);
    [[nodiscard]] Status saveConfig(const Actor& actor);
    [[nodiscard]] QString gitDirectoryFor(const QString& path, const QString& id) const;
    void restoreSecurityLabels(const Runtime& runtime, const RestorePlan& plan) const;

    ServiceLayout m_layout;
    std::shared_ptr<const IProcessRunner> m_runner;
    std::shared_ptr<AttributionJournal> m_journal;
    std::unique_ptr<IAttributionSource> m_source;
    ConfigStore m_store;
    ServiceConfig m_config;
    std::vector<std::unique_ptr<Runtime>> m_runtimes;
    Status m_attribution;
    bool m_monitoring{false};
};

} // namespace etcmgr
