#pragma once

// See AppSession.h for why engine headers are hidden from moc.
#ifndef Q_MOC_RUN
#include "timeline/TimelineGeometry.h"
#include "destiny/model/TimelineEdit.h"
#endif

#include <QWidget>

class QMimeData;

#include <optional>
#include <vector>

namespace destiny::ui {

class ActionManager;

class AppSession;
class TimelineController;

/// The timeline: ruler, track headers, clips and playhead, painted in one
/// widget so that hit-testing and painting share the same geometry.
///
/// Mouse:   click = select / place playhead, drag clip = move (also to other
///          tracks), drag clip edge = trim, drag ruler = scrub, drag empty = box select
/// Wheel:   zoom around the cursor; Shift+wheel = horizontal, Ctrl+wheel = vertical scroll
/// Drops:   assets from the media panel are placed where they are dropped
///
/// Every gesture is previewed live on a copy of the timeline and committed as
/// a single undo step on release; Esc cancels.
class TimelineCanvas final : public QWidget {
    Q_OBJECT

public:
    TimelineCanvas(AppSession& session, ActionManager& actions, QWidget* parent = nullptr);

    [[nodiscard]] TimelineGeometry& geometry() noexcept { return m_geom; }
    void setScroll(double x, int y);
    void zoomBy(double factor); ///< around the playhead
    /// Content size for the scroll bars.
    [[nodiscard]] double contentWidth() const;
    [[nodiscard]] int contentHeight() const;
    [[nodiscard]] int laneWidth() const;
    [[nodiscard]] int laneHeight() const;

    // Exposed for tests.
    [[nodiscard]] QRect clipRect(std::size_t trackIndex, const model::Clip& clip) const;
    [[nodiscard]] bool isDropPreviewValid() const noexcept { return m_dropValid; }

signals:
    void viewChanged(); ///< zoom or scroll changed

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dragLeaveEvent(QDragLeaveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    enum class Mode { None, PressedClip, Move, TrimStart, TrimEnd, Scrub, Box, PressedEmpty, PressedKey, MoveKey };
    enum class HeaderButton { None, Lock, Toggle };

    struct ClipHit {
        model::ClipId id;
        std::size_t track = 0;
        bool startEdge = false;
        bool endEdge = false;
    };

    [[nodiscard]] const model::Timeline& shown() const; ///< preview while dragging, else the document
    [[nodiscard]] std::optional<ClipHit> hitClip(const QPoint& pos) const;
    struct KeyHit {
        model::ClipId clip;
        std::size_t track = 0;
        std::int64_t frame = 0; ///< clip-relative
    };
    /// Keyframe diamond (drawn along a clip's bottom edge) under the cursor.
    [[nodiscard]] std::optional<KeyHit> hitKeyframe(const QPoint& pos) const;
    void updateKeyMove(const QPoint& pos);
    [[nodiscard]] HeaderButton hitHeaderButton(const QPoint& pos, std::size_t* track) const;
    [[nodiscard]] QRect headerButtonRect(std::size_t track, HeaderButton which) const;
    [[nodiscard]] std::int64_t snapThresholdFrames() const;
    [[nodiscard]] std::int64_t snapped(std::int64_t frame, const std::vector<model::ClipId>& exclude);
    [[nodiscard]] std::vector<model::AssetId> assetIdsFrom(const QMimeData* mime) const;

    void updateMove(const QPoint& pos);
    void updateTrim(const QPoint& pos);
    void updateBox(const QPoint& pos);
    void finishGesture(const QPoint& pos, Qt::KeyboardModifiers mods);
    void cancelGesture();
    void updateHoverCursor(const QPoint& pos);
    void ensureFrameVisible(std::int64_t frame);
    void clampAndNotify();

    void paintRuler(QPainter& p);
    void paintTracks(QPainter& p);
    void paintClip(QPainter& p, const QRect& r, const model::Clip& clip, const model::Track& track, bool selected,
                   bool ghost);
    void paintHeaders(QPainter& p);
    void paintOverlays(QPainter& p);

    void showClipMenu(const QPoint& globalPos);
    void showLaneMenu(const QPoint& globalPos, std::optional<std::size_t> track, std::int64_t frame);
    void showHeaderMenu(const QPoint& globalPos, std::size_t track);
    void renameTrackInteractive(std::size_t track);

    AppSession& m_session;
    TimelineController& m_controller;
    ActionManager& m_actions;
    TimelineGeometry m_geom;

    // Gesture state.
    Mode m_mode = Mode::None;
    QPoint m_pressPos;
    std::optional<ClipHit> m_pressClip;
    std::int64_t m_pressBoundary = 0;
    std::int64_t m_moveDelta = 0;
    int m_moveTrackDelta = 0;
    std::int64_t m_trimFrame = 0;
    std::optional<model::Timeline> m_preview;
    bool m_previewValid = true;
    std::optional<std::int64_t> m_snapLine;
    QRect m_box;
    std::optional<KeyHit> m_pressKey;
    std::int64_t m_keyTo = 0; ///< clip-relative frame the dragged keyframes go to

    // Drop preview.
    std::vector<model::ClipOnTrack> m_dropGhost;
    bool m_dropValid = false;
};

} // namespace destiny::ui
