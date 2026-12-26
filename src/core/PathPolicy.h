/// @file PathPolicy.h
/// Rules about the directories that can be monitored.
#pragma once

#include "core/ConfigStore.h"

namespace etcmgr {

class PathPolicy
{
public:
    /// Larger trees would exhaust the inotify watches and make the history slow.
    static constexpr int kMaximumEntries = 200000;

    /// Checks a new directory and returns its canonical path.
    [[nodiscard]] static Result<QString>
    validate(const QString& path, const QList<Directory>& existing, const ServiceLayout& layout);

    /// Unique and readable identifier, for example "srv-www-1f3a9c".
    [[nodiscard]] static QString identifier(const QString& canonicalPath);

    /// True when every user can go through each parent and list the directory.
    [[nodiscard]] static bool isPublicDirectory(const QString& path);
};

} // namespace etcmgr
