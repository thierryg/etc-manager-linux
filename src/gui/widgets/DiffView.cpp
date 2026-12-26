#include "gui/widgets/DiffView.h"

#include "gui/Theme.h"

#include <QFontDatabase>
#include <QPainter>
#include <QTextBlock>

#include <algorithm>

namespace etcmgr {

/// Margin that shows the line numbers.
class DiffView::Gutter final : public QWidget
{
public:
    explicit Gutter(DiffView& view) : QWidget(&view), m_view(view) {}
    [[nodiscard]] QSize sizeHint() const override { return {m_view.gutterWidth(), 0}; }

protected:
    void paintEvent(QPaintEvent* event) override { m_view.paintGutter(event); }

private:
    DiffView& m_view;
};

DiffView::DiffView(QWidget* parent) : QPlainTextEdit(parent), m_gutter(new Gutter(*this))
{
    setObjectName(QStringLiteral("diff"));
    setReadOnly(true);
    setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    setLineWrapMode(QPlainTextEdit::NoWrap);
    setAccessibleName(tr("Differences"));
    connect(this, &QPlainTextEdit::updateRequest, m_gutter, [this](const QRect& rect, int dy) {
        if (dy != 0) {
            m_gutter->scroll(0, dy);
        } else {
            m_gutter->update(0, rect.y(), m_gutter->width(), rect.height());
        }
    });
}

void DiffView::setDiff(const QString& text, bool truncated)
{
    m_lines = parseUnifiedDiff(text);
    if (truncated) {
        m_lines.append({DiffLine::Kind::Note,
                        tr("The rest is not displayed. Save a patch to read everything.")});
    }
    rebuild();
}

void DiffView::setMessage(const QString& text)
{
    m_lines = {{DiffLine::Kind::Note, text}};
    rebuild();
}

void DiffView::rebuild()
{
    const auto& colors = Theme::colors();
    clear();
    QTextCursor cursor(document());
    cursor.beginEditBlock();
    for (qsizetype i = 0; i < m_lines.size(); ++i) {
        const auto& line = m_lines.at(i);
        QTextBlockFormat block;
        QTextCharFormat format;
        format.setForeground(colors.text);
        QString prefix = QStringLiteral("  ");
        switch (line.kind) {
        case DiffLine::Kind::Added:
            block.setBackground(colors.addedLine);
            prefix = QStringLiteral("+ ");
            break;
        case DiffLine::Kind::Removed:
            block.setBackground(colors.removedLine);
            prefix = QStringLiteral("- ");
            break;
        case DiffLine::Kind::Hunk:
            block.setBackground(colors.raised);
            format.setForeground(colors.muted);
            prefix.clear();
            break;
        case DiffLine::Kind::File:
            format.setFontWeight(QFont::Bold);
            prefix.clear();
            break;
        case DiffLine::Kind::Note:
            format.setForeground(colors.muted);
            prefix.clear();
            break;
        case DiffLine::Kind::Context:
            break;
        }
        if (i > 0) {
            cursor.insertBlock();
        }
        cursor.setBlockFormat(block);
        cursor.insertText(prefix + line.text, format);
    }
    cursor.endEditBlock();
    updateMargin();
    moveCursor(QTextCursor::Start);
}

int DiffView::gutterWidth() const
{
    int largest = 0;
    for (const auto& line : m_lines) {
        largest = std::max({largest, line.oldNumber, line.newNumber});
    }
    if (largest == 0) {
        return 0;
    }
    const int digits = static_cast<int>(QString::number(largest).size());
    return 2 * digits * fontMetrics().horizontalAdvance(QLatin1Char('9')) + 26;
}

void DiffView::updateMargin()
{
    setViewportMargins(gutterWidth(), 0, 0, 0);
    const QRect area = contentsRect();
    m_gutter->setGeometry(area.left(), area.top(), gutterWidth(), area.height());
    m_gutter->update();
}

void DiffView::resizeEvent(QResizeEvent* event)
{
    QPlainTextEdit::resizeEvent(event);
    updateMargin();
}

void DiffView::changeEvent(QEvent* event)
{
    QPlainTextEdit::changeEvent(event);
    if (event->type() == QEvent::PaletteChange && !m_lines.isEmpty()) {
        rebuild();
    }
}

void DiffView::paintGutter(QPaintEvent* event)
{
    QPainter painter(m_gutter);
    const auto& colors = Theme::colors();
    painter.fillRect(event->rect(), colors.window);
    painter.setFont(font());
    painter.setPen(colors.muted);
    const int column = (gutterWidth() - 14) / 2;
    auto block = firstVisibleBlock();
    auto top = blockBoundingGeometry(block).translated(contentOffset()).top();
    while (block.isValid() && top <= event->rect().bottom()) {
        const auto line = m_lines.value(block.blockNumber());
        const auto height = blockBoundingRect(block).height();
        const auto draw = [&](int x, int number) {
            if (number > 0) {
                painter.drawText(QRectF(x, top, column, height),
                                 static_cast<int>(Qt::AlignRight | Qt::AlignVCenter),
                                 QString::number(number));
            }
        };
        draw(0, line.oldNumber);
        draw(column + 6, line.newNumber);
        block = block.next();
        top += height;
    }
}

} // namespace etcmgr
