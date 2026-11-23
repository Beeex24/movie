#pragma once

#ifndef Q_MOC_RUN
#include "destiny/model/Project.h"
#endif

#include <QObject>
#include <QPointF>
#include <QPolygonF>

#include <optional>

class QMouseEvent;

namespace destiny::ui {

class AppSession;
class PreviewPresenter;
class PreviewView;
struct LayerBox;

/// Direct manipulation of objects on the preview (AviUtl-style):
///   click            select the topmost object under the cursor
///   drag             move (Shift: horizontal or vertical only)
///   drag a corner    scale around the centre, keeping the aspect ratio
///                    (Shift: free aspect)
///   drag the knob    rotate (Shift: 15° steps)
/// Every drag is a single undo step. Geometry comes from what was actually
/// rendered (PreviewPresenter::currentBoxes), so text works too.
class PreviewInteraction final : public QObject {
    Q_OBJECT

public:
    PreviewInteraction(AppSession& session, PreviewPresenter& presenter, PreviewView& view);

    enum class Hit { None, Body, Corner, Rotate };

    // Exposed for tests: the same entry points the event filter uses
    // (positions in widget pixels).
    bool press(const QPointF& widgetPos, Qt::KeyboardModifiers mods);
    void move(const QPointF& widgetPos, Qt::KeyboardModifiers mods);
    void release();
    [[nodiscard]] Hit hitTest(const QPointF& widgetPos, std::optional<Uuid>* clip = nullptr) const;

    /// Rotated box of a layer in canvas pixels (top-left, top-right, bottom-right, bottom-left).
    [[nodiscard]] static QPolygonF outline(const LayerBox& box);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void updateOverlay();
    [[nodiscard]] const LayerBox* selectedBox() const;
    [[nodiscard]] QPointF toCanvas(const QPointF& widgetPos) const;
    [[nodiscard]] double widgetPixelsPerCanvasPixel() const;
    void apply(const model::Transform& t);
    void updateCursor(const QPointF& widgetPos);

    AppSession& m_session;
    PreviewPresenter& m_presenter;
    PreviewView& m_view;

    Hit m_gesture = Hit::None;
    std::optional<Uuid> m_clip;
    model::Transform m_start;
    std::int64_t m_localFrame = 0; ///< clip frame the gesture edits (keyframes)
    QPointF m_pressCanvas;
    QPointF m_center;     ///< object centre in canvas pixels at press
    QPointF m_halfSize;   ///< unrotated half size in canvas pixels at press
    double m_rotation = 0;
    int m_gestureSerial = 0;
    bool m_changed = false;
};

} // namespace destiny::ui
