/// @file ProcessInspector.h
/// Identity of a running process, read from /proc.
#pragma once

#include "core/Types.h"

#include <optional>

namespace etcmgr {

class ProcessInspector
{
public:
    explicit ProcessInspector(QString procRoot = QStringLiteral("/proc"))
        : m_root(std::move(procRoot))
    {
    }

    /// Describes a process, or returns nothing when it does not exist anymore.
    [[nodiscard]] std::optional<Actor> inspect(qint64 pid) const;

private:
    [[nodiscard]] QByteArray read(qint64 pid, const char* name) const;

    QString m_root;
};

} // namespace etcmgr
