#include "PanelRegistry.h"

#include "EmptyState.h"
#include "MediaPanel.h"
#include "PanelHeader.h"
#include "PreviewPanel.h"
#include "effects/EffectsPanel.h"
#include "properties/PropertiesPanel.h"
#include "timeline/TimelinePanel.h"
#include "actions/ActionManager.h"
#include "actions/AppActions.h"

#include <QCoreApplication>
#include <QLabel>
#include <QVBoxLayout>
#include <QtGlobal>

namespace destiny::ui {

bool PanelRegistry::add(PanelDescriptor descriptor)
{
    if (descriptor.id.isEmpty() || !descriptor.create || find(descriptor.id)) {
        qWarning("PanelRegistry: rejected panel '%s'", qPrintable(descriptor.id));
        return false;
    }
    m_panels.push_back(std::move(descriptor));
    return true;
}

const PanelDescriptor* PanelRegistry::find(const QString& id) const
{
    for (const auto& p : m_panels) {
        if (p.id == id) {
            return &p;
        }
    }
    return nullptr;
}

namespace {

QString tr(const char* text)
{
    return QCoreApplication::translate("Panels", text);
}

QWidget* createMediaPanel(const PanelContext& ctx)
{
    return new MediaPanel(ctx.actions, ctx.session);
}

QWidget* createTimelinePanel(const PanelContext& ctx)
{
    return new TimelinePanel(ctx.actions, ctx.session);
}

QWidget* createPropertiesPanel(const PanelContext& ctx)
{
    return new PropertiesPanel(ctx.session);
}

QWidget* createEffectsPanel(const PanelContext& ctx)
{
    return new EffectsPanel(ctx.session);
}

} // namespace

void registerBuiltinPanels(PanelRegistry& registry)
{
    registry.add({panel_ids::Media, tr("素材"), IconId::Media, Qt::LeftDockWidgetArea, createMediaPanel});
    registry.add({panel_ids::Preview, tr("プレビュー"), IconId::Preview, Qt::LeftDockWidgetArea,
                  [](const PanelContext& ctx) -> QWidget* { return new PreviewPanel(ctx.actions, ctx.session); }});
    registry.add({panel_ids::Properties, tr("プロパティ"), IconId::Properties, Qt::RightDockWidgetArea,
                  createPropertiesPanel});
    registry.add({panel_ids::Effects, tr("エフェクト"), IconId::Effects, Qt::RightDockWidgetArea,
                  createEffectsPanel});
    registry.add({panel_ids::Timeline, tr("タイムライン"), IconId::Timeline, Qt::BottomDockWidgetArea,
                  createTimelinePanel});
}

} // namespace destiny::ui
