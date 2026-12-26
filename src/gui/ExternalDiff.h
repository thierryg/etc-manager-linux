/// @file ExternalDiff.h
/// Comparison in Meld or KDiff3.
#pragma once

#include "core/Types.h"

#include <QObject>
#include <QTemporaryDir>

#include <memory>
#include <vector>

namespace etcmgr {

/// Program that compares two files or two directories.
struct ComparisonTool
{
    QString id; ///< Also the name of the program.
    QString name;
    QString program; ///< Absolute path.
};

/// Writes both versions in a private temporary directory, then starts a tool.
/// The directory is deleted as soon as the tool exits.
class ExternalDiff final : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;

    /// Installed tools. `searchPaths` replaces PATH in the tests.
    [[nodiscard]] static QList<ComparisonTool> availableTools(const QStringList& searchPaths = {});

    /// Preferred tool, or the first one installed. Empty when there is none.
    [[nodiscard]] static ComparisonTool selectTool(const QList<ComparisonTool>& tools,
                                                   const QString& preferred);

    /// Opens a single file directly, and several files as two directories.
    [[nodiscard]] Status open(const ComparisonTool& tool, const QList<FileVersions>& files,
                              const QString& before, const QString& after);

signals:
    void finished();

private:
    std::vector<std::unique_ptr<QTemporaryDir>> m_directories;
};

} // namespace etcmgr
