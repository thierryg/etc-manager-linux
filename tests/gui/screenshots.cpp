/// @file screenshots.cpp
/// Renders the documentation images with demonstration data. The real /etc is
/// never read.
#include "client/LocalClient.h"
#include "gui/MainWindow.h"
#include "gui/Theme.h"
#include "gui/dialogs/Dialogs.h"
#include "gui/pages/TimelinePage.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLineEdit>
#include <QListView>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include <sys/stat.h>

using namespace etcmgr;

namespace {

/// Pretends that the processes are identified.
class DemoAttribution final : public IAttributionSource
{
public:
    Status start() override { return {}; }
    void stop() override {}
    void watch(const QStringList&) override {}
};

/// Shows the temporary directories with the paths of a real system.
class DemoClient final : public ManagerClient
{
public:
    DemoClient(ManagerService& service, QString base) : m_local(service), m_base(std::move(base))
    {
        connect(&m_local, &ManagerClient::stateChanged, this, &ManagerClient::stateChanged);
        connect(&m_local, &ManagerClient::revisionRecorded, this, &ManagerClient::revisionRecorded);
    }
    void request(const QString& name, const QJsonObject& arguments, QObject* context,
                 Reply reply) override
    {
        m_local.request(name, arguments, context, [this, reply](const Result<QJsonValue>& result) {
            if (!result) {
                reply(result);
                return;
            }
            auto text = QJsonDocument(QJsonObject{{"r", *result}}).toJson();
            text.replace(m_base.toUtf8() + "/state", "/var/lib/etc-manager-linux");
            text.replace(m_base.toUtf8(), "");
            // The identifier of an extra directory contains its temporary path.
            const QByteArray prefix =
                m_base.mid(1).replace(QLatin1Char('/'), QLatin1Char('-')).toLower().toUtf8() + '-';
            text.replace("repositories/" + prefix, "repositories/");
            reply(QJsonDocument::fromJson(text).object()[QLatin1String("r")]);
        });
    }
    bool isAvailable() const override { return m_local.isAvailable(); }
    void setAvailable(bool available)
    {
        m_local.setAvailable(available);
        emit availabilityChanged(available);
    }

private:
    LocalClient m_local;
    QString m_base;
};

/// Builds a plausible history.
class DemoSystem
{
public:
    explicit DemoSystem(QString root) : m_root(std::move(root)) {}

    void write(const QString& path, const QByteArray& content, mode_t mode = 0644) const
    {
        const QString file = m_root + QLatin1Char('/') + path;
        QDir().mkpath(QFileInfo(file).absolutePath());
        QFile output(file);
        if (!output.open(QIODevice::WriteOnly) || output.write(content) != content.size()) {
            qFatal("Cannot write %s", qPrintable(file));
        }
        output.close();
        ::chmod(QFile::encodeName(file).constData(), mode);
    }

private:
    QString m_root;
};

Actor actor(const QString& login, const QString& process, const QString& command,
            const QStringList& ancestry)
{
    static qint64 pid = 4100;
    Actor result;
    result.pid = pid += 37;
    result.process = process;
    result.executable = QStringLiteral("/usr/bin/") + process;
    result.commandLine = command;
    result.uid = 0;
    result.user = QStringLiteral("root");
    if (!login.isEmpty()) {
        result.loginUid = 1000;
        result.loginUser = login;
    }
    result.ancestry = ancestry;
    return result;
}

void settle()
{
    QTest::qWait(500);
}

} // namespace

int main(int argc, char* argv[])
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QStandardPaths::setTestModeEnabled(true);
    QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
    QApplication application(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("etc-manager-linux-demo"));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/etc-manager/icons/etc-manager.svg")));
    QApplication::setFont(QFont(QStringLiteral("Ubuntu"), 10));
    const QString output = application.arguments().value(1, QStringLiteral("docs/screenshots"));
    QDir().mkpath(output);
    const auto save = [&](QWidget& widget, const QString& name) {
        settle();
        const QString file = output + QLatin1Char('/') + name + QStringLiteral(".png");
        if (!widget.grab().save(file)) {
            qFatal("Cannot write %s", qPrintable(file));
        }
    };

    const QTemporaryDir directory;
    const QString base = QFileInfo(directory.path()).canonicalFilePath();
    ::chmod(QFile::encodeName(base).constData(), 0755);
    ServiceLayout layout;
    layout.primaryDirectory = base + QStringLiteral("/etc");
    layout.configFile = base + QStringLiteral("/etc-manager.json");
    layout.stateDirectory = base + QStringLiteral("/state");
    const auto runner = std::make_shared<SystemProcessRunner>();
    const auto journal = std::make_shared<AttributionJournal>();
    const GitRepository repository(runner, layout.primaryDirectory + QStringLiteral("/.git"),
                                   layout.primaryDirectory);
    const Recorder recorder(repository, journal);
    const DemoSystem etc(layout.primaryDirectory);

    const QByteArray sshd = "# OpenSSH server configuration\nPort 22\nAddressFamily any\n\n"
                            "LoginGraceTime 2m\nPermitRootLogin yes\nStrictModes yes\n"
                            "MaxAuthTries 6\n\nPubkeyAuthentication yes\n"
                            "PasswordAuthentication yes\nX11Forwarding yes\nUsePAM yes\n";
    etc.write(QStringLiteral("ssh/sshd_config"), sshd);
    etc.write(QStringLiteral("hosts"), "127.0.0.1\tlocalhost\n127.0.1.1\tatlas\n");
    etc.write(QStringLiteral("fstab"), "UUID=6f1c / ext4 errors=remount-ro 0 1\n");
    etc.write(QStringLiteral("shadow"), "root:*:20000::::::\n", 0640);
    etc.write(QStringLiteral("sudoers"), "Defaults env_reset\n%sudo ALL=(ALL:ALL) ALL\n", 0440);
    etc.write(QStringLiteral("nginx/nginx.conf"), "worker_processes auto;\n");
    etc.write(QStringLiteral("nginx/sites-available/default"),
              "server {\n    listen 80;\n    root /var/www/html;\n}\n");
    etc.write(QStringLiteral("sysctl.conf"), "#net.ipv4.ip_forward=1\n");
    if (!repository.initialize()) {
        qFatal("Cannot create the demonstration history");
    }
    const auto now = QDateTime::currentDateTime();
    const auto record = [&](RevisionSource source, const std::optional<Actor>& author, int days,
                            const QTime& time, const QString& note = {}) {
        RecordRequest request;
        request.source = source;
        request.actor = author;
        request.time = std::min(QDateTime(now.date().addDays(-days), time), now);
        request.note = note;
        if (!recorder.record(request, Settings{})) {
            qFatal("Cannot record the demonstration history");
        }
    };
    const QStringList shell{QStringLiteral("sudo"), QStringLiteral("bash"), QStringLiteral("sshd")};
    record(RevisionSource::Baseline, {}, 29, {9, 2, 11});

    // Regular activity, for the charts.
    const QList<QPair<QString, QString>> people{
        {QStringLiteral("alice"), QStringLiteral("vim")},
        {QStringLiteral("bob"), QStringLiteral("nano")},
        {QStringLiteral("alice"), QStringLiteral("ansible")},
        {QString(), QStringLiteral("dpkg")}};
    const QList<int> amounts{2, 0, 3, 1, 4, 0, 0, 5, 2, 3, 1, 0, 1,
                             6, 2, 4, 3, 0, 1, 2, 5, 3, 1, 0, 2};
    for (int i = 0; i < amounts.size(); ++i) {
        for (int j = 0; j < amounts.at(i); ++j) {
            const auto& [user, process] = people.at((i + 2 * j) % people.size());
            const QString file =
                QStringList{QStringLiteral("nginx/conf.d/proxy.conf"),
                            QStringLiteral("sysctl.conf"), QStringLiteral("cron.d/backup"),
                            QStringLiteral("nginx/nginx.conf")}
                    .at((i * 3 + j) % 4);
            etc.write(file, "# revision " + QByteArray::number(i * 10 + j) + "\n");
            record(RevisionSource::Monitor,
                   actor(user, process, process + QStringLiteral(" /etc/") + file, shell), 28 - i,
                   {9 + 2 * j % 9, (i * 7 + j * 11) % 60, 14});
        }
    }
    etc.write(QStringLiteral("nginx/sites-available/default"),
              "server {\n    listen 443 ssl;\n    server_name atlas.example.org;\n"
              "    root /srv/www;\n}\n");
    etc.write(QStringLiteral("nginx/conf.d/tls.conf"), "ssl_protocols TLSv1.3;\n");
    record(RevisionSource::Monitor,
           actor(QStringLiteral("bob"), QStringLiteral("nano"),
                 QStringLiteral("nano /etc/nginx/sites-available/default"), shell),
           2, {15, 41, 8});
    etc.write(QStringLiteral("shadow"), "root:*:20000::::::\ncarol:!:20400::::::\n", 0640);
    etc.write(QStringLiteral("passwd"),
              "root:x:0:0::/root:/bin/bash\ncarol:x:1003:1003::/home/carol:/bin/bash\n");
    record(RevisionSource::Monitor,
           actor(QStringLiteral("alice"), QStringLiteral("useradd"),
                 QStringLiteral("useradd -m carol"), shell),
           2, {16, 20, 33});
    etc.write(QStringLiteral("apt/sources.list.d/docker.list"),
              "deb https://download.docker.com/linux/debian trixie stable\n");
    record(RevisionSource::Offline, {}, 1, {8, 0, 2});
    record(RevisionSource::Monitor, actor({}, QStringLiteral("cron"), {}, {}), 1, {8, 30, 0});
    ::chmod(QFile::encodeName(layout.primaryDirectory + QStringLiteral("/sudoers")).constData(),
            0644);
    record(RevisionSource::Monitor,
           actor(QStringLiteral("bob"), QStringLiteral("chmod"),
                 QStringLiteral("chmod 644 /etc/sudoers"), shell),
           1, {11, 12, 47});
    ::chmod(QFile::encodeName(layout.primaryDirectory + QStringLiteral("/sudoers")).constData(),
            0440);
    record(RevisionSource::Revert,
           actor(QStringLiteral("alice"), QStringLiteral("etc-manager"),
                 QStringLiteral("etc-manager"), {}),
           1, {11, 15, 3});
    etc.write(QStringLiteral("hosts"),
              "127.0.0.1\tlocalhost\n127.0.1.1\tatlas\n10.0.4.12\tdatabase.internal\n");
    record(RevisionSource::Monitor,
           actor(QStringLiteral("alice"), QStringLiteral("tee"),
                 QStringLiteral("tee -a /etc/hosts"), shell),
           0, {0, 0, 21});
    (void)repository.addTag(QStringLiteral("before-hardening"), *repository.head());
    QByteArray hardened = sshd;
    hardened.replace("PermitRootLogin yes", "PermitRootLogin no")
        .replace("PasswordAuthentication yes", "PasswordAuthentication no")
        .replace("X11Forwarding yes", "X11Forwarding no")
        .replace("MaxAuthTries 6", "MaxAuthTries 3");
    etc.write(QStringLiteral("ssh/sshd_config"), hardened);
    record(RevisionSource::Monitor,
           actor(QStringLiteral("alice"), QStringLiteral("vim"),
                 QStringLiteral("vim /etc/ssh/sshd_config"), shell),
           0, {0, 4, 52});

    ManagerService service(layout, runner, std::make_unique<DemoAttribution>(), journal);
    if (!service.initialize()) {
        qFatal("Cannot start the demonstration service");
    }
    service.startMonitoring();
    const DemoSystem site(base + QStringLiteral("/srv/website/config"));
    site.write(QStringLiteral("app.yaml"), "debug: false\n");
    if (!service.addDirectory(base + QStringLiteral("/srv/website/config"),
                              QStringLiteral("Website"), actor({}, {}, {}, {}))) {
        qFatal("Cannot add the demonstration directory");
    }

    Theme::apply(application, ThemeMode::Light);
    DemoClient client(service, base);
    AppContext context(client);
    MainWindow window(context);
    window.resize(1240, 780);
    window.show();
    context.refresh();
    settle();
    save(window, QStringLiteral("overview"));
    window.showPage(QStringLiteral("timeline"));
    window.timeline()->selectRow(0);
    save(window, QStringLiteral("timeline"));

    window.timeline()->panel()->revert();
    settle();
    for (auto* widget : QApplication::topLevelWidgets()) {
        if (auto* dialog = qobject_cast<RestoreDialog*>(widget)) {
            save(*dialog, QStringLiteral("revert"));
            dialog->reject();
        }
    }
    window.timeline()->view()->selectionModel()->select(window.timeline()->model()->index(7),
                                                        QItemSelectionModel::Select);
    save(window, QStringLiteral("compare"));
    // The change that contains /etc/shadow, with its protected content.
    window.timeline()->showUser(QStringLiteral("alice"));
    settle();
    for (int row = 0; row < window.timeline()->model()->rowCount(); ++row) {
        if (window.timeline()->model()->at(row).actor.process == QLatin1String("useradd")) {
            window.timeline()->selectRow(row);
            break;
        }
    }
    settle();
    auto* files =
        window.timeline()->panel()->findChild<QAbstractItemView*>(QStringLiteral("files"));
    files->setCurrentIndex(files->model()->index(1, 0));
    save(window, QStringLiteral("protected"));
    window.timeline()->clearFilters();
    window.showPage(QStringLiteral("directories"));
    save(window, QStringLiteral("directories"));
    window.showPage(QStringLiteral("settings"));
    save(window, QStringLiteral("settings"));

    Theme::apply(application, ThemeMode::Dark);
    window.showPage(QStringLiteral("overview"));
    save(window, QStringLiteral("overview-dark"));
    window.showPage(QStringLiteral("timeline"));
    window.timeline()->selectRow(0);
    save(window, QStringLiteral("timeline-dark"));
    Theme::apply(application, ThemeMode::Light);
    window.resize(560, 820);
    save(window, QStringLiteral("timeline-narrow"));
    window.showPage(QStringLiteral("overview"));
    save(window, QStringLiteral("overview-narrow"));
    window.resize(1240, 780);
    client.setAvailable(false);
    save(window, QStringLiteral("service-stopped"));
    AboutDialog about;
    about.show();
    save(about, QStringLiteral("about"));
    return 0;
}
