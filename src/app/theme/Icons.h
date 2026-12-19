#pragma once

#include <QColor>
#include <QIcon>
#include <QRectF>

class QPainter;

namespace destiny::ui {

/// The application's icon set. All icons are drawn in code on a 24x24 design
/// grid with one stroke weight, so they are visually uniform, crisp at every
/// DPI, recolour with the theme, and need no third-party icon assets
/// (no extra license to track).
///
/// Convention: transport glyphs (play/pause/stop/step) are filled,
/// everything else is outline-only.
enum class IconId {
    New,
    Open,
    Save,
    Import,
    Export,
    Undo,
    Redo,
    Split,
    Snap,
    ZoomIn,
    ZoomOut,
    Play,
    Pause,
    Stop,
    StepBack,
    StepForward,
    Media,
    Preview,
    Timeline,
    Properties,
    Effects,
    Close,
    Float,
    Info,
    Audio,
    Image,
    Warning,
    Lock,
    Unlock,
    Eye,
    EyeOff,
    Speaker,
    SpeakerOff,
    Text,
    Plus,
    ArrowUp,
    ArrowDown,
    Trash,
    Duplicate,
    Reset,
    More,
    Grip,
    ChevronRight,
    ChevronDown,
    Search,
    Camera,
    Count_ // keep last
};

/// Themed icon. Normal = text colour, Disabled = disabled colour,
/// checked (On state) = accent colour.
[[nodiscard]] QIcon makeIcon(IconId id);

/// Paints a single icon into target using color. Exposed for custom widgets.
void paintIcon(QPainter& painter, IconId id, const QRectF& target, const QColor& color);

} // namespace destiny::ui
