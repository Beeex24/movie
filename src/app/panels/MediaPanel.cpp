#include "MediaPanel.h"

#include "AppSession.h"
#include "EmptyState.h"
#include "PanelHeader.h"
#include "actions/ActionManager.h"
#include "actions/AppActions.h"
#include "media/MediaImportController.h"
#include "media/MediaItemDelegate.h"
#include "media/MediaLibraryModel.h"
#include "media/Paths.h"
#include "theme/Icons.h"
#include "theme/Theme.h"

#include "destiny/media/SupportedFormats.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QListView>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QStackedWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace destiny::ui {

/// Translucent highlight shown while files are dragged over the panel.
class DropOverlay final : public QWidget {
public:
    explicit DropOverlay(QWidget* parent) : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        hide();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const auto& c = darkColors();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(6, 6, -6, -6);
        QPainterPath path;
        path.addRoundedRect(r, 8, 8);
        p.fillPath(path, QColor(c.base.red(), c.base.green(), c.base.blue(), 200));
        QPen pen(c.accent, 1.5, Qt::DashLine);
        pen.setDashPattern({6, 4});
        p.setPen(pen);
        p.drawPath(path);
        const QRectF icon(r.center().x() - 18, r.center().y() - 30, 36, 36);
        paintIcon(p, IconId::Import, icon, c.accent);
        p.setPen(c.text);
        p.drawText(QRectF(r.left(), icon.bottom() + 8, r.width(), 24), Qt::AlignHCenter | Qt::AlignTop,
                   tr("ドロップして素材を読み込む"));
    }

private:
    static QString tr(const char* s) { return QCoreApplication::translate("MediaPanel", s); }
};

MediaPanel::MediaPanel(ActionManager& actions, AppSession& session, QWidget* parent)
    : QWidget(parent), m_session(session)
{
    setObjectName(QStringLiteral("PanelBody"));
    setAttribute(Qt::WA_StyledBackground, true);
    setAcceptDrops(true);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(new PanelHeader({actions.get(action_ids::MediaImport)}, this));

    m_stack = new QStackedWidget(this);
    m_stack->addWidget(new EmptyState(IconId::Media, tr("素材がありません"),
                                      tr("動画・画像・音声ファイルやフォルダーをここにドラッグ＆ドロップするか、"
                                         "「素材を読み込み」（Ctrl+I）を使います"),
                                      {}, m_stack));

    m_view = new QListView(m_stack);
    m_view->setObjectName(QStringLiteral("MediaGrid"));
    m_view->setModel(&session.libraryModel());
    m_view->setItemDelegate(new MediaItemDelegate(m_view));
    m_view->setViewMode(QListView::IconMode);
    m_view->setFlow(QListView::LeftToRight);
    m_view->setWrapping(true);
    m_view->setResizeMode(QListView::Adjust);
    m_view->setMovement(QListView::Static);
    m_view->setUniformItemSizes(true);
    m_view->setSpacing(2);
    m_view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_view->setDragDropMode(QAbstractItemView::DragOnly); // drops are handled by the panel
    m_view->setDragEnabled(true);
    m_view->setMouseTracking(true);
    m_view->setFrameShape(QFrame::NoFrame);
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    m_view->setStyleSheet(QStringLiteral("QListView { background: transparent; padding: 4px; }"));
    connect(m_view, &QListView::customContextMenuRequested, this, &MediaPanel::showContextMenu);
    m_stack->addWidget(m_view);
    layout->addWidget(m_stack, 1);

    m_overlay = new DropOverlay(this);

    auto& model = session.libraryModel();
    connect(&model, &QAbstractItemModel::rowsInserted, this, &MediaPanel::updateEmptyState);
    connect(&model, &QAbstractItemModel::rowsRemoved, this, &MediaPanel::updateEmptyState);
    connect(&model, &QAbstractItemModel::modelReset, this, &MediaPanel::updateEmptyState);
    updateEmptyState();
}

QString MediaPanel::importFileFilter()
{
    QStringList patterns;
    for (const auto& ext : media::supportedExtensions()) {
        patterns << QStringLiteral("*.") + QString::fromStdString(ext);
    }
    return QCoreApplication::translate("MediaPanel", "対応する素材 (%1);;すべてのファイル (*)")
        .arg(patterns.join(QLatin1Char(' ')));
}

void MediaPanel::openImportDialog(QWidget* parent, AppSession& session)
{
    const QStringList files = QFileDialog::getOpenFileNames(
        parent, QCoreApplication::translate("MediaPanel", "素材を読み込み"), QString(), importFileFilter());
    if (!files.isEmpty()) {
        session.importPaths(files);
    }
}

QStringList MediaPanel::localPathsFromMime(const QMimeData* mime)
{
    QStringList paths;
    if (!mime || !mime->hasUrls() || mime->hasFormat(MediaLibraryModel::kAssetIdsMimeType)) {
        return paths; // our own assets being dragged around: not an import
    }
    for (const QUrl& url : mime->urls()) {
        if (url.isLocalFile()) {
            paths << url.toLocalFile();
        }
    }
    return paths;
}

bool MediaPanel::isDropHighlighted() const noexcept
{
    return m_overlay->isVisible();
}

void MediaPanel::dragEnterEvent(QDragEnterEvent* event)
{
    if (localPathsFromMime(event->mimeData()).isEmpty()) {
        event->ignore();
        return;
    }
    event->setDropAction(Qt::CopyAction);
    event->accept();
    m_overlay->setGeometry(rect());
    m_overlay->raise();
    m_overlay->show();
}

void MediaPanel::dragMoveEvent(QDragMoveEvent* event)
{
    event->setDropAction(Qt::CopyAction);
    event->accept();
}

void MediaPanel::dragLeaveEvent(QDragLeaveEvent* event)
{
    m_overlay->hide();
    QWidget::dragLeaveEvent(event);
}

void MediaPanel::dropEvent(QDropEvent* event)
{
    m_overlay->hide();
    const QStringList paths = localPathsFromMime(event->mimeData());
    if (paths.isEmpty()) {
        event->ignore();
        return;
    }
    event->setDropAction(Qt::CopyAction);
    event->accept();
    m_session.importPaths(paths);
}

void MediaPanel::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    m_overlay->setGeometry(rect());
}

void MediaPanel::updateEmptyState()
{
    m_stack->setCurrentIndex(m_session.libraryModel().rowCount() > 0 ? 1 : 0);
}

void MediaPanel::showContextMenu(const QPoint& pos)
{
    auto& model = m_session.libraryModel();
    const QModelIndexList selected = m_view->selectionModel()->selectedIndexes();
    QMenu menu(this);

    if (selected.size() == 1) {
        const model::MediaAsset* asset = model.assetAt(selected.first());
        auto* relink = menu.addAction(tr("再リンク..."), this, &MediaPanel::relinkSelected);
        relink->setToolTip(tr("移動・名前変更されたファイルを指定し直します"));
        if (asset) {
            const QString folder = QFileInfo(toQString(asset->path)).absolutePath();
            auto* reveal = menu.addAction(tr("フォルダーを開く"), this,
                                          [folder] { QDesktopServices::openUrl(QUrl::fromLocalFile(folder)); });
            reveal->setEnabled(QFileInfo::exists(folder));
        }
    }
    if (!selected.isEmpty()) {
        menu.addAction(makeIcon(IconId::Close), tr("一覧から削除（ファイルは削除しません）"), this, [this, selected] {
            std::vector<model::AssetId> ids;
            for (const QModelIndex& idx : selected) {
                if (const auto* a = m_session.libraryModel().assetAt(idx)) {
                    ids.push_back(a->id);
                }
            }
            m_session.removeAssets(ids);
        });
        menu.addSeparator();
    }
    menu.addAction(makeIcon(IconId::Import), tr("素材を読み込み..."), this,
                   [this] { openImportDialog(this, m_session); });
    menu.addAction(tr("リンク切れを確認"), this, [this] { m_session.importer().refreshLinkStatus(); });
    menu.exec(m_view->viewport()->mapToGlobal(pos));
}

void MediaPanel::relinkSelected()
{
    const QModelIndexList selected = m_view->selectionModel()->selectedIndexes();
    if (selected.size() != 1) {
        return;
    }
    const model::MediaAsset* asset = m_session.libraryModel().assetAt(selected.first());
    if (!asset) {
        return;
    }
    const model::AssetId id = asset->id;
    const QString oldPath = toQString(asset->path);
    QString startDir = QFileInfo(oldPath).absolutePath();
    if (!QFileInfo::exists(startDir)) {
        startDir.clear();
    }
    const QString file = QFileDialog::getOpenFileName(
        this, tr("「%1」の新しい場所を指定").arg(QFileInfo(oldPath).fileName()), startDir, importFileFilter());
    if (file.isEmpty()) {
        return;
    }
    if (!m_session.importer().relink(id, file)) {
        QMessageBox::warning(this, tr("再リンクできません"),
                             tr("このファイルは別の素材として既に読み込まれています。\n%1").arg(file));
    }
}

} // namespace destiny::ui
