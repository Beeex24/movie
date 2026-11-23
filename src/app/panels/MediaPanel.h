#pragma once

#include <QStringList>
#include <QWidget>

class QListView;
class QMimeData;
class QStackedWidget;

namespace destiny::ui {

class ActionManager;
class AppSession;
class DropOverlay;

/// "素材" panel: grid of imported media with thumbnails. Accepts files and
/// folders by drag & drop, lets assets be dragged out (to the timeline from
/// Phase 3), and offers relink / show-in-folder / remove via context menu.
class MediaPanel final : public QWidget {
    Q_OBJECT

public:
    MediaPanel(ActionManager& actions, AppSession& session, QWidget* parent = nullptr);

    /// Shows the file dialog and imports the chosen files.
    static void openImportDialog(QWidget* parent, AppSession& session);
    /// Name filter for QFileDialog built from media::supportedExtensions().
    [[nodiscard]] static QString importFileFilter();
    /// Local files/folders contained in a drag (empty if none).
    [[nodiscard]] static QStringList localPathsFromMime(const QMimeData* mime);

    [[nodiscard]] QListView* view() const noexcept { return m_view; }
    [[nodiscard]] bool isDropHighlighted() const noexcept;

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dragLeaveEvent(QDragLeaveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void updateEmptyState();
    void showContextMenu(const QPoint& pos);
    void relinkSelected();

    AppSession& m_session;
    QStackedWidget* m_stack = nullptr;
    QListView* m_view = nullptr;
    DropOverlay* m_overlay = nullptr;
};

} // namespace destiny::ui
