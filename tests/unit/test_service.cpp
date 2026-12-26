// Service facade, configuration, requests and authorization.
#include "TestSupport.h"

#include "daemon/PolkitAuthorizer.h"

#include <QJsonDocument>
#include <QSignalSpy>

using namespace etcmgr;
using namespace etcmgr::testing_support;

class ServiceTest : public TreeTest
{
protected:
    void SetUp() override
    {
        TreeTest::SetUp();
        write(QStringLiteral("hosts"), "127.0.0.1\n");
        write(QStringLiteral("shadow"), "root:x\n", 0600);
    }

    std::unique_ptr<ManagerService> create()
    {
        auto service = std::make_unique<ManagerService>(
            layout, runner, std::make_unique<NullAttributionSource>(), journal);
        EXPECT_EQ(errorOf(service->initialize()), "success");
        id = service->status().directories.value(0).directory.id;
        return service;
    }

    QString id;
    Actor alice = makeActor(QStringLiteral("alice"), QStringLiteral("etc-manager"));
};

TEST_F(ServiceTest, CreatesTheRepositoryInTheDirectory)
{
    const auto service = create();
    const auto status = service->status();
    ASSERT_EQ(status.directories.size(), 1);
    EXPECT_EQ(status.directories.first().directory.gitDir, at(QStringLiteral(".git")));
    EXPECT_EQ(status.directories.first().trackedFiles, 2);
    EXPECT_EQ(status.directories.first().revisions, 1);
    EXPECT_TRUE(ConfigStore(layout.configFile).load());
}

TEST_F(ServiceTest, NeverTouchesAnExistingRepository)
{
    ASSERT_TRUE(runChecked(*runner, {QStringLiteral("git"), {QStringLiteral("init"), root}}));
    QFile config(at(QStringLiteral(".git/config")));
    ASSERT_TRUE(config.open(QIODevice::ReadOnly));
    const QByteArray before = config.readAll();
    config.close();
    const auto service = create();
    EXPECT_EQ(service->status().directories.first().directory.gitDir,
              layout.repositoriesDirectory() + QLatin1Char('/') + id + QStringLiteral(".git"));
    ASSERT_TRUE(config.open(QIODevice::ReadOnly));
    EXPECT_EQ(config.readAll(), before);
    EXPECT_TRUE(QDir(at(QStringLiteral(".git/refs/heads"))).isEmpty());
}

TEST_F(ServiceTest, RecordsWhatChangedWhileStopped)
{
    create().reset();
    write(QStringLiteral("hosts"), "changed\n");
    const auto service = create();
    const auto log = service->log(id, {}).value();
    ASSERT_EQ(log.size(), 2);
    EXPECT_EQ(log.first().source, RevisionSource::Offline);
}

TEST_F(ServiceTest, MonitorsAndSignalsTheChanges)
{
    const auto service = create();
    ASSERT_TRUE(service->configure({.quietSeconds = 1}, alice));
    service->startMonitoring();
    EXPECT_TRUE(service->status().directories.first().watching);
    EXPECT_FALSE(service->status().attribution);
    EXPECT_FALSE(service->status().attributionDetail.isEmpty());
    QSignalSpy recorded(service.get(), &ManagerService::revisionRecorded);
    write(QStringLiteral("hosts"), "new\n");
    ASSERT_TRUE(recorded.wait(5000));
    EXPECT_EQ(recorded.first().at(1).value<Revision>().subject, QStringLiteral("Modify hosts"));
}

TEST_F(ServiceTest, RevertsWithItsAuthor)
{
    const auto service = create();
    write(QStringLiteral("hosts"), "bad\n");
    const auto changed = service->snapshot(id, {}, alice).value();
    ASSERT_EQ(changed.size(), 1);
    const auto reverted = service->execute(id, changed.first().id, {}, true, alice);
    ASSERT_EQ(errorOf(reverted), "success");
    EXPECT_EQ(reverted->source, RevisionSource::Revert);
    EXPECT_EQ(reverted->target, changed.first().id);
    EXPECT_EQ(reverted->actor.displayUser(), QStringLiteral("alice"));
    EXPECT_EQ(read(QStringLiteral("hosts")), "127.0.0.1\n");
}

TEST_F(ServiceTest, SavesPendingChangesBeforeARestore)
{
    const auto service = create();
    const QString baseline = service->log(id, {})->first().id;
    write(QStringLiteral("hosts"), "not recorded yet\n");
    ASSERT_TRUE(service->execute(id, baseline, {QStringLiteral("hosts")}, false, alice));
    const auto log = service->log(id, {}).value();
    ASSERT_EQ(log.size(), 3); // The baseline, the pending change and the restore.
    EXPECT_EQ(log.at(0).source, RevisionSource::Restore);
    EXPECT_TRUE(service->diff(id, baseline, log.at(1).id, QStringLiteral("hosts"))
                    ->contains("+not recorded yet"));
}

TEST_F(ServiceTest, MarksAMomentWithANote)
{
    const auto service = create();
    const auto revisions = service->snapshot(id, QStringLiteral("Before the upgrade"), alice);
    ASSERT_TRUE(revisions);
    ASSERT_EQ(revisions->size(), 1);
    EXPECT_EQ(service->log(id, {})->first().note, QStringLiteral("Before the upgrade"));
    EXPECT_TRUE(service->snapshot(id, {}, alice)->isEmpty());
}

TEST_F(ServiceTest, AddsAndRemovesDirectories)
{
    const auto service = create();
    const QString other = base + QStringLiteral("/site");
    ASSERT_TRUE(QDir().mkpath(other));
    const auto added = service->addDirectory(other, QStringLiteral("Site"), alice);
    ASSERT_EQ(errorOf(added), "success");
    EXPECT_TRUE(added->gitDir.startsWith(layout.repositoriesDirectory()));
    EXPECT_FALSE(QFile::exists(other + QStringLiteral("/.git")));
    EXPECT_EQ(service->addDirectory(other, {}, alice).error().code, ErrorCode::Conflict);
    EXPECT_EQ(ConfigStore(layout.configFile).load()->directories.size(), 2);

    EXPECT_TRUE(service->removeDirectory(added->id, false, alice));
    EXPECT_TRUE(QFile::exists(added->gitDir));
    // The history continues when the directory is added again.
    ASSERT_TRUE(service->addDirectory(other, {}, alice));
    EXPECT_TRUE(service->removeDirectory(added->id, true, alice));
    EXPECT_FALSE(QFile::exists(added->gitDir));
    EXPECT_FALSE(service->removeDirectory(added->id, true, alice));
}

TEST_F(ServiceTest, ComputesStatistics)
{
    const auto service = create();
    write(QStringLiteral("hosts"), "1\n");
    journal->record(at(QStringLiteral("hosts")),
                    makeActor(QStringLiteral("bob"), QStringLiteral("vim")));
    ASSERT_TRUE(service->snapshot(id, {}, alice));
    const auto statistics = service->statistics(id, 7).value();
    EXPECT_EQ(statistics.total, 1);
    ASSERT_EQ(statistics.days.size(), 7);
    EXPECT_EQ(statistics.days.last().second, 1);
    EXPECT_EQ(statistics.users, (Statistics::Counter{{QStringLiteral("bob"), 1}}));
    EXPECT_EQ(statistics.files, (Statistics::Counter{{QStringLiteral("hosts"), 1}}));
}

TEST_F(ServiceTest, AFileProtectedLaterIsSensitiveEverywhere)
{
    const auto service = create();
    write(QStringLiteral("hosts"), "secret\n");
    const QString leaked = service->snapshot(id, {}, alice)->last().id;
    const QString before = service->revision(id, leaked)->parent();
    EXPECT_FALSE(service->changes(id, before, leaked)->first().sensitive);
    ASSERT_EQ(::chmod(QFile::encodeName(at(QStringLiteral("hosts"))).constData(), 0600), 0);
    ASSERT_TRUE(service->snapshot(id, {}, alice));
    EXPECT_TRUE(service->changes(id, before, leaked)->first().sensitive);
}

TEST_F(ServiceTest, ReportsADamagedConfiguration)
{
    create().reset();
    for (const QByteArray content : {"{", "[]", R"({"settings":{"quietSeconds":0}})",
                                     R"({"directories":[{"id":"x","path":"relative"}]})"}) {
        QFile file(layout.configFile);
        ASSERT_TRUE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(content);
        file.close();
        ManagerService service(layout, runner, std::make_unique<NullAttributionSource>(), journal);
        EXPECT_FALSE(service.initialize()) << content.toStdString();
    }
}

TEST_F(ServiceTest, AMissingDirectoryDoesNotStopTheOthers)
{
    auto service = create();
    const QString other = base + QStringLiteral("/disk");
    ASSERT_TRUE(QDir().mkpath(other));
    ASSERT_TRUE(service->addDirectory(other, {}, alice));
    service.reset();
    ASSERT_TRUE(QDir(other).removeRecursively());
    service = create();
    const auto status = service->status();
    ASSERT_EQ(status.directories.size(), 2);
    EXPECT_TRUE(status.directories.at(0).problem.isEmpty());
    EXPECT_FALSE(status.directories.at(1).problem.isEmpty());
}

// ---- Requests ----

/// Remembers the permission and answers as configured.
class FakeAuthorizer final : public IAuthorizer
{
public:
    void authorize(const Caller&, Permission permission, Callback callback) override
    {
        requested.append(permission);
        callback(accept ? Status{} : fail(ErrorCode::Denied, QStringLiteral("No")));
    }
    QList<Permission> requested;
    bool accept{true};
};

class RequestTest : public ServiceTest
{
protected:
    void SetUp() override
    {
        ServiceTest::SetUp();
        service = create();
        dispatcher = std::make_unique<RequestDispatcher>(*service, authorizer);
        write(QStringLiteral("hosts"), "new\n");
        latest = service->snapshot(id, {}, alice)->last();
    }

    Result<QJsonValue> call(const QString& name, QJsonObject arguments = {})
    {
        arguments[QLatin1String("directory")] = id;
        Result<QJsonValue> result = fail(ErrorCode::Unavailable, QStringLiteral("no reply"));
        dispatcher->dispatch(name, arguments, {{}, QCoreApplication::applicationPid(), ::getuid()},
                             [&](const Result<QJsonValue>& reply) { result = reply; });
        return result;
    }

    std::unique_ptr<ManagerService> service;
    FakeAuthorizer authorizer;
    std::unique_ptr<RequestDispatcher> dispatcher;
    Revision latest;
};

TEST_F(RequestTest, UsesTheRightPermissions)
{
    const auto permission = [this](const QString& name, const QJsonObject& arguments) {
        authorizer.accept = false;
        EXPECT_EQ(call(name, arguments).error().code, ErrorCode::Denied) << name.toStdString();
        return authorizer.requested.takeLast();
    };
    const QJsonObject range{{"from", latest.parent()}, {"to", latest.id}};
    const QJsonObject everything{{"from", ""}, {"to", latest.id}};
    EXPECT_EQ(permission(QStringLiteral("status"), {}), Permission::View);
    EXPECT_EQ(permission(QStringLiteral("log"), {}), Permission::View);
    EXPECT_EQ(permission(QStringLiteral("patch"), range), Permission::View);
    EXPECT_EQ(permission(QStringLiteral("patch"), everything), Permission::ViewSensitive);
    QJsonObject file = everything;
    file[QLatin1String("path")] = QStringLiteral("hosts");
    EXPECT_EQ(permission(QStringLiteral("diff"), file), Permission::View);
    file[QLatin1String("path")] = QStringLiteral("shadow");
    EXPECT_EQ(permission(QStringLiteral("diff"), file), Permission::ViewSensitive);
    file[QLatin1String("path")] = QString();
    EXPECT_EQ(permission(QStringLiteral("diff"), file), Permission::ViewSensitive);
    for (const auto* name : {"revert", "restore", "preview-revert", "snapshot", "tag", "untag"}) {
        EXPECT_EQ(permission(QLatin1String(name), {}), Permission::Modify);
    }
    for (const auto* name : {"add-directory", "remove-directory", "configure"}) {
        EXPECT_EQ(permission(QLatin1String(name), {}), Permission::Configure);
    }
}

TEST_F(RequestTest, ThePrivateDirectoriesNeedAPassword)
{
    ASSERT_EQ(::chmod(QFile::encodeName(root).constData(), 0700), 0);
    ASSERT_TRUE(call(QStringLiteral("log")));
    EXPECT_EQ(authorizer.requested.last(), Permission::ViewSensitive);
}

TEST_F(RequestTest, ReadsTheHistory)
{
    EXPECT_EQ(listFromJson<Revision>(*call(QStringLiteral("log"))).size(), 2);
    const auto details = call(QStringLiteral("revision"), {{"id", latest.id}});
    ASSERT_TRUE(details);
    EXPECT_EQ(listFromJson<FileChange>((*details)[QLatin1String("files")]).size(), 1);
    const QJsonObject range{{"from", latest.parent()}, {"to", latest.id}, {"path", "hosts"}};
    EXPECT_TRUE((*call(QStringLiteral("diff"), range))[QLatin1String("text")].toString().contains(
        QStringLiteral("+new")));
    const auto patch =
        call(QStringLiteral("patch"), {{"from", latest.parent()}, {"to", latest.id}});
    EXPECT_TRUE(QByteArray::fromBase64(patch->toString().toLatin1()).startsWith("From "));
    EXPECT_EQ(fromJson<Statistics>(*call(QStringLiteral("statistics"))).total, 1);
    EXPECT_EQ(listFromJson<FileChange>(*call(QStringLiteral("compare"), range)).size(), 1);
}

TEST_F(RequestTest, ReturnsBothVersionsForAnExternalTool)
{
    const QJsonObject range{{"from", latest.parent()}, {"to", latest.id}};
    const auto reply = call(QStringLiteral("versions"), range);
    ASSERT_EQ(errorOf(reply), "success");
    const auto files = listFromJson<FileVersions>(*reply);
    ASSERT_EQ(files.size(), 1);
    EXPECT_EQ(files.first().before, "127.0.0.1\n");
    EXPECT_EQ(files.first().after, "new\n");
    // The first snapshot has no earlier version, and contains protected files.
    const auto first = call(QStringLiteral("versions"), {{"from", ""}, {"to", latest.parent()}});
    ASSERT_EQ(errorOf(first), "success");
    EXPECT_EQ(authorizer.requested.last(), Permission::ViewSensitive);
    EXPECT_TRUE(listFromJson<FileVersions>(*first).first().before.isEmpty());
    EXPECT_EQ(call(QStringLiteral("versions"),
                   {{"from", latest.parent()}, {"to", latest.id}, {"paths", QJsonArray{"none"}}})
                  .error()
                  .code,
              ErrorCode::NotFound);
}

TEST_F(RequestTest, PreviewsThenReverts)
{
    const auto preview = call(QStringLiteral("preview-revert"), {{"id", latest.id}});
    ASSERT_TRUE(preview);
    EXPECT_TRUE(
        (*preview)[QLatin1String("text")].toString().contains(QStringLiteral("+127.0.0.1")));
    EXPECT_EQ(read(QStringLiteral("hosts")), "new\n");
    ASSERT_TRUE(call(QStringLiteral("revert"), {{"id", latest.id}}));
    EXPECT_EQ(read(QStringLiteral("hosts")), "127.0.0.1\n");
}

TEST_F(RequestTest, PartialSettingsKeepTheOthers)
{
    ASSERT_TRUE(call(QStringLiteral("configure"),
                     {{"settings", QJsonObject{{"maximumFileMegabytes", 3}}}}));
    const auto settings = service->status().settings;
    EXPECT_EQ(settings.maximumFileMegabytes, 3);
    EXPECT_EQ(settings.quietSeconds, 2);
    EXPECT_FALSE(
        call(QStringLiteral("configure"), {{"settings", QJsonObject{{"quietSeconds", -1}}}}));
}

TEST_F(RequestTest, RejectsInvalidRequests)
{
    EXPECT_EQ(call(QStringLiteral("unknown")).error().code, ErrorCode::InvalidArgument);
    EXPECT_FALSE(call(QStringLiteral("revision"), {{"id", "--help"}}));
    EXPECT_FALSE(
        call(QStringLiteral("restore"), {{"id", latest.id}, {"paths", QJsonArray{"../x"}}}));
}

TEST(PolkitAuthorizer, HasOneActionPerPermission)
{
    QFile file(QStringLiteral(ETCMGR_POLICY_FILE));
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    const QString policy = QString::fromUtf8(file.readAll());
    for (const auto permission :
         {Permission::View, Permission::ViewSensitive, Permission::Modify, Permission::Configure}) {
        EXPECT_TRUE(policy.contains(
            QStringLiteral("<action id=\"%1\">").arg(PolkitAuthorizer::actionName(permission))));
    }
}

TEST(SameUserAuthorizer, RejectsOtherUsers)
{
    SameUserAuthorizer authorizer;
    Status mine = fail(ErrorCode::Denied, {});
    Status other;
    authorizer.authorize({{}, 1, ::geteuid()}, Permission::Modify,
                         [&](const Status& s) { mine = s; });
    authorizer.authorize({{}, 1, ::geteuid() + 1}, Permission::View,
                         [&](const Status& s) { other = s; });
    EXPECT_TRUE(mine);
    EXPECT_FALSE(other);
}
