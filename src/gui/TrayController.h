/// @file TrayController.h
/// Icon in the system tray.
#pragma once

#include "gui/AppContext.h"

#include <QMenu>
#include <QSystemTrayIcon>
#include <QTimer>

namespace etcmgr {

class MainWindow;

/// Shows the state of the monitoring and notifies the changes.
class TrayController final : public QObject
{
    Q_OBJECT

public:
    TrayController(AppContext& context, MainWindow& window, QObject* parent = nullptr);

    void show() { m_icon.show(); }

    /// Text of the notification for changes received together.
    [[nodiscard]] static QString describe(const QList<Revision>& revisions);

private:
    void updateState();
    void updateRecent();
    void notify();

    AppContext& m_context;
    MainWindow& m_window;
    QMenu m_menu;
    QMenu* m_recentMenu{nullptr};
    QAction* m_state{nullptr};
    QSystemTrayIcon m_icon;
    QTimer m_delay; ///< Groups the notifications of a package upgrade.
    QList<Revision> m_pending;
    QList<QPair<QString, Revision>> m_recent; ///< Directory and revision.
};

} // namespace etcmgr
