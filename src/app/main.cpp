/// @file main.cpp
/// Entry point of the graphical application.
#include "client/DbusClient.h"
#include "gui/AppContext.h"
#include "gui/MainWindow.h"
#include "gui/Preferences.h"
#include "gui/SingleInstance.h"
#include "gui/Theme.h"
#include "gui/TrayController.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QTimer>

#include <unistd.h>

using namespace etcmgr;

int main(int argc, char* argv[])
{
    QApplication application(argc, argv);
    QApplication::setApplicationName(QStringLiteral("etc-manager"));
    QApplication::setApplicationDisplayName(QStringLiteral("Etc Manager"));
    QApplication::setOrganizationName(QStringLiteral("etc-manager-linux"));
    QApplication::setApplicationVersion(QStringLiteral(ETCMGR_VERSION));
    QApplication::setDesktopFileName(QStringLiteral("etc-manager"));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/etc-manager/icons/etc-manager.svg")));
    QApplication::setQuitOnLastWindowClosed(false);

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("Records, explains and reverts the changes made in /etc."));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption tray(QStringLiteral("tray"),
                                  QStringLiteral("Start hidden, with an icon in the tray."));
    const QCommandLineOption page(
        QStringLiteral("page"),
        QStringLiteral("Open a page: overview, timeline, directories or settings."),
        QStringLiteral("name"));
    const QCommandLineOption session(QStringLiteral("session-bus"),
                                     QStringLiteral("Use the session bus (for tests)."));
    parser.addOptions({tray, page, session});
    parser.process(application);

    if (::geteuid() == 0) {
        qWarning("The interface does not need to run as root: the service asks for a password "
                 "when necessary.");
    }
    SingleInstance instance(QStringLiteral("etc-manager-linux-%1").arg(::getuid()));
    if (!instance.acquire(!parser.isSet(tray))) {
        return 0;
    }

    Theme::apply(application, Theme::savedMode());
    DbusClient client(parser.isSet(session) ? QDBusConnection::sessionBus()
                                            : QDBusConnection::systemBus());
    AppContext context(client);
    MainWindow window(context);
    TrayController trayController(context, window);
    QObject::connect(&window, &MainWindow::themeChanged, &application,
                     [&application] { Theme::apply(application, Theme::savedMode()); });
    context.refresh();

    const auto updateTray = [&] {
        const bool available = QSystemTrayIcon::isSystemTrayAvailable();
        if (available) {
            trayController.show();
        }
        window.setHideOnClose(available && Preferences::load().closeToTray);
        return available;
    };
    QObject::connect(&application, &QGuiApplication::applicationStateChanged, &application,
                     updateTray);
    QObject::connect(&window, &MainWindow::preferencesChanged, &application, updateTray);
    QObject::connect(&instance, &SingleInstance::activationRequested, &window,
                     &MainWindow::present);

    if (parser.isSet(page)) {
        window.showPage(parser.value(page));
    }
    if (!parser.isSet(tray)) {
        updateTray();
        window.present();
    } else if (!updateTray()) {
        // At login the tray can appear after this program: wait, then fall back
        // to the window rather than running invisibly.
        auto* retry = new QTimer(&application);
        QObject::connect(retry, &QTimer::timeout, &application, [&, retry, attempts = 0]() mutable {
            if (updateTray()) {
                retry->deleteLater();
            } else if (++attempts >= 30) {
                retry->deleteLater();
                window.showMinimized();
            }
        });
        retry->start(std::chrono::seconds{2});
    }
    return QApplication::exec();
}
