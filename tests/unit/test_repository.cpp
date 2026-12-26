// History: repository, recorder and queries.
#include "TestSupport.h"

using namespace etcmgr;
using namespace etcmgr::testing_support;

namespace {

QStringList subjects(const QList<Revision>& revisions)
{
    QStringList result;
    for (const auto& revision : revisions) {
        result.append(revision.subject);
    }
    return result;
}

} // namespace

class RepositoryTest : public HistoryTest
{
};

TEST_F(RepositoryTest, IsPrivateAndMarked)
{
    struct stat info
    {
    };
    ASSERT_EQ(::stat(QFile::encodeName(history.gitDir()).constData(), &info), 0);
    EXPECT_EQ(info.st_mode & 0777, 0700u);
    EXPECT_TRUE(history.isManaged());
    EXPECT_EQ(history.head().value(), QString());
    EXPECT_TRUE(history.log({}).value().isEmpty());
}

TEST_F(RepositoryTest, ARepositoryOfAnotherProgramIsNotManaged)
{
    ProcessRequest request{QStringLiteral("git"), {QStringLiteral("init"), root}};
    ASSERT_TRUE(runChecked(*runner, request));
    EXPECT_FALSE(GitRepository(runner, at(QStringLiteral(".git")), root).isManaged());
}

TEST_F(RepositoryTest, RecordsTheInitialSnapshot)
{
    write(QStringLiteral("hosts"), "127.0.0.1\n");
    write(QStringLiteral("shadow"), "root:x\n", 0600);
    const QString id = record();
    const auto log = history.log({}).value();
    ASSERT_EQ(log.size(), 1);
    EXPECT_EQ(log.first().source, RevisionSource::Baseline);
    EXPECT_EQ(log.first().fileCount, 2);
    EXPECT_EQ(history.tree(id)->keys(),
              (QStringList{QStringLiteral("hosts"), QStringLiteral("shadow")}));
    EXPECT_EQ(history.manifest(id)->entries().value(QStringLiteral("shadow")).mode, 0600u);
}

TEST_F(RepositoryTest, NothingIsRecordedWithoutAChange)
{
    write(QStringLiteral("hosts"), "a");
    record();
    EXPECT_TRUE(recorder.record({}, settings)->isEmpty());
    EXPECT_EQ(history.revisionCount().value(), 1);
}

TEST_F(RepositoryTest, DetectsEveryKindOfChange)
{
    write(QStringLiteral("changed"), "a\nb\n");
    write(QStringLiteral("deleted"), "x");
    write(QStringLiteral("protected"), "x", 0644);
    const QString before = record();
    write(QStringLiteral("changed"), "a\nc\n");
    write(QStringLiteral("sub dir/added é"), "x");
    ASSERT_TRUE(QFile::remove(at(QStringLiteral("deleted"))));
    write(QStringLiteral("protected"), "x", 0600);
    const QString after = record();

    QMap<QString, FileChange> changes;
    const auto found = history.changes(before, after).value();
    for (const auto& change : found) {
        changes.insert(change.path, change);
    }
    ASSERT_EQ(changes.size(), 4);
    EXPECT_EQ(changes[QStringLiteral("changed")].kind, ChangeKind::Modified);
    EXPECT_EQ(changes[QStringLiteral("changed")].added, 1);
    EXPECT_EQ(changes[QStringLiteral("changed")].removed, 1);
    EXPECT_FALSE(changes[QStringLiteral("changed")].sensitive);
    EXPECT_EQ(changes[QStringLiteral("deleted")].kind, ChangeKind::Deleted);
    EXPECT_EQ(changes[QStringLiteral("sub dir/added é")].kind, ChangeKind::Added);
    EXPECT_EQ(changes[QStringLiteral("protected")].kind, ChangeKind::Permissions);
    EXPECT_TRUE(changes[QStringLiteral("protected")].sensitive);
    EXPECT_TRUE(
        changes[QStringLiteral("protected")].attributesAfter.startsWith(QStringLiteral("0600 ")));
}

TEST_F(RepositoryTest, OneRevisionPerAuthor)
{
    write(QStringLiteral("a"), "1");
    write(QStringLiteral("b"), "1");
    write(QStringLiteral("c"), "1");
    record();
    write(QStringLiteral("a"), "2");
    write(QStringLiteral("b"), "2");
    write(QStringLiteral("c"), "2", 0600);
    journal->record(at(QStringLiteral("a")),
                    makeActor(QStringLiteral("alice"), QStringLiteral("vim")));
    journal->record(at(QStringLiteral("b")),
                    makeActor(QStringLiteral("bob"), QStringLiteral("sed")));
    const auto revisions = recorder.record({}, settings).value();
    ASSERT_EQ(revisions.size(), 3);
    EXPECT_EQ(revisions.at(0).actor.displayUser(), QStringLiteral("alice"));
    EXPECT_EQ(revisions.at(1).actor.process, QStringLiteral("sed"));
    EXPECT_FALSE(revisions.at(2).actor.isKnown());
    EXPECT_EQ(revisions.at(2).parent(), revisions.at(1).id);
    EXPECT_EQ(journal->size(), 0);
    // Each revision contains only the changes of its author.
    const auto changes = history.changes(revisions.at(0).id, revisions.at(1).id).value();
    ASSERT_EQ(changes.size(), 1);
    EXPECT_EQ(changes.first().path, QStringLiteral("b"));
}

TEST_F(RepositoryTest, FiltersTheLog)
{
    write(QStringLiteral("a.conf"), "1");
    record();
    RecordRequest alice;
    alice.actor = makeActor(QStringLiteral("alice"), QStringLiteral("vim"));
    write(QStringLiteral("a.conf"), "2");
    record(alice);
    RecordRequest bob;
    bob.actor = makeActor(QStringLiteral("bob"), QStringLiteral("sed"));
    write(QStringLiteral("b[1].conf"), "1");
    record(bob);

    const auto log = [this](const RevisionFilter& filter) {
        return subjects(history.log(filter).value());
    };
    EXPECT_EQ(log({}).size(), 3);
    EXPECT_EQ(log({.user = QStringLiteral("alice")}), QStringList{QStringLiteral("Modify a.conf")});
    EXPECT_EQ(log({.user = QStringLiteral("ali")}), QStringList{});
    EXPECT_EQ(log({.user = QStringLiteral("root")}).size(), 2);
    EXPECT_EQ(log({.process = QStringLiteral("sed")}),
              QStringList{QStringLiteral("Add b[1].conf")});
    EXPECT_EQ(log({.text = QStringLiteral("B[1]")}), QStringList{QStringLiteral("Add b[1].conf")});
    EXPECT_EQ(log({.text = QStringLiteral("b.1")}), QStringList{});
    EXPECT_EQ(log({.path = QStringLiteral("a.conf")}).size(), 2);
    EXPECT_EQ(log({.path = QStringLiteral("b[1].conf")}).size(), 1);
    EXPECT_EQ(log({.skip = 1, .limit = 1}), QStringList{QStringLiteral("Modify a.conf")});
    EXPECT_EQ(log({.since = QDateTime::currentDateTime().addDays(1)}).size(), 0);
    EXPECT_EQ(log({.until = QDateTime::currentDateTime().addDays(-1)}).size(), 0);
}

TEST_F(RepositoryTest, HonorsTheExclusions)
{
    write(QStringLiteral("hosts"), "x");
    write(QStringLiteral("hosts.swp"), "x");
    record();
    EXPECT_EQ(history.trackedFiles().value(), QStringList{QStringLiteral("hosts")});

    settings.exclusions.append(QStringLiteral("/hosts"));
    const auto revisions = recorder.record({}, settings).value();
    ASSERT_EQ(revisions.size(), 1);
    EXPECT_EQ(revisions.first().source, RevisionSource::Configuration);
    EXPECT_TRUE(QFile::exists(at(QStringLiteral("hosts"))));
    EXPECT_TRUE(recorder.record({}, settings)->isEmpty());
}

TEST_F(RepositoryTest, LeavesOutLargeFiles)
{
    settings.maximumFileMegabytes = 1;
    write(QStringLiteral("small"), "x");
    write(QStringLiteral("big [1]"), QByteArray(2 * 1024 * 1024, 'x'));
    record();
    EXPECT_EQ(history.trackedFiles().value(), QStringList{QStringLiteral("small")});
}

TEST_F(RepositoryTest, KeepsTheBytesDespiteAttributes)
{
    write(QStringLiteral(".gitattributes"), "* text eol=lf ident\n");
    write(QStringLiteral("dos"), "a\r\n$Id$\r\n");
    const QString id = record();
    EXPECT_EQ(history.blob(history.tree(id)->value(QStringLiteral("dos")).blob).value(),
              "a\r\n$Id$\r\n");
}

TEST_F(RepositoryTest, IgnoresNestedRepositories)
{
    write(QStringLiteral("a"), "x");
    ASSERT_TRUE(runChecked(
        *runner, {QStringLiteral("git"), {QStringLiteral("init"), at(QStringLiteral("nested"))}}));
    write(QStringLiteral("nested/file"), "x");
    record();
    EXPECT_EQ(history.trackedFiles().value(), QStringList{QStringLiteral("a")});
    EXPECT_TRUE(recorder.record({}, settings)->isEmpty());
}

TEST_F(RepositoryTest, HooksAreNeverExecuted)
{
    write(QStringLiteral("a"), "x");
    const QString hook = history.gitDir() + QStringLiteral("/hooks/reference-transaction");
    ASSERT_TRUE(QDir().mkpath(QFileInfo(hook).absolutePath()));
    QFile script(hook);
    ASSERT_TRUE(script.open(QIODevice::WriteOnly));
    script.write("#!/bin/sh\ntouch '" + QFile::encodeName(base) + "/executed'\n");
    script.close();
    ASSERT_EQ(::chmod(QFile::encodeName(hook).constData(), 0755), 0);
    record();
    EXPECT_FALSE(QFile::exists(base + QStringLiteral("/executed")));
}

TEST_F(RepositoryTest, ProducesAPatchThatGitAccepts)
{
    write(QStringLiteral("hosts"), "a\nb\n");
    write(QStringLiteral("binary"), QByteArray("\0\1\2", 3));
    record();
    write(QStringLiteral("hosts"), "a\nc\n");
    write(QStringLiteral("binary"), QByteArray("\0\3\4", 3));
    const QString id = record();
    const auto patch = history.formatPatch(id);
    ASSERT_TRUE(patch);
    EXPECT_FALSE(patch->contains(Manifest::kFileName));

    write(QStringLiteral("hosts"), "a\nb\n");
    write(QStringLiteral("binary"), QByteArray("\0\1\2", 3));
    ProcessRequest apply{
        QStringLiteral("git"), {QStringLiteral("apply"), QStringLiteral("-")}, *patch};
    apply.workingDirectory = root;
    apply.environment = {{QStringLiteral("GIT_CEILING_DIRECTORIES"), base}};
    EXPECT_EQ(errorOf(runChecked(*runner, apply)), "success");
    EXPECT_EQ(read(QStringLiteral("hosts")), "a\nc\n");
    EXPECT_EQ(read(QStringLiteral("binary")), QByteArray("\0\3\4", 3));
}

TEST_F(RepositoryTest, ManagesTags)
{
    write(QStringLiteral("a"), "x");
    const QString id = record();
    EXPECT_EQ(errorOf(history.addTag(QStringLiteral("before-upgrade"), id)), "success");
    EXPECT_EQ(history.log({})->first().tags, QStringList{QStringLiteral("before-upgrade")});
    EXPECT_EQ(history.resolve(QStringLiteral("before-upgrade")).value(), id);
    EXPECT_EQ(history.addTag(QStringLiteral("before-upgrade"), id).error().code,
              ErrorCode::Conflict);
    for (const auto* name : {"", "-x", "a b", "a..b", "HEAD", "deadbeef", "x.lock", "a/b"}) {
        EXPECT_FALSE(history.addTag(QLatin1String(name), id)) << name;
    }
    EXPECT_TRUE(history.removeTag(QStringLiteral("before-upgrade")));
    EXPECT_FALSE(history.removeTag(QStringLiteral("before-upgrade")));
}

TEST_F(RepositoryTest, RejectsInvalidRevisions)
{
    write(QStringLiteral("a"), "x");
    record();
    for (const auto* name :
         {"", "--output=/tmp/x", "HEAD..HEAD", "a:b", "HEAD^{tree}", "0000000"}) {
        EXPECT_FALSE(history.resolve(QLatin1String(name))) << name;
    }
    EXPECT_TRUE(history.resolve(history.head()->left(8)));
}

TEST_F(RepositoryTest, CountsTheActivityPerFile)
{
    write(QStringLiteral("a"), "1");
    record();
    write(QStringLiteral("a"), "2");
    record();
    write(QStringLiteral("a"), "3");
    write(QStringLiteral("b"), "1");
    record();
    const auto counts = history.fileActivity(QDateTime::currentDateTime().addDays(-1)).value();
    EXPECT_EQ(counts.value(QStringLiteral("a")), 2);
    EXPECT_EQ(counts.value(QStringLiteral("b")), 1);
    EXPECT_EQ(counts.size(), 2);
}

TEST_F(RepositoryTest, RecordsAFileThatBecomesADirectory)
{
    write(QStringLiteral("x"), "file");
    write(QStringLiteral("other"), "file");
    record();
    ASSERT_TRUE(QFile::remove(at(QStringLiteral("x"))));
    write(QStringLiteral("x/inside"), "file");
    record();
    EXPECT_EQ(history.trackedFiles().value(),
              (QStringList{QStringLiteral("other"), QStringLiteral("x/inside")}));
    EXPECT_TRUE(recorder.record({}, settings)->isEmpty());
}

TEST(GitFailures, AreReported)
{
    const auto runner = std::make_shared<MockProcessRunner>();
    EXPECT_CALL(*runner, run)
        .WillRepeatedly(::testing::Return(Result<ProcessOutput>(ProcessOutput{128, {}, "broken"})));
    const GitRepository repository(runner, QStringLiteral("/nonexistent"), QStringLiteral("/tmp"));
    EXPECT_EQ(repository.head().error().details, QStringLiteral("broken"));
    EXPECT_FALSE(repository.trackedFiles());
    EXPECT_FALSE(repository.log({}));
}
