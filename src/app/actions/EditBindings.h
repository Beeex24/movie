#pragma once

namespace destiny::ui {

class ActionManager;
class AppSession;

/// Connects the edit / timeline / playhead actions to the session and keeps
/// their enabled state and texts ("元に戻す: クリップの移動") up to date.
/// File actions need dialogs and are handled by MainWindow.
void bindEditActions(ActionManager& actions, AppSession& session);

} // namespace destiny::ui
