/// @file SettingsPage.h
/// Preferences of the interface and options of the service.
#pragma once

#include "gui/AppContext.h"
#include "gui/widgets/Widgets.h"

class QPlainTextEdit;
class QSpinBox;

namespace etcmgr {

class SettingsPage final : public ScrollPage
{
    Q_OBJECT

public:
    explicit SettingsPage(AppContext& context, QWidget* parent = nullptr);

signals:
    void themeChanged();
    void preferencesChanged();
    void messageRequested(const QString& text);

private:
    void addAppearance();
    void addTray();
    void addComparison();
    void addMonitoring();
    void loadService();
    void applyService();
    [[nodiscard]] Settings editedSettings() const;

    AppContext& m_context;
    QSpinBox* m_quiet{nullptr};
    QSpinBox* m_size{nullptr};
    QPlainTextEdit* m_exclusions{nullptr};
    QPushButton* m_apply{nullptr};
    Settings m_loaded;
};

} // namespace etcmgr
