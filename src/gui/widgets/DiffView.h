/// @file DiffView.h
/// Colored difference with line numbers.
#pragma once

#include "core/DiffModel.h"

#include <QPlainTextEdit>

namespace etcmgr {

class DiffView final : public QPlainTextEdit
{
    Q_OBJECT

public:
    explicit DiffView(QWidget* parent = nullptr);

    void setDiff(const QString& text, bool truncated = false);
    /// Shows a sentence instead of a difference.
    void setMessage(const QString& text);
    [[nodiscard]] const QList<DiffLine>& lines() const { return m_lines; }

protected:
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    class Gutter;
    void rebuild();
    void updateMargin();
    void paintGutter(QPaintEvent* event);
    [[nodiscard]] int gutterWidth() const;

    Gutter* m_gutter;
    QList<DiffLine> m_lines;
};

} // namespace etcmgr
