/// @file TimelineModel.h
/// Revisions of the selected directory, loaded progressively.
#pragma once

#include "gui/AppContext.h"

#include <QAbstractListModel>
#include <QStyledItemDelegate>

namespace etcmgr {

class TimelineModel final : public QAbstractListModel
{
    Q_OBJECT

public:
    enum Role {
        RevisionRole = Qt::UserRole + 1,
        FirstOfDayRole, ///< True for the most recent revision of a day.
        LastRole,       ///< True for the oldest revision.
    };

    explicit TimelineModel(AppContext& context, QObject* parent = nullptr);

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] bool canFetchMore(const QModelIndex& parent) const override;
    void fetchMore(const QModelIndex& parent) override;

    void setFilter(const RevisionFilter& filter);
    [[nodiscard]] const RevisionFilter& filter() const { return m_filter; }
    /// Reads the revisions again and keeps the number of rows already loaded.
    void reload();

    [[nodiscard]] Revision at(int row) const { return m_revisions.value(row); }
    [[nodiscard]] int rowOf(const QString& id) const;

signals:
    void loaded();
    void failed(const etcmgr::Error& error);

private:
    void load(int skip, int limit);

    static constexpr int kPageSize = 100;

    AppContext& m_context;
    RevisionFilter m_filter;
    QList<Revision> m_revisions;
    bool m_complete{true};
    bool m_loading{false};
    int m_generation{0}; ///< Identifies the replies of an obsolete filter.
};

/// Draws the line of time, the points and the text of each revision.
class TimelineDelegate final : public QStyledItemDelegate
{
    Q_OBJECT

public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override;
    [[nodiscard]] QSize sizeHint(const QStyleOptionViewItem& option,
                                 const QModelIndex& index) const override;
};

} // namespace etcmgr
