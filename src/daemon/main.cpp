/// @file main.cpp
/// Entry point of the monitoring service.
#include "core/ManagerService.h"
#include "daemon/BusService.h"
#include "daemon/PolkitAuthorizer.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QSocketNotifier>
#include <QTextStream>
#include <QThreadPool>
#include <QTimer>

#include <csignal>

#include <sys/signalfd.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace etcmgr;
using namespace std::chrono_literals;

namespace {

/// Stops the event loop when a service manager or a terminal asks for it.
class SignalHandler
{
public:
    SignalHandler()
    {
        sigset_t mask;
        ::sigemptyset(&mask);
        for (const int signal : {SIGTERM, SIGINT, SIGHUP}) {
            ::sigaddset(&mask, signal);
        }
        // Threads inherit the mask, so this happens before their creation.
        ::pthread_sigmask(SIG_BLOCK, &mask, nullptr);
        m_descriptor = ::signalfd(-1, &mask, SFD_CLOEXEC | SFD_NONBLOCK);
    }
    ~SignalHandler() { ::close(m_descriptor); }
    SignalHandler(const SignalHandler&) = delete;
    SignalHandler& operator=(const SignalHandler&) = delete;

    void connectTo(QCoreApplication& application)
    {
        m_notifier = std::make_unique<QSocketNotifier>(m_descriptor, QSocketNotifier::Read);
        QObject::connect(m_notifier.get(), &QSocketNotifier::activated, &application,
                         &QCoreApplication::quit);
    }

private:
    int m_descriptor;
    std::unique_ptr<QSocketNotifier> m_notifier;
};

int reportError(const Error& error)
{
    QTextStream(stderr) << "etc-managerd: " << error.fullText() << Qt::endl;
    return EXIT_FAILURE;
}

} // namespace

int main(int argc, char* argv[])
{
    // Every file created by the service is private unless stated otherwise.
    ::umask(0077);
    SignalHandler signalHandler;
    QCoreApplication application(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("etc-managerd"));
    QCoreApplication::setApplicationVersion(QStringLiteral(ETCMGR_VERSION));

    ServiceLayout layout;
    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("Records the changes of /etc and of other directories."));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption initialize(
        QStringLiteral("initialize"),
        QStringLiteral("Create the history with a first snapshot, then exit."));
    const QCommandLineOption session(
        QStringLiteral("session-bus"),
        QStringLiteral("Use the session bus and accept only the current user (for tests)."));
    const QCommandLineOption directory(QStringLiteral("directory"),
                                       QStringLiteral("Main directory to monitor."),
                                       QStringLiteral("path"), layout.primaryDirectory);
    const QCommandLineOption config(QStringLiteral("config"), QStringLiteral("Configuration file."),
                                    QStringLiteral("path"), layout.configFile);
    const QCommandLineOption state(QStringLiteral("state"), QStringLiteral("Data directory."),
                                   QStringLiteral("path"), layout.stateDirectory);
    parser.addOptions({initialize, session, directory, config, state});
    parser.process(application);
    layout.primaryDirectory = parser.value(directory);
    layout.configFile = parser.value(config);
    layout.stateDirectory = parser.value(state);

    const bool privateBus = parser.isSet(session);
    if (::geteuid() != 0 && !privateBus && !parser.isSet(initialize)) {
        return reportError({ErrorCode::Denied, QStringLiteral("The service must run as root.")});
    }

    const auto runner = std::make_shared<SystemProcessRunner>();
    if (runner->findExecutable(QStringLiteral("git")).isEmpty()) {
        return reportError(
            {ErrorCode::NotFound, QStringLiteral("The git program is not installed.")});
    }
    const auto journal = std::make_shared<AttributionJournal>();
    ManagerService service(layout, runner, std::make_unique<FanotifyAttributionSource>(journal),
                           journal);

    auto connection = privateBus ? QDBusConnection::sessionBus() : QDBusConnection::systemBus();
    std::unique_ptr<IAuthorizer> authorizer;
    if (privateBus) {
        authorizer = std::make_unique<SameUserAuthorizer>();
    } else {
        authorizer = std::make_unique<PolkitAuthorizer>(connection);
    }
    BusService busService(service, *authorizer);

    if (parser.isSet(initialize)) {
        if (const auto status = service.initialize(); !status) {
            return reportError(status.error());
        }
        QTextStream output(stdout);
        bool healthy = true;
        for (const auto& entry : service.status().directories) {
            output << entry.directory.path << ": " << entry.trackedFiles << " files, "
                   << entry.revisions << " revisions, history in " << entry.directory.gitDir
                   << Qt::endl;
            if (!entry.problem.isEmpty()) {
                healthy = false;
                reportError({ErrorCode::Io, entry.problem});
            }
        }
        return healthy ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    // The name is taken first: it guarantees that a single instance writes in
    // the histories. Requests wait until the event loop starts.
    if (const auto status = busService.publish(connection); !status) {
        return reportError(status.error());
    }
    if (const auto status = service.initialize(); !status) {
        return reportError(status.error());
    }
    service.startMonitoring();
    signalHandler.connectTo(application);

    // Packs the loose objects once a day, without blocking the monitoring.
    QTimer maintenance;
    const auto collectGarbage = [&service, runner] {
        for (const auto& entry : service.status().directories) {
            QThreadPool::globalInstance()->start([runner, target = entry.directory] {
                const GitRepository repository(runner, target.gitDir, target.path);
                if (const auto status = repository.collectGarbage(); !status) {
                    qWarning("%s", qPrintable(status.error().fullText()));
                }
            });
        }
    };
    QObject::connect(&maintenance, &QTimer::timeout, &application, collectGarbage);
    maintenance.start(24h);
    QTimer::singleShot(5min, &application, collectGarbage);

    qInfo("Etc Manager %s is monitoring %lld directories.", ETCMGR_VERSION,
          static_cast<long long>(service.status().directories.size()));
    const int code = QCoreApplication::exec();
    QThreadPool::globalInstance()->waitForDone();
    return code;
}
