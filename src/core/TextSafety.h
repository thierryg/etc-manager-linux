/// @file TextSafety.h
/// Neutralizes text that comes from other processes or from file names.
#pragma once

#include <QString>
#include <QStringList>

namespace etcmgr {

/// Replaces control characters by C-style escapes, so that a value always fits
/// on one line and cannot forge another field.
[[nodiscard]] QString escapeControls(const QString& text);

/// Reverses escapeControls().
[[nodiscard]] QString unescapeControls(const QString& text);

/// Joins arguments into a readable command line, masks the values that look
/// like passwords and limits the length.
[[nodiscard]] QString describeCommand(const QStringList& arguments, qsizetype maximum = 500);

} // namespace etcmgr
