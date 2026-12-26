#include "gui/timeline/TimelineModel.h"

#include "gui/Theme.h"
#include "gui/widgets/Widgets.h"

#include <QPainter>

#include <algorithm>

namespace etcmgr {
namespace {

constexpr int kRowHeight = 58;
constexpr int kDayHeight = 30;
constexpr int kLane = 22; ///< Horizontal position of the line.
constexpr int kTextLeft = 44;

} // namespace

TimelineModel::TimelineModel(AppContext& context, QObject* parent)
    : QAbstractListModel(parent), m_context(context)
{
}

int TimelineModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(m_revisions.size());
}

QVariant TimelineModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= m_revisions.size()) {
        return {};
    }
    const auto& revision = m_revisions.at(index.row());
    switch (role) {
    case RevisionRole:
        return QVariant::fromValue(revision);
    case FirstOfDayRole:
        return index.row() == 0 ||
               m_revisions.at(index.row() - 1).time.date() != revision.time.date();
    case LastRole:
        return m_complete && index.row() + 1 == m_revisions.size();
    case Qt::DisplayRole:
        return revision.subject;
    case Qt::AccessibleTextRole:
        return QStringLiteral("%1, %2, %3")
            .arg(revision.subject, authorText(revision), revision.time.toString(Qt::ISODate));
    default:
        return {};
    }
}

bool TimelineModel::canFetchMore(const QModelIndex& parent) const
{
    return !parent.isValid() && !m_complete && !m_loading;
}

void TimelineModel::fetchMore(const QModelIndex&)
{
    load(static_cast<int>(m_revisions.size()), kPageSize);
}

void TimelineModel::setFilter(const RevisionFilter& filter)
{
    m_filter = filter;
    ++m_generation;
    load(0, kPageSize);
}

void TimelineModel::reload()
{
    ++m_generation;
    load(0, std::clamp(static_cast<int>(m_revisions.size()) + 1, kPageSize, 1000));
}

int TimelineModel::rowOf(const QString& id) const
{
    const auto found = std::ranges::find(m_revisions, id, &Revision::id);
    return found == m_revisions.end() ? -1 : static_cast<int>(found - m_revisions.begin());
}

void TimelineModel::load(int skip, int limit)
{
    if (m_context.directoryId().isEmpty()) {
        return;
    }
    m_loading = true;
    RevisionFilter filter = m_filter;
    filter.skip = skip;
    filter.limit = limit;
    m_context.request(
        QStringLiteral("log"), {{"filter", toJson(filter)}}, this,
        [this, skip, limit, generation = m_generation](const Result<QJsonValue>& reply) {
            if (generation != m_generation) {
                return;
            }
            m_loading = false;
            if (!reply) {
                emit failed(reply.error());
                return;
            }
            const auto revisions = listFromJson<Revision>(*reply);
            m_complete = revisions.size() < limit;
            if (skip == 0) {
                beginResetModel();
                m_revisions = revisions;
                endResetModel();
            } else if (!revisions.isEmpty()) {
                beginInsertRows({}, skip, skip + static_cast<int>(revisions.size()) - 1);
                m_revisions.append(revisions);
                endInsertRows();
            }
            emit loaded();
        });
}

QSize TimelineDelegate::sizeHint(const QStyleOptionViewItem&, const QModelIndex& index) const
{
    const bool day = index.data(TimelineModel::FirstOfDayRole).toBool();
    return {200, kRowHeight + (day ? kDayHeight : 0)};
}

void TimelineDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option,
                             const QModelIndex& index) const
{
    const auto revision = index.data(TimelineModel::RevisionRole).value<Revision>();
    const auto& colors = Theme::colors();
    const bool selected = option.state.testFlag(QStyle::State_Selected);
    const bool hovered = option.state.testFlag(QStyle::State_MouseOver);
    QRect row = option.rect;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);

    QFont small = option.font;
    small.setPointSizeF(small.pointSizeF() * 0.9);
    QFont bold = option.font;
    bold.setWeight(QFont::DemiBold);

    const bool first = index.row() == 0;
    const bool last = index.data(TimelineModel::LastRole).toBool();
    const int lineTop = row.top();
    if (index.data(TimelineModel::FirstOfDayRole).toBool()) {
        painter->setFont(small);
        painter->setPen(colors.muted);
        painter->drawText(
            QRect(row.left() + kTextLeft, row.top(), row.width() - kTextLeft, kDayHeight),
            static_cast<int>(Qt::AlignLeft | Qt::AlignVCenter), dayText(revision.time.date()));
        row.setTop(row.top() + kDayHeight);
    }
    if (selected || hovered) {
        QColor background = colors.raised;
        background.setAlphaF(selected ? 1.0F : 0.5F);
        painter->setPen(Qt::NoPen);
        painter->setBrush(background);
        painter->drawRoundedRect(row.adjusted(kTextLeft - 8, 2, -6, -2), 6, 6);
    }

    // Line of time, with a point colored by the origin of the revision.
    const QPoint center(row.left() + kLane, row.center().y());
    painter->setPen(QPen(colors.border, 2));
    if (!first) {
        painter->drawLine(center.x(), lineTop, center.x(), center.y());
    }
    if (!last) {
        painter->drawLine(center.x(), center.y(), center.x(), option.rect.bottom() + 1);
    }
    painter->setPen(QPen(colors.surface, 2));
    painter->setBrush(sourceColor(revision.source));
    painter->drawEllipse(center, selected ? 8 : 6, selected ? 8 : 6);

    const QRect text = row.adjusted(kTextLeft, 8, -16, -8);
    const int half = text.height() / 2;
    int right = text.right();

    painter->setFont(small);
    painter->setPen(colors.muted);
    const QString time = revision.time.toString(QStringLiteral("HH:mm:ss"));
    painter->drawText(QRect(text.left(), text.top(), text.width(), half),
                      static_cast<int>(Qt::AlignRight | Qt::AlignVCenter), time);
    right -= painter->fontMetrics().horizontalAdvance(time) + 10;

    for (const auto& tag : revision.tags) {
        const QString label =
            painter->fontMetrics().elidedText(tag, Qt::ElideRight, text.width() / 3);
        const int width = painter->fontMetrics().horizontalAdvance(label) + 14;
        if (right - width < text.left() + text.width() / 3) {
            break;
        }
        const QRect chip(right - width, text.top() + 1, width, half - 2);
        painter->setPen(QPen(colors.accent, 1));
        painter->setBrush(Qt::NoBrush);
        painter->drawRoundedRect(chip, 8, 8);
        painter->setPen(colors.accent);
        painter->drawText(chip, static_cast<int>(Qt::AlignCenter), label);
        right -= width + 6;
    }

    painter->setFont(bold);
    painter->setPen(colors.text);
    painter->drawText(
        QRect(text.left(), text.top(), right - text.left(), half),
        static_cast<int>(Qt::AlignLeft | Qt::AlignVCenter),
        painter->fontMetrics().elidedText(revision.subject, Qt::ElideMiddle, right - text.left()));

    QStringList details{authorText(revision)};
    // For these origins the author already tells the same thing.
    if (revision.source != RevisionSource::Monitor && revision.source != RevisionSource::Offline) {
        details.append(sourceLabel(revision.source));
    }
    if (revision.fileCount > 1) {
        details.append(tr("%1 files").arg(revision.fileCount));
    }
    painter->setFont(small);
    painter->setPen(colors.muted);
    painter->drawText(QRect(text.left(), text.top() + half, text.width(), half),
                      static_cast<int>(Qt::AlignLeft | Qt::AlignVCenter),
                      painter->fontMetrics().elidedText(details.join(QStringLiteral("  ·  ")),
                                                        Qt::ElideRight, text.width()));
    painter->restore();
}

} // namespace etcmgr
