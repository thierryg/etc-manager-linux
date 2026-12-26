#include "gui/Theme.h"

#include <QApplication>
#include <QGuiApplication>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPalette>
#include <QSettings>
#include <QStyleFactory>
#include <QSvgRenderer>

namespace etcmgr {
namespace {

Theme::Colors g_colors;
bool g_dark = false;

Theme::Colors lightColors()
{
    return {QColor(0xf3f5f7), QColor(0xffffff), QColor(0xe9eef1), QColor(0xd3dbe1),
            QColor(0x17212b), QColor(0x586675), QColor(0x0f766e), QColor(0xffffff),
            QColor(0x1f7a45), QColor(0x2563a8), QColor(0x96600a), QColor(0xb3261e),
            QColor(0xe3f5ea), QColor(0xfce8e6)};
}

Theme::Colors darkColors()
{
    return {QColor(0x12171c), QColor(0x1a2127), QColor(0x252e36), QColor(0x36414b),
            QColor(0xe4e9ed), QColor(0x97a6b4), QColor(0x3cc7b6), QColor(0x06201d),
            QColor(0x5fc98a), QColor(0x74b0f0), QColor(0xe5b04f), QColor(0xf2867e),
            QColor(0x17362a), QColor(0x44242a)};
}

QString styleSheet(const Theme::Colors& c)
{
    QString sheet = QStringLiteral(R"(
QMainWindow, QDialog, QWizard, QWizardPage, #page, #pageContent { background: @window; }
QToolTip { background: @surface; color: @text; border: 1px solid @border; padding: 4px; }
#sidebar { background: @surface; border: none; border-right: 1px solid @border; }
#sidebar QListWidget { background: transparent; border: none; outline: none; }
#sidebar QListWidget::item { padding: 8px 10px; margin: 1px 8px; border-radius: 6px; }
#sidebar QListWidget::item:hover { background: @raised; }
#sidebar QListWidget::item:selected { background: @raised; color: @accent; }
#card { background: @surface; border: 1px solid @border; border-radius: 8px; }
#cardTitle { font-weight: 600; }
#pageTitle { font-size: 20px; font-weight: 600; }
#muted { color: @muted; }
#mono { font-family: monospace; color: @muted; }
#errorText { color: @error; }
#figure { font-size: 26px; font-weight: 600; }
#banner { background: @surface; border: 1px solid @warning; border-radius: 8px; }
#pendingBar { background: @surface; border-top: 1px solid @border; }
#toolbar { background: @surface; border-bottom: 1px solid @border; }
#details { background: @surface; }
#timeline, #files { border: none; border-radius: 0; background: @surface; }
#files::item { padding: 3px 4px; border: none; }
#files::item:selected, #timeline::item:selected { background: @raised; color: @text; }
#diff { border: none; border-top: 1px solid @border; border-radius: 0; background: @surface; }
#chip { background: @raised; border-radius: 9px; padding: 2px 9px; color: @muted; }
QSplitter::handle { background: @border; }
QMenu { background: @surface; border: 1px solid @border; padding: 4px; }
QMenu::item { padding: 6px 24px 6px 10px; border-radius: 4px; }
QMenu::item:selected { background: @raised; }
QMenu::item:disabled { color: @muted; }
QMenu::separator { height: 1px; background: @border; margin: 4px 6px; }
QPushButton { background: @raised; border: 1px solid @border; border-radius: 6px;
              padding: 6px 14px; }
QPushButton:hover { border-color: @muted; }
QPushButton:pressed { background: @border; }
QPushButton:focus, QToolButton:focus { border-color: @accent; }
QPushButton:disabled { color: @muted; background: @window; }
QPushButton[primary="true"] { background: @accent; color: @accentText; border-color: @accent;
                              font-weight: 600; }
QPushButton[primary="true"]:disabled { background: @raised; color: @muted;
                                       border-color: @border; }
QToolButton { background: transparent; border: 1px solid transparent; border-radius: 6px;
              padding: 5px; }
QToolButton:hover { background: @raised; }
QToolButton[popupMode="1"] { padding-right: 24px; }
QToolButton::menu-button { background: transparent; border: none; width: 20px; }
QToolButton::menu-arrow { image: url(:/etc-manager/icons/chevron.svg); width: 12px; height: 12px; }
QLineEdit, QComboBox, QSpinBox, QPlainTextEdit, QListWidget, QListView, QTreeWidget {
    background: @surface; border: 1px solid @border; border-radius: 6px;
    selection-background-color: @accent; selection-color: @accentText; }
QLineEdit, QComboBox, QSpinBox { padding: 5px 8px; min-height: 20px; }
QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QPlainTextEdit:focus { border-color: @accent; }
QLineEdit[invalid="true"] { border-color: @error; }
QComboBox::drop-down { border: none; width: 22px; }
QComboBox::down-arrow { image: url(:/etc-manager/icons/chevron.svg); width: 12px; height: 12px;
    margin-right: 8px; }
QSpinBox::up-button, QSpinBox::down-button { background: transparent; border: none; width: 20px; }
QSpinBox::up-arrow { image: url(:/etc-manager/icons/chevron-up.svg); width: 10px; height: 10px; }
QSpinBox::down-arrow { image: url(:/etc-manager/icons/chevron.svg); width: 10px; height: 10px; }
QComboBox QAbstractItemView { background: @surface; border: 1px solid @border;
    selection-background-color: @raised; selection-color: @text; outline: none; }
QHeaderView::section { background: @raised; color: @muted; border: none;
    border-bottom: 1px solid @border; padding: 6px; font-weight: 600; text-align: left; }
QScrollArea { border: none; background: transparent; }
QScrollBar:vertical { background: transparent; width: 10px; }
QScrollBar::handle:vertical { background: @border; border-radius: 5px; min-height: 30px; }
QScrollBar:horizontal { background: transparent; height: 10px; }
QScrollBar::handle:horizontal { background: @border; border-radius: 5px; min-width: 30px; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
)");
    const QList<QPair<QString, QColor>> variables{
        {QStringLiteral("@accentText"), c.accentText},
        {QStringLiteral("@accent"), c.accent},
        {QStringLiteral("@window"), c.window},
        {QStringLiteral("@surface"), c.surface},
        {QStringLiteral("@raised"), c.raised},
        {QStringLiteral("@border"), c.border},
        {QStringLiteral("@text"), c.text},
        {QStringLiteral("@muted"), c.muted},
        {QStringLiteral("@warning"), c.warning},
        {QStringLiteral("@error"), c.error},
    };
    for (const auto& [name, color] : variables) {
        sheet.replace(name, color.name());
    }
    return sheet;
}

/// Original icons on a 24 x 24 grid, drawn with strokes only.
const QHash<QString, QString>& iconShapes()
{
    static const QHash<QString, QString> shapes{
        {QStringLiteral("overview"),
         QStringLiteral("<rect x='3' y='3' width='8' height='8' rx='1.5'/><rect x='13' y='3' "
                        "width='8' height='5' rx='1.5'/><rect x='13' y='11' width='8' height='10' "
                        "rx='1.5'/><rect x='3' y='14' width='8' height='7' rx='1.5'/>")},
        {QStringLiteral("timeline"),
         QStringLiteral("<path d='M6 3v18'/><circle cx='6' cy='7' r='2.2'/><circle cx='6' cy='16' "
                        "r='2.2'/><path d='M11 7h9M11 16h9'/>")},
        {QStringLiteral("directories"),
         QStringLiteral("<path d='M3 19V6a1.5 1.5 0 0 1 1.5-1.5H9l2.5 2.5h8A1.5 1.5 0 0 1 21 "
                        "8.5V19a1 1 0 0 1-1 1H4a1 1 0 0 1-1-1z'/>")},
        {QStringLiteral("settings"),
         QStringLiteral(
             "<path d='M4 6h9M17 6h3M4 12h3M11 12h9M4 18h11M19 18h1'/><circle cx='15' cy='6' "
             "r='2'/><circle cx='9' cy='12' r='2'/><circle cx='17' cy='18' r='2'/>")},
        {QStringLiteral("about"),
         QStringLiteral("<circle cx='12' cy='12' r='9'/><path d='M12 11v6M12 7.5v.2'/>")},
        {QStringLiteral("close"), QStringLiteral("<path d='M6 6l12 12M18 6L6 18'/>")},
        {QStringLiteral("revert"),
         QStringLiteral("<path d='M8 5L4 9l4 4'/><path d='M4 9h10a6 6 0 0 1 0 12h-3'/>")},
        {QStringLiteral("restore"),
         QStringLiteral("<path d='M4 5v5h5M4.5 10a8 8 0 1 1-.5 4'/><path d='M12 8v4.5l3 2'/>")},
        {QStringLiteral("patch"),
         QStringLiteral("<path d='M12 4v11M7.5 10.5L12 15l4.5-4.5M4 20h16'/>")},
        {QStringLiteral("compare"),
         QStringLiteral(
             "<path d='M4 4h7v16H4zM13 4h7v16h-7M6.5 8h2M6.5 12h2M15.5 8h2M15.5 16h2'/>")},
        {QStringLiteral("tag"), QStringLiteral("<path d='M4 4h8l8 8-8 8-8-8zM8.5 8.5v.2'/>")},
        {QStringLiteral("copy"),
         QStringLiteral(
             "<rect x='9' y='9' width='11' height='11' rx='2'/><path d='M5 15H4V4h11v1'/>")},
        {QStringLiteral("refresh"),
         QStringLiteral("<path d='M20 5v5h-5M19.5 10a8 8 0 1 0 .5 4'/>")},
        {QStringLiteral("add"), QStringLiteral("<path d='M12 5v14M5 12h14'/>")},
        {QStringLiteral("snapshot"),
         QStringLiteral("<path d='M4 8h3l2-3h6l2 3h3v11H4z'/><circle cx='12' cy='13' r='3.5'/>")},
        {QStringLiteral("history"),
         QStringLiteral("<circle cx='12' cy='12' r='9'/><path d='M12 7v5l3.5 2'/>")},
        {QStringLiteral("lock"), QStringLiteral("<rect x='5' y='11' width='14' height='9' "
                                                "rx='2'/><path d='M8 11V8a4 4 0 0 1 8 0v3'/>")},
    };
    return shapes;
}

/// Renders an icon with the current colors each time it is painted.
class ThemeIconEngine final : public QIconEngine
{
public:
    ThemeIconEngine(QString name, QColor Theme::Colors::*color)
        : m_name(std::move(name)), m_color(color)
    {
    }

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State) override
    {
        QColor Theme::Colors::*role = m_color;
        if (mode == QIcon::Selected) {
            role = &Theme::Colors::accent;
        } else if (mode == QIcon::Disabled) {
            role = &Theme::Colors::border;
        }
        const QString svg =
            QStringLiteral("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' "
                           "fill='none' stroke='%1' stroke-width='1.7' stroke-linecap='round' "
                           "stroke-linejoin='round'>%2</svg>")
                .arg((g_colors.*role).name(), iconShapes().value(m_name));
        QSvgRenderer(svg.toUtf8()).render(painter, rect);
    }

    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override
    {
        if (size.isEmpty()) {
            return {};
        }
        QPixmap pixmap(size);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        paint(&painter, QRect(QPoint(), size), mode, state);
        return pixmap;
    }

    QIconEngine* clone() const override { return new ThemeIconEngine(*this); }

private:
    QString m_name;
    QColor Theme::Colors::*m_color;
};

} // namespace

void Theme::apply(QApplication& application, ThemeMode mode)
{
    static const bool systemIsDark =
        QGuiApplication::palette().color(QPalette::Window).lightness() < 128;
    g_dark = mode == ThemeMode::Dark || (mode == ThemeMode::System && systemIsDark);
    g_colors = g_dark ? darkColors() : lightColors();

    QPalette palette;
    palette.setColor(QPalette::Window, g_colors.window);
    palette.setColor(QPalette::WindowText, g_colors.text);
    palette.setColor(QPalette::Base, g_colors.surface);
    palette.setColor(QPalette::AlternateBase, g_colors.window);
    palette.setColor(QPalette::Text, g_colors.text);
    palette.setColor(QPalette::PlaceholderText, g_colors.muted);
    palette.setColor(QPalette::Button, g_colors.raised);
    palette.setColor(QPalette::ButtonText, g_colors.text);
    palette.setColor(QPalette::Highlight, g_colors.accent);
    palette.setColor(QPalette::HighlightedText, g_colors.accentText);
    palette.setColor(QPalette::Link, g_colors.info);
    palette.setColor(QPalette::ToolTipBase, g_colors.surface);
    palette.setColor(QPalette::ToolTipText, g_colors.text);
    palette.setColor(QPalette::Mid, g_colors.border);
    palette.setColor(QPalette::Disabled, QPalette::Text, g_colors.muted);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, g_colors.muted);
    palette.setColor(QPalette::Disabled, QPalette::WindowText, g_colors.muted);
    application.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    application.setPalette(palette);
    application.setStyleSheet(styleSheet(g_colors));
}

const Theme::Colors& Theme::colors()
{
    return g_colors;
}

bool Theme::isDark()
{
    return g_dark;
}

ThemeMode Theme::savedMode()
{
    const int value = QSettings().value(QStringLiteral("theme"), 0).toInt();
    return value >= 0 && value <= 2 ? static_cast<ThemeMode>(value) : ThemeMode::System;
}

void Theme::saveMode(ThemeMode mode)
{
    QSettings().setValue(QStringLiteral("theme"), static_cast<int>(mode));
}

QIcon Theme::icon(const QString& name, QColor Colors::*color)
{
    return QIcon(new ThemeIconEngine(name, color));
}

} // namespace etcmgr
