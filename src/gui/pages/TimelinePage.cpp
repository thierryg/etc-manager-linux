#include "gui/pages/TimelinePage.h"

#include "gui/Theme.h"
#include "gui/widgets/Widgets.h"

#include <QInputDialog>
#include <QLineEdit>
#include <QListView>
#include <QResizeEvent>
#include <QScrollBar>
#include <QSplitter>
#include <QStackedWidget>

#include <algorithm>

namespace etcmgr {

using namespace std::chrono_literals;

TimelinePage::TimelinePage(AppContext& context, QWidget* parent)
    : QWidget(parent), m_context(context), m_model(new TimelineModel(context, this))
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(createToolbar());

    m_view = new QListView;
    m_view->setObjectName(QStringLiteral("timeline"));
    m_view->setModel(m_model);
    m_view->setItemDelegate(new TimelineDelegate(m_view));
    m_view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_view->setResizeMode(QListView::Adjust);
    m_view->setMouseTracking(true);
    m_view->setAccessibleName(tr("Timeline"));
    m_empty = mutedLabel({});
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setContentsMargins(24, 24, 24, 24);
    m_listStack = new QStackedWidget;
    m_listStack->addWidget(m_view);
    m_listStack->addWidget(m_empty);
    m_listStack->setMinimumWidth(240);

    m_panel = new RevisionPanel(context);
    m_panel->setMinimumWidth(280);
    m_splitter = new QSplitter(Qt::Horizontal);
    m_splitter->setHandleWidth(1);
    m_splitter->setChildrenCollapsible(false);
    m_splitter->addWidget(m_listStack);
    m_splitter->addWidget(m_panel);
    m_splitter->setStretchFactor(0, 2);
    m_splitter->setStretchFactor(1, 3);
    layout->addWidget(m_splitter, 1);

    m_delay.setSingleShot(true);
    m_delay.setInterval(250ms);
    connect(&m_delay, &QTimer::timeout, this, &TimelinePage::applyFilter);
    connect(m_view->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            &TimelinePage::updateSelection);
    connect(m_model, &TimelineModel::loaded, this, [this] {
        const bool empty = m_model->rowCount() == 0;
        m_empty->setText(tr("No change matches these criteria."));
        m_listStack->setCurrentIndex(empty ? 1 : 0);
        const int row = m_wanted.isEmpty() ? -1 : m_model->rowOf(m_wanted);
        if (row >= 0) {
            selectRow(row);
        } else if (empty || !m_view->selectionModel()->hasSelection()) {
            m_shown.clear();
            m_panel->clear();
        }
    });
    connect(m_model, &TimelineModel::failed, this, [this](const Error& error) {
        m_empty->setText(error.fullText());
        m_listStack->setCurrentIndex(1);
    });
    connect(m_panel, &RevisionPanel::historyRequested, this, &TimelinePage::showPath);
    connect(m_panel, &RevisionPanel::messageRequested, this, &TimelinePage::messageRequested);
    connect(&context, &AppContext::directorySelected, this, [this] {
        m_wanted.clear();
        m_shown.clear();
        m_view->clearSelection();
        clearFilters();
    });
    // Tags change without a new revision, so every status reloads the list.
    connect(&context, &AppContext::statusChanged, this, [this] { m_model->reload(); });
}

QWidget* TimelinePage::createToolbar()
{
    auto* bar = new QFrame;
    bar->setObjectName(QStringLiteral("toolbar"));
    auto* layout = new QHBoxLayout(bar);
    layout->setContentsMargins(14, 10, 14, 10);
    m_search = new QLineEdit;
    m_search->setObjectName(QStringLiteral("search"));
    m_search->setPlaceholderText(tr("Search a path, a user, a process or a command"));
    m_search->setClearButtonEnabled(true);
    m_search->setMinimumWidth(120);
    layout->addWidget(m_search, 1);
    m_chip = new QToolButton;
    m_chip->setObjectName(QStringLiteral("chip"));
    m_chip->setIcon(Theme::icon(QStringLiteral("close"), &Theme::Colors::muted));
    m_chip->setIconSize({12, 12});
    m_chip->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_chip->setLayoutDirection(Qt::RightToLeft);
    m_chip->setToolTip(tr("Remove this filter"));
    m_chip->hide();
    layout->addWidget(m_chip);
    m_period = new CalmComboBox;
    m_period->setAccessibleName(tr("Period"));
    m_period->addItem(tr("All dates"), 0);
    m_period->addItem(tr("Today"), 1);
    m_period->addItem(tr("Last 7 days"), 7);
    m_period->addItem(tr("Last 30 days"), 30);
    layout->addWidget(m_period);
    auto* snapshot =
        iconButton(QStringLiteral("snapshot"), {}, tr("Record the current state with a note"));
    layout->addWidget(snapshot);
    auto* refresh = iconButton(QStringLiteral("refresh"), {}, tr("Refresh (F5)"));
    refresh->setShortcut(QKeySequence::Refresh);
    layout->addWidget(refresh);

    connect(m_search, &QLineEdit::textChanged, &m_delay, qOverload<>(&QTimer::start));
    connect(m_period, &QComboBox::activated, this, [this] {
        const int days = m_period->currentData().toInt();
        m_filter.since =
            days == 0 ? QDateTime() : QDate::currentDate().addDays(1 - days).startOfDay();
        m_filter.until = {};
        applyFilter();
    });
    connect(m_chip, &QToolButton::clicked, this, &TimelinePage::clearFilters);
    connect(snapshot, &QToolButton::clicked, this, &TimelinePage::takeSnapshot);
    connect(refresh, &QToolButton::clicked, &m_context, &AppContext::refresh);
    return bar;
}

void TimelinePage::applyFilter()
{
    m_delay.stop();
    m_filter.text = m_search->text().trimmed();
    QString chip;
    if (!m_filter.user.isEmpty()) {
        chip = tr("User: %1").arg(m_filter.user);
    } else if (!m_filter.process.isEmpty()) {
        chip = tr("Process: %1").arg(m_filter.process);
    } else if (!m_filter.path.isEmpty()) {
        chip = tr("File: %1").arg(m_filter.path);
    } else if (m_filter.until.isValid()) {
        chip = dayText(m_filter.since.date());
    }
    m_chip->setToolTip(chip.isEmpty() ? QString() : tr("Remove this filter (%1)").arg(chip));
    m_chip->setText(fontMetrics().elidedText(chip, Qt::ElideMiddle, 180));
    m_chip->setVisible(!chip.isEmpty());
    m_model->setFilter(m_filter);
}

void TimelinePage::clearFilters()
{
    m_filter = {};
    const QSignalBlocker blocker(m_search);
    m_search->clear();
    m_period->setCurrentIndex(0);
    applyFilter();
}

void TimelinePage::showUser(const QString& user)
{
    m_filter = {.user = user};
    applyFilter();
}

void TimelinePage::showProcess(const QString& process)
{
    m_filter = {.process = process};
    applyFilter();
}

void TimelinePage::showPath(const QString& path)
{
    m_filter = {.path = path};
    applyFilter();
}

void TimelinePage::showDay(const QDate& day)
{
    m_filter = {.since = day.startOfDay(), .until = day.endOfDay()};
    applyFilter();
}

void TimelinePage::selectRow(int row)
{
    const auto index = m_model->index(row);
    m_view->selectionModel()->setCurrentIndex(index, QItemSelectionModel::ClearAndSelect);
    m_view->scrollTo(index);
}

void TimelinePage::selectRevision(const QString& id)
{
    m_wanted = id;
    if (const int row = m_model->rowOf(id); row >= 0) {
        selectRow(row);
    } else {
        m_model->reload();
    }
}

void TimelinePage::updateSelection()
{
    auto rows = m_view->selectionModel()->selectedIndexes();
    if (rows.isEmpty()) {
        return; // The model is being reset: the selection comes back afterwards.
    }
    std::ranges::sort(rows, {}, &QModelIndex::row);
    const auto newest = m_model->at(rows.first().row());
    const auto oldest = m_model->at(rows.last().row());
    m_wanted = rows.size() == 1 ? newest.id : QString();
    const QString key = oldest.id + newest.id;
    if (key == m_shown) {
        return; // A reload must not lose the file or the scroll position.
    }
    m_shown = key;
    if (rows.size() == 1) {
        m_panel->showRevision(newest);
    } else {
        m_panel->showComparison(oldest, newest);
    }
}

void TimelinePage::takeSnapshot()
{
    bool accepted = false;
    const QString note = QInputDialog::getText(
        this, tr("Snapshot"), tr("Note, for example: before the network migration"),
        QLineEdit::Normal, {}, &accepted);
    if (!accepted) {
        return;
    }
    m_context.request(QStringLiteral("snapshot"), {{"note", note}}, this,
                      [this](const Result<QJsonValue>& reply) {
                          if (!reply) {
                              showError(this, reply.error());
                          } else {
                              emit messageRequested(reply->toArray().isEmpty()
                                                        ? tr("Everything was already recorded.")
                                                        : tr("The current state was recorded."));
                          }
                      });
}

Qt::Orientation TimelinePage::orientation() const
{
    return m_splitter->orientation();
}

void TimelinePage::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    const auto wanted = event->size().width() < 760 ? Qt::Vertical : Qt::Horizontal;
    if (m_splitter->orientation() != wanted) {
        m_splitter->setOrientation(wanted);
        const int size = wanted == Qt::Vertical ? event->size().height() : event->size().width();
        m_splitter->setSizes({size * 2 / 5, size * 3 / 5});
    }
}

} // namespace etcmgr
