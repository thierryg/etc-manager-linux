#include "gui/TrayController.h"

#include "gui/MainWindow.h"
#include "gui/Preferences.h"
#include "gui/widgets/Widgets.h"

#include <QApplication>

namespace etcmgr {

using namespace std::chrono_literals;

namespace {
constexpr qsizetype kMaximumRecent = 8;
}

TrayController::TrayController(AppContext& context, MainWindow& window, QObject* parent)
    : QObject(parent), m_context(context), m_window(window)
{
    const auto addPage = [this](const QString& text, const QString& page) {
        connect(m_menu.addAction(text), &QAction::triggered, this, [this, page] {
            m_window.showPage(page);
            m_window.present();
        });
    };
    addPage(tr("Open Etc Manager"), QStringLiteral("overview"));
    m_state = m_menu.addAction(QString());
    m_state->setEnabled(false);
    m_menu.addSeparator();
    m_recentMenu = m_menu.addMenu(tr("Recent changes"));
    addPage(tr("Timeline"), QStringLiteral("timeline"));
    addPage(tr("Directories"), QStringLiteral("directories"));
    connect(m_menu.addAction(tr("Monitor another directory…")), &QAction::triggered, this, [this] {
        m_window.present();
        m_window.addDirectory();
    });
    addPage(tr("Settings"), QStringLiteral("settings"));
    m_menu.addSeparator();
    connect(m_menu.addAction(tr("About")), &QAction::triggered, this, [this] {
        m_window.present();
        m_window.openAbout();
    });
    connect(m_menu.addAction(tr("Quit")), &QAction::triggered, qApp, &QCoreApplication::quit);

    m_icon.setIcon(QApplication::windowIcon());
    m_icon.setContextMenu(&m_menu);
    connect(&m_icon, &QSystemTrayIcon::activated, this,
            [this](QSystemTrayIcon::ActivationReason reason) {
                if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
                    m_window.present();
                }
            });
    connect(&m_icon, &QSystemTrayIcon::messageClicked, this, [this] {
        if (!m_recent.isEmpty()) {
            m_window.showRevision(m_recent.first().first, m_recent.first().second.id);
        }
        m_window.present();
    });

    m_delay.setSingleShot(true);
    m_delay.setInterval(1500ms);
    connect(&m_delay, &QTimer::timeout, this, &TrayController::notify);
    connect(&context, &AppContext::revisionRecorded, this,
            [this](const QString& directory, const Revision& revision) {
                m_recent.prepend({directory, revision});
                m_recent.resize(std::min(m_recent.size(), kMaximumRecent));
                updateRecent();
                m_pending.append(revision);
                m_delay.start();
            });
    connect(&context, &AppContext::statusChanged, this, &TrayController::updateState);
    connect(&context, &AppContext::availabilityChanged, this, &TrayController::updateState);
    updateState();
    updateRecent();
}

void TrayController::updateState()
{
    const auto count = m_context.status().directories.size();
    m_state->setText(!m_context.isAvailable() ? tr("Service stopped")
                     : count == 1             ? tr("Monitoring 1 directory")
                                              : tr("Monitoring %1 directories").arg(count));
    m_icon.setToolTip(tr("Etc Manager") + QLatin1Char('\n') + m_state->text());
}

void TrayController::updateRecent()
{
    m_recentMenu->clear();
    m_recentMenu->setEnabled(!m_recent.isEmpty());
    for (const auto& [directory, revision] : m_recent) {
        QString text = QStringLiteral("%1  %2").arg(revision.time.toString(QStringLiteral("HH:mm")),
                                                    revision.subject.left(60));
        text.replace(QLatin1Char('&'), QStringLiteral("&&")); // Not a keyboard shortcut.
        connect(m_recentMenu->addAction(text), &QAction::triggered, this,
                [this, directory = directory, id = revision.id] {
                    m_window.showRevision(directory, id);
                    m_window.present();
                });
    }
}

QString TrayController::describe(const QList<Revision>& revisions)
{
    if (revisions.isEmpty()) {
        return {};
    }
    if (revisions.size() == 1) {
        return revisions.first().subject + QLatin1Char('\n') + authorText(revisions.first());
    }
    return tr("%1 changes were recorded. Latest: %2")
        .arg(revisions.size())
        .arg(revisions.last().subject);
}

void TrayController::notify()
{
    const QString text = describe(std::exchange(m_pending, {}));
    if (m_icon.isVisible() && !text.isEmpty() && Preferences::load().notifications) {
        m_icon.showMessage(tr("Etc Manager"), text, QApplication::windowIcon(), 6000);
    }
}

} // namespace etcmgr
