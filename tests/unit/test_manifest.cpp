// Permissions, scans, safe writes and process inspection.
#include "TestSupport.h"

#include "core/PathPolicy.h"
#include "core/SafeTree.h"
#include "core/TreeScanner.h"

using namespace etcmgr;
using namespace etcmgr::testing_support;

namespace {

FileAttributes file(mode_t mode)
{
    return {FileAttributes::Type::File, mode, 0, 0};
}

FileAttributes folder(mode_t mode)
{
    return {FileAttributes::Type::Directory, mode, 0, 0};
}

} // namespace

TEST(Manifest, RoundTripsUnusualNames)
{
    const Manifest manifest({{QStringLiteral("."), folder(0755)},
                             {QStringLiteral("with space\nand line"), file(04755)}});
    const auto parsed = Manifest::parse(manifest.serialize());
    ASSERT_TRUE(parsed);
    EXPECT_TRUE(*parsed == manifest);
}

TEST(Manifest, RejectsDamagedText)
{
    for (const auto* text : {"f 0644 0 0", "x 0644 0 0 a", "f 9999 0 0 a", "f 0644 root 0 a",
                             "f 77777 0 0 a", " 0644 0 0 a"}) {
        const auto parsed = Manifest::parse(text);
        ASSERT_FALSE(parsed) << text;
        EXPECT_EQ(parsed.error().code, ErrorCode::Format);
    }
}

TEST(Manifest, ListsTheParents)
{
    EXPECT_EQ(Manifest::parents(QStringLiteral("a/b/c")),
              (QStringList{QStringLiteral("a/b"), QStringLiteral("a"), QStringLiteral(".")}));
    EXPECT_TRUE(Manifest::parents(QStringLiteral(".")).isEmpty());
}

TEST(Manifest, AFileIsPublicOnlyWhenItsParentsAre)
{
    const Manifest manifest({{QStringLiteral("."), folder(0755)},
                             {QStringLiteral("hosts"), file(0644)},
                             {QStringLiteral("shadow"), file(0640)},
                             {QStringLiteral("private"), folder(0700)},
                             {QStringLiteral("private/key"), file(0644)}});
    EXPECT_TRUE(manifest.isPublic(QStringLiteral("hosts")));
    EXPECT_FALSE(manifest.isPublic(QStringLiteral("shadow")));
    EXPECT_FALSE(manifest.isPublic(QStringLiteral("private/key")));
    EXPECT_FALSE(manifest.isPublic(QStringLiteral("unknown")));
}

TEST(Manifest, AdoptsOnlyTheRequestedPaths)
{
    Manifest manifest({{QStringLiteral("a"), file(0644)}, {QStringLiteral("b"), file(0644)}});
    const Manifest current({{QStringLiteral("a"), file(0600)}, {QStringLiteral("b"), file(0600)}});
    manifest.adopt(current, {QStringLiteral("a")});
    EXPECT_EQ(manifest.differences(current), QStringList{QStringLiteral("b")});
    manifest.adopt(Manifest(), {QStringLiteral("a")});
    EXPECT_FALSE(manifest.entries().contains(QStringLiteral("a")));
}

class ScannerTest : public TreeTest
{
};

TEST_F(ScannerTest, ReadsAttributesWithoutFollowingLinks)
{
    write(QStringLiteral("hosts"), "x", 0600);
    write(QStringLiteral("sub/file"), "x");
    ASSERT_TRUE(QFile::link(QStringLiteral("/"), at(QStringLiteral("loop"))));
    ASSERT_TRUE(QDir().mkpath(at(QStringLiteral(".git/objects"))));
    const auto snapshot = TreeScanner::scan(root, 100);
    ASSERT_TRUE(snapshot);
    const auto& entries = snapshot->manifest.entries();
    EXPECT_EQ(entries.size(), 5); // The root, hosts, sub, sub/file and loop.
    EXPECT_EQ(entries.value(QStringLiteral("hosts")).mode, 0600u);
    EXPECT_EQ(entries.value(QStringLiteral("loop")).type, FileAttributes::Type::Link);
    EXPECT_EQ(TreeScanner::directories(root).size(), 2);
}

TEST_F(ScannerTest, ReportsLargeFiles)
{
    write(QStringLiteral("big"), QByteArray(200, 'x'));
    EXPECT_EQ(TreeScanner::scan(root, 100)->oversized, QStringList{QStringLiteral("big")});
}

TEST_F(ScannerTest, IgnoresNamesThatAreNotUtf8)
{
    write(QStringLiteral("good"), "x");
    const QByteArray bad = QFile::encodeName(root) + "/bad\xff";
    ASSERT_EQ(::mkdir(bad.constData(), 0755), 0);
    EXPECT_EQ(TreeScanner::scan(root, 100)->manifest.entries().size(), 2);
}

TEST_F(ScannerTest, FailsOnAMissingDirectory)
{
    EXPECT_EQ(TreeScanner::scan(at(QStringLiteral("none")), 1).error().code, ErrorCode::NotFound);
}

TEST_F(ScannerTest, StopsCountingAtTheLimit)
{
    for (int i = 0; i < 10; ++i) {
        write(QString::number(i), "x");
    }
    EXPECT_EQ(TreeScanner::countEntries(root, 100), 10);
    EXPECT_EQ(TreeScanner::countEntries(root, 5), 6);
}

class SafeTreeTest : public TreeTest
{
protected:
    FileState state(const QByteArray& content, mode_t permissions) const
    {
        return {content, {FileAttributes::Type::File, permissions, ::getuid(), ::getgid()}};
    }
};

TEST_F(SafeTreeTest, WritesContentAndMode)
{
    write(QStringLiteral("secret"), "old", 0644);
    const auto tree = SafeTree::open(root);
    ASSERT_TRUE(tree);
    EXPECT_EQ(errorOf(tree->write(QStringLiteral("secret"), state("new", 0640))), "success");
    EXPECT_EQ(read(QStringLiteral("secret")), "new");
    EXPECT_EQ(mode(QStringLiteral("secret")), 0640u);
    EXPECT_EQ(QDir(root).entryList(QDir::Files | QDir::Hidden).size(), 1); // No temporary file.
}

TEST_F(SafeTreeTest, RefusesToLeaveTheTree)
{
    ASSERT_TRUE(QDir().mkpath(base + QStringLiteral("/outside")));
    ASSERT_TRUE(QFile::link(base + QStringLiteral("/outside"), at(QStringLiteral("link"))));
    const auto tree = SafeTree::open(root);
    ASSERT_TRUE(tree);
    for (const auto* path :
         {"link/file", "../outside/file", "/absolute", "a//b", ".git/config", "a/../../x", "."}) {
        EXPECT_FALSE(tree->write(QLatin1String(path), state("x", 0644))) << path;
    }
    EXPECT_TRUE(QDir(base + QStringLiteral("/outside")).isEmpty());
}

TEST_F(SafeTreeTest, ReplacesALinkInsteadOfFollowingIt)
{
    QFile victim(base + QStringLiteral("/victim"));
    ASSERT_TRUE(victim.open(QIODevice::ReadWrite));
    victim.write("safe");
    victim.close();
    ASSERT_TRUE(QFile::link(victim.fileName(), at(QStringLiteral("file"))));
    const auto tree = SafeTree::open(root);
    EXPECT_TRUE(tree->write(QStringLiteral("file"), state("new", 0644)));
    ASSERT_TRUE(victim.open(QIODevice::ReadOnly));
    EXPECT_EQ(victim.readAll(), "safe");
    EXPECT_FALSE(QFileInfo(at(QStringLiteral("file"))).isSymLink());
}

TEST_F(SafeTreeTest, ReadsAndWritesLinks)
{
    const auto tree = SafeTree::open(root);
    const FileState link{"../usr/share/zoneinfo/UTC",
                         {FileAttributes::Type::Link, 0777, ::getuid(), ::getgid()}};
    ASSERT_TRUE(tree->write(QStringLiteral("localtime"), link));
    const auto found = tree->read(QStringLiteral("localtime"));
    ASSERT_TRUE(found && *found);
    EXPECT_EQ((*found)->content, link.content);
    EXPECT_EQ((*found)->attributes.type, FileAttributes::Type::Link);
}

TEST_F(SafeTreeTest, MissingFilesAreNotErrors)
{
    const auto tree = SafeTree::open(root);
    EXPECT_FALSE(tree->read(QStringLiteral("none")).value());
    EXPECT_FALSE(tree->read(QStringLiteral("no/such/file")).value());
    EXPECT_TRUE(tree->remove(QStringLiteral("none")));
    EXPECT_TRUE(tree->remove(QStringLiteral("no/such/file")));
}

TEST_F(SafeTreeTest, CreatesParentsWithTheirMode)
{
    const auto tree = SafeTree::open(root);
    const Manifest manifest(
        {{QStringLiteral("a"), {FileAttributes::Type::Directory, 0750, ::getuid(), ::getgid()}}});
    ASSERT_EQ(errorOf(tree->createParents(QStringLiteral("a/b/file"), manifest)), "success");
    EXPECT_EQ(mode(QStringLiteral("a")), 0750u);
    EXPECT_EQ(mode(QStringLiteral("a/b")), 0755u);
}

class InspectorTest : public TreeTest
{
protected:
    /// Creates a fake /proc entry.
    void process(int pid, int parent, const QByteArray& name, const QByteArray& command,
                 const QByteArray& login)
    {
        const QString entry = QString::number(pid) + QLatin1Char('/');
        write(entry + QStringLiteral("status"), "Name:\t" + name + "\nPPid:\t" +
                                                    QByteArray::number(parent) +
                                                    "\nUid:\t1000\t0\t0\t0\n");
        write(entry + QStringLiteral("cmdline"), command);
        write(entry + QStringLiteral("loginuid"), login);
    }
};

TEST_F(InspectorTest, DescribesAProcessBehindSudo)
{
    process(1, 0, "systemd", "init", "4294967295");
    process(20, 1, "bash", "bash", "0");
    process(30, 20, "vim", QByteArray("vim\0/etc/hosts\0", 15), "0");
    ASSERT_TRUE(QFile::link(QStringLiteral("/usr/bin/vim"), at(QStringLiteral("30/exe"))));
    const auto actor = ProcessInspector(root).inspect(30);
    ASSERT_TRUE(actor);
    EXPECT_EQ(actor->process, QStringLiteral("vim"));
    EXPECT_EQ(actor->executable, QStringLiteral("/usr/bin/vim"));
    EXPECT_EQ(actor->commandLine, QStringLiteral("vim /etc/hosts"));
    EXPECT_EQ(actor->uid, 0);
    EXPECT_EQ(actor->user, QStringLiteral("root"));
    EXPECT_EQ(actor->loginUid, 0);
    EXPECT_EQ(actor->ancestry, (QStringList{QStringLiteral("bash"), QStringLiteral("systemd")}));
}

TEST_F(InspectorTest, AServiceHasNoSession)
{
    process(5, 1, "cron", "cron", "4294967295");
    EXPECT_EQ(ProcessInspector(root).inspect(5)->loginUid, -1);
}

TEST_F(InspectorTest, AFinishedProcessIsUnknown)
{
    EXPECT_FALSE(ProcessInspector(root).inspect(99));
    EXPECT_FALSE(ProcessInspector(root).inspect(0));
}

class PolicyTest : public TreeTest
{
protected:
    Status validate(const QString& path, const QList<Directory>& existing = {}) const
    {
        return toStatus(PathPolicy::validate(path, existing, layout));
    }
};

TEST_F(PolicyTest, AcceptsAnOrdinaryDirectory)
{
    EXPECT_EQ(errorOf(validate(root)), "success");
    EXPECT_EQ(*PathPolicy::validate(root + QStringLiteral("/../etc/"), {}, layout), root);
}

TEST_F(PolicyTest, RejectsDangerousDirectories)
{
    ASSERT_TRUE(QDir().mkpath(layout.stateDirectory));
    for (const auto& path : {QStringLiteral("/"), QStringLiteral("/proc"), QStringLiteral("/sys"),
                             QStringLiteral("/dev/shm"), QStringLiteral("relative"), base,
                             layout.stateDirectory, at(QStringLiteral("none"))}) {
        EXPECT_FALSE(validate(path)) << path.toStdString();
    }
}

TEST_F(PolicyTest, RejectsOverlaps)
{
    ASSERT_TRUE(QDir().mkpath(at(QStringLiteral("sub"))));
    ASSERT_TRUE(QDir().mkpath(root + QStringLiteral("2")));
    const QList<Directory> existing{{QStringLiteral("x"), {}, root, {}}};
    EXPECT_FALSE(validate(at(QStringLiteral("sub")), existing));
    EXPECT_FALSE(validate(root, {{QStringLiteral("x"), {}, at(QStringLiteral("sub")), {}}}));
    EXPECT_TRUE(validate(root + QStringLiteral("2"), existing)); // Only a common prefix.
}

TEST_F(PolicyTest, BuildsReadableIdentifiers)
{
    EXPECT_EQ(PathPolicy::identifier(QStringLiteral("/etc")), QStringLiteral("etc"));
    const QString id = PathPolicy::identifier(QStringLiteral("/srv/My Site"));
    EXPECT_TRUE(id.startsWith(QStringLiteral("srv-my-site-")));
    EXPECT_NE(id, PathPolicy::identifier(QStringLiteral("/srv/my-site")));
}

TEST_F(PolicyTest, DetectsPrivateDirectories)
{
    EXPECT_TRUE(PathPolicy::isPublicDirectory(root));
    ASSERT_EQ(::chmod(QFile::encodeName(base).constData(), 0700), 0);
    EXPECT_FALSE(PathPolicy::isPublicDirectory(root));
}
