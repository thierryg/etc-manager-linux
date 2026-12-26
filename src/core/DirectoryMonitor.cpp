#include "core/DirectoryMonitor.h"

namespace etcmgr {

using namespace std::chrono_literals;

DirectoryMonitor::DirectoryMonitor(QString path, IAttributionSource& source, QObject* parent)
    : QObject(parent), m_path(std::move(path)), m_source(source)
{
    m_quiet.setSingleShot(true);
    connect(&m_quiet, &QTimer::timeout, this, [this] {
        m_firstChange.invalidate();
        emit settled();
    });
    m_verification.setInterval(kVerificationInterval);
    connect(&m_verification, &QTimer::timeout, this, &DirectoryMonitor::settled);
    // The directory can come back, for example when a disk is mounted.
    m_retry.setInterval(30s);
    connect(&m_retry, &QTimer::timeout, this, [this] {
        if (start()) {
            onChange();
            emit stateChanged();
        }
    });
    connect(&m_watcher, &InotifyWatcher::changed, this, &DirectoryMonitor::onChange);
    connect(&m_watcher, &InotifyWatcher::directoriesChanged, this,
            [this] { m_source.watch(m_watcher.directories()); });
    connect(&m_watcher, &InotifyWatcher::watchFailed, this, [this](const Error& error) {
        m_problem = error.fullText();
        emit stateChanged();
    });
    connect(&m_watcher, &InotifyWatcher::rootLost, this, &DirectoryMonitor::onRootLost,
            Qt::QueuedConnection);
}

Status DirectoryMonitor::start()
{
    if (const auto status = m_watcher.start(m_path); !status) {
        m_problem = status.error().fullText();
        m_retry.start();
        return status;
    }
    m_problem.clear();
    m_retry.stop();
    m_verification.start();
    m_source.watch(m_watcher.directories());
    return {};
}

void DirectoryMonitor::stop()
{
    m_watcher.stop();
    m_quiet.stop();
    m_verification.stop();
    m_retry.stop();
}

void DirectoryMonitor::onChange()
{
    if (!m_firstChange.isValid()) {
        m_firstChange.start();
    }
    const auto remaining = kMaximumDelay - std::chrono::milliseconds(m_firstChange.elapsed());
    m_quiet.start(std::max(0ms, std::min<std::chrono::milliseconds>(m_quietPeriod, remaining)));
}

void DirectoryMonitor::onRootLost()
{
    // Nothing is recorded: an unmounted directory must not look like a mass deletion.
    stop();
    m_problem = QStringLiteral("%1 is not available.").arg(m_path);
    m_retry.start();
    emit stateChanged();
}

} // namespace etcmgr
