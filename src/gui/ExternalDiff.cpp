#include "gui/ExternalDiff.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>

namespace etcmgr {
namespace {

/// A path of the history must stay inside the temporary directory.
bool isSafe(const QString& path)
{
    const QString clean = QDir::cleanPath(path);
    return !clean.isEmpty() && !QDir::isAbsolutePath(clean) && clean != QLatin1String("..") &&
           !clean.startsWith(QLatin1String("../"));
}

Status writeVersion(const QString& path, const QByteArray& content)
{
    QFile file(path);
    if (!QDir().mkpath(QFileInfo(path).absolutePath()) || !file.open(QIODevice::WriteOnly) ||
        file.write(content) != content.size()) {
        return fail(ErrorCode::Io, QStringLiteral("Cannot write a temporary file."),
                    file.errorString());
    }
    file.close();
    // Read-only: a change in the tool would be lost, not applied to the system.
    file.setPermissions(QFile::ReadOwner);
    return {};
}

} // namespace

QList<ComparisonTool> ExternalDiff::availableTools(const QStringList& searchPaths)
{
    QList<ComparisonTool> tools{{QStringLiteral("meld"), QStringLiteral("Meld"), {}},
                                {QStringLiteral("kdiff3"), QStringLiteral("KDiff3"), {}}};
    for (auto& tool : tools) {
        tool.program = QStandardPaths::findExecutable(tool.id, searchPaths);
    }
    tools.removeIf([](const ComparisonTool& tool) { return tool.program.isEmpty(); });
    return tools;
}

ComparisonTool ExternalDiff::selectTool(const QList<ComparisonTool>& tools,
                                        const QString& preferred)
{
    for (const auto& tool : tools) {
        if (tool.id == preferred) {
            return tool;
        }
    }
    return tools.value(0);
}

Status ExternalDiff::open(const ComparisonTool& tool, const QList<FileVersions>& files,
                          const QString& before, const QString& after)
{
    if (files.isEmpty()) {
        return fail(ErrorCode::InvalidArgument, QStringLiteral("There is nothing to compare."));
    }
    // QTemporaryDir uses the mode 0700: other users cannot read the files.
    auto directory =
        std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/etc-manager-XXXXXX"));
    if (!directory->isValid()) {
        return fail(ErrorCode::Io, QStringLiteral("Cannot create a temporary directory."),
                    directory->errorString());
    }
    // The tools show these names in their title.
    const QString left = directory->filePath(QStringLiteral("before-") + before);
    const QString right = directory->filePath(QStringLiteral("after-") + after);
    for (const auto& file : files) {
        if (!isSafe(file.path)) {
            return fail(ErrorCode::InvalidArgument,
                        QStringLiteral("\"%1\" is not a valid path.").arg(file.path));
        }
        for (const auto& [side, content] :
             {std::pair(left, file.before), std::pair(right, file.after)}) {
            if (const auto status = writeVersion(side + QLatin1Char('/') + file.path, content);
                !status) {
                return status;
            }
        }
    }
    const QString suffix = files.size() == 1 ? QLatin1Char('/') + files.first().path : QString();

    auto* process = new QProcess(this);
    const auto* owned = directory.get();
    m_directories.push_back(std::move(directory));
    const auto finish = [this, process, owned] {
        process->deleteLater();
        std::erase_if(m_directories, [owned](const auto& item) { return item.get() == owned; });
        emit finished();
    };
    connect(process, &QProcess::finished, this, finish);
    process->setStandardOutputFile(QProcess::nullDevice());
    process->setStandardErrorFile(QProcess::nullDevice());
    process->start(tool.program, {left + suffix, right + suffix});
    if (!process->waitForStarted()) {
        const QString reason = process->errorString();
        finish();
        return fail(ErrorCode::Process, QStringLiteral("Cannot start %1.").arg(tool.name), reason);
    }
    return {};
}

} // namespace etcmgr
