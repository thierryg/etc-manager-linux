/// @file TreeScanner.h
/// Reads the attributes of a directory tree without following symbolic links.
#pragma once

#include "core/Manifest.h"

#include <QStringList>

namespace etcmgr {

/// Result of a scan. Paths are relative to the root.
struct TreeSnapshot
{
    Manifest manifest;
    QStringList oversized; ///< Files larger than the limit.
};

class TreeScanner
{
public:
    /// Reads every file and directory, except Git repositories.
    [[nodiscard]] static Result<TreeSnapshot> scan(const QString& root, qint64 maximumFileBytes);

    /// Lists the root and its subdirectories as absolute paths.
    [[nodiscard]] static QStringList directories(const QString& root);

    /// Counts the entries and stops once `maximum` is exceeded.
    [[nodiscard]] static int countEntries(const QString& root, int maximum);
};

} // namespace etcmgr
