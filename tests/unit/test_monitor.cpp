// inotify, delays, attribution journal and fanotify.
#include "TestSupport.h"

#include "core/DirectoryMonitor.h"

#include <QSignalSpy>

#include <csignal>

using namespace etcmgr;
using namespace etcmgr::testing_support;
using namespace std::chrono_literals;

TEST(AttributionJournal, FindsTheClosestAncestor)
{
    AttributionJournal journal;
    journal.record(QStringLiteral("/etc/new"),
                   makeActor(QStringLiteral("alice"), QStringLiteral("cp")));
    journal.record(QStringLiteral("/etc/new/x"),
                   makeActor(QStringLiteral("bob"), QStringLiteral("vi")));
    EXPECT_EQ(journal.find(QStringLiteral("/etc/new/a/b"))->process, QStringLiteral("cp"));
    EXPECT_EQ(journal.find(QStringLiteral("/etc/new/x"))->process, QStringLiteral("vi"));
    EXPECT_FALSE(journal.find(QStringLiteral("/etc/newer")));
    journal.record(QStringLiteral("/etc2/a"),
                   makeActor(QStringLiteral("bob"), QStringLiteral("vi")));
    journal.clear(QStringLiteral("/etc"));
    EXPECT_EQ(journal.size(), 1);
}

class MonitorTest : public TreeTest
{
protected:
    NullAttributionSource source;
};

TEST_F(MonitorTest, ReportsChangesInNewDirectories)
{
    InotifyWatcher watcher;
    ASSERT_TRUE(watcher.start(root));
    QSignalSpy changes(&watcher, &InotifyWatcher::changed);
    write(QStringLiteral("a/b/c"), "x");
    ASSERT_TRUE(changes.wait(2000));
    EXPECT_TRUE(QTest::qWaitFor([&] { return watcher.directories().size() == 3; }, 2000));
    changes.clear();
    write(QStringLiteral("a/b/later"), "x");
    ASSERT_TRUE(changes.wait(2000));
    EXPECT_EQ(changes.first().first().toString(), at(QStringLiteral("a/b/later")));
}

TEST_F(MonitorTest, FollowsMovedDirectories)
{
    write(QStringLiteral("old/file"), "x");
    InotifyWatcher watcher;
    ASSERT_TRUE(watcher.start(root));
    QSignalSpy changes(&watcher, &InotifyWatcher::changed);
    ASSERT_TRUE(QDir(root).rename(QStringLiteral("old"), QStringLiteral("new")));
    ASSERT_TRUE(changes.wait(2000));
    EXPECT_TRUE(watcher.directories().contains(at(QStringLiteral("new"))));
    EXPECT_FALSE(watcher.directories().contains(at(QStringLiteral("old"))));
}

TEST_F(MonitorTest, IgnoresItsOwnFiles)
{
    InotifyWatcher watcher;
    ASSERT_TRUE(watcher.start(root));
    QSignalSpy changes(&watcher, &InotifyWatcher::changed);
    write(QStringLiteral(".etc-manager.tmp"), "x");
    ASSERT_TRUE(QDir().mkpath(at(QStringLiteral(".git"))));
    EXPECT_FALSE(changes.wait(200));
}

TEST_F(MonitorTest, WaitsForSilence)
{
    DirectoryMonitor monitor(root, source);
    monitor.setQuietPeriod(150ms);
    ASSERT_TRUE(monitor.start());
    EXPECT_EQ(monitor.directoryCount(), 1);
    QSignalSpy settled(&monitor, &DirectoryMonitor::settled);
    for (int i = 0; i < 5; ++i) {
        write(QStringLiteral("a"), QByteArray::number(i));
        QTest::qWait(50);
    }
    EXPECT_EQ(settled.count(), 0);
    EXPECT_TRUE(settled.wait(2000));
    QTest::qWait(300);
    EXPECT_EQ(settled.count(), 1);
}

TEST_F(MonitorTest, ReportsALostDirectory)
{
    DirectoryMonitor monitor(root, source);
    ASSERT_TRUE(monitor.start());
    QSignalSpy state(&monitor, &DirectoryMonitor::stateChanged);
    ASSERT_TRUE(QDir(root).removeRecursively());
    ASSERT_TRUE(state.wait(2000));
    EXPECT_FALSE(monitor.isActive());
    EXPECT_FALSE(monitor.problem().isEmpty());
}

TEST_F(MonitorTest, FailsOnAMissingDirectory)
{
    InotifyWatcher watcher;
    EXPECT_FALSE(watcher.start(at(QStringLiteral("none"))));
    EXPECT_FALSE(watcher.isActive());
}

// Needs root and a kernel that identifies processes. The integration test of
// tests/scripts/test_container.sh runs it in a container.
TEST_F(MonitorTest, FanotifyIdentifiesTheProcess)
{
    FanotifyAttributionSource fanotify(journal);
    if (const auto status = fanotify.start(); !status) {
        GTEST_SKIP() << errorOf(status);
    }
    write(QStringLiteral("sub/file"), "x");
    fanotify.watch({root, at(QStringLiteral("sub"))});
    const auto output =
        runner->run({QStringLiteral("sh"),
                     {QStringLiteral("-c"), QStringLiteral("echo y > \"$0\"; sleep 0.2"),
                      at(QStringLiteral("sub/file"))}});
    ASSERT_TRUE(output && output->succeeded());
    ASSERT_TRUE(QTest::qWaitFor(
        [&] { return journal->find(at(QStringLiteral("sub/file"))).has_value(); }, 2000));
    const auto actor = journal->find(at(QStringLiteral("sub/file")));
    EXPECT_EQ(actor->process, QStringLiteral("sh"));
    EXPECT_EQ(actor->uid, 0);
    EXPECT_FALSE(actor->ancestry.isEmpty());
}
