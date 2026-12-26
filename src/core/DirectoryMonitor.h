/// @file DirectoryMonitor.h
/// Decides when the changes of a directory are complete enough to be recorded.
#pragma once

#include "core/Attribution.h"
#include "core/InotifyWatcher.h"

#include <QElapsedTimer>
#include <QTimer>

namespace etcmgr {

class DirectoryMonitor final : public QObject
{
    Q_OBJECT

public:
    /// `source` must outlive this object.
    DirectoryMonitor(QString path, IAttributionSource& source, QObject* parent = nullptr);

    [[nodiscard]] Status start();
    void stop();
    void setQuietPeriod(std::chrono::milliseconds period) { m_quietPeriod = period; }

    [[nodiscard]] bool isActive() const { return m_watcher.isActive(); }
    [[nodiscard]] int directoryCount() const
    {
        return static_cast<int>(m_watcher.directories().size());
    }
    [[nodiscard]] QString problem() const { return m_problem; }

signals:
    /// The directory changed, then stayed quiet for the configured period.
    void settled();
    /// The monitoring started, stopped or met a problem.
    void stateChanged();

private:
    void onChange();
    void onRootLost();

    /// A file that never stops changing is recorded at least at this interval.
    static constexpr std::chrono::seconds kMaximumDelay{30};
    /// Complete verification, in case a change was not reported.
    static constexpr std::chrono::minutes kVerificationInterval{15};

    QString m_path;
    IAttributionSource& m_source;
    InotifyWatcher m_watcher;
    QTimer m_quiet;
    QTimer m_verification;
    QTimer m_retry;
    QElapsedTimer m_firstChange;
    std::chrono::milliseconds m_quietPeriod{2000};
    QString m_problem;
};

} // namespace etcmgr
