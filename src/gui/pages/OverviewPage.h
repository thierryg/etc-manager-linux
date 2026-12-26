/// @file OverviewPage.h
/// Summary of the monitoring and of the recent activity.
#pragma once

#include "gui/AppContext.h"
#include "gui/widgets/Widgets.h"

namespace etcmgr {

class ActivityChart;
class RankingChart;

class OverviewPage final : public ScrollPage
{
    Q_OBJECT

public:
    explicit OverviewPage(AppContext& context, QWidget* parent = nullptr);

    void refresh();

signals:
    void userSelected(const QString& user);
    void processSelected(const QString& process);
    void pathSelected(const QString& path);
    void daySelected(const QDate& day);
    void revisionSelected(const QString& id);

private:
    /// Creates a card with a large value and returns its labels.
    struct Figure
    {
        QLabel* value;
        QLabel* detail;
    };
    [[nodiscard]] Figure addFigure(ResponsiveGrid& grid, const QString& title);
    void updateStatus();
    void showLatest(const QList<Revision>& revisions);

    AppContext& m_context;
    Figure m_state{};
    Figure m_changes{};
    Figure m_files{};
    Figure m_identification{};
    ActivityChart* m_activity;
    RankingChart* m_users;
    RankingChart* m_processes;
    RankingChart* m_paths;
    QVBoxLayout* m_latest;
};

} // namespace etcmgr
