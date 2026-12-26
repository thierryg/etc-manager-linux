#include "gui/widgets/ActivityChart.h"

#include "gui/Theme.h"

#include <QHelpEvent>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>

#include <algorithm>

namespace etcmgr {
namespace {

int maximum(const Statistics::Counter& items)
{
    int result = 0;
    for (const auto& item : items) {
        result = std::max(result, item.second);
    }
    return result;
}

/// Rounds up to 2, 4 or 10 times a power of ten, so that the middle line has
/// an integer value.
int niceMaximum(int value)
{
    for (int power = 1;; power *= 10) {
        for (const int factor : {2, 4, 10}) {
            if (factor * power >= value) {
                return factor * power;
            }
        }
    }
}

} // namespace

ActivityChart::ActivityChart(QWidget* parent) : QWidget(parent)
{
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setAccessibleName(tr("Changes per day"));
}

void ActivityChart::setDays(const Statistics::Counter& days)
{
    m_days = days;
    update();
}

QRectF ActivityChart::plotArea() const
{
    return QRectF(rect()).adjusted(34, 10, -4, -24);
}

int ActivityChart::indexAt(double x) const
{
    const auto area = plotArea();
    if (m_days.isEmpty() || x < area.left() || x >= area.right()) {
        return -1;
    }
    return static_cast<int>((x - area.left()) * static_cast<double>(m_days.size()) / area.width());
}

void ActivityChart::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto& colors = Theme::colors();
    const auto area = plotArea();
    const int top = niceMaximum(maximum(m_days));
    QFont small = font();
    small.setPointSizeF(small.pointSizeF() * 0.85);
    painter.setFont(small);
    for (const int value : {0, top / 2, top}) {
        const double y = area.bottom() - area.height() * value / top;
        painter.setPen(QPen(colors.border, 1));
        painter.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        painter.setPen(colors.muted);
        painter.drawText(QRectF(0, y - 8, area.left() - 8, 16),
                         static_cast<int>(Qt::AlignRight | Qt::AlignVCenter),
                         QString::number(value));
    }
    if (m_days.isEmpty()) {
        return;
    }
    const double slot = area.width() / static_cast<double>(m_days.size());
    const double width = std::min(26.0, slot * 0.7);
    painter.setPen(Qt::NoPen);
    for (qsizetype i = 0; i < m_days.size(); ++i) {
        const double height = area.height() * m_days.at(i).second / top;
        if (height <= 0) {
            continue;
        }
        const QRectF bar(area.left() + slot * (static_cast<double>(i) + 0.5) - width / 2,
                         area.bottom() - height, width, height);
        const double radius = std::min({3.0, width / 2, height});
        QPainterPath path; // Only the top corners are rounded.
        path.moveTo(bar.bottomLeft());
        path.lineTo(bar.left(), bar.top() + radius);
        path.quadTo(bar.topLeft(), {bar.left() + radius, bar.top()});
        path.lineTo(bar.right() - radius, bar.top());
        path.quadTo(bar.topRight(), {bar.right(), bar.top() + radius});
        path.lineTo(bar.bottomRight());
        QColor color = colors.accent;
        if (m_hovered >= 0 && m_hovered != i) {
            color.setAlphaF(0.45F);
        }
        painter.fillPath(path, color);
    }
    painter.setPen(colors.muted);
    const auto label = [&](qsizetype index, Qt::Alignment alignment) {
        const auto day = QDate::fromString(m_days.at(index).first, Qt::ISODate);
        painter.drawText(QRectF(area.left(), area.bottom() + 5, area.width(), 18),
                         static_cast<int>(alignment),
                         QLocale().toString(day, QStringLiteral("d MMM")));
    };
    label(0, Qt::AlignLeft);
    label(m_days.size() / 2, Qt::AlignHCenter);
    label(m_days.size() - 1, Qt::AlignRight);
}

void ActivityChart::mouseMoveEvent(QMouseEvent* event)
{
    const int index = indexAt(event->position().x());
    if (index != m_hovered) {
        m_hovered = index;
        update();
    }
    if (index >= 0) {
        const auto& [day, count] = m_days.at(index);
        const QString date =
            QLocale().toString(QDate::fromString(day, Qt::ISODate), QStringLiteral("ddd d MMMM"));
        QToolTip::showText(event->globalPosition().toPoint(),
                           tr("%1. Changes: %2").arg(date).arg(count), this);
    }
}

void ActivityChart::mousePressEvent(QMouseEvent* event)
{
    if (const int index = indexAt(event->position().x()); index >= 0) {
        emit daySelected(QDate::fromString(m_days.at(index).first, Qt::ISODate));
    }
}

void ActivityChart::leaveEvent(QEvent*)
{
    m_hovered = -1;
    update();
}

RankingChart::RankingChart(QWidget* parent) : QWidget(parent)
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void RankingChart::setItems(const Statistics::Counter& items)
{
    m_items = items.first(std::min<qsizetype>(kMaximumRows, items.size()));
    setCursor(m_items.isEmpty() ? Qt::ArrowCursor : Qt::PointingHandCursor);
    updateGeometry();
    update();
}

QSize RankingChart::sizeHint() const
{
    return {260, static_cast<int>(std::max<qsizetype>(1, m_items.size())) * kRowHeight};
}

void RankingChart::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto& colors = Theme::colors();
    if (m_items.isEmpty()) {
        painter.setPen(colors.muted);
        painter.drawText(rect(), static_cast<int>(Qt::AlignLeft | Qt::AlignVCenter),
                         tr("Nothing in this period"));
        return;
    }
    const int top = std::max(1, maximum(m_items));
    for (int i = 0; i < m_items.size(); ++i) {
        const auto& [name, count] = m_items.at(i);
        const QRect row(0, i * kRowHeight, width(), kRowHeight);
        const QString value = QString::number(count);
        const int valueWidth = fontMetrics().horizontalAdvance(value) + 8;
        painter.setPen(colors.text);
        painter.drawText(row.adjusted(0, 0, -valueWidth, -10),
                         static_cast<int>(Qt::AlignLeft | Qt::AlignVCenter),
                         fontMetrics().elidedText(name, Qt::ElideMiddle, width() - valueWidth));
        painter.setPen(colors.muted);
        painter.drawText(row.adjusted(0, 0, 0, -10),
                         static_cast<int>(Qt::AlignRight | Qt::AlignVCenter), value);
        painter.setPen(Qt::NoPen);
        const QRectF track(0, row.bottom() - 9, width(), 5);
        painter.setBrush(colors.raised);
        painter.drawRoundedRect(track, 2.5, 2.5);
        painter.setBrush(colors.accent);
        painter.drawRoundedRect(QRectF(track.topLeft(), QSizeF(track.width() * count / top, 5)),
                                2.5, 2.5);
    }
}

void RankingChart::mousePressEvent(QMouseEvent* event)
{
    const int index = static_cast<int>(event->position().y()) / kRowHeight;
    if (index >= 0 && index < m_items.size()) {
        emit itemSelected(m_items.at(index).first);
    }
}

bool RankingChart::event(QEvent* event)
{
    if (event->type() == QEvent::ToolTip) {
        const auto* help = static_cast<QHelpEvent*>(event);
        const int index = help->pos().y() / kRowHeight;
        if (index >= 0 && index < m_items.size()) {
            QToolTip::showText(help->globalPos(), m_items.at(index).first, this);
        }
        return true;
    }
    return QWidget::event(event);
}

} // namespace etcmgr
