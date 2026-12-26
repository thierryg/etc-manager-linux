/// @file Widgets.h
/// Small building blocks shared by the pages.
#pragma once

#include "core/Types.h"

#include <QComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QLabel>
#include <QLayout>
#include <QPushButton>
#include <QScrollArea>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

namespace etcmgr {

/// Framed group with an optional title and description.
class Card : public QFrame
{
    Q_OBJECT

public:
    explicit Card(const QString& title = {}, const QString& description = {},
                  QWidget* parent = nullptr);

    /// Layout that receives the content.
    [[nodiscard]] QVBoxLayout* body() const { return m_body; }

private:
    QVBoxLayout* m_body;
};

/// Grid that adapts its number of columns to the available width.
class ResponsiveGrid : public QWidget
{
    Q_OBJECT

public:
    explicit ResponsiveGrid(int minimumColumnWidth, QWidget* parent = nullptr);

    void addWidget(QWidget* widget);
    [[nodiscard]] int columns() const { return m_columns; }
    [[nodiscard]] QSize minimumSizeHint() const override;

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void arrange(int columns);

    QGridLayout* m_grid;
    QList<QWidget*> m_widgets;
    int m_minimumColumnWidth;
    int m_columns{0};
};

/// Places widgets side by side and continues on the next line when needed.
class FlowLayout final : public QLayout
{
public:
    explicit FlowLayout(QWidget* parent = nullptr, int gap = 6);
    ~FlowLayout() override;

    void addItem(QLayoutItem* item) override { m_items.append(item); }
    [[nodiscard]] int count() const override { return static_cast<int>(m_items.size()); }
    [[nodiscard]] QLayoutItem* itemAt(int index) const override { return m_items.value(index); }
    QLayoutItem* takeAt(int index) override;
    [[nodiscard]] Qt::Orientations expandingDirections() const override { return {}; }
    [[nodiscard]] bool hasHeightForWidth() const override { return true; }
    [[nodiscard]] int heightForWidth(int width) const override;
    void setGeometry(const QRect& rect) override;
    [[nodiscard]] QSize sizeHint() const override { return minimumSize(); }
    [[nodiscard]] QSize minimumSize() const override;

private:
    int arrange(const QRect& rect, bool apply) const;

    QList<QLayoutItem*> m_items;
    int m_gap;
};

/// Page with a title and a scrollable column of cards.
class ScrollPage : public QScrollArea
{
    Q_OBJECT

public:
    ScrollPage(const QString& title, const QString& description, QWidget* parent = nullptr);

protected:
    [[nodiscard]] QVBoxLayout* body() const { return m_body; }

private:
    QVBoxLayout* m_body;
};

/// Word-wrapped label that never interprets HTML.
[[nodiscard]] QLabel* textLabel(const QString& text, QWidget* parent = nullptr);
/// Same with the secondary color.
[[nodiscard]] QLabel* mutedLabel(const QString& text, QWidget* parent = nullptr);
/// Button for the main action of a page or dialog.
[[nodiscard]] QPushButton* primaryButton(const QString& text, QWidget* parent = nullptr);
/// Flat button with an icon.
[[nodiscard]] QToolButton* iconButton(const QString& icon, const QString& text,
                                      const QString& toolTip, QWidget* parent = nullptr);

/// Displays an error in a message box.
void showError(QWidget* parent, const Error& error);

/// Deletes every item of a layout, including nested layouts.
void clearLayout(QLayout* layout);

/// Texts for users.
[[nodiscard]] QString sourceLabel(RevisionSource source);
[[nodiscard]] QString kindLabel(ChangeKind kind);
[[nodiscard]] QColor kindColor(ChangeKind kind);
/// Color of the point of a revision in the timeline.
[[nodiscard]] QColor sourceColor(RevisionSource source);
/// "alice with vim", or the reason why the author is unknown.
[[nodiscard]] QString authorText(const Revision& revision);
/// "Today", "Yesterday" or a date.
[[nodiscard]] QString dayText(const QDate& date);

/// Ignores the wheel, so that scrolling a page never changes a value.
class CalmComboBox final : public QComboBox
{
public:
    using QComboBox::QComboBox;

protected:
    void wheelEvent(QWheelEvent* event) override { event->ignore(); }
};

} // namespace etcmgr
