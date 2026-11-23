#include "ActionManager.h"

#include <QAction>
#include <QRegularExpression>
#include <QtGlobal>

namespace destiny::ui {

ActionManager::ActionManager(QObject* parent) : QObject(parent) {}

QString ActionManager::buildToolTip(const ActionSpec& spec)
{
    QString plain = spec.text;
    plain.remove(QStringLiteral("..."));
    plain.remove(QRegularExpression(QStringLiteral("\\(&.\\)$"))); // "保存(&S)" style mnemonic
    plain.remove(QLatin1Char('&'));

    QString tip = plain;
    if (!spec.shortcuts.isEmpty()) {
        tip += QStringLiteral(" (%1)").arg(spec.shortcuts.first().toString(QKeySequence::NativeText));
    }
    if (!spec.description.isEmpty()) {
        tip += QStringLiteral("\n") + spec.description;
    }
    if (!spec.plannedPhase.isEmpty()) {
        tip += QStringLiteral("\n") + tr("未実装（%1で対応予定）").arg(spec.plannedPhase);
    }
    return tip;
}

QAction* ActionManager::add(const ActionSpec& spec)
{
    Q_ASSERT_X(!spec.id.isEmpty(), "ActionManager::add", "action id must not be empty");
    if (auto* existing = m_byId.value(spec.id)) {
        Q_ASSERT_X(false, "ActionManager::add", "duplicate action id");
        qWarning("ActionManager: duplicate action id '%s'", qPrintable(spec.id));
        return existing;
    }

    auto* action = new QAction(spec.text, this);
    action->setObjectName(spec.id);
    action->setShortcuts(spec.shortcuts);
    action->setToolTip(buildToolTip(spec));
    action->setStatusTip(spec.description.isEmpty() ? action->toolTip().section(QLatin1Char('\n'), 0, 0)
                                                    : spec.description);
    action->setCheckable(spec.checkable);
    if (spec.icon) {
        action->setIcon(makeIcon(*spec.icon));
    }
    const bool implemented = spec.plannedPhase.isEmpty();
    action->setEnabled(implemented);

    m_byId.insert(spec.id, action);
    m_specs.insert(spec.id, spec);
    m_implemented.insert(spec.id, implemented);
    m_order.push_back(action);
    return action;
}

QAction* ActionManager::find(const QString& id) const
{
    return m_byId.value(id, nullptr);
}

QAction* ActionManager::get(const QString& id) const
{
    QAction* action = find(id);
    Q_ASSERT_X(action, "ActionManager::get", qPrintable(QStringLiteral("unknown action id: ") + id));
    return action;
}

bool ActionManager::isImplemented(const QString& id) const
{
    return m_implemented.value(id, false);
}

QList<QKeySequence> ActionManager::defaultShortcuts(const QString& id) const
{
    return m_specs.value(id).shortcuts;
}

void ActionManager::setShortcuts(const QString& id, const QList<QKeySequence>& keys)
{
    QAction* a = find(id);
    if (!a || !m_specs.contains(id)) {
        return;
    }
    a->setShortcuts(keys);
    ActionSpec shown = m_specs.value(id);
    shown.shortcuts = keys;
    a->setToolTip(buildToolTip(shown));
}

void ActionManager::applyShortcutOverrides(const QMap<QString, QList<QKeySequence>>& overrides)
{
    for (QAction* a : m_order) {
        const QString id = a->objectName();
        setShortcuts(id, overrides.contains(id) ? overrides.value(id) : defaultShortcuts(id));
    }
}

QString ActionManager::displayName(const QString& id) const
{
    QString text = m_specs.value(id).text;
    text.remove(QRegularExpression(QStringLiteral("\\(&.\\)")));
    text.remove(QLatin1Char('&'));
    text.remove(QStringLiteral("..."));
    return text.trimmed();
}

} // namespace destiny::ui
