#include "DockLayout.h"

#include "PanelRegistry.h"

#include <QDockWidget>
#include <QMainWindow>
#include <QSettings>

namespace destiny::ui {

QString dockObjectName(const QString& panelId)
{
    return QStringLiteral("dock.") + panelId;
}

namespace {

QDockWidget* findDock(const std::vector<QDockWidget*>& docks, const QString& panelId)
{
    const QString name = dockObjectName(panelId);
    for (auto* d : docks) {
        if (d->objectName() == name) {
            return d;
        }
    }
    return nullptr;
}

const QString kKeyVersion = QStringLiteral("layout/version");
const QString kKeyGeometry = QStringLiteral("layout/geometry");
const QString kKeyState = QStringLiteral("layout/state");

} // namespace

void applyDefaultLayout(QMainWindow& window, const std::vector<QDockWidget*>& docks)
{
    // Timeline spans the full width below everything else.
    window.setCorner(Qt::BottomLeftCorner, Qt::BottomDockWidgetArea);
    window.setCorner(Qt::BottomRightCorner, Qt::BottomDockWidgetArea);

    for (auto* d : docks) {
        d->setFloating(false);
        window.removeDockWidget(d);
    }

    auto* media = findDock(docks, panel_ids::Media);
    auto* preview = findDock(docks, panel_ids::Preview);
    auto* properties = findDock(docks, panel_ids::Properties);
    auto* effects = findDock(docks, panel_ids::Effects);
    auto* timeline = findDock(docks, panel_ids::Timeline);

    if (media) {
        window.addDockWidget(Qt::LeftDockWidgetArea, media);
    }
    if (preview) {
        if (media) {
            window.splitDockWidget(media, preview, Qt::Horizontal);
        } else {
            window.addDockWidget(Qt::LeftDockWidgetArea, preview);
        }
    }
    if (properties) {
        window.addDockWidget(Qt::RightDockWidgetArea, properties);
    }
    if (effects) {
        if (properties) {
            // Same column as tabs: the property editor gets the full height.
            window.tabifyDockWidget(properties, effects);
        } else {
            window.addDockWidget(Qt::RightDockWidgetArea, effects);
        }
    }
    if (timeline) {
        window.addDockWidget(Qt::BottomDockWidgetArea, timeline);
    }

    // Any other (future) panel: tabify into its default area's first dock.
    for (auto* d : docks) {
        if (d == media || d == preview || d == properties || d == effects || d == timeline) {
            continue;
        }
        const auto area = static_cast<Qt::DockWidgetArea>(d->property("defaultArea").toInt());
        window.addDockWidget(area == Qt::NoDockWidgetArea ? Qt::RightDockWidgetArea : area, d);
    }

    for (auto* d : docks) {
        d->show();
    }
    if (properties) {
        properties->raise(); // the visible tab
    }

    if (window.isVisible()) {
        applyDefaultDockSizes(window, docks);
    }
}

void applyDefaultDockSizes(QMainWindow& window, const std::vector<QDockWidget*>& docks)
{
    auto* media = findDock(docks, panel_ids::Media);
    auto* preview = findDock(docks, panel_ids::Preview);
    auto* properties = findDock(docks, panel_ids::Properties);
    auto* timeline = findDock(docks, panel_ids::Timeline);
    // Qt clamps these to the available space.
    if (media && preview && properties) {
        window.resizeDocks({media, preview, properties}, {340, 780, 360}, Qt::Horizontal);
    }
    if (timeline && preview) {
        // Preview row about 60% of the height, timeline the rest.
        const int h = window.height();
        window.resizeDocks({preview, timeline}, {h * 3 / 5, h * 2 / 5}, Qt::Vertical);
    } else if (timeline) {
        window.resizeDocks({timeline}, {380}, Qt::Vertical);
    }
}

void LayoutStore::save(const QMainWindow& window, QSettings& settings)
{
    settings.setValue(kKeyVersion, kLayoutVersion);
    settings.setValue(kKeyGeometry, window.saveGeometry());
    settings.setValue(kKeyState, window.saveState(kLayoutVersion));
}

bool LayoutStore::restore(QMainWindow& window, QSettings& settings)
{
    if (settings.value(kKeyVersion).toInt() != kLayoutVersion) {
        return false;
    }
    const QByteArray geometry = settings.value(kKeyGeometry).toByteArray();
    const QByteArray state = settings.value(kKeyState).toByteArray();
    if (state.isEmpty()) {
        return false;
    }
    if (!geometry.isEmpty()) {
        window.restoreGeometry(geometry);
    }
    return window.restoreState(state, kLayoutVersion);
}

} // namespace destiny::ui
