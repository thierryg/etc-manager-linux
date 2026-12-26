#include "core/InotifyWatcher.h"

#include "core/SafeTree.h"
#include "core/TreeScanner.h"

#include <QFile>

#include <array>
#include <cerrno>
#include <cstring>

#include <sys/inotify.h>
#include <unistd.h>

namespace etcmgr {
namespace {

constexpr std::uint32_t kEvents = IN_MODIFY | IN_CLOSE_WRITE | IN_CREATE | IN_DELETE |
                                  IN_MOVED_FROM | IN_MOVED_TO | IN_ATTRIB | IN_DELETE_SELF |
                                  IN_MOVE_SELF | IN_ONLYDIR | IN_DONT_FOLLOW | IN_EXCL_UNLINK;

} // namespace

InotifyWatcher::InotifyWatcher(QObject* parent) : QObject(parent) {}

InotifyWatcher::~InotifyWatcher()
{
    stop();
}

Status InotifyWatcher::start(const QString& root)
{
    stop();
    m_descriptor = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (m_descriptor < 0) {
        return fail(ErrorCode::Unavailable, QStringLiteral("Cannot start inotify."),
                    QString::fromLocal8Bit(std::strerror(errno)));
    }
    m_root = root;
    if (const auto status = addTree(root); !status) {
        stop();
        return status;
    }
    m_rootWatch = m_paths.key(root, -1);
    m_notifier = std::make_unique<QSocketNotifier>(m_descriptor, QSocketNotifier::Read);
    connect(m_notifier.get(), &QSocketNotifier::activated, this, &InotifyWatcher::readEvents);
    return {};
}

void InotifyWatcher::stop()
{
    m_notifier.reset();
    if (m_descriptor >= 0) {
        ::close(std::exchange(m_descriptor, -1));
    }
    m_paths.clear();
    m_rootWatch = -1;
}

Status InotifyWatcher::addTree(const QString& directory)
{
    for (const auto& path : TreeScanner::directories(directory)) {
        const int watch =
            ::inotify_add_watch(m_descriptor, QFile::encodeName(path).constData(), kEvents);
        if (watch >= 0) {
            m_paths.insert(watch, path); // Also updates the path of a moved directory.
        } else if (errno == ENOSPC) {
            return fail(ErrorCode::Unavailable,
                        QStringLiteral("The limit of monitored directories is reached. Increase "
                                       "fs.inotify.max_user_watches with sysctl."));
        } else if (path == m_root) {
            return fail(ErrorCode::Io, QStringLiteral("Cannot monitor %1.").arg(path),
                        QString::fromLocal8Bit(std::strerror(errno)));
        }
    }
    return {};
}

void InotifyWatcher::readEvents()
{
    alignas(inotify_event) std::array<char, 65536> buffer{};
    bool newDirectories = false;
    bool lost = false;
    QStringList changes;
    ssize_t size = 0;
    while ((size = ::read(m_descriptor, buffer.data(), buffer.size())) > 0) {
        for (ssize_t offset = 0; offset < size;) {
            const auto* event = reinterpret_cast<const inotify_event*>(buffer.data() + offset);
            offset += static_cast<ssize_t>(sizeof(inotify_event) + event->len);
            if ((event->mask & IN_Q_OVERFLOW) != 0) {
                // Events were lost. The next snapshot reads everything anyway.
                changes.append(m_root);
                newDirectories = true;
                continue;
            }
            if ((event->mask & IN_IGNORED) != 0) {
                m_paths.remove(event->wd);
                continue;
            }
            const auto directory = m_paths.constFind(event->wd);
            if (directory == m_paths.cend()) {
                continue;
            }
            if ((event->mask & (IN_DELETE_SELF | IN_MOVE_SELF | IN_UNMOUNT)) != 0) {
                lost = lost || event->wd == m_rootWatch;
                continue; // The parent directory reports the same change.
            }
            const QString name = event->len > 0 ? QFile::decodeName(event->name) : QString();
            if (name == QLatin1String(".git") ||
                name.startsWith(QLatin1String(SafeTree::kTemporaryPrefix))) {
                continue;
            }
            const QString path = name.isEmpty() ? *directory : *directory + QLatin1Char('/') + name;
            if ((event->mask & IN_ISDIR) != 0 && (event->mask & (IN_CREATE | IN_MOVED_TO)) != 0) {
                newDirectories = true;
                if (const auto status = addTree(path); !status) {
                    emit watchFailed(status.error());
                }
            }
            changes.append(path);
        }
    }
    if (newDirectories) {
        emit directoriesChanged();
    }
    changes.removeDuplicates();
    for (const auto& path : changes) {
        emit changed(path);
    }
    if (lost) {
        emit rootLost();
    }
}

} // namespace etcmgr
