#pragma once

#include <QColor>
#include <QPalette>
#include <QString>

class QApplication;

namespace destiny::ui {

/// Design tokens of the dark theme. Every colour used by the UI comes from
/// here; widgets never hard-code colours.
///
/// Greys are kept neutral (no blue tint) so that the UI does not bias the
/// user's colour judgement of the video. The single accent is a muted amber.
struct ThemeColors {
    QColor base;         ///< deepest background: window, preview surround
    QColor panel;        ///< panel content background
    QColor raised;       ///< title bars, toolbars, menus
    QColor sunken;       ///< inputs, wells
    QColor border;
    QColor borderStrong;
    QColor text;
    QColor textMuted;
    QColor textDisabled;
    QColor hover;
    QColor pressed;
    QColor accent;
    QColor accentText;   ///< text drawn on top of the accent colour
    QColor accentSoft;   ///< translucent accent for selections
    QColor warning;
    QColor danger;
};

[[nodiscard]] const ThemeColors& darkColors();
[[nodiscard]] QPalette buildPalette(const ThemeColors& c);
[[nodiscard]] QString buildStyleSheet(const ThemeColors& c);

/// Applies Fusion style + palette + style sheet + UI font to the application.
void applyDarkTheme(QApplication& app);

} // namespace destiny::ui
