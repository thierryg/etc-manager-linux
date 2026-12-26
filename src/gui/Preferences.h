/// @file Preferences.h
/// Options of the interface, private to each user.
#pragma once

#include "core/Result.h"

#include <QString>

namespace etcmgr {

struct Preferences
{
    bool closeToTray{true};
    bool notifications{true};
    QString comparisonTool{}; ///< Identifier of an ExternalDiff tool, or empty.

    [[nodiscard]] static Preferences load();
    void save() const;
};

/// Start of the tray icon when the user logs in (XDG autostart).
class Autostart
{
public:
    [[nodiscard]] static QString filePath();
    [[nodiscard]] static bool isEnabled();
    [[nodiscard]] static Status setEnabled(bool enabled, const QString& program);
};

} // namespace etcmgr
