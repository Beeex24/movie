#include "destiny/model/History.h"

namespace destiny::model {

TimelineChangeCommand::TimelineChangeCommand(std::string label, SceneId scene, Timeline before, Timeline after,
                                             std::string mergeKey)
    : m_label(std::move(label)), m_scene(scene), m_before(std::move(before)), m_after(std::move(after)),
      m_mergeKey(std::move(mergeKey))
{
}

void TimelineChangeCommand::apply(Project& project)
{
    if (Scene* s = project.findScene(m_scene)) {
        s->timeline = m_after;
    }
}

void TimelineChangeCommand::revert(Project& project)
{
    if (Scene* s = project.findScene(m_scene)) {
        s->timeline = m_before;
    }
}

bool TimelineChangeCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const TimelineChangeCommand*>(&next);
    if (!other || m_mergeKey.empty() || other->m_mergeKey != m_mergeKey || other->m_scene != m_scene) {
        return false;
    }
    m_after = other->m_after;
    return true;
}

History::History(std::size_t limit) : m_limit(limit < 1 ? 1 : limit) {}

void History::execute(std::unique_ptr<Command> command, Project& project)
{
    if (!command) {
        return;
    }
    command->apply(project);

    // Drop redo steps. If the saved state was among them it is now unreachable.
    if (m_index < m_commands.size()) {
        m_commands.erase(m_commands.begin() + static_cast<std::ptrdiff_t>(m_index), m_commands.end());
        if (m_cleanIndex && *m_cleanIndex > m_index) {
            m_cleanIndex.reset();
        }
    }

    // Merge into the previous step unless that would hide the saved state.
    const bool previousIsSavedState = m_cleanIndex && *m_cleanIndex == m_index;
    if (m_index > 0 && !previousIsSavedState && m_commands[m_index - 1]->mergeWith(*command)) {
        notify();
        return;
    }

    m_commands.push_back(std::move(command));
    ++m_index;

    if (m_commands.size() > m_limit) {
        m_commands.erase(m_commands.begin());
        --m_index;
        if (m_cleanIndex) {
            m_cleanIndex = *m_cleanIndex == 0 ? std::nullopt : std::optional<std::size_t>(*m_cleanIndex - 1);
        }
    }
    notify();
}

bool History::undo(Project& project)
{
    if (!canUndo()) {
        return false;
    }
    --m_index;
    m_commands[m_index]->revert(project);
    notify();
    return true;
}

bool History::redo(Project& project)
{
    if (!canRedo()) {
        return false;
    }
    m_commands[m_index]->apply(project);
    ++m_index;
    notify();
    return true;
}

std::string History::undoLabel() const
{
    return canUndo() ? m_commands[m_index - 1]->label() : std::string();
}

std::string History::redoLabel() const
{
    return canRedo() ? m_commands[m_index]->label() : std::string();
}

void History::markClean()
{
    m_cleanIndex = m_index;
    notify();
}

void History::markDirty()
{
    m_cleanIndex.reset();
    notify();
}

void History::clear()
{
    m_commands.clear();
    m_index = 0;
    m_cleanIndex = 0;
    notify();
}

void History::notify()
{
    if (m_onChanged) {
        m_onChanged();
    }
}

} // namespace destiny::model
