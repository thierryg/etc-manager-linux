#include "gui/pages/OverviewPage.h"

#include "gui/widgets/ActivityChart.h"

#include <QLocale>

namespace etcmgr {
namespace {

constexpr int kDays = 30;

QString number(int count)
{
    return QLocale().toString(count);
}

} // namespace

OverviewPage::OverviewPage(AppContext& context, QWidget* parent)
    : ScrollPage(tr("Overview"),
                 tr("State of the monitoring and activity of the last %1 days.").arg(kDays),
                 parent),
      m_context(context), m_activity(new ActivityChart), m_users(new RankingChart),
      m_processes(new RankingChart), m_paths(new RankingChart), m_latest(new QVBoxLayout)
{
    auto* figures = new ResponsiveGrid(190);
    m_state = addFigure(*figures, tr("Monitoring"));
    m_changes = addFigure(*figures, tr("Changes"));
    m_files = addFigure(*figures, tr("Files"));
    m_identification = addFigure(*figures, tr("Process identification"));
    body()->addWidget(figures);

    auto* activity = new Card(tr("Changes per day"));
    activity->body()->addWidget(m_activity);
    body()->addWidget(activity);

    auto* rankings = new ResponsiveGrid(240);
    const auto addRanking = [&](const QString& title, RankingChart* chart) {
        auto* card = new Card(title);
        card->body()->addWidget(chart);
        card->body()->addStretch();
        rankings->addWidget(card);
    };
    addRanking(tr("Users"), m_users);
    addRanking(tr("Processes"), m_processes);
    addRanking(tr("Most modified files"), m_paths);
    body()->addWidget(rankings);

    auto* latest = new Card(tr("Latest changes"));
    m_latest->setSpacing(2);
    latest->body()->addLayout(m_latest);
    body()->addWidget(latest);
    body()->addStretch();

    connect(m_users, &RankingChart::itemSelected, this, &OverviewPage::userSelected);
    connect(m_processes, &RankingChart::itemSelected, this, &OverviewPage::processSelected);
    connect(m_paths, &RankingChart::itemSelected, this, &OverviewPage::pathSelected);
    connect(m_activity, &ActivityChart::daySelected, this, &OverviewPage::daySelected);
    connect(&context, &AppContext::statusChanged, this, &OverviewPage::refresh);
    connect(&context, &AppContext::directorySelected, this, &OverviewPage::refresh);
    connect(&context, &AppContext::availabilityChanged, this, &OverviewPage::updateStatus);
    updateStatus();
}

OverviewPage::Figure OverviewPage::addFigure(ResponsiveGrid& grid, const QString& title)
{
    auto* card = new Card(title);
    auto* value = textLabel(QStringLiteral("–"));
    value->setObjectName(QStringLiteral("figure"));
    auto* detail = mutedLabel({});
    card->body()->addWidget(value);
    card->body()->addWidget(detail);
    card->body()->addStretch();
    grid.addWidget(card);
    return {value, detail};
}

void OverviewPage::updateStatus()
{
    if (!m_context.isAvailable()) {
        m_state.value->setText(tr("Stopped"));
        m_state.detail->setText(tr("The service is not running."));
        return;
    }
    const auto& status = m_context.status();
    for (const auto& entry : status.directories) {
        if (entry.directory.id != m_context.directoryId()) {
            continue;
        }
        m_state.value->setText(entry.watching ? tr("Active") : tr("Paused"));
        m_state.detail->setText(entry.problem.isEmpty() ? entry.directory.path : entry.problem);
        m_files.value->setText(number(entry.trackedFiles));
        m_files.detail->setText(tr("in %1 directories").arg(number(entry.watchedDirectories)));
    }
    m_identification.value->setText(status.attribution ? tr("Active") : tr("Unavailable"));
    m_identification.detail->setText(status.attribution ? tr("User and process of each change")
                                                        : status.attributionDetail);
}

void OverviewPage::refresh()
{
    updateStatus();
    if (m_context.directoryId().isEmpty()) {
        return;
    }
    m_context.request(QStringLiteral("statistics"), {{"days", kDays}}, this,
                      [this](const Result<QJsonValue>& reply) {
                          if (!reply) {
                              return;
                          }
                          const auto statistics = fromJson<Statistics>(*reply);
                          m_changes.value->setText(number(statistics.total));
                          m_changes.detail->setText(tr("in the last %1 days").arg(kDays));
                          m_activity->setDays(statistics.days);
                          m_users->setItems(statistics.users);
                          m_processes->setItems(statistics.processes);
                          m_paths->setItems(statistics.files);
                      });
    RevisionFilter filter;
    filter.limit = 6;
    m_context.request(QStringLiteral("log"), {{"filter", toJson(filter)}}, this,
                      [this](const Result<QJsonValue>& reply) {
                          if (reply) {
                              showLatest(listFromJson<Revision>(*reply));
                          }
                      });
}

void OverviewPage::showLatest(const QList<Revision>& revisions)
{
    clearLayout(m_latest);
    for (const auto& revision : revisions) {
        auto* row = new QHBoxLayout;
        auto* subject = new QToolButton;
        subject->setText(fontMetrics().elidedText(revision.subject, Qt::ElideMiddle, 420));
        subject->setToolTip(revision.subject);
        subject->setCursor(Qt::PointingHandCursor);
        connect(subject, &QToolButton::clicked, this,
                [this, id = revision.id] { emit revisionSelected(id); });
        row->addWidget(subject);
        auto* detail = mutedLabel(QStringLiteral("%1, %2").arg(
            authorText(revision),
            QLocale().toString(revision.time, QStringLiteral("d MMM HH:mm"))));
        detail->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        row->addWidget(detail, 1);
        m_latest->addLayout(row);
    }
}

} // namespace etcmgr
