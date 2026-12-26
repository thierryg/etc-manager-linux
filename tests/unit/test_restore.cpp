// Revert and restore.
#include "TestSupport.h"

using namespace etcmgr;
using namespace etcmgr::testing_support;

class RestoreTest : public HistoryTest
{
protected:
    /// Prepares and executes a plan.
    Status apply(const Result<RestorePlan>& plan)
    {
        return plan ? plan->execute(history) : std::unexpected(plan.error());
    }
    Status revert(const QString& id, const QStringList& paths = {})
    {
        return apply(RestorePlan::revert(history, id, paths));
    }
    Status restore(const QString& id, const QStringList& paths = {})
    {
        return apply(RestorePlan::restore(history, id, paths));
    }
};

TEST_F(RestoreTest, RevertsAModification)
{
    write(QStringLiteral("hosts"), "a\n");
    record();
    write(QStringLiteral("hosts"), "b\n");
    const QString id = record();
    EXPECT_EQ(errorOf(revert(id)), "success");
    EXPECT_EQ(read(QStringLiteral("hosts")), "a\n");
    record();
    EXPECT_EQ(revert(id).error().code, ErrorCode::Conflict); // Already undone.
}

TEST_F(RestoreTest, RecreatesADeletedFileWithItsMode)
{
    write(QStringLiteral("ssl/key"), "secret", 0600);
    ASSERT_EQ(::chmod(QFile::encodeName(at(QStringLiteral("ssl"))).constData(), 0710), 0);
    write(QStringLiteral("other"), "x");
    record();
    ASSERT_TRUE(QDir(at(QStringLiteral("ssl"))).removeRecursively());
    const QString id = record();
    EXPECT_EQ(errorOf(revert(id)), "success");
    EXPECT_EQ(read(QStringLiteral("ssl/key")), "secret");
    EXPECT_EQ(mode(QStringLiteral("ssl/key")), 0600u);
    EXPECT_EQ(mode(QStringLiteral("ssl")), 0710u);
}

TEST_F(RestoreTest, RevertsAnAdditionAndItsDirectory)
{
    write(QStringLiteral("a"), "x");
    record();
    write(QStringLiteral("conf.d/new"), "x");
    const QString id = record();
    EXPECT_EQ(errorOf(revert(id)), "success");
    EXPECT_FALSE(QFile::exists(at(QStringLiteral("conf.d"))));
}

TEST_F(RestoreTest, RevertsPermissionsOnly)
{
    write(QStringLiteral("sudoers"), "x", 0440);
    record();
    ASSERT_EQ(::chmod(QFile::encodeName(at(QStringLiteral("sudoers"))).constData(), 0666), 0);
    const QString id = record();
    EXPECT_EQ(errorOf(revert(id)), "success");
    EXPECT_EQ(mode(QStringLiteral("sudoers")), 0440u);
}

TEST_F(RestoreTest, KeepsLaterChangesOfOtherLines)
{
    write(QStringLiteral("conf"), "1\n2\n3\n4\n5\n6\n7\n8\n");
    record();
    write(QStringLiteral("conf"), "ONE\n2\n3\n4\n5\n6\n7\n8\n");
    const QString id = record();
    write(QStringLiteral("conf"), "ONE\n2\n3\n4\n5\n6\n7\nEIGHT\n", 0600);
    record();
    EXPECT_EQ(errorOf(revert(id)), "success");
    EXPECT_EQ(read(QStringLiteral("conf")), "1\n2\n3\n4\n5\n6\n7\nEIGHT\n");
    EXPECT_EQ(mode(QStringLiteral("conf")), 0600u); // The later permissions are kept.
}

TEST_F(RestoreTest, AConflictChangesNothing)
{
    write(QStringLiteral("conf"), "a\n");
    write(QStringLiteral("free"), "a\n");
    record();
    write(QStringLiteral("conf"), "b\n");
    write(QStringLiteral("free"), "b\n");
    const QString id = record();
    write(QStringLiteral("conf"), "c\n");
    record();
    const auto status = revert(id);
    ASSERT_FALSE(status);
    EXPECT_EQ(status.error().code, ErrorCode::Conflict);
    EXPECT_EQ(status.error().details, QStringLiteral("conf"));
    EXPECT_EQ(read(QStringLiteral("free")), "b\n");
    // The other file can be reverted alone.
    EXPECT_TRUE(revert(id, {QStringLiteral("free")}));
    EXPECT_EQ(read(QStringLiteral("free")), "a\n");
}

TEST_F(RestoreTest, TheFirstSnapshotCannotBeReverted)
{
    write(QStringLiteral("a"), "x");
    EXPECT_EQ(revert(record()).error().code, ErrorCode::InvalidArgument);
}

TEST_F(RestoreTest, RestoresOneFile)
{
    write(QStringLiteral("a"), "1");
    write(QStringLiteral("b"), "1");
    const QString id = record();
    write(QStringLiteral("a"), "2");
    write(QStringLiteral("b"), "2");
    record();
    EXPECT_TRUE(restore(id, {QStringLiteral("a")}));
    EXPECT_EQ(read(QStringLiteral("a")), "1");
    EXPECT_EQ(read(QStringLiteral("b")), "2");
}

TEST_F(RestoreTest, RestoresTheWholeTree)
{
    write(QStringLiteral("a"), "1", 0640);
    write(QStringLiteral("dir/b"), "1");
    ASSERT_TRUE(QFile::link(QStringLiteral("a"), at(QStringLiteral("link"))));
    const QString id = record();
    write(QStringLiteral("a"), "2", 0644);
    ASSERT_TRUE(QDir(at(QStringLiteral("dir"))).removeRecursively());
    ASSERT_TRUE(QFile::remove(at(QStringLiteral("link"))));
    write(QStringLiteral("new"), "x");
    record();
    EXPECT_EQ(errorOf(restore(id)), "success");
    const QString latest = record();
    EXPECT_TRUE(history.changes(id, latest)->isEmpty());
    EXPECT_EQ(mode(QStringLiteral("a")), 0640u);
    EXPECT_EQ(QFile::symLinkTarget(at(QStringLiteral("link"))), at(QStringLiteral("a")));
    EXPECT_FALSE(restore(id)); // Identical.
}

TEST_F(RestoreTest, KeepsTheFilesExcludedSinceThen)
{
    write(QStringLiteral("a"), "1");
    write(QStringLiteral("cache"), "1");
    const QString id = record();
    settings.exclusions.append(QStringLiteral("/cache"));
    write(QStringLiteral("a"), "2");
    write(QStringLiteral("cache"), "current");
    record();
    EXPECT_TRUE(restore(id));
    EXPECT_EQ(read(QStringLiteral("a")), "1");
    EXPECT_EQ(read(QStringLiteral("cache")), "current");
}

TEST_F(RestoreTest, UndoesEverythingAfterAFailure)
{
    if (::geteuid() == 0) {
        GTEST_SKIP() << "root ignores the permissions of the directory";
    }
    write(QStringLiteral("a"), "1");
    write(QStringLiteral("locked/b"), "1");
    const QString id = record();
    write(QStringLiteral("a"), "2");
    write(QStringLiteral("locked/b"), "2");
    record();
    const auto plan = RestorePlan::restore(history, id, {});
    ASSERT_TRUE(plan);
    ASSERT_EQ(::chmod(QFile::encodeName(at(QStringLiteral("locked"))).constData(), 0555), 0);
    const auto status = plan->execute(history);
    ASSERT_EQ(::chmod(QFile::encodeName(at(QStringLiteral("locked"))).constData(), 0755), 0);
    ASSERT_FALSE(status);
    EXPECT_TRUE(status.error().details.contains(QStringLiteral("No file was modified")));
    EXPECT_EQ(read(QStringLiteral("a")), "2");
}

TEST_F(RestoreTest, PreviewsTheResult)
{
    write(QStringLiteral("conf"), "1\n2\n3\n4\n5\n");
    write(QStringLiteral("gone"), "x\n");
    write(QStringLiteral("perm"), "x\n", 0600);
    const QString id = record();
    write(QStringLiteral("conf"), "1\n2\n3\n4\nfive\n");
    ASSERT_TRUE(QFile::remove(at(QStringLiteral("gone"))));
    write(QStringLiteral("perm"), "x\n", 0644);
    write(QStringLiteral("new"), "y\n");
    record();
    const auto plan = RestorePlan::restore(history, id, {});
    ASSERT_TRUE(plan);
    const auto text = plan->preview(history);
    ASSERT_TRUE(text);
    EXPECT_TRUE(text->contains("--- a/conf\n+++ b/conf\n@@"));
    EXPECT_TRUE(text->contains("-five\n+5\n"));
    EXPECT_TRUE(text->contains("--- /dev/null\n+++ b/gone\n"));
    EXPECT_TRUE(text->contains("--- a/new\n+++ /dev/null\n"));
    EXPECT_TRUE(text->contains("new mode 0600 "));
    EXPECT_EQ(read(QStringLiteral("conf")), "1\n2\n3\n4\nfive\n"); // Nothing was executed.

    QMap<QString, ChangeKind> kinds;
    for (const auto& change : plan->changes()) {
        kinds.insert(change.path, change.kind);
    }
    EXPECT_EQ(kinds.value(QStringLiteral("gone")), ChangeKind::Added);
    EXPECT_EQ(kinds.value(QStringLiteral("new")), ChangeKind::Deleted);
    EXPECT_EQ(kinds.value(QStringLiteral("perm")), ChangeKind::Permissions);
}
