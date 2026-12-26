#include "gui/MainWindow.h"

#include "gui/Theme.h"
#include "gui/dialogs/Dialogs.h"
#include "gui/pages/DirectoriesPage.h"
#include "gui/pages/OverviewPage.h"
#include "gui/pages/SettingsPage.h"
#include "gui/pages/TimelinePage.h"
#include "gui/widgets/Widgets.h"

#include <QCloseEvent>
#include <QCoreApplication>
#include <QFile>
#include <QListWidget>
#include <QProcess>
#include <QSettings>
#include <QShortcut>
#include <QStackedWidget>
#include <QTimer>

namespace etcmgr {

using namespace std::chrono_literals;

MainWindow::MainWindow(AppContext& context, QWidget* parent)
    : QMainWindow(parent), m_context(context)
{
    setWindowTitle(tr("Etc Manager"));
    setMinimumSize(480, 420);
    auto* central = new QWidget;
    central->setObjectName(QStringLiteral("page"));
    auto* columns = new QHBoxLayout(central);
    columns->setContentsMargins(0, 0, 0, 0);
    columns->setSpacing(0);
    m_sidebar = createSidebar();
    columns->addWidget(m_sidebar);
    auto* main = new QVBoxLayout;
    main->setSpacing(0);
    main->addWidget(createBanner());
    m_stack = new QStackedWidget;
    main->addWidget(m_stack, 1);
    m_message = mutedLabel({});
    m_message->setContentsMargins(18, 8, 18, 8);
    m_message->hide();
    main->addWidget(m_message);
    columns->addLayout(main, 1);
    setCentralWidget(central);

    auto* overview = new OverviewPage(context);
    m_timeline = new TimelinePage(context);
    m_directoriesPage = new DirectoriesPage(context);
    auto* settings = new SettingsPage(context);
    addPage(QStringLiteral("overview"), tr("Overview"), overview);
    addPage(QStringLiteral("timeline"), tr("Timeline"), m_timeline);
    addPage(QStringLiteral("directories"), tr("Directories"), m_directoriesPage);
    addPage(QStringLiteral("settings"), tr("Settings"), settings);
    connect(m_navigation, &QListWidget::currentRowChanged, m_stack,
            &QStackedWidget::setCurrentIndex);

    // Each element of the overview leads to the corresponding part of the timeline.
    const auto openTimeline = [this](auto method) {
        return [this, method](const auto& value) {
            (m_timeline->*method)(value);
            showPage(QStringLiteral("timeline"));
        };
    };
    connect(overview, &OverviewPage::userSelected, this, openTimeline(&TimelinePage::showUser));
    connect(overview, &OverviewPage::processSelected, this,
            openTimeline(&TimelinePage::showProcess));
    connect(overview, &OverviewPage::pathSelected, this, openTimeline(&TimelinePage::showPath));
    connect(overview, &OverviewPage::daySelected, this, openTimeline(&TimelinePage::showDay));
    connect(overview, &OverviewPage::revisionSelected, this,
            [this](const QString& id) { showRevision(m_context.directoryId(), id); });
    connect(m_directoriesPage, &DirectoriesPage::timelineRequested, this,
            [this](const QString& id) {
                m_context.selectDirectory(id);
                showPage(QStringLiteral("timeline"));
            });
    connect(m_timeline, &TimelinePage::messageRequested, this, &MainWindow::showMessage);
    connect(m_directoriesPage, &DirectoriesPage::messageRequested, this, &MainWindow::showMessage);
    connect(settings, &SettingsPage::messageRequested, this, &MainWindow::showMessage);
    connect(settings, &SettingsPage::themeChanged, this, &MainWindow::themeChanged);
    connect(settings, &SettingsPage::preferencesChanged, this, &MainWindow::preferencesChanged);
    connect(&context, &AppContext::statusChanged, this, [this] {
        updateDirectories();
        updateBanner();
    });
    connect(&context, &AppContext::directorySelected, this, &MainWindow::updateDirectories);
    connect(&context, &AppContext::availabilityChanged, this, &MainWindow::updateBanner);
    connect(new QShortcut(QKeySequence::Quit, this), &QShortcut::activated, qApp,
            &QCoreApplication::quit);

    m_navigation->setCurrentRow(0);
    updateDirectories();
    updateBanner();
    if (!restoreGeometry(QSettings().value(QStringLiteral("geometry")).toByteArray())) {
        resize(1240, 780);
    }
}

QWidget* MainWindow::createSidebar()
{
    auto* sidebar = new QFrame;
    sidebar->setObjectName(QStringLiteral("sidebar"));
    auto* layout = new QVBoxLayout(sidebar);
    layout->setContentsMargins(0, 16, 0, 12);
    layout->setSpacing(8);
    m_brand = new QLabel(tr("Etc Manager"));
    m_brand->setObjectName(QStringLiteral("cardTitle"));
    m_brand->setContentsMargins(20, 0, 0, 0);
    layout->addWidget(m_brand);

    auto* selector = new QHBoxLayout;
    selector->setContentsMargins(12, 0, 12, 4);
    m_directories = new CalmComboBox;
    m_directories->setObjectName(QStringLiteral("directories"));
    m_directories->setAccessibleName(tr("Monitored directory"));
    m_directories->setToolTip(tr("Directory displayed by the overview and the timeline"));
    m_directories->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    connect(m_directories, &QComboBox::activated, this,
            [this] { m_context.selectDirectory(m_directories->currentData().toString()); });
    selector->addWidget(m_directories);
    layout->addLayout(selector);

    m_navigation = new QListWidget;
    m_navigation->setIconSize({20, 20});
    m_navigation->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_navigation->setAccessibleName(tr("Navigation"));
    layout->addWidget(m_navigation, 1);

    m_about =
        iconButton(QStringLiteral("about"), tr("About"), tr("Version, license and project page"));
    m_about->setObjectName(QStringLiteral("aboutButton"));
    m_about->setIconSize({20, 20});
    connect(m_about, &QToolButton::clicked, this, &MainWindow::openAbout);
    auto* row = new QHBoxLayout;
    row->setContentsMargins(12, 0, 8, 0);
    row->addWidget(m_about);
    row->addStretch();
    layout->addLayout(row);
    return sidebar;
}

QWidget* MainWindow::createBanner()
{
    m_banner = new QWidget;
    auto* outer = new QVBoxLayout(m_banner);
    outer->setContentsMargins(18, 12, 18, 12);
    auto* frame = new QFrame;
    frame->setObjectName(QStringLiteral("banner"));
    auto* layout = new QHBoxLayout(frame);
    layout->setContentsMargins(14, 8, 8, 8);
    m_bannerText = textLabel({});
    layout->addWidget(m_bannerText, 1);
    m_bannerAction = primaryButton(tr("Start the service"));
    connect(m_bannerAction, &QPushButton::clicked, this, &MainWindow::startService);
    layout->addWidget(m_bannerAction);
    outer->addWidget(frame);
    return m_banner;
}

void MainWindow::addPage(const QString& id, const QString& title, QWidget* page)
{
    m_ids.append(id);
    m_titles.append(title);
    auto* item = new QListWidgetItem(Theme::icon(id), title, m_navigation);
    item->setToolTip(title);
    m_stack->addWidget(page);
}

void MainWindow::showPage(const QString& id)
{
    if (const auto index = m_ids.indexOf(id); index >= 0) {
        m_navigation->setCurrentRow(static_cast<int>(index));
    }
}

void MainWindow::showRevision(const QString& directory, const QString& id)
{
    if (!directory.isEmpty()) {
        m_context.selectDirectory(directory);
    }
    m_timeline->clearFilters();
    m_timeline->selectRevision(id);
    showPage(QStringLiteral("timeline"));
}

void MainWindow::updateDirectories()
{
    m_directories->clear();
    for (const auto& entry : m_context.status().directories) {
        m_directories->addItem(Theme::icon(QStringLiteral("directories")), entry.directory.name,
                               entry.directory.id);
    }
    m_directories->setCurrentIndex(m_directories->findData(m_context.directoryId()));
}

void MainWindow::updateBanner()
{
    QString text;
    if (!m_context.isAvailable()) {
        text = tr("The monitoring service is not running: changes are not recorded.");
    } else {
        for (const auto& entry : m_context.status().directories) {
            if (!entry.problem.isEmpty()) {
                text = tr("%1: %2").arg(entry.directory.path, entry.problem);
                break;
            }
        }
    }
    m_bannerText->setText(text);
    m_bannerAction->setVisible(!m_context.isAvailable());
    m_banner->setVisible(!text.isEmpty());
}

void MainWindow::startService()
{
    // Both service managers ask for the password through polkit.
    const bool systemd = QFile::exists(QStringLiteral("/run/systemd/system"));
    const QString program = systemd ? QStringLiteral("systemctl") : QStringLiteral("pkexec");
    const QStringList arguments =
        systemd ? QStringList{QStringLiteral("start"), QStringLiteral("etc-managerd.service")}
                : QStringList{QStringLiteral("rc-service"), QStringLiteral("etc-managerd"),
                              QStringLiteral("start")};
    auto* process = new QProcess(this);
    m_bannerAction->setEnabled(false);
    const auto finish = [this, process](const QString& problem) {
        process->deleteLater();
        m_bannerAction->setEnabled(true);
        if (!problem.isEmpty() && !m_context.isAvailable()) {
            showError(this, {ErrorCode::Process, tr("The service could not be started."), problem});
        }
    };
    connect(process, &QProcess::finished, this, [process, finish](int code) {
        finish(code == 0 ? QString()
                         : QString::fromLocal8Bit(process->readAllStandardError()).trimmed());
    });
    connect(process, &QProcess::errorOccurred, this,
            [process, finish](QProcess::ProcessError error) {
                if (error == QProcess::FailedToStart) {
                    finish(process->errorString());
                }
            });
    process->start(program, arguments);
}

void MainWindow::present()
{
    show();
    setWindowState(windowState() & ~Qt::WindowMinimized);
    raise();
    activateWindow();
}

void MainWindow::openAbout()
{
    AboutDialog(this).exec();
}

void MainWindow::addDirectory()
{
    showPage(QStringLiteral("directories"));
    m_directoriesPage->addDirectory();
}

void MainWindow::showMessage(const QString& text)
{
    m_message->setText(text);
    m_message->show();
    QTimer::singleShot(8s, m_message, [this, text] {
        if (m_message->text() == text) {
            m_message->hide();
        }
    });
}

void MainWindow::setCompact(bool compact)
{
    m_sidebar->setFixedWidth(compact ? 60 : 210);
    m_brand->setVisible(!compact);
    m_directories->setVisible(!compact);
    m_about->setToolButtonStyle(compact ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
    for (int i = 0; i < m_navigation->count(); ++i) {
        m_navigation->item(i)->setText(compact ? QString() : m_titles.at(i));
    }
}

void MainWindow::resizeEvent(QResizeEvent* event)
{
    QMainWindow::resizeEvent(event);
    setCompact(event->size().width() < 900);
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    QSettings().setValue(QStringLiteral("geometry"), saveGeometry());
    if (m_hideOnClose) {
        hide();
        event->ignore();
        return;
    }
    event->accept();
    QCoreApplication::quit();
}

} // namespace etcmgr
