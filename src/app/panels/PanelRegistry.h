#pragma once

#include "theme/Icons.h"

#include <QString>
#include <Qt>

#include <functional>
#include <vector>

class QWidget;

namespace destiny::ui {

class ActionManager;
class AppSession;

/// Everything a panel may depend on. Grows as the engine grows
/// (project model, playback controller, ...), so panels never reach for
/// globals or for the MainWindow.
struct PanelContext {
    ActionManager& actions;
    AppSession& session;
};

struct PanelDescriptor {
    QString id;      ///< stable; persisted in the saved layout
    QString title;
    IconId icon;
    Qt::DockWidgetArea defaultArea;
    std::function<QWidget*(const PanelContext&)> create;
};

/// List of available panels. MainWindow turns each descriptor into a dock;
/// adding a panel means registering a descriptor, not editing MainWindow.
class PanelRegistry {
public:
    /// Returns false (and ignores the descriptor) if the id is empty,
    /// already registered, or the factory is missing.
    bool add(PanelDescriptor descriptor);

    [[nodiscard]] const std::vector<PanelDescriptor>& panels() const noexcept { return m_panels; }
    [[nodiscard]] const PanelDescriptor* find(const QString& id) const;

private:
    std::vector<PanelDescriptor> m_panels;
};

namespace panel_ids {
inline const QString Media = QStringLiteral("media");
inline const QString Preview = QStringLiteral("preview");
inline const QString Timeline = QStringLiteral("timeline");
inline const QString Properties = QStringLiteral("properties");
inline const QString Effects = QStringLiteral("effects");
} // namespace panel_ids

void registerBuiltinPanels(PanelRegistry& registry);

} // namespace destiny::ui
