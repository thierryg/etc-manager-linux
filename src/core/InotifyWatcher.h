/// @file InotifyWatcher.h
/// Recursive observation of a directory with inotify.
#pragma once

#include "core/Result.h"

#include <QHash>
#include <QObject>
#include <QSocketNotifier>

#include <memory>

namespace etcmgr {

class InotifyWatcher final : public QObject
{
    Q_OBJECT

public:
    explicit InotifyWatcher(QObject* parent = nullptr);
    ~InotifyWatcher() override;

    /// Observes a directory and its subdirectories, except Git repositories.
    [[nodiscard]] Status start(const QString& root);
    void stop();

    [[nodiscard]] bool isActive() const { return m_descriptor >= 0; }
    [[nodiscard]] QStringList directories() const { return m_paths.values(); }

signals:
    /// Something changed at this absolute path.
    void changed(const QString& path);
    /// Directories were created or moved: the list of directories is new.
    void directoriesChanged();
    /// The root was deleted, moved or unmounted.
    void rootLost();
    /// Some directories could not be observed.
    void watchFailed(const etcmgr::Error& error);

private:
    void readEvents();
    [[nodiscard]] Status addTree(const QString& directory);

    int m_descriptor{-1};
    int m_rootWatch{-1};
    QString m_root;
    std::unique_ptr<QSocketNotifier> m_notifier;
    QHash<int, QString> m_paths; ///< Watch descriptor to directory.
};

} // namespace etcmgr
