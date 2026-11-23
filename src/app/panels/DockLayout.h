#pragma once

#include <QString>

#include <vector>

class QDockWidget;
class QMainWindow;
class QSettings;

namespace destiny::ui {

/// Places docks in the factory layout:
///
///   +--------+-----------------+--------------------+
///   | Media  |     Preview     | Properties|Effects |  (tabs)
///   +--------+-----------------+--------------------+
///   |               Timeline                |
///   +---------------------------------------+
///
/// Docks with unknown ids (future/plugin panels) go to their own default area.
/// Every dock's objectName must be "dock.<panel id>".
void applyDefaultLayout(QMainWindow& window, const std::vector<QDockWidget*>& docks);

/// Initial panel proportions. Only effective once the window is shown
/// (QMainWindow ignores resizeDocks before its first layout).
void applyDefaultDockSizes(QMainWindow& window, const std::vector<QDockWidget*>& docks);

/// Persists window geometry + dock arrangement. The layout version is bumped
/// whenever the built-in panel set changes incompatibly; an outdated saved
/// layout is then ignored instead of producing a broken arrangement.
class LayoutStore {
public:
    static constexpr int kLayoutVersion = 2; // 2: properties/effects as tabs (Phase 5)

    static void save(const QMainWindow& window, QSettings& settings);
    /// Returns false if nothing usable was stored (caller keeps the default layout).
    static bool restore(QMainWindow& window, QSettings& settings);
};

[[nodiscard]] QString dockObjectName(const QString& panelId);

} // namespace destiny::ui
