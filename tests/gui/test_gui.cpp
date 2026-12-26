// Windows and dialogs, on the offscreen platform with a local service.
#include "TestSupport.h"

#include "client/LocalClient.h"
#include "gui/ExternalDiff.h"
#include "gui/MainWindow.h"
#include "gui/Preferences.h"
#include "gui/SingleInstance.h"
#include "gui/Theme.h"
#include "gui/TrayController.h"
#include "gui/dialogs/Dialogs.h"
#include "gui/pages/TimelinePage.h"
#include "gui/widgets/ActivityChart.h"
#include "gui/widgets/DiffView.h"
#include "gui/widgets/Widgets.h"

#include <QApplication>
#include <QComboBox>
#include <QLineEdit>
#include <QListView>
#include <QPlainTextEdit>
#include <QSettings>
#include <QSignalSpy>
#include <QTextBlock>
#include <QToolButton>
#include <QTreeWidget>

using namespace etcmgr;
using namespace etcmgr::testing_support;

class GuiTest : public TreeTest
{
protected:
    void SetUp() override
    {
        TreeTest::SetUp();
        QSettings().clear();
        write(QStringLiteral("hosts"), "127.0.0.1 localhost\n");
        write(QStringLiteral("shadow"), "root:x\n", 0600);
        service = std::make_unique<ManagerService>(
            layout, runner, std::make_unique<NullAttributionSource>(), journal);
        ASSERT_EQ(errorOf(service->initialize()), "success");
        id = service->status().directories.first().directory.id;
        change(QStringLiteral("hosts"), "127.0.0.1 server\n", QStringLiteral("alice"));
        change(QStringLiteral("shadow"), "root:y\n", QStringLiteral("bob"));
        client = std::make_unique<LocalClient>(*service);
        context = std::make_unique<AppContext>(*client);
        window = std::make_unique<MainWindow>(*context);
        window->resize(1200, 760);
        window->show();
        context->refresh();
        ASSERT_TRUE(wait([&] { return model()->rowCount() == 3; }));
    }

    void change(const QString& path, const QByteArray& content, const QString& user)
    {
        write(path, content, mode(path) == 0 ? 0644 : mode(path));
        journal->record(at(path), makeActor(user, QStringLiteral("vim")));
        ASSERT_TRUE(service->snapshot(id, {}, {}));
    }

    template <typename Condition> static bool wait(Condition condition)
    {
        return QTest::qWaitFor(condition, 5000);
    }

    [[nodiscard]] TimelineModel* model() const { return window->timeline()->model(); }
    [[nodiscard]] RevisionPanel* panel() const { return window->timeline()->panel(); }

    /// Selects the change of a user and waits for its files.
    void open(int row)
    {
        window->showPage(QStringLiteral("timeline"));
        window->timeline()->selectRow(row);
        ASSERT_TRUE(wait([&] { return panel()->fileList()->topLevelItemCount() > 0; }));
    }

    template <typename Dialog> Dialog* dialog() const
    {
        for (auto* widget : QApplication::topLevelWidgets()) {
            if (auto* found = qobject_cast<Dialog*>(widget); found && found->isVisible()) {
                return found;
            }
        }
        return nullptr;
    }

    [[nodiscard]] static bool contains(const DiffView* view, const QString& text)
    {
        return view->toPlainText().contains(text);
    }

    std::unique_ptr<ManagerService> service;
    std::unique_ptr<LocalClient> client;
    std::unique_ptr<AppContext> context;
    std::unique_ptr<MainWindow> window;
    QString id;
};

TEST_F(GuiTest, ShowsTheAuthorAndTheDifference)
{
    open(1);
    EXPECT_EQ(panel()->currentPath(), QStringLiteral("hosts"));
    EXPECT_TRUE(
        wait([&] { return contains(panel()->diffView(), QStringLiteral("+ 127.0.0.1 server")); }));
    bool found = false;
    for (const auto* label : panel()->findChildren<QLabel*>()) {
        found = found || label->text().contains(QStringLiteral("alice with vim"));
    }
    EXPECT_TRUE(found);
}

TEST_F(GuiTest, HidesProtectedContentUntilRequested)
{
    open(0);
    EXPECT_EQ(panel()->currentPath(), QStringLiteral("shadow"));
    QTest::qWait(100);
    EXPECT_FALSE(contains(panel()->diffView(), QStringLiteral("root:y")));
    for (auto* button : panel()->findChildren<QPushButton*>()) {
        if (button->isVisible() && button->text().startsWith(QStringLiteral("Show the content"))) {
            button->click();
        }
    }
    EXPECT_TRUE(wait([&] { return contains(panel()->diffView(), QStringLiteral("+ root:y")); }));
}

TEST_F(GuiTest, FiltersTheTimeline)
{
    window->timeline()->showUser(QStringLiteral("alice"));
    EXPECT_TRUE(wait([&] { return model()->rowCount() == 1; }));
    window->timeline()->clearFilters();
    EXPECT_TRUE(wait([&] { return model()->rowCount() == 3; }));
    auto* search = window->findChild<QLineEdit*>(QStringLiteral("search"));
    ASSERT_NE(search, nullptr);
    search->setText(QStringLiteral("shadow"));
    EXPECT_TRUE(wait([&] { return model()->rowCount() == 1; }));
    window->timeline()->showDay(QDate::currentDate());
    EXPECT_TRUE(wait([&] { return model()->filter().until.isValid(); }));
}

TEST_F(GuiTest, ComparesTwoRevisions)
{
    open(0);
    auto* selection = window->timeline()->view()->selectionModel();
    selection->select(model()->index(2), QItemSelectionModel::Select);
    EXPECT_TRUE(wait([&] { return panel()->fileList()->topLevelItemCount() == 2; }));
}

TEST_F(GuiTest, NewChangesKeepTheSelection)
{
    open(1);
    const QString selected = model()->at(1).id;
    change(QStringLiteral("hosts"), "127.0.0.1 other\n", QStringLiteral("carol"));
    EXPECT_TRUE(wait([&] { return model()->rowCount() == 4; }));
    const auto rows = window->timeline()->view()->selectionModel()->selectedIndexes();
    ASSERT_EQ(rows.size(), 1);
    EXPECT_EQ(model()->at(rows.first().row()).id, selected);
}

TEST_F(GuiTest, RevertsAfterAPreview)
{
    open(1);
    panel()->revert();
    auto* restore = dialog<RestoreDialog>();
    ASSERT_NE(restore, nullptr);
    auto* view = restore->findChild<DiffView*>();
    ASSERT_TRUE(wait([&] { return contains(view, QStringLiteral("+ 127.0.0.1 localhost")); }));
    EXPECT_EQ(read(QStringLiteral("hosts")), "127.0.0.1 server\n");
    for (auto* button : restore->findChildren<QPushButton*>()) {
        if (button->text() == QStringLiteral("Revert")) {
            button->click();
        }
    }
    EXPECT_TRUE(wait([&] { return read(QStringLiteral("hosts")) == "127.0.0.1 localhost\n"; }));
    EXPECT_TRUE(wait([&] { return model()->at(0).source == RevisionSource::Revert; }));
}

TEST_F(GuiTest, ExplainsAConflict)
{
    change(QStringLiteral("hosts"), "something else\n", QStringLiteral("carol"));
    ASSERT_TRUE(wait([&] { return model()->rowCount() == 4; }));
    open(2);
    panel()->revert();
    auto* restore = dialog<RestoreDialog>();
    ASSERT_NE(restore, nullptr);
    auto* view = restore->findChild<DiffView*>();
    EXPECT_TRUE(wait([&] { return contains(view, QStringLiteral("hosts")); }));
    for (auto* button : restore->findChildren<QPushButton*>()) {
        if (button->text() == QStringLiteral("Revert")) {
            EXPECT_FALSE(button->isEnabled());
        }
    }
    restore->reject();
}

TEST_F(GuiTest, AddsADirectory)
{
    const QString other = base + QStringLiteral("/site");
    ASSERT_TRUE(QDir().mkpath(other));
    window->addDirectory();
    auto* add = dialog<AddDirectoryDialog>();
    ASSERT_NE(add, nullptr);
    auto* path = add->findChild<QLineEdit*>(QStringLiteral("directoryPath"));
    auto* button = add->findChild<QPushButton*>(QStringLiteral("addDirectory"));
    path->setText(QStringLiteral("relative"));
    EXPECT_FALSE(button->isEnabled());
    path->setText(QStringLiteral("/proc"));
    button->click();
    ASSERT_TRUE(wait([&] { return button->isEnabled(); })); // Refused: the dialog stays open.
    EXPECT_EQ(service->status().directories.size(), 1);
    path->setText(other);
    button->click();
    EXPECT_TRUE(wait([&] { return service->status().directories.size() == 2; }));
    EXPECT_TRUE(wait([&] { return context->directory().path == other; }));
}

TEST_F(GuiTest, AppliesTheServiceSettings)
{
    auto* exclusions = window->findChild<QPlainTextEdit*>(QStringLiteral("exclusions"));
    auto* apply = window->findChild<QPushButton*>(QStringLiteral("applySettings"));
    EXPECT_FALSE(apply->isEnabled());
    exclusions->appendPlainText(QStringLiteral("*.bak"));
    EXPECT_TRUE(apply->isEnabled());
    context->refresh(); // An edition in progress survives a refresh.
    QTest::qWait(100);
    EXPECT_TRUE(exclusions->toPlainText().contains(QStringLiteral("*.bak")));
    apply->click();
    EXPECT_TRUE(wait(
        [&] { return service->status().settings.exclusions.contains(QStringLiteral("*.bak")); }));
}

TEST_F(GuiTest, AdaptsToNarrowWindows)
{
    window->showPage(QStringLiteral("timeline"));
    QTest::qWait(20);
    EXPECT_EQ(window->timeline()->orientation(), Qt::Horizontal);
    auto* directories = window->findChild<QComboBox*>(QStringLiteral("directories"));
    EXPECT_TRUE(directories->isVisible());
    window->resize(500, 700);
    QTest::qWait(20);
    EXPECT_EQ(window->timeline()->orientation(), Qt::Vertical);
    EXPECT_FALSE(directories->isVisible());
    EXPECT_LE(window->width(), 500);
}

TEST_F(GuiTest, ReportsAStoppedService)
{
    const auto visibleStart = [&] {
        for (const auto* button : window->findChildren<QPushButton*>()) {
            if (button->text() == QStringLiteral("Start the service") && button->isVisible()) {
                return true;
            }
        }
        return false;
    };
    EXPECT_FALSE(visibleStart());
    client->setAvailable(false);
    EXPECT_TRUE(visibleStart());
    client->setAvailable(true);
    EXPECT_FALSE(visibleStart());
}

TEST_F(GuiTest, EveryPageOpens)
{
    for (const auto& page : window->pageIds()) {
        window->showPage(page);
        QTest::qWait(20);
        EXPECT_FALSE(window->grab().isNull());
    }
}

TEST_F(GuiTest, TheThemeChangesAtRunTime)
{
    open(1);
    Theme::apply(*qApp, ThemeMode::Dark);
    QTest::qWait(20);
    EXPECT_TRUE(Theme::isDark());
    EXPECT_FALSE(window->grab().isNull());
    Theme::apply(*qApp, ThemeMode::Light);
}

TEST(AboutDialog, ShowsTheLicenseAndTheAddress)
{
    AboutDialog about;
    const auto* license = about.findChild<QPlainTextEdit*>(QStringLiteral("licenseText"));
    ASSERT_NE(license, nullptr);
    EXPECT_TRUE(license->toPlainText().startsWith(QStringLiteral("MIT License")));
    EXPECT_TRUE(about.findChild<QLabel*>(QStringLiteral("projectLink"))
                    ->text()
                    .contains(QLatin1String(kProjectUrl)));
}

TEST(RestoreDialog, KnowsTheCriticalFiles)
{
    for (const auto* path :
         {"passwd", "sudoers", "sudoers.d/admin", "fstab", "pam.d/login", "ssh/sshd_config"}) {
        EXPECT_TRUE(RestoreDialog::isCritical(QLatin1String(path))) << path;
    }
    EXPECT_FALSE(RestoreDialog::isCritical(QStringLiteral("hosts")));
    EXPECT_FALSE(RestoreDialog::isCritical(QStringLiteral("app/passwd")));
}

class ExternalDiffTest : public TreeTest
{
protected:
    /// Installs a fake tool that copies what it receives.
    void install(const QString& name)
    {
        write(QStringLiteral("bin/") + name,
              "#!/bin/sh\necho \"$1|$2\" > '" + QFile::encodeName(base) +
                  "/arguments'\n"
                  "cp -r \"$1\" '" +
                  QFile::encodeName(base) +
                  "/left'\n"
                  "cp -r \"$2\" '" +
                  QFile::encodeName(base) + "/right'\n",
              0755);
    }
    [[nodiscard]] QByteArray result(const QString& path) const
    {
        QFile file(base + QLatin1Char('/') + path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("<missing>");
    }
    [[nodiscard]] QList<ComparisonTool> tools() const
    {
        return ExternalDiff::availableTools({at(QStringLiteral("bin"))});
    }
};

TEST_F(ExternalDiffTest, DetectsAndSelectsTheTools)
{
    EXPECT_TRUE(tools().isEmpty());
    EXPECT_TRUE(ExternalDiff::selectTool({}, QStringLiteral("meld")).program.isEmpty());
    install(QStringLiteral("kdiff3"));
    EXPECT_EQ(ExternalDiff::selectTool(tools(), QStringLiteral("meld")).id,
              QStringLiteral("kdiff3"));
    install(QStringLiteral("meld"));
    EXPECT_EQ(ExternalDiff::selectTool(tools(), {}).id, QStringLiteral("meld"));
    EXPECT_EQ(ExternalDiff::selectTool(tools(), QStringLiteral("kdiff3")).id,
              QStringLiteral("kdiff3"));
}

TEST_F(ExternalDiffTest, OpensOneFileThenCleansUp)
{
    install(QStringLiteral("meld"));
    ExternalDiff diff;
    QSignalSpy finished(&diff, &ExternalDiff::finished);
    ASSERT_EQ(errorOf(diff.open(tools().first(), {{QStringLiteral("ssh/config"), "old", "new"}},
                                QStringLiteral("a"), QStringLiteral("b"))),
              "success");
    ASSERT_TRUE(finished.wait(5000));
    EXPECT_EQ(result(QStringLiteral("left")), "old");
    EXPECT_EQ(result(QStringLiteral("right")), "new");
    const QString left =
        QString::fromUtf8(result(QStringLiteral("arguments"))).section(QLatin1Char('|'), 0, 0);
    EXPECT_TRUE(left.endsWith(QStringLiteral("/before-a/ssh/config")));
    EXPECT_FALSE(QFile::exists(left));
}

TEST_F(ExternalDiffTest, OpensSeveralFilesAsDirectories)
{
    install(QStringLiteral("meld"));
    ExternalDiff diff;
    QSignalSpy finished(&diff, &ExternalDiff::finished);
    ASSERT_TRUE(diff.open(tools().first(),
                          {{QStringLiteral("a"), "1", "2"}, {QStringLiteral("d/b"), "3", "4"}},
                          QStringLiteral("x"), QStringLiteral("y")));
    ASSERT_TRUE(finished.wait(5000));
    EXPECT_EQ(result(QStringLiteral("left/d/b")), "3");
    EXPECT_EQ(result(QStringLiteral("right/a")), "2");
}

TEST_F(ExternalDiffTest, RefusesUnsafePathsAndMissingTools)
{
    install(QStringLiteral("meld"));
    ExternalDiff diff;
    for (const auto* path : {"../x", "/etc/x", "a/../../x", ""}) {
        EXPECT_FALSE(diff.open(tools().first(), {{QLatin1String(path), "", ""}},
                               QStringLiteral("a"), QStringLiteral("b")))
            << path;
    }
    EXPECT_FALSE(diff.open(tools().first(), {}, QStringLiteral("a"), QStringLiteral("b")));
    const ComparisonTool missing{QStringLiteral("x"), QStringLiteral("X"),
                                 at(QStringLiteral("none"))};
    EXPECT_FALSE(diff.open(missing, {{QStringLiteral("a"), "", ""}}, QStringLiteral("a"),
                           QStringLiteral("b")));
}

TEST(DiffViewWidget, ColorsTheLines)
{
    DiffView view;
    view.setDiff(QStringLiteral("@@ -1 +1 @@\n-a\n+b\n"), true);
    EXPECT_EQ(view.lines().size(), 4);
    EXPECT_EQ(view.blockCount(), 4);
    EXPECT_EQ(view.document()->findBlockByNumber(2).blockFormat().background().color(),
              Theme::colors().addedLine);
    view.setMessage(QStringLiteral("nothing"));
    EXPECT_EQ(view.toPlainText(), QStringLiteral("nothing"));
}

TEST(Charts, AcceptEmptyAndLargeValues)
{
    ActivityChart activity;
    activity.resize(300, 170);
    EXPECT_FALSE(activity.grab().isNull());
    activity.setDays({{QStringLiteral("2026-01-01"), 0}, {QStringLiteral("2026-01-02"), 123456}});
    EXPECT_FALSE(activity.grab().isNull());
    QSignalSpy day(&activity, &ActivityChart::daySelected);
    QTest::mouseClick(&activity, Qt::LeftButton, {}, QPoint(280, 80));
    ASSERT_EQ(day.count(), 1);
    EXPECT_EQ(day.first().first().toDate(), QDate(2026, 1, 2));

    RankingChart ranking;
    ranking.setItems({{QStringLiteral("alice"), 3}, {QStringLiteral("bob"), 1}});
    ranking.resize(ranking.sizeHint());
    QSignalSpy item(&ranking, &RankingChart::itemSelected);
    QTest::mouseClick(&ranking, Qt::LeftButton, {}, QPoint(10, 40));
    ASSERT_EQ(item.count(), 1);
    EXPECT_EQ(item.first().first().toString(), QStringLiteral("bob"));
}

TEST(FlowLayout, WrapsToTheNextLine)
{
    QWidget widget;
    auto* layout = new FlowLayout(&widget, 0);
    layout->setContentsMargins(0, 0, 0, 0);
    for (int i = 0; i < 3; ++i) {
        auto* item = new QWidget;
        item->setFixedSize(50, 20);
        layout->addWidget(item);
    }
    EXPECT_EQ(layout->heightForWidth(150), 20);
    EXPECT_EQ(layout->heightForWidth(100), 40);
    EXPECT_EQ(layout->heightForWidth(10), 60);
}

TEST(TrayController, DescribesTheChanges)
{
    Revision revision;
    revision.subject = QStringLiteral("Modify hosts");
    revision.source = RevisionSource::Monitor;
    revision.actor = makeActor(QStringLiteral("alice"), QStringLiteral("vim"));
    EXPECT_TRUE(TrayController::describe({}).isEmpty());
    EXPECT_EQ(TrayController::describe({revision}), QStringLiteral("Modify hosts\nalice with vim"));
    EXPECT_TRUE(
        TrayController::describe({revision, revision}).startsWith(QStringLiteral("2 changes")));
}

TEST(Autostart, CreatesAndDeletesTheEntry)
{
    ASSERT_TRUE(Autostart::setEnabled(true, QStringLiteral("/opt/my app/etc-manager")));
    EXPECT_TRUE(Autostart::isEnabled());
    QFile file(Autostart::filePath());
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    EXPECT_TRUE(file.readAll().contains("Exec=\"/opt/my app/etc-manager\" --tray"));
    ASSERT_TRUE(Autostart::setEnabled(false, {}));
    EXPECT_FALSE(Autostart::isEnabled());
    EXPECT_TRUE(Autostart::setEnabled(false, {}));
}

TEST(SingleInstance, ActivatesTheFirstOne)
{
    const QString name =
        QStringLiteral("etc-manager-test-%1").arg(QCoreApplication::applicationPid());
    SingleInstance first(name);
    ASSERT_TRUE(first.acquire(true));
    QSignalSpy activated(&first, &SingleInstance::activationRequested);
    SingleInstance second(name);
    EXPECT_FALSE(second.acquire(true));
    EXPECT_TRUE(activated.count() == 1 || activated.wait(2000));
}
