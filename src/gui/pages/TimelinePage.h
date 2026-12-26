/// @file TimelinePage.h
/// History of the selected directory, with its details.
#pragma once

#include "gui/timeline/RevisionPanel.h"
#include "gui/timeline/TimelineModel.h"

#include <QTimer>
#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QListView;
class QSplitter;
class QStackedWidget;
class QToolButton;

namespace etcmgr {

class TimelinePage final : public QWidget
{
    Q_OBJECT

public:
    explicit TimelinePage(AppContext& context, QWidget* parent = nullptr);

    void showUser(const QString& user);
    void showProcess(const QString& process);
    void showPath(const QString& path);
    void showDay(const QDate& day);
    void clearFilters();
    void selectRow(int row);
    void selectRevision(const QString& id);

    [[nodiscard]] QListView* view() const { return m_view; }
    [[nodiscard]] TimelineModel* model() const { return m_model; }
    [[nodiscard]] RevisionPanel* panel() const { return m_panel; }
    [[nodiscard]] Qt::Orientation orientation() const;

signals:
    void messageRequested(const QString& text);

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    [[nodiscard]] QWidget* createToolbar();
    void applyFilter();
    void updateSelection();
    void takeSnapshot();

    AppContext& m_context;
    TimelineModel* m_model;
    QTimer m_delay; ///< Avoids a request for each typed character.
    RevisionFilter m_filter;
    QString m_wanted; ///< Revision to select after the next loading.
    QString m_shown;  ///< Selection already displayed in the panel.

    QLineEdit* m_search{nullptr};
    QComboBox* m_period{nullptr};
    QToolButton* m_chip{nullptr};
    QListView* m_view{nullptr};
    QStackedWidget* m_listStack{nullptr};
    QLabel* m_empty{nullptr};
    QSplitter* m_splitter{nullptr};
    RevisionPanel* m_panel{nullptr};
};

} // namespace etcmgr
