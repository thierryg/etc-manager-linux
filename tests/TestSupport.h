/// @file TestSupport.h
/// Fixtures and mocks shared by the test suites.
#pragma once

#include "core/ManagerService.h"
#include "core/ProcessRunner.h"
#include "core/Requests.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

#include <gmock/gmock.h>

#include <memory>
#include <ostream>

#include <sys/stat.h>
#include <unistd.h>

// Readable values in the messages of GoogleTest.
inline void PrintTo(const QString& text, std::ostream* stream)
{
    *stream << '"' << text.toStdString() << '"';
}

namespace etcmgr {

inline void PrintTo(const Error& error, std::ostream* stream)
{
    *stream << error.fullText().toStdString();
}

namespace testing_support {

/// GoogleMock double of the process port.
class MockProcessRunner : public IProcessRunner
{
public:
    MOCK_METHOD(Result<ProcessOutput>, run, (const ProcessRequest&), (const, override));
    MOCK_METHOD(QString, findExecutable, (const QString&), (const, override));
};

/// Text of the error of a result, for the assertions.
template <typename T> std::string errorOf(const Result<T>& result)
{
    return result ? std::string("success") : result.error().fullText().toStdString();
}

inline Actor makeActor(const QString& user, const QString& process, qint64 pid = 4242)
{
    Actor actor;
    actor.pid = pid;
    actor.process = process;
    actor.executable = QStringLiteral("/usr/bin/") + process;
    actor.commandLine = process + QStringLiteral(" /etc/file");
    actor.uid = 0;
    actor.user = QStringLiteral("root");
    actor.loginUid = 1000;
    actor.loginUser = user;
    actor.ancestry = {QStringLiteral("sudo"), QStringLiteral("bash")};
    return actor;
}

/// Temporary tree that plays the role of /etc.
class TreeTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        ASSERT_TRUE(directory.isValid());
        // The paths of the service are canonical.
        base = QFileInfo(directory.path()).canonicalFilePath();
        // The mode 0700 of QTemporaryDir would make every file private.
        ASSERT_EQ(::chmod(QFile::encodeName(base).constData(), 0755), 0);
        root = base + QStringLiteral("/etc");
        ASSERT_TRUE(QDir().mkpath(root));
        ASSERT_EQ(::chmod(QFile::encodeName(root).constData(), 0755), 0);
        layout.primaryDirectory = root;
        layout.configFile = base + QStringLiteral("/config/config.json");
        layout.stateDirectory = base + QStringLiteral("/state");
    }

    [[nodiscard]] QString at(const QString& path) const { return root + QLatin1Char('/') + path; }

    void write(const QString& path, const QByteArray& content, mode_t mode = 0644) const
    {
        const QString file = at(path);
        QString parent = root;
        for (const auto& part : path.split(QLatin1Char('/')).mid(0, path.count(QLatin1Char('/')))) {
            parent += QLatin1Char('/') + part;
            if (!QFileInfo::exists(parent)) {
                ASSERT_TRUE(QDir().mkdir(parent));
                ASSERT_EQ(::chmod(QFile::encodeName(parent).constData(), 0755), 0);
            }
        }
        QFile output(file);
        ASSERT_TRUE(output.open(QIODevice::WriteOnly | QIODevice::Truncate));
        ASSERT_EQ(output.write(content), content.size());
        output.close();
        ASSERT_EQ(::chmod(QFile::encodeName(file).constData(), mode), 0);
    }

    [[nodiscard]] QByteArray read(const QString& path) const
    {
        QFile file(at(path));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("<missing>");
    }

    [[nodiscard]] mode_t mode(const QString& path) const
    {
        struct stat info
        {
        };
        return ::lstat(QFile::encodeName(at(path)).constData(), &info) == 0 ? info.st_mode & 07777
                                                                            : mode_t{0};
    }

    /// Creates a repository outside of the tree.
    [[nodiscard]] GitRepository repository() const
    {
        return {runner, base + QStringLiteral("/history.git"), root};
    }

    QTemporaryDir directory;
    QString base;
    QString root;
    ServiceLayout layout;
    std::shared_ptr<const IProcessRunner> runner = std::make_shared<SystemProcessRunner>();
    std::shared_ptr<AttributionJournal> journal = std::make_shared<AttributionJournal>();
};

/// Tree with a repository and a recorder.
class HistoryTest : public TreeTest
{
protected:
    void SetUp() override
    {
        TreeTest::SetUp();
        ASSERT_EQ(errorOf(history.initialize()), "success");
    }

    /// Records the current state and returns the latest revision.
    QString record(const RecordRequest& request = {})
    {
        const auto revisions = recorder.record(request, settings);
        EXPECT_EQ(errorOf(revisions), "success");
        return history.head().value_or(QString());
    }

    Settings settings;
    GitRepository history{runner, QString(), QString()};
    Recorder recorder{history, journal};

public:
    HistoryTest()
    {
        const QString canonical = QFileInfo(directory.path()).canonicalFilePath();
        history = GitRepository(runner, canonical + QStringLiteral("/history.git"),
                                canonical + QStringLiteral("/etc"));
    }
};

} // namespace testing_support
} // namespace etcmgr
