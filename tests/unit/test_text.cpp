// Text handling: escaping, passwords, messages, differences and JSON.
#include "TestSupport.h"

#include "client/ManagerClient.h"
#include "core/DiffModel.h"
#include "core/RevisionMessage.h"
#include "core/TextSafety.h"

#include <QJsonDocument>

using namespace etcmgr;
using namespace etcmgr::testing_support;

TEST(EscapeControls, RoundTripsEverySpecialCharacter)
{
    const QString text = QStringLiteral("a\\b\nc\td\x01\x7f é €");
    const QString escaped = escapeControls(text);
    EXPECT_FALSE(escaped.contains(QLatin1Char('\n')));
    EXPECT_EQ(unescapeControls(escaped), text);
}

TEST(EscapeControls, KeepsAnIncompleteSequence)
{
    EXPECT_EQ(unescapeControls(QStringLiteral("end\\")), QStringLiteral("end\\"));
}

struct CommandCase
{
    QStringList arguments;
    QString expected;
};

class DescribeCommand : public ::testing::TestWithParam<CommandCase>
{
};

TEST_P(DescribeCommand, MasksSecrets)
{
    EXPECT_EQ(describeCommand(GetParam().arguments), GetParam().expected);
}

INSTANTIATE_TEST_SUITE_P(
    Commands, DescribeCommand,
    ::testing::Values(
        CommandCase{{QStringLiteral("vim"), QStringLiteral("/etc/hosts")},
                    QStringLiteral("vim /etc/hosts")},
        CommandCase{{QStringLiteral("tool"), QStringLiteral("--password=abc")},
                    QStringLiteral("tool --password=********")},
        CommandCase{{QStringLiteral("tool"), QStringLiteral("--api-key"), QStringLiteral("abc")},
                    QStringLiteral("tool --api-key ********")},
        CommandCase{{QStringLiteral("env"), QStringLiteral("DB_PASSWORD=abc")},
                    QStringLiteral("env DB_PASSWORD=********")},
        CommandCase{{QStringLiteral("/usr/sbin/usermod"), QStringLiteral("-p"),
                     QStringLiteral("$6$hash"), QStringLiteral("bob")},
                    QStringLiteral("/usr/sbin/usermod -p ******** bob")},
        CommandCase{
            {QStringLiteral("cp"), QStringLiteral("-p"), QStringLiteral("a"), QStringLiteral("b")},
            QStringLiteral("cp -p a b")},
        CommandCase{{QStringLiteral("curl"), QStringLiteral("https://bob:abc@example.org/x")},
                    QStringLiteral("curl https://bob:********@example.org/x")},
        CommandCase{{QStringLiteral("sh"), QStringLiteral("-c"), QStringLiteral("echo a")},
                    QStringLiteral("sh -c 'echo a'")}));

TEST(DescribeCommand, LimitsTheLength)
{
    EXPECT_EQ(describeCommand({QString(1000, QLatin1Char('x'))}, 20).size(), 20);
}

TEST(RevisionMessage, SummarizesTheChanges)
{
    using enum ChangeKind;
    const auto summary = [](const QList<ChangedPath>& changes) {
        return RevisionMessage::summarize(changes);
    };
    EXPECT_EQ(summary({}), QStringLiteral("No change"));
    EXPECT_EQ(summary({{QStringLiteral("hosts"), Modified}}), QStringLiteral("Modify hosts"));
    EXPECT_EQ(summary({{QStringLiteral("shadow"), Permissions}}),
              QStringLiteral("Change permissions of shadow"));
    EXPECT_EQ(summary({{QStringLiteral("ssh/a"), Added}, {QStringLiteral("ssh/b/c"), Added}}),
              QStringLiteral("Add 2 files in ssh"));
    EXPECT_EQ(summary({{QStringLiteral("a/x"), Added}, {QStringLiteral("b/x"), Deleted}}),
              QStringLiteral("Modify 2 files"));
}

TEST(RevisionMessage, RoundTripsTheActor)
{
    Revision revision;
    revision.subject = QStringLiteral("Modify hosts");
    revision.source = RevisionSource::Revert;
    revision.target = QStringLiteral("abc");
    revision.note = QStringLiteral("Before\nthe upgrade");
    revision.actor = makeActor(QStringLiteral("alice"), QStringLiteral("vim"));
    const auto message =
        RevisionMessage::compose(revision, {{QStringLiteral("hosts"), ChangeKind::Modified}});

    Revision parsed;
    RevisionMessage::parse(QString::fromUtf8(message), parsed);
    EXPECT_EQ(parsed.subject, revision.subject);
    EXPECT_EQ(parsed.source, revision.source);
    EXPECT_EQ(parsed.target, revision.target);
    EXPECT_EQ(parsed.note, revision.note);
    EXPECT_EQ(parsed.fileCount, 1);
    EXPECT_TRUE(parsed.actor == revision.actor);
}

TEST(RevisionMessage, ProcessNamesCannotForgeTrailers)
{
    Revision revision;
    revision.subject = QStringLiteral("Modify x");
    revision.source = RevisionSource::Monitor;
    revision.actor = makeActor(QStringLiteral("mallory"), QStringLiteral("evil"));
    revision.actor.commandLine = QStringLiteral("evil\nEtc-Manager-Login: alice (1)");
    const auto message = RevisionMessage::compose(
        revision, {{QStringLiteral("x\nEtc-Manager-Login: alice (1)"), ChangeKind::Added}});
    Revision parsed;
    RevisionMessage::parse(QString::fromUtf8(message), parsed);
    EXPECT_EQ(parsed.actor.loginUser, QStringLiteral("mallory"));
}

TEST(RevisionMessage, ForeignMessagesAreExternal)
{
    Revision parsed;
    RevisionMessage::parse(QStringLiteral("Fix DNS\n\nDetails"), parsed);
    EXPECT_EQ(parsed.subject, QStringLiteral("Fix DNS"));
    EXPECT_EQ(parsed.source, RevisionSource::External);
    EXPECT_FALSE(parsed.actor.isKnown());
}

TEST(DiffModel, NumbersTheLines)
{
    const auto lines = parseUnifiedDiff(QStringLiteral("diff --git a/hosts b/hosts\n"
                                                       "index 1..2 100644\n"
                                                       "--- a/hosts\n+++ b/hosts\n"
                                                       "@@ -3,3 +3,3 @@ context\n"
                                                       " a\n--- b\n+++ c\n d\n"
                                                       "\\ No newline at end of file\n"));
    ASSERT_EQ(lines.size(), 7);
    EXPECT_EQ(lines.at(0), (DiffLine{DiffLine::Kind::File, QStringLiteral("hosts"), 0, 0}));
    EXPECT_EQ(lines.at(1).kind, DiffLine::Kind::Hunk);
    EXPECT_EQ(lines.at(2), (DiffLine{DiffLine::Kind::Context, QStringLiteral("a"), 3, 3}));
    EXPECT_EQ(lines.at(3), (DiffLine{DiffLine::Kind::Removed, QStringLiteral("-- b"), 4, 0}));
    EXPECT_EQ(lines.at(4), (DiffLine{DiffLine::Kind::Added, QStringLiteral("++ c"), 0, 4}));
    EXPECT_EQ(lines.at(5), (DiffLine{DiffLine::Kind::Context, QStringLiteral("d"), 5, 5}));
    EXPECT_EQ(lines.at(6).kind, DiffLine::Kind::Note);
}

TEST(DiffModel, AcceptsShortHunksAndEmptyText)
{
    EXPECT_TRUE(parseUnifiedDiff(QString()).isEmpty());
    const auto lines = parseUnifiedDiff(QStringLiteral("@@ -0,0 +1 @@\n+x\n"));
    ASSERT_EQ(lines.size(), 2);
    EXPECT_EQ(lines.at(1).newNumber, 1);
}

TEST(Json, RoundTripsARevision)
{
    Revision revision{QStringLiteral("abc")};
    revision.parents = {QStringLiteral("def")};
    revision.time = QDateTime::fromSecsSinceEpoch(1700000000);
    revision.source = RevisionSource::Offline;
    revision.tags = {QStringLiteral("stable")};
    revision.fileCount = 3;
    revision.actor = makeActor(QStringLiteral("alice"), QStringLiteral("vim"));
    const auto copy = fromJson<Revision>(toJson(revision));
    EXPECT_EQ(copy.id, revision.id);
    EXPECT_EQ(copy.parent(), QStringLiteral("def"));
    EXPECT_EQ(copy.time, revision.time);
    EXPECT_EQ(copy.source, revision.source);
    EXPECT_EQ(copy.tags, revision.tags);
    EXPECT_TRUE(copy.actor == revision.actor);
}

TEST(Json, TimesComeBackInLocalTime)
{
    Revision revision;
    revision.time = QDateTime(QDate(2026, 1, 2), QTime(0, 4, 52), Qt::UTC);
    const auto copy = fromJson<Revision>(toJson(revision));
    EXPECT_EQ(copy.time, revision.time);
    EXPECT_EQ(copy.time.timeSpec(), Qt::LocalTime);
}

TEST(Json, RoundTripsTheStatusAndTheStatistics)
{
    ServiceStatus status{QStringLiteral("1")};
    status.settings.quietSeconds = 9;
    DirectoryStatus entry;
    entry.directory = {QStringLiteral("etc"), QStringLiteral("n"), QStringLiteral("/etc"),
                       QStringLiteral("/g")};
    entry.watching = true;
    entry.problem = QStringLiteral("p");
    status.directories = {entry};
    const auto copy = fromJson<ServiceStatus>(toJson(status));
    EXPECT_TRUE(copy.settings == status.settings);
    ASSERT_EQ(copy.directories.size(), 1);
    EXPECT_TRUE(copy.directories.first().directory == entry.directory);
    EXPECT_TRUE(copy.directories.first().watching);

    Statistics statistics;
    statistics.total = 2;
    statistics.users = {{QStringLiteral("alice"), 2}};
    EXPECT_EQ(fromJson<Statistics>(toJson(statistics)).users, statistics.users);
}

TEST(Json, AFileWithoutInformationIsSensitive)
{
    EXPECT_TRUE(fromJson<FileChange>(QJsonObject{{"path", "x"}}).sensitive);
}

TEST(Settings, RejectsInvalidValues)
{
    Settings settings;
    EXPECT_TRUE(settings.validate());
    settings.quietSeconds = 0;
    EXPECT_FALSE(settings.validate());
    settings = {};
    settings.maximumFileMegabytes = 5000;
    EXPECT_FALSE(settings.validate());
    settings = {};
    settings.exclusions = {QStringLiteral("a\nb")};
    EXPECT_FALSE(settings.validate());
}

TEST(BusErrors, RoundTripEveryCode)
{
    for (const auto code :
         {ErrorCode::InvalidArgument, ErrorCode::NotFound, ErrorCode::Io, ErrorCode::Conflict,
          ErrorCode::Denied, ErrorCode::Unavailable, ErrorCode::Process, ErrorCode::Timeout,
          ErrorCode::Format, ErrorCode::Integrity}) {
        EXPECT_EQ(bus::errorCode(bus::errorName(code)), code);
    }
}
