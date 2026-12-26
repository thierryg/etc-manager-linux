/// @file MainWindow.h
#pragma once

#include "gui/AppContext.h"

#include <QMainWindow>

class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QStackedWidget;
class QToolButton;

namespace etcmgr {

class DirectoriesPage;
class OverviewPage;
class SettingsPage;
class TimelinePage;

/// Main window: navigation, selected directory, pages and notices.
class MainWindow final : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(AppContext& context, QWidget* parent = nullptr);

    /// Shows a page by identifier: overview, timeline, directories or settings.
    void showPage(const QString& id);
    [[nodiscard]] QStringList pageIds() const { return m_ids; }
    [[nodiscard]] TimelinePage* timeline() const { return m_timeline; }

    void present();
    /// Shows a revision in the timeline.
    void showRevision(const QString& directory, const QString& id);
    /// Set to false to quit when the window closes.
    void setHideOnClose(bool hide) { m_hideOnClose = hide; }

public slots:
    void openAbout();
    void addDirectory();
    void showMessage(const QString& text);

signals:
    void themeChanged();
    void preferencesChanged();

protected:
    void resizeEvent(QResizeEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    [[nodiscard]] QWidget* createSidebar();
    [[nodiscard]] QWidget* createBanner();
    void addPage(const QString& id, const QString& title, QWidget* page);
    void updateDirectories();
    void updateBanner();
    void startService();
    void setCompact(bool compact);

    AppContext& m_context;
    QStringList m_ids;
    QStringList m_titles;
    QWidget* m_sidebar{nullptr};
    QLabel* m_brand{nullptr};
    QComboBox* m_directories{nullptr};
    QListWidget* m_navigation{nullptr};
    QToolButton* m_about{nullptr};
    QWidget* m_banner{nullptr};
    QLabel* m_bannerText{nullptr};
    QPushButton* m_bannerAction{nullptr};
    QStackedWidget* m_stack{nullptr};
    QLabel* m_message{nullptr};
    TimelinePage* m_timeline{nullptr};
    DirectoriesPage* m_directoriesPage{nullptr};
    bool m_hideOnClose{false};
};

} // namespace etcmgr
