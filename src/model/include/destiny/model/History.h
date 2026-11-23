#pragma once

#include "destiny/model/Project.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace destiny::model {

/// An undoable change to a Project. `apply` must be idempotent with respect
/// to the state it was created for: History calls apply/revert alternately.
class Command {
public:
    virtual ~Command() = default;
    [[nodiscard]] virtual std::string label() const = 0;
    virtual void apply(Project& project) = 0;
    virtual void revert(Project& project) = 0;
    /// Merges `next` into this command (e.g. many small nudges of the same
    /// thing become one undo step). Return false to keep them separate.
    virtual bool mergeWith(const Command& next) { (void)next; return false; }
};

/// Stores the scene's timeline before and after an edit. Edits are computed
/// with the pure functions in TimelineEdit.h on a copy, so undo/redo is just
/// swapping snapshots — simple and impossible to get subtly wrong.
/// (Memory: two timeline copies per step; fine for typical projects. A
/// per-track diff can replace this later without changing callers.)
class TimelineChangeCommand final : public Command {
public:
    TimelineChangeCommand(std::string label, SceneId scene, Timeline before, Timeline after,
                          std::string mergeKey = {});

    [[nodiscard]] std::string label() const override { return m_label; }
    void apply(Project& project) override;
    void revert(Project& project) override;
    bool mergeWith(const Command& next) override;

private:
    std::string m_label;
    SceneId m_scene;
    Timeline m_before;
    Timeline m_after;
    std::string m_mergeKey;
};

/// Changes the project's render settings (resolution, frame rate, ...).
class SettingsChangeCommand final : public Command {
public:
    SettingsChangeCommand(RenderSettings before, RenderSettings after)
        : m_before(before), m_after(after) {}
    [[nodiscard]] std::string label() const override { return "プロジェクト設定の変更"; }
    void apply(Project& project) override { project.settings = m_after; }
    void revert(Project& project) override { project.settings = m_before; }

private:
    RenderSettings m_before;
    RenderSettings m_after;
};

/// Linear undo/redo history with a "saved" marker.
class History {
public:
    explicit History(std::size_t limit = 300);

    /// Applies the command and records it. Discards any redo steps.
    void execute(std::unique_ptr<Command> command, Project& project);

    bool undo(Project& project);
    bool redo(Project& project);

    [[nodiscard]] bool canUndo() const noexcept { return m_index > 0; }
    [[nodiscard]] bool canRedo() const noexcept { return m_index < m_commands.size(); }
    [[nodiscard]] std::string undoLabel() const;
    [[nodiscard]] std::string redoLabel() const;
    [[nodiscard]] std::size_t size() const noexcept { return m_commands.size(); }

    /// True when the project equals the last saved state.
    [[nodiscard]] bool isClean() const noexcept { return m_cleanIndex && *m_cleanIndex == m_index; }
    void markClean();
    /// No state is the saved one any more (e.g. a recovered autosave that was never saved).
    void markDirty();
    void clear();

    /// Called after every change of the history state.
    void setOnChanged(std::function<void()> callback) { m_onChanged = std::move(callback); }

private:
    void notify();

    std::vector<std::unique_ptr<Command>> m_commands;
    std::size_t m_index = 0; ///< number of applied commands
    std::optional<std::size_t> m_cleanIndex = 0;
    std::size_t m_limit;
    std::function<void()> m_onChanged;
};

} // namespace destiny::model
