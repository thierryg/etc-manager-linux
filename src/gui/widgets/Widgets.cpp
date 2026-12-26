#include "gui/widgets/Widgets.h"

#include "gui/Theme.h"

#include <QLocale>
#include <QMessageBox>
#include <QResizeEvent>

#include <algorithm>

namespace etcmgr {

Card::Card(const QString& title, const QString& description, QWidget* parent)
    : QFrame(parent), m_body(new QVBoxLayout(this))
{
    setObjectName(QStringLiteral("card"));
    m_body->setContentsMargins(16, 14, 16, 14);
    m_body->setSpacing(8);
    if (!title.isEmpty()) {
        auto* label = textLabel(title);
        label->setObjectName(QStringLiteral("cardTitle"));
        m_body->addWidget(label);
    }
    if (!description.isEmpty()) {
        m_body->addWidget(mutedLabel(description));
    }
}

ResponsiveGrid::ResponsiveGrid(int minimumColumnWidth, QWidget* parent)
    : QWidget(parent), m_grid(new QGridLayout(this)), m_minimumColumnWidth(minimumColumnWidth)
{
    m_grid->setContentsMargins(0, 0, 0, 0);
    m_grid->setSpacing(12);
    // The widget must be able to shrink below the width of its current columns.
    m_grid->setSizeConstraint(QLayout::SetNoConstraint);
}

void ResponsiveGrid::addWidget(QWidget* widget)
{
    m_widgets.append(widget);
    arrange(std::max(1, m_columns));
}

QSize ResponsiveGrid::minimumSizeHint() const
{
    return {m_minimumColumnWidth, m_grid->minimumSize().height()};
}

void ResponsiveGrid::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    const int count = std::max(1, static_cast<int>(m_widgets.size()));
    const int columns = std::clamp((event->size().width() + m_grid->spacing()) /
                                       (m_minimumColumnWidth + m_grid->spacing()),
                                   1, count);
    if (columns != m_columns) {
        arrange(columns);
    }
}

void ResponsiveGrid::arrange(int columns)
{
    m_columns = columns;
    while (auto* item = m_grid->takeAt(0)) {
        delete item; // Only the layout item: the widget is added again below.
    }
    for (int column = 0; column < m_grid->columnCount(); ++column) {
        m_grid->setColumnStretch(column, column < columns ? 1 : 0);
    }
    for (int i = 0; i < m_widgets.size(); ++i) {
        m_grid->addWidget(m_widgets.at(i), i / columns, i % columns);
        m_grid->setColumnStretch(i % columns, 1);
    }
    updateGeometry();
}

FlowLayout::FlowLayout(QWidget* parent, int gap) : QLayout(parent), m_gap(gap) {}

FlowLayout::~FlowLayout()
{
    qDeleteAll(m_items);
}

QLayoutItem* FlowLayout::takeAt(int index)
{
    return index >= 0 && index < m_items.size() ? m_items.takeAt(index) : nullptr;
}

int FlowLayout::heightForWidth(int width) const
{
    return arrange({0, 0, width, 0}, false);
}

void FlowLayout::setGeometry(const QRect& rect)
{
    QLayout::setGeometry(rect);
    arrange(rect, true);
}

QSize FlowLayout::minimumSize() const
{
    QSize size;
    for (const auto* item : m_items) {
        size = size.expandedTo(item->minimumSize());
    }
    const auto margins = contentsMargins();
    return size + QSize(margins.left() + margins.right(), margins.top() + margins.bottom());
}

int FlowLayout::arrange(const QRect& rect, bool apply) const
{
    const auto margins = contentsMargins();
    const QRect area = rect.marginsRemoved(margins);
    int x = area.x();
    int y = area.y();
    int lineHeight = 0;
    for (auto* item : m_items) {
        if (item->isEmpty()) {
            continue; // Hidden widget.
        }
        const QSize size = item->sizeHint();
        if (x > area.x() && x + size.width() > area.right() + 1) {
            x = area.x();
            y += lineHeight + m_gap;
            lineHeight = 0;
        }
        if (apply) {
            item->setGeometry({QPoint(x, y), size});
        }
        x += size.width() + m_gap;
        lineHeight = std::max(lineHeight, size.height());
    }
    return y + lineHeight - rect.y() + margins.bottom();
}

ScrollPage::ScrollPage(const QString& title, const QString& description, QWidget* parent)
    : QScrollArea(parent)
{
    setWidgetResizable(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* content = new QWidget;
    content->setObjectName(QStringLiteral("pageContent"));
    m_body = new QVBoxLayout(content);
    m_body->setContentsMargins(24, 20, 24, 24);
    m_body->setSpacing(12);
    auto* heading = textLabel(title);
    heading->setObjectName(QStringLiteral("pageTitle"));
    m_body->addWidget(heading);
    m_body->addWidget(mutedLabel(description));
    setWidget(content);
}

QLabel* textLabel(const QString& text, QWidget* parent)
{
    auto* label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

QLabel* mutedLabel(const QString& text, QWidget* parent)
{
    auto* label = textLabel(text, parent);
    label->setObjectName(QStringLiteral("muted"));
    return label;
}

QPushButton* primaryButton(const QString& text, QWidget* parent)
{
    auto* button = new QPushButton(text, parent);
    button->setProperty("primary", true);
    return button;
}

QToolButton* iconButton(const QString& icon, const QString& text, const QString& toolTip,
                        QWidget* parent)
{
    auto* button = new QToolButton(parent);
    button->setIcon(Theme::icon(icon));
    button->setIconSize({18, 18});
    button->setText(text);
    button->setToolTip(toolTip);
    button->setAccessibleName(text.isEmpty() ? toolTip : text);
    button->setToolButtonStyle(text.isEmpty() ? Qt::ToolButtonIconOnly
                                              : Qt::ToolButtonTextBesideIcon);
    return button;
}

void showError(QWidget* parent, const Error& error)
{
    QMessageBox box(QMessageBox::Warning, QObject::tr("Etc Manager"), error.message,
                    QMessageBox::Ok, parent);
    box.setTextFormat(Qt::PlainText);
    box.setInformativeText(error.details);
    box.exec();
}

void clearLayout(QLayout* layout)
{
    while (auto* item = layout->takeAt(0)) {
        if (auto* widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        } else if (auto* child = item->layout()) {
            clearLayout(child);
        }
        delete item;
    }
}

QString sourceLabel(RevisionSource source)
{
    switch (source) {
    case RevisionSource::Monitor:
        return QObject::tr("Detected");
    case RevisionSource::Baseline:
        return QObject::tr("Initial snapshot");
    case RevisionSource::Offline:
        return QObject::tr("Found at startup");
    case RevisionSource::Revert:
        return QObject::tr("Revert");
    case RevisionSource::Restore:
        return QObject::tr("Restore");
    case RevisionSource::Manual:
        return QObject::tr("Snapshot");
    case RevisionSource::Configuration:
        return QObject::tr("Settings");
    case RevisionSource::External:
        return QObject::tr("External");
    }
    return {};
}

QString kindLabel(ChangeKind kind)
{
    switch (kind) {
    case ChangeKind::Added:
        return QObject::tr("Added");
    case ChangeKind::Modified:
        return QObject::tr("Modified");
    case ChangeKind::Deleted:
        return QObject::tr("Deleted");
    case ChangeKind::Permissions:
        return QObject::tr("Permissions");
    }
    return {};
}

QColor kindColor(ChangeKind kind)
{
    const auto& colors = Theme::colors();
    switch (kind) {
    case ChangeKind::Added:
        return colors.success;
    case ChangeKind::Modified:
        return colors.info;
    case ChangeKind::Deleted:
        return colors.error;
    case ChangeKind::Permissions:
        return colors.warning;
    }
    return colors.text;
}

QColor sourceColor(RevisionSource source)
{
    const auto& colors = Theme::colors();
    switch (source) {
    case RevisionSource::Monitor:
        return colors.accent;
    case RevisionSource::Offline:
        return colors.warning;
    case RevisionSource::Revert:
    case RevisionSource::Restore:
        return colors.info;
    case RevisionSource::Manual:
        return colors.success;
    default:
        return colors.muted;
    }
}

QString authorText(const Revision& revision)
{
    const auto& actor = revision.actor;
    if (actor.isKnown()) {
        const QString user = actor.displayUser();
        if (user.isEmpty()) {
            return QObject::tr("process %1, already finished").arg(actor.pid);
        }
        return actor.process.isEmpty() ? user : QObject::tr("%1 with %2").arg(user, actor.process);
    }
    switch (revision.source) {
    case RevisionSource::Baseline:
    case RevisionSource::Configuration:
        return QObject::tr("Etc Manager");
    case RevisionSource::Offline:
        return QObject::tr("changed while the service was stopped");
    case RevisionSource::External:
        return actor.user;
    default:
        return QObject::tr("unknown process");
    }
}

QString dayText(const QDate& date)
{
    const auto days = date.daysTo(QDate::currentDate());
    return days == 0   ? QObject::tr("Today")
           : days == 1 ? QObject::tr("Yesterday")
                       : QLocale().toString(date, QStringLiteral("dddd d MMMM yyyy"));
}

} // namespace etcmgr
