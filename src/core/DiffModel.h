/// @file DiffModel.h
/// Structure of a unified difference, for the display.
#pragma once

#include <QList>
#include <QString>

namespace etcmgr {

/// One line of a unified difference.
struct DiffLine
{
    enum class Kind { File, Hunk, Context, Added, Removed, Note };

    Kind kind{Kind::Context};
    QString text;
    int oldNumber{0}; ///< Line number before the change, or 0.
    int newNumber{0}; ///< Line number after the change, or 0.

    bool operator==(const DiffLine&) const = default;
};

/// Reads the output of "git diff". Technical headers are left out.
[[nodiscard]] QList<DiffLine> parseUnifiedDiff(const QString& text);

} // namespace etcmgr
