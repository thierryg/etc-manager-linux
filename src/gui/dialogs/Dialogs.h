/// @file Dialogs.h
/// Dialogs of the application.
#pragma once

#include "gui/AppContext.h"

#include <QDialog>

class QLabel;
class QLineEdit;
class QPushButton;

namespace etcmgr {

class DiffView;

inline constexpr auto kProjectUrl = "https://github.com/thierryg/etc-manager-linux";

/// Shows what a revert or a restore will do, then executes it.
class RestoreDialog final : public QDialog
{
    Q_OBJECT

public:
    RestoreDialog(AppContext& context, const QString& id, const QStringList& paths, bool revert,
                  QWidget* parent = nullptr);

    /// True for the files whose damage can prevent a login or a boot.
    [[nodiscard]] static bool isCritical(const QString& path);

private:
    void preview();
    void apply();

    AppContext& m_context;
    QJsonObject m_arguments;
    QString m_request;
    QLabel* m_summary;
    QLabel* m_warning;
    DiffView* m_diff;
    QPushButton* m_apply;
};

/// Adds a directory to the monitoring.
class AddDirectoryDialog final : public QDialog
{
    Q_OBJECT

public:
    explicit AddDirectoryDialog(AppContext& context, QWidget* parent = nullptr);

private:
    void submit();

    AppContext& m_context;
    QLineEdit* m_path;
    QLineEdit* m_name;
    QLabel* m_error;
    QPushButton* m_add;
};

/// Version, license and address of the project.
class AboutDialog final : public QDialog
{
    Q_OBJECT

public:
    explicit AboutDialog(QWidget* parent = nullptr);
};

} // namespace etcmgr
