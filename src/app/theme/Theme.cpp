#include "Theme.h"

#include <QApplication>
#include <QFont>
#include <QStyleFactory>

#include <algorithm>
#include <utility>
#include <vector>

namespace destiny::ui {

const ThemeColors& darkColors()
{
    static const ThemeColors colors{
        .base = QColor(0x16, 0x17, 0x1A),
        .panel = QColor(0x1E, 0x1F, 0x23),
        .raised = QColor(0x26, 0x28, 0x2D),
        .sunken = QColor(0x13, 0x14, 0x16),
        .border = QColor(0x2E, 0x30, 0x36),
        .borderStrong = QColor(0x3A, 0x3D, 0x44),
        .text = QColor(0xDA, 0xDB, 0xDF),
        .textMuted = QColor(0x8C, 0x90, 0x99),
        .textDisabled = QColor(0x55, 0x58, 0x61),
        .hover = QColor(0x2F, 0x32, 0x38),
        .pressed = QColor(0x38, 0x3B, 0x42),
        .accent = QColor(0xE3, 0xA6, 0x51),
        .accentText = QColor(0x1A, 0x14, 0x07),
        .accentSoft = QColor(0xE3, 0xA6, 0x51, 46),
        .warning = QColor(0xE8, 0xC0, 0x60),
        .danger = QColor(0xE0, 0x6C, 0x5A),
    };
    return colors;
}

QPalette buildPalette(const ThemeColors& c)
{
    QPalette p;
    p.setColor(QPalette::Window, c.base);
    p.setColor(QPalette::WindowText, c.text);
    p.setColor(QPalette::Base, c.sunken);
    p.setColor(QPalette::AlternateBase, c.panel);
    p.setColor(QPalette::ToolTipBase, c.raised);
    p.setColor(QPalette::ToolTipText, c.text);
    p.setColor(QPalette::PlaceholderText, c.textMuted);
    p.setColor(QPalette::Text, c.text);
    p.setColor(QPalette::Button, c.raised);
    p.setColor(QPalette::ButtonText, c.text);
    p.setColor(QPalette::BrightText, c.accent);
    p.setColor(QPalette::Light, c.borderStrong);
    p.setColor(QPalette::Midlight, c.border);
    p.setColor(QPalette::Mid, c.border);
    p.setColor(QPalette::Dark, c.sunken);
    p.setColor(QPalette::Shadow, Qt::black);
    p.setColor(QPalette::Highlight, c.accent);
    p.setColor(QPalette::HighlightedText, c.accentText);
    p.setColor(QPalette::Link, c.accent);

    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) {
        p.setColor(QPalette::Disabled, role, c.textDisabled);
    }
    p.setColor(QPalette::Disabled, QPalette::Highlight, c.borderStrong);
    return p;
}

namespace {

QString css(const QColor& color)
{
    return QStringLiteral("rgba(%1,%2,%3,%4)")
        .arg(color.red())
        .arg(color.green())
        .arg(color.blue())
        .arg(color.alpha());
}

// Token-based template. Tokens are replaced longest-first so that e.g.
// @borderStrong is never clobbered by @border.
constexpr const char* kStyleTemplate = R"(
QMainWindow, QDialog { background: @base; }
QMainWindow::separator { background: @base; width: 4px; height: 4px; }
QMainWindow::separator:hover { background: @accentSoft; }

QWidget#PanelBody { background: @panel; }
QWidget#DockTitleBar { background: @raised; border-bottom: 1px solid @border; }
QWidget#DockTitleBar QLabel { color: @textMuted; font-weight: 600; }
QWidget#PanelHeader { background: @panel; border-bottom: 1px solid @border; }
QWidget#TransportBar { background: @base; }

QLabel[role="muted"] { color: @textMuted; }
QFrame#EffectCard { background: @raised; border: 1px solid @border; border-radius: 6px; }
QFrame#EffectCard[effectOff="true"] { background: @panel; border-style: dashed; }
QLabel[role="emptyTitle"] { color: @text; font-weight: 600; }
QLabel[role="phaseTag"] { color: @accent; background: @accentSoft; border-radius: 3px; padding: 1px 6px; }
QLabel[role="warning"] { color: @warning; }
QLabel#TimecodeLabel {
    color: @text; background: @sunken; border: 1px solid @border; border-radius: 4px;
    padding: 2px 8px; font-family: "Cascadia Mono", Consolas, "DejaVu Sans Mono", monospace;
}

QMenuBar { background: @raised; color: @text; border-bottom: 1px solid @border; padding: 1px 4px; }
QMenuBar::item { background: transparent; padding: 4px 10px; border-radius: 4px; }
QMenuBar::item:selected { background: @hover; }
QMenuBar::item:pressed { background: @pressed; }
QMenu { background: @raised; color: @text; border: 1px solid @borderStrong; padding: 4px; }
QMenu::item { padding: 5px 28px 5px 10px; border-radius: 4px; }
QMenu::item:selected { background: @accentSoft; }
QMenu::item:disabled { color: @textDisabled; }
QMenu::separator { height: 1px; background: @border; margin: 4px 6px; }
QMenu::icon { padding-left: 6px; }

QToolBar { background: @raised; border: none; border-bottom: 1px solid @border; padding: 3px 6px; spacing: 2px; }
QToolBar::separator { background: @border; width: 1px; margin: 5px 6px; }
QToolButton { background: transparent; color: @text; border: 1px solid transparent; border-radius: 4px; padding: 3px; }
QToolButton:hover { background: @hover; }
QToolButton:pressed { background: @pressed; }
QToolButton:checked { background: @accentSoft; border-color: @accentSoft; }
QToolButton:disabled { background: transparent; }

QStatusBar { background: @raised; color: @textMuted; border-top: 1px solid @border; }
QStatusBar::item { border: none; }
QStatusBar QLabel { padding: 0 8px; }

QToolTip { background: @raised; color: @text; border: 1px solid @borderStrong; padding: 4px 6px; }

QComboBox {
    background: @sunken; color: @text; border: 1px solid @border; border-radius: 4px; padding: 2px 8px;
}
QComboBox:hover { border-color: @borderStrong; }
QComboBox:disabled { color: @textDisabled; }
QComboBox QAbstractItemView { background: @raised; border: 1px solid @borderStrong; selection-background-color: @accentSoft; }

QTabBar::tab {
    background: @raised; color: @textMuted; padding: 5px 12px; border: none;
    border-bottom: 2px solid transparent;
}
QTabBar::tab:selected { color: @text; border-bottom-color: @accent; }
QTabBar::tab:hover { color: @text; }

QScrollBar:vertical { background: transparent; width: 10px; margin: 0; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 0; }
QScrollBar::handle { background: @borderStrong; border-radius: 3px; margin: 2px; }
QScrollBar::handle:vertical { min-height: 24px; }
QScrollBar::handle:horizontal { min-width: 24px; }
QScrollBar::handle:hover { background: @textDisabled; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: none; }
)";

} // namespace

QString buildStyleSheet(const ThemeColors& c)
{
    std::vector<std::pair<QString, QColor>> tokens{
        {QStringLiteral("@base"), c.base},
        {QStringLiteral("@panel"), c.panel},
        {QStringLiteral("@raised"), c.raised},
        {QStringLiteral("@sunken"), c.sunken},
        {QStringLiteral("@border"), c.border},
        {QStringLiteral("@borderStrong"), c.borderStrong},
        {QStringLiteral("@text"), c.text},
        {QStringLiteral("@textMuted"), c.textMuted},
        {QStringLiteral("@textDisabled"), c.textDisabled},
        {QStringLiteral("@hover"), c.hover},
        {QStringLiteral("@pressed"), c.pressed},
        {QStringLiteral("@accent"), c.accent},
        {QStringLiteral("@accentText"), c.accentText},
        {QStringLiteral("@accentSoft"), c.accentSoft},
        {QStringLiteral("@warning"), c.warning},
        {QStringLiteral("@danger"), c.danger},
    };
    std::sort(tokens.begin(), tokens.end(),
              [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });

    QString sheet = QString::fromUtf8(kStyleTemplate);
    for (const auto& [token, color] : tokens) {
        sheet.replace(token, css(color));
    }
    return sheet;
}

void applyDarkTheme(QApplication& app)
{
    if (auto* fusion = QStyleFactory::create(QStringLiteral("Fusion"))) {
        QApplication::setStyle(fusion);
    }
    const auto& c = darkColors();
    QApplication::setPalette(buildPalette(c));

    QFont font = QApplication::font();
    font.setFamilies({QStringLiteral("Segoe UI"), QStringLiteral("Yu Gothic UI"),
                      QStringLiteral("Meiryo UI"), QStringLiteral("Noto Sans CJK JP")});
    font.setPointSizeF(9.0);
    QApplication::setFont(font);

    app.setStyleSheet(buildStyleSheet(c));
}

} // namespace destiny::ui
