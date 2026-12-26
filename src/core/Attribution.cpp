#include "core/Attribution.h"

#include <QDateTime>
#include <QFile>

#include <array>
#include <cerrno>
#include <cstring>

#include <fcntl.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/fanotify.h>
#include <sys/statfs.h>
#include <unistd.h>

#ifndef AT_HANDLE_FID
#define AT_HANDLE_FID 0x200
#endif

namespace etcmgr {
namespace {

constexpr std::uint64_t kEvents = FAN_CLOSE_WRITE | FAN_MODIFY | FAN_CREATE | FAN_DELETE |
                                  FAN_MOVED_FROM | FAN_MOVED_TO | FAN_ATTRIB | FAN_EVENT_ON_CHILD |
                                  FAN_ONDIR;
constexpr qint64 kRecentMilliseconds = 5000;

} // namespace

void AttributionJournal::record(const QString& absolutePath, const Actor& actor)
{
    const QMutexLocker lock(&m_mutex);
    if (m_actors.size() < kMaximumEntries || m_actors.contains(absolutePath)) {
        m_actors.insert(absolutePath, actor);
    }
}

std::optional<Actor> AttributionJournal::find(const QString& absolutePath) const
{
    const QMutexLocker lock(&m_mutex);
    for (QString path = absolutePath; !path.isEmpty();
         path = path.section(QLatin1Char('/'), 0, -2)) {
        const auto found = m_actors.constFind(path);
        if (found != m_actors.cend()) {
            return *found;
        }
    }
    return std::nullopt;
}

void AttributionJournal::clear(const QString& directory)
{
    const QMutexLocker lock(&m_mutex);
    const QString prefix = directory + QLatin1Char('/');
    m_actors.removeIf([&](const auto& entry) {
        return entry.key() == directory || entry.key().startsWith(prefix);
    });
}

qsizetype AttributionJournal::size() const
{
    const QMutexLocker lock(&m_mutex);
    return m_actors.size();
}

FanotifyAttributionSource::FanotifyAttributionSource(std::shared_ptr<AttributionJournal> journal,
                                                     ProcessInspector inspector)
    : m_journal(std::move(journal)), m_inspector(std::move(inspector))
{
}

FanotifyAttributionSource::~FanotifyAttributionSource()
{
    stop();
}

Status FanotifyAttributionSource::start()
{
    // An unprivileged group exists since Linux 5.13, but without identifiers.
    if (::geteuid() != 0) {
        return fail(ErrorCode::Unavailable,
                    QStringLiteral("Processes are identified only when the service runs as root."));
    }
    m_descriptor = ::fanotify_init(FAN_CLASS_NOTIF | FAN_CLOEXEC | FAN_NONBLOCK |
                                       FAN_REPORT_DFID_NAME | FAN_UNLIMITED_MARKS,
                                   O_RDONLY | O_CLOEXEC);
    if (m_descriptor < 0) {
        return fail(ErrorCode::Unavailable,
                    QStringLiteral("The kernel does not identify the processes (fanotify)."),
                    QString::fromLocal8Bit(std::strerror(errno)));
    }
    m_wakeUp = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    m_thread = std::jthread([this] { readEvents(); });
    return {};
}

void FanotifyAttributionSource::stop()
{
    if (m_thread.joinable()) {
        const std::uint64_t one = 1;
        [[maybe_unused]] const auto written = ::write(m_wakeUp, &one, sizeof one);
        m_thread.join();
    }
    for (int* descriptor : {&m_descriptor, &m_wakeUp}) {
        if (*descriptor >= 0) {
            ::close(std::exchange(*descriptor, -1));
        }
    }
}

QByteArray FanotifyAttributionSource::directoryKey(const QByteArray& path)
{
    struct statfs system
    {
    };
    alignas(file_handle) std::array<char, sizeof(file_handle) + MAX_HANDLE_SZ> buffer{};
    auto* handle = reinterpret_cast<file_handle*>(buffer.data());
    handle->handle_bytes = MAX_HANDLE_SZ;
    int mount = 0;
    if (::statfs(path.constData(), &system) != 0) {
        return {};
    }
    // Some file systems, such as overlayfs, only provide identifiers that
    // cannot be opened. They are sufficient here.
    if (::name_to_handle_at(AT_FDCWD, path.constData(), handle, &mount, 0) != 0) {
        handle->handle_bytes = MAX_HANDLE_SZ;
        if (::name_to_handle_at(AT_FDCWD, path.constData(), handle, &mount, AT_HANDLE_FID) != 0) {
            return {};
        }
    }
    QByteArray key(reinterpret_cast<const char*>(&system.f_fsid), sizeof system.f_fsid);
    key.append(reinterpret_cast<const char*>(&handle->handle_type), sizeof handle->handle_type);
    key.append(reinterpret_cast<const char*>(handle->f_handle),
               static_cast<qsizetype>(handle->handle_bytes));
    return key;
}

void FanotifyAttributionSource::watch(const QStringList& directories)
{
    if (m_descriptor < 0) {
        return;
    }
    for (const auto& directory : directories) {
        const QByteArray path = QFile::encodeName(directory);
        const QByteArray key = directoryKey(path);
        if (key.isEmpty()) {
            continue;
        }
        {
            const QMutexLocker lock(&m_mutex);
            m_directories.insert(key, directory);
        }
        // Adding an existing mark again has no effect.
        if (::fanotify_mark(m_descriptor, FAN_MARK_ADD | FAN_MARK_ONLYDIR | FAN_MARK_DONT_FOLLOW,
                            kEvents, AT_FDCWD, path.constData()) != 0 &&
            errno != ENOENT) {
            qWarning("Processes are not identified in %s: %s", path.constData(),
                     std::strerror(errno));
        }
    }
}

void FanotifyAttributionSource::readEvents()
{
    alignas(fanotify_event_metadata) std::array<char, 65536> buffer{};
    std::array<pollfd, 2> descriptors{{{m_descriptor, POLLIN, 0}, {m_wakeUp, POLLIN, 0}}};
    while (true) {
        if (::poll(descriptors.data(), descriptors.size(), -1) < 0 && errno != EINTR) {
            return;
        }
        if (descriptors[1].revents != 0) {
            return;
        }
        ssize_t size = 0;
        while ((size = ::read(m_descriptor, buffer.data(), buffer.size())) > 0) {
            handle(buffer.data(), static_cast<std::size_t>(size));
        }
    }
}

void FanotifyAttributionSource::handle(const char* data, std::size_t size)
{
    const auto* event = reinterpret_cast<const fanotify_event_metadata*>(data);
    auto remaining = static_cast<long>(size);
    for (; FAN_EVENT_OK(event, remaining); event = FAN_EVENT_NEXT(event, remaining)) {
        if (event->vers != FANOTIFY_METADATA_VERSION) {
            return;
        }
        if (event->fd >= 0) {
            ::close(event->fd);
        }
        // The service names the author of its own changes itself.
        if (event->pid == ::getpid() || event->event_len <= event->metadata_len) {
            continue;
        }
        const auto* info = reinterpret_cast<const fanotify_event_info_fid*>(
            reinterpret_cast<const char*>(event) + event->metadata_len);
        if (info->hdr.info_type != FAN_EVENT_INFO_TYPE_DFID_NAME) {
            continue;
        }
        const auto* handle = reinterpret_cast<const file_handle*>(info->handle);
        QByteArray key(reinterpret_cast<const char*>(&info->fsid), sizeof info->fsid);
        key.append(reinterpret_cast<const char*>(&handle->handle_type), sizeof handle->handle_type);
        key.append(reinterpret_cast<const char*>(handle->f_handle),
                   static_cast<qsizetype>(handle->handle_bytes));
        const char* name = reinterpret_cast<const char*>(handle->f_handle) + handle->handle_bytes;

        QString path;
        {
            const QMutexLocker lock(&m_mutex);
            path = m_directories.value(key);
        }
        if (path.isEmpty()) {
            continue;
        }
        // The kernel uses "." for a change of the directory itself.
        if (std::strcmp(name, ".") != 0) {
            path += QLatin1Char('/') + QFile::decodeName(name);
        }
        if (const auto actor = identify(event->pid)) {
            m_journal->record(path, *actor);
        }
    }
}

std::optional<Actor> FanotifyAttributionSource::identify(qint64 pid)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (auto actor = m_inspector.inspect(pid)) {
        // A terminating process keeps its name but loses its command line.
        const auto known = m_recent.constFind(pid);
        if (actor->commandLine.isEmpty() && known != m_recent.cend() &&
            now - known->time < kRecentMilliseconds) {
            return known->actor;
        }
        if (m_recent.size() > 256) {
            m_recent.removeIf(
                [&](const auto& entry) { return now - entry.value().time > kRecentMilliseconds; });
        }
        m_recent.insert(pid, {*actor, now});
        return actor;
    }
    const auto known = m_recent.constFind(pid);
    if (known != m_recent.cend() && now - known->time < kRecentMilliseconds) {
        return known->actor;
    }
    if (pid <= 0) {
        return std::nullopt;
    }
    Actor unknown;
    unknown.pid = pid;
    return unknown;
}

} // namespace etcmgr
