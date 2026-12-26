#include "core/ManagerService.h"

#include "core/PathPolicy.h"

#include <QDir>
#include <QFile>
#include <QHash>

#include <algorithm>

namespace etcmgr {
namespace {

constexpr int kMaximumLogLimit = 1000;
constexpr int kMaximumStatisticsRevisions = 5000;
constexpr int kMaximumDays = 366;
/// A D-Bus message is limited to 32 MB, and Base64 adds a third.
constexpr qsizetype kMaximumVersionsBytes = 20 * 1024 * 1024;

/// Sorts counters by decreasing count, then by name.
Statistics::Counter ranking(const QHash<QString, int>& counts, qsizetype limit)
{
    Statistics::Counter result;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
        result.append({it.key(), it.value()});
    }
    std::ranges::sort(result, [](const auto& a, const auto& b) {
        return a.second != b.second ? a.second > b.second : a.first < b.first;
    });
    return result.first(std::min(limit, result.size()));
}

} // namespace

/// Objects attached to one monitored directory.
struct ManagerService::Runtime
{
    Runtime(Directory description, std::shared_ptr<const IProcessRunner> runner,
            const std::shared_ptr<AttributionJournal>& journal, IAttributionSource& source)
        : directory(std::move(description)),
          repository(std::move(runner), directory.gitDir, directory.path),
          recorder(repository, journal), monitor(directory.path, source)
    {
    }

    Directory directory;
    GitRepository repository;
    Recorder recorder;
    DirectoryMonitor monitor;
    QString problem;
};

ManagerService::ManagerService(ServiceLayout layout, std::shared_ptr<const IProcessRunner> runner,
                               std::unique_ptr<IAttributionSource> source,
                               std::shared_ptr<AttributionJournal> journal, QObject* parent)
    : QObject(parent), m_layout(std::move(layout)), m_runner(std::move(runner)),
      m_journal(std::move(journal)), m_source(std::move(source)), m_store(m_layout.configFile)
{
}

ManagerService::~ManagerService() = default;

Status ManagerService::initialize()
{
    if (!QDir().mkpath(m_layout.repositoriesDirectory())) {
        return fail(ErrorCode::Io,
                    QStringLiteral("Cannot create %1.").arg(m_layout.repositoriesDirectory()));
    }
    for (const auto& path : {m_layout.stateDirectory, m_layout.repositoriesDirectory()}) {
        QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    }
    if (m_store.exists()) {
        auto config = m_store.load();
        if (!config) {
            return std::unexpected(config.error());
        }
        m_config = std::move(*config);
    } else {
        const QString id = PathPolicy::identifier(m_layout.primaryDirectory);
        m_config.directories = {{id, m_layout.primaryDirectory, m_layout.primaryDirectory,
                                 gitDirectoryFor(m_layout.primaryDirectory, id)}};
        if (const auto status = m_store.save(m_config); !status) {
            return status;
        }
    }
    for (const auto& directory : m_config.directories) {
        if (const auto status = open(directory); !status) {
            // The other directories stay useful, and the status shows the reason.
            qWarning("%s: %s", qPrintable(directory.path), qPrintable(status.error().fullText()));
        }
    }
    return {};
}

QString ManagerService::gitDirectoryFor(const QString& path, const QString& id) const
{
    if (path == m_layout.primaryDirectory) {
        // A repository made by someone else is never modified: it can have a
        // remote, and the passwords of the system must not be pushed to it.
        const QString local = path + QStringLiteral("/.git");
        if (!QFile::exists(local) || GitRepository(m_runner, local, path).isManaged()) {
            return local;
        }
    }
    return m_layout.repositoriesDirectory() + QLatin1Char('/') + id + QStringLiteral(".git");
}

Status ManagerService::open(const Directory& directory)
{
    m_runtimes.push_back(std::make_unique<Runtime>(directory, m_runner, m_journal, *m_source));
    auto& runtime = *m_runtimes.back();
    const auto keep = [&runtime](const Error& error) {
        runtime.problem = error.fullText();
        return std::unexpected(error);
    };
    if (!QDir(directory.path).exists()) {
        return keep(
            {ErrorCode::NotFound, QStringLiteral("%1 is not available.").arg(directory.path)});
    }
    if (!runtime.repository.isManaged()) {
        if (QFile::exists(directory.gitDir + QStringLiteral("/HEAD"))) {
            return keep({ErrorCode::Conflict,
                         QStringLiteral("%1 belongs to another program.").arg(directory.gitDir)});
        }
        if (const auto status = runtime.repository.initialize(); !status) {
            return keep(status.error());
        }
    }
    const auto recorded = record(runtime, {RevisionSource::Offline});
    return recorded ? Status{} : std::unexpected(recorded.error());
}

void ManagerService::startMonitoring()
{
    m_attribution = m_source->start();
    if (!m_attribution) {
        qWarning("%s", qPrintable(m_attribution.error().fullText()));
    }
    m_monitoring = true;
    for (const auto& runtime : m_runtimes) {
        watch(*runtime);
    }
    emit stateChanged();
}

void ManagerService::watch(Runtime& runtime)
{
    runtime.monitor.setQuietPeriod(std::chrono::seconds(m_config.settings.quietSeconds));
    connect(&runtime.monitor, &DirectoryMonitor::settled, this, [this, &runtime] {
        if (const auto result = record(runtime, {}); !result) {
            qWarning("%s: %s", qPrintable(runtime.directory.path),
                     qPrintable(result.error().fullText()));
        }
    });
    connect(&runtime.monitor, &DirectoryMonitor::stateChanged, this, &ManagerService::stateChanged);
    if (const auto status = runtime.monitor.start(); !status) {
        qWarning("%s", qPrintable(status.error().fullText()));
    }
}

Result<ManagerService::Runtime*> ManagerService::find(const QString& id) const
{
    for (const auto& runtime : m_runtimes) {
        // A path always starts with "/", an identifier never does.
        if (runtime->directory.id == id || runtime->directory.path == id) {
            return runtime.get();
        }
    }
    return fail(ErrorCode::NotFound,
                QStringLiteral("The directory \"%1\" is not monitored.").arg(id));
}

Result<QList<Revision>> ManagerService::record(Runtime& runtime, const RecordRequest& request)
{
    auto revisions = runtime.recorder.record(request, m_config.settings);
    const QString problem = revisions ? QString() : revisions.error().fullText();
    const bool changed = problem != runtime.problem;
    runtime.problem = problem;
    if (revisions) {
        for (const auto& revision : *revisions) {
            emit revisionRecorded(runtime.directory.id, revision);
        }
    }
    if (changed) {
        emit stateChanged();
    }
    return revisions;
}

ServiceStatus ManagerService::status() const
{
    ServiceStatus status;
    status.version = QStringLiteral(ETCMGR_VERSION);
    status.attribution = m_monitoring && m_attribution.has_value();
    status.attributionDetail = m_attribution ? QString() : m_attribution.error().fullText();
    status.settings = m_config.settings;
    for (const auto& runtime : m_runtimes) {
        DirectoryStatus entry;
        entry.directory = runtime->directory;
        entry.watching = runtime->monitor.isActive();
        entry.watchedDirectories = runtime->monitor.directoryCount();
        entry.problem = runtime->problem.isEmpty() ? runtime->monitor.problem() : runtime->problem;
        entry.trackedFiles =
            static_cast<int>(runtime->repository.trackedFiles().value_or(QStringList{}).size());
        entry.revisions = runtime->repository.revisionCount().value_or(0);
        RevisionFilter last;
        last.limit = 1;
        if (const auto log = runtime->repository.log(last); log && !log->isEmpty()) {
            entry.lastChange = log->first().time;
        }
        status.directories.append(entry);
    }
    return status;
}

Result<QList<Revision>> ManagerService::log(const QString& directory,
                                            const RevisionFilter& filter) const
{
    const auto runtime = find(directory);
    if (!runtime) {
        return std::unexpected(runtime.error());
    }
    RevisionFilter bounded = filter;
    bounded.limit = std::clamp(filter.limit, 1, kMaximumLogLimit);
    bounded.skip = std::max(0, filter.skip);
    return (*runtime)->repository.log(bounded);
}

Result<Revision> ManagerService::revision(const QString& directory, const QString& id) const
{
    const auto runtime = find(directory);
    return runtime ? (*runtime)->repository.revision(id) : std::unexpected(runtime.error());
}

Result<QList<FileChange>> ManagerService::changes(const QString& directory, const QString& from,
                                                  const QString& to) const
{
    const auto runtime = find(directory);
    if (!runtime) {
        return std::unexpected(runtime.error());
    }
    const auto& repository = (*runtime)->repository;
    const auto start = from.isEmpty() ? Result<QString>(QLatin1String(GitRepository::kEmptyTree))
                                      : repository.resolve(from);
    const auto end = repository.resolve(to);
    if (!start || !end) {
        return std::unexpected(start ? end.error() : start.error());
    }
    auto changes = repository.changes(*start, *end);
    const auto head = repository.head();
    if (!changes) {
        return changes;
    }
    if (!head) {
        return std::unexpected(head.error());
    }
    // A file that was protected afterwards is protected in its history too.
    const auto current = repository.manifest(*head);
    const bool hidden = !PathPolicy::isPublicDirectory((*runtime)->directory.path);
    for (auto& change : *changes) {
        change.sensitive =
            change.sensitive || hidden || !current ||
            (current->entries().contains(change.path) && !current->isPublic(change.path));
    }
    return changes;
}

Result<QByteArray> ManagerService::diff(const QString& directory, const QString& from,
                                        const QString& to, const QString& path) const
{
    const auto runtime = find(directory);
    if (!runtime) {
        return std::unexpected(runtime.error());
    }
    const auto& repository = (*runtime)->repository;
    const auto start = from.isEmpty() ? Result<QString>(QLatin1String(GitRepository::kEmptyTree))
                                      : repository.resolve(from);
    const auto end = repository.resolve(to);
    if (!start || !end) {
        return std::unexpected(start ? end.error() : start.error());
    }
    return repository.diff(*start, *end, {path});
}

Result<QList<FileVersions>> ManagerService::versions(const QString& directory, const QString& from,
                                                     const QString& to,
                                                     const QStringList& paths) const
{
    const auto changed = changes(directory, from, to);
    if (!changed) {
        return std::unexpected(changed.error());
    }
    const auto& repository = (*find(directory))->repository;
    // The names were validated by changes().
    const auto before = from.isEmpty() ? Result<QMap<QString, TreeEntry>>()
                                       : repository.tree(*repository.resolve(from));
    const auto after = repository.tree(*repository.resolve(to));
    if (!before || !after) {
        return std::unexpected(before ? after.error() : before.error());
    }
    QList<FileVersions> result;
    qsizetype total = 0;
    for (const auto& change : *changed) {
        if (change.kind == ChangeKind::Permissions ||
            (!paths.isEmpty() && !paths.contains(change.path))) {
            continue;
        }
        FileVersions entry{change.path};
        for (const auto& [tree, content] :
             {std::pair(&*before, &entry.before), std::pair(&*after, &entry.after)}) {
            const QString id = tree->value(change.path).blob;
            if (id.isEmpty()) {
                continue;
            }
            const auto blob = repository.blob(id);
            if (!blob) {
                return std::unexpected(blob.error());
            }
            *content = *blob;
            total += blob->size();
        }
        if (total > kMaximumVersionsBytes) {
            return fail(ErrorCode::InvalidArgument,
                        QStringLiteral("These files are too large for an external comparison. "
                                       "Select a single file, or save a patch."));
        }
        result.append(entry);
    }
    if (result.isEmpty()) {
        return fail(ErrorCode::NotFound,
                    QStringLiteral("There is no content to compare: only permissions changed."));
    }
    return result;
}

Result<QByteArray> ManagerService::patch(const QString& directory, const QString& from,
                                         const QString& to, const QStringList& paths) const
{
    const auto runtime = find(directory);
    if (!runtime) {
        return std::unexpected(runtime.error());
    }
    const auto& repository = (*runtime)->repository;
    const auto end = repository.revision(to);
    if (!end) {
        return std::unexpected(end.error());
    }
    const auto start = from.isEmpty() ? Result<QString>(QLatin1String(GitRepository::kEmptyTree))
                                      : repository.resolve(from);
    if (!start) {
        return std::unexpected(start.error());
    }
    const bool single = from.isEmpty() ? end->parents.isEmpty() : *start == end->parent();
    return single && paths.isEmpty() ? repository.formatPatch(end->id)
                                     : repository.diff(*start, end->id, paths, true);
}

Result<Statistics> ManagerService::statistics(const QString& directory, int days) const
{
    const auto runtime = find(directory);
    if (!runtime) {
        return std::unexpected(runtime.error());
    }
    days = std::clamp(days, 1, kMaximumDays);
    const QDate today = QDate::currentDate();
    RevisionFilter filter;
    filter.since = today.addDays(1 - days).startOfDay();
    filter.limit = kMaximumStatisticsRevisions;
    const auto revisions = (*runtime)->repository.log(filter);
    const auto files = (*runtime)->repository.fileActivity(filter.since);
    if (!revisions || !files) {
        return std::unexpected(revisions ? files.error() : revisions.error());
    }
    Statistics statistics;
    QHash<QString, int> perDay;
    QHash<QString, int> perUser;
    QHash<QString, int> perProcess;
    for (const auto& revision : *revisions) {
        if (revision.source == RevisionSource::Baseline) {
            continue;
        }
        ++statistics.total;
        ++perDay[revision.time.toLocalTime().date().toString(Qt::ISODate)];
        if (revision.actor.isKnown()) {
            ++perUser[revision.actor.displayUser()];
            ++perProcess[revision.actor.process];
        }
    }
    for (int i = days - 1; i >= 0; --i) {
        const QString day = today.addDays(-i).toString(Qt::ISODate);
        statistics.days.append({day, perDay.value(day)});
    }
    statistics.users = ranking(perUser, 8);
    statistics.processes = ranking(perProcess, 8);
    statistics.files = ranking(*files, 8);
    return statistics;
}

bool ManagerService::isPrivate(const QString& directory) const
{
    const auto runtime = find(directory);
    return runtime && !PathPolicy::isPublicDirectory((*runtime)->directory.path);
}

Result<QList<Revision>> ManagerService::snapshot(const QString& directory, const QString& note,
                                                 const Actor& actor)
{
    const auto runtime = find(directory);
    if (!runtime) {
        return std::unexpected(runtime.error());
    }
    // The pending changes keep their own authors.
    auto revisions = record(**runtime, {});
    if (!revisions || note.isEmpty()) {
        return revisions;
    }
    const auto marked = (*runtime)->recorder.mark(
        {RevisionSource::Manual, actor, note.simplified().left(200), note.left(2000), {}});
    if (!marked) {
        return std::unexpected(marked.error());
    }
    emit revisionRecorded(directory, *marked);
    revisions->append(*marked);
    return revisions;
}

Result<RestorePlan> ManagerService::prepare(const QString& directory, const QString& id,
                                            const QStringList& paths, bool revert)
{
    const auto runtime = find(directory);
    if (!runtime) {
        return std::unexpected(runtime.error());
    }
    // The current state is recorded first, so it can always be found again.
    if (const auto recorded = record(**runtime, {}); !recorded) {
        return std::unexpected(recorded.error());
    }
    const auto& repository = (*runtime)->repository;
    return revert ? RestorePlan::revert(repository, id, paths)
                  : RestorePlan::restore(repository, id, paths);
}

Result<QByteArray> ManagerService::preview(const QString& directory, const RestorePlan& plan) const
{
    const auto runtime = find(directory);
    return runtime ? plan.preview((*runtime)->repository) : std::unexpected(runtime.error());
}

Result<Revision> ManagerService::execute(const QString& directory, const QString& id,
                                         const QStringList& paths, bool revert, const Actor& actor)
{
    const auto plan = prepare(directory, id, paths, revert);
    if (!plan) {
        return std::unexpected(plan.error());
    }
    auto& runtime = **find(directory);
    const auto target = runtime.repository.revision(id);
    if (!target) {
        return target;
    }
    if (const auto status = plan->execute(runtime.repository); !status) {
        return std::unexpected(status.error());
    }
    restoreSecurityLabels(runtime, *plan);
    RecordRequest request;
    request.source = revert ? RevisionSource::Revert : RevisionSource::Restore;
    request.actor = actor;
    request.target = target->id;
    const QString shortId = target->id.left(10);
    request.subject =
        revert ? QStringLiteral("Revert \"%1\"").arg(target->subject)
        : paths.size() == 1
            ? QStringLiteral("Restore %1 from %2").arg(paths.first(), shortId)
            : QStringLiteral("Restore %1 files from %2").arg(plan->steps().size()).arg(shortId);
    const auto revisions = record(runtime, request);
    if (!revisions) {
        return std::unexpected(revisions.error());
    }
    if (revisions->isEmpty()) {
        return fail(ErrorCode::Conflict, QStringLiteral("The files did not change."));
    }
    return revisions->last();
}

void ManagerService::restoreSecurityLabels(const Runtime& runtime, const RestorePlan& plan) const
{
    // A file created again receives a generic SELinux label.
    const QString program = m_runner->findExecutable(QStringLiteral("restorecon"));
    if (program.isEmpty() || !QFile::exists(QStringLiteral("/sys/fs/selinux/enforce"))) {
        return;
    }
    QStringList files;
    for (const auto& step : plan.steps()) {
        if (step.action == RestoreStep::Action::Write && step.blobBefore.isEmpty()) {
            files.append(runtime.directory.path + QLatin1Char('/') + step.path);
        }
    }
    if (!files.isEmpty()) {
        ProcessRequest request;
        request.program = program;
        request.arguments = QStringList{QStringLiteral("--")} + files;
        if (const auto output = runChecked(*m_runner, request); !output) {
            qWarning("%s", qPrintable(output.error().fullText()));
        }
    }
}

Status ManagerService::addTag(const QString& directory, const QString& id, const QString& name)
{
    const auto runtime = find(directory);
    if (!runtime) {
        return std::unexpected(runtime.error());
    }
    const auto resolved = (*runtime)->repository.resolve(id);
    if (!resolved) {
        return std::unexpected(resolved.error());
    }
    const auto status = (*runtime)->repository.addTag(name, *resolved);
    if (status) {
        emit stateChanged();
    }
    return status;
}

Status ManagerService::removeTag(const QString& directory, const QString& name)
{
    const auto runtime = find(directory);
    if (!runtime) {
        return std::unexpected(runtime.error());
    }
    const auto status = (*runtime)->repository.removeTag(name);
    if (status) {
        emit stateChanged();
    }
    return status;
}

Result<Directory> ManagerService::addDirectory(const QString& path, const QString& name,
                                               const Actor& actor)
{
    const auto canonical = PathPolicy::validate(path, m_config.directories, m_layout);
    if (!canonical) {
        return std::unexpected(canonical.error());
    }
    const QString id = PathPolicy::identifier(*canonical);
    const Directory directory{id, name.trimmed().isEmpty() ? *canonical : name.simplified(),
                              *canonical, gitDirectoryFor(*canonical, id)};
    if (const auto status = open(directory); !status) {
        m_runtimes.pop_back();
        return std::unexpected(status.error());
    }
    m_config.directories.append(directory);
    if (const auto status = saveConfig(actor); !status) {
        m_config.directories.removeLast();
        m_runtimes.pop_back();
        return std::unexpected(status.error());
    }
    if (m_monitoring) {
        watch(*m_runtimes.back());
    }
    emit stateChanged();
    return directory;
}

Status ManagerService::removeDirectory(const QString& id, bool deleteHistory, const Actor& actor)
{
    const auto runtime = find(id);
    if (!runtime) {
        return std::unexpected(runtime.error());
    }
    const Directory directory = (*runtime)->directory;
    const ServiceConfig previous = m_config;
    m_config.directories.removeAll(directory);
    if (const auto status = saveConfig(actor); !status) {
        m_config = previous;
        return status;
    }
    const bool managed = (*runtime)->repository.isManaged();
    std::erase_if(m_runtimes, [&](const auto& item) { return item->directory.id == directory.id; });
    emit stateChanged();
    if (deleteHistory && managed && !QDir(directory.gitDir).removeRecursively()) {
        return fail(ErrorCode::Io, QStringLiteral("Cannot delete %1.").arg(directory.gitDir));
    }
    return {};
}

Status ManagerService::configure(const Settings& settings, const Actor& actor)
{
    if (const auto status = settings.validate(); !status) {
        return status;
    }
    const ServiceConfig previous = m_config;
    m_config.settings = settings;
    if (const auto status = saveConfig(actor); !status) {
        m_config = previous;
        return status;
    }
    for (const auto& runtime : m_runtimes) {
        runtime->monitor.setQuietPeriod(std::chrono::seconds(settings.quietSeconds));
        if (previous.settings.exclusions != settings.exclusions ||
            previous.settings.maximumFileMegabytes != settings.maximumFileMegabytes) {
            if (const auto recorded = record(*runtime, {}); !recorded) {
                return std::unexpected(recorded.error());
            }
        }
    }
    emit stateChanged();
    return {};
}

Status ManagerService::saveConfig(const Actor& actor)
{
    // The configuration is in /etc, so this write is itself recorded.
    m_journal->record(m_layout.configFile, actor);
    return m_store.save(m_config);
}

} // namespace etcmgr
