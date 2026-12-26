/// @file ActivityChart.h
/// Charts of the overview.
#pragma once

#include "core/Types.h"

#include <QWidget>

namespace etcmgr {

/// Number of changes per day. The value of a bar is shown under the pointer.
class ActivityChart final : public QWidget
{
    Q_OBJECT

public:
    explicit ActivityChart(QWidget* parent = nullptr);

    void setDays(const Statistics::Counter& days);
    [[nodiscard]] QSize sizeHint() const override { return {400, 170}; }
    [[nodiscard]] QSize minimumSizeHint() const override { return {200, 150}; }

signals:
    void daySelected(const QDate& day);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    [[nodiscard]] QRectF plotArea() const;
    [[nodiscard]] int indexAt(double x) const;

    Statistics::Counter m_days;
    int m_hovered{-1};
};

/// Horizontal bars with a name and a value.
class RankingChart final : public QWidget
{
    Q_OBJECT

public:
    explicit RankingChart(QWidget* parent = nullptr);

    void setItems(const Statistics::Counter& items);
    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override { return {160, sizeHint().height()}; }

signals:
    void itemSelected(const QString& name);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    bool event(QEvent* event) override;

private:
    static constexpr int kRowHeight = 36;
    static constexpr int kMaximumRows = 5;
    Statistics::Counter m_items;
};

} // namespace etcmgr
