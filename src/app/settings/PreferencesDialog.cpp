#include "PreferencesDialog.h"

#include "actions/ActionManager.h"

#include <QAction>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QPushButton>
#include <QCheckBox>
#include <QComboBox>
#include <QSpinBox>

#include <algorithm>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace destiny::ui {

namespace {

QString keysText(const QList<QKeySequence>& keys)
{
    QStringList parts;
    for (const auto& k : keys) {
        parts << k.toString(QKeySequence::NativeText);
    }
    return parts.join(QStringLiteral("、"));
}

} // namespace

PreferencesDialog::PreferencesDialog(const Preferences& current, const ActionManager& actions, QWidget* parent,
                                     const QString& gpuStatus)
    : QDialog(parent), m_actions(actions), m_prefs(current)
{
    setWindowTitle(tr("環境設定"));
    resize(620, 560);
    for (QAction* a : actions.actions()) {
        const QString id = a->objectName();
        m_effective.insert(id, current.shortcuts.contains(id) ? current.shortcuts.value(id) : actions.defaultShortcuts(id));
    }
    auto* v = new QVBoxLayout(this);
    auto* tabs = new QTabWidget(this);
    tabs->addTab(buildGeneralPage(), tr("全般"));
    tabs->addTab(buildRenderPage(gpuStatus), tr("表示と処理"));
    tabs->addTab(buildShortcutPage(), tr("ショートカット"));
    v->addWidget(tabs);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_ok = buttons->button(QDialogButtonBox::Ok);
    m_ok->setObjectName(QStringLiteral("pref.ok"));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(buttons);
    refreshShortcuts();
}

QWidget* PreferencesDialog::buildGeneralPage()
{
    auto* page = new QWidget(this);
    auto* form = new QFormLayout(page);
    m_autosave = new QSpinBox(page);
    m_autosave->setObjectName(QStringLiteral("pref.autosave"));
    m_autosave->setRange(0, Preferences::kMaxAutosaveMinutes);
    m_autosave->setSuffix(tr(" 分ごと"));
    m_autosave->setSpecialValueText(tr("しない"));
    m_autosave->setValue(m_prefs.autosaveMinutes);
    form->addRow(tr("自動保存"), m_autosave);
    auto* autosaveNote = new QLabel(tr("保存していない変更を、作業用フォルダに定期的に保存します（元のファイルは変わりません）。"
                                       "異常終了したときは、次の起動時に復元できます。"),
                                    page);
    autosaveNote->setWordWrap(true);
    autosaveNote->setProperty("role", QStringLiteral("muted"));
    form->addRow(QString(), autosaveNote);

    m_backups = new QSpinBox(page);
    m_backups->setObjectName(QStringLiteral("pref.backups"));
    m_backups->setRange(0, Preferences::kMaxBackups);
    m_backups->setSuffix(tr(" 世代"));
    m_backups->setSpecialValueText(tr("作らない"));
    m_backups->setValue(m_prefs.backupCount);
    form->addRow(tr("バックアップ"), m_backups);
    auto* backupNote = new QLabel(tr("上書き保存する前のファイルを「<プロジェクト名>_backup」フォルダに残します。"
                                     "古いものから削除します。"),
                                  page);
    backupNote->setWordWrap(true);
    backupNote->setProperty("role", QStringLiteral("muted"));
    form->addRow(QString(), backupNote);
    return page;
}

QWidget* PreferencesDialog::buildRenderPage(const QString& gpuStatus)
{
    auto* page = new QWidget(this);
    auto* form = new QFormLayout(page);
    m_quality = new QComboBox(page);
    m_quality->setObjectName(QStringLiteral("pref.previewQuality"));
    m_quality->addItems({tr("書き出しと同じ"), tr("再生中だけ軽くする"), tr("常に軽くする")});
    m_quality->setCurrentIndex(std::clamp(m_prefs.previewQuality, 0, 2));
    form->addRow(tr("プレビューの品質"), m_quality);
    auto* qualityNote = new QLabel(
        tr("軽くすると、放射ブラー・レンズブラー・拡散などの重いエフェクトを少ない計算で表示します。"
           "書き出しは常に設定どおりの品質です。"),
        page);
    qualityNote->setWordWrap(true);
    qualityNote->setProperty("role", QStringLiteral("muted"));
    form->addRow(QString(), qualityNote);

    m_cache = new QSpinBox(page);
    m_cache->setObjectName(QStringLiteral("pref.effectCache"));
    m_cache->setRange(0, Preferences::kMaxEffectCacheMB);
    m_cache->setSingleStep(64);
    m_cache->setSuffix(tr(" MB"));
    m_cache->setSpecialValueText(tr("使わない"));
    m_cache->setValue(m_prefs.effectCacheMB);
    form->addRow(tr("エフェクトのキャッシュ"), m_cache);
    auto* cacheNote = new QLabel(tr("同じフレームを表示し直すとき（ほかのオブジェクトの編集中など）、"
                                    "エフェクトの結果を再利用します。"),
                                 page);
    cacheNote->setWordWrap(true);
    cacheNote->setProperty("role", QStringLiteral("muted"));
    form->addRow(QString(), cacheNote);

    m_gpu = new QCheckBox(tr("GPU（OpenGL）でエフェクトを処理する（実験的）"), page);
    m_gpu->setObjectName(QStringLiteral("pref.gpu"));
    m_gpu->setChecked(m_prefs.gpuEffects);
    form->addRow(tr("GPU"), m_gpu);
    auto* gpuNote = new QLabel(
        (gpuStatus.isEmpty() ? QString() : gpuStatus + QStringLiteral("\n")) +
            tr("色調補正・ぼかし・放射ブラー・シャープ・ラスター・モザイク・色ずれ などが対象です。"
               "起動時に CPU と同じ結果になるかを確かめ、合わないエフェクトや失敗したときは自動で CPU に戻します。"),
        page);
    gpuNote->setObjectName(QStringLiteral("pref.gpuStatus"));
    gpuNote->setWordWrap(true);
    gpuNote->setProperty("role", QStringLiteral("muted"));
    form->addRow(QString(), gpuNote);
    return page;
}

QWidget* PreferencesDialog::buildShortcutPage()
{
    auto* page = new QWidget(this);
    auto* v = new QVBoxLayout(page);
    m_tree = new QTreeWidget(page);
    m_tree->setObjectName(QStringLiteral("pref.shortcuts"));
    m_tree->setColumnCount(2);
    m_tree->setHeaderLabels({tr("操作"), tr("ショートカット")});
    m_tree->setRootIsDecorated(false);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (QAction* a : m_actions.actions()) {
        auto* item = new QTreeWidgetItem(m_tree);
        item->setText(0, m_actions.displayName(a->objectName()));
        item->setData(0, Qt::UserRole, a->objectName());
    }
    v->addWidget(m_tree, 1);

    auto* row = new QHBoxLayout;
    m_keyEdit = new QKeySequenceEdit(page);
    m_keyEdit->setObjectName(QStringLiteral("pref.key"));
    m_keyEdit->setEnabled(false);
    auto* clear = new QPushButton(tr("なし"), page);
    auto* reset = new QPushButton(tr("既定に戻す"), page);
    auto* resetAll = new QPushButton(tr("すべて既定に戻す"), page);
    resetAll->setObjectName(QStringLiteral("pref.resetAll"));
    row->addWidget(new QLabel(tr("新しいキー："), page));
    row->addWidget(m_keyEdit, 1);
    row->addWidget(clear);
    row->addWidget(reset);
    v->addLayout(row);
    m_conflictLabel = new QLabel(page);
    m_conflictLabel->setProperty("role", QStringLiteral("warning"));
    m_conflictLabel->setWordWrap(true);
    v->addWidget(m_conflictLabel);
    auto* bottom = new QHBoxLayout;
    bottom->addStretch(1);
    bottom->addWidget(resetAll);
    v->addLayout(bottom);

    connect(m_tree, &QTreeWidget::currentItemChanged, this, [this] {
        const QString id = selectedId();
        m_keyEdit->setEnabled(!id.isEmpty());
        const QSignalBlocker block(m_keyEdit);
        const auto keys = m_effective.value(id);
        m_keyEdit->setKeySequence(keys.isEmpty() ? QKeySequence() : keys.front());
    });
    connect(m_keyEdit, &QKeySequenceEdit::editingFinished, this, [this] {
        const QString id = selectedId();
        if (!id.isEmpty()) {
            assignShortcut(id, m_keyEdit->keySequence());
        }
    });
    connect(clear, &QPushButton::clicked, this, [this] {
        const QString id = selectedId();
        if (!id.isEmpty()) {
            m_effective[id] = {};
            m_keyEdit->clear();
            refreshShortcuts();
        }
    });
    connect(reset, &QPushButton::clicked, this, [this] {
        const QString id = selectedId();
        if (!id.isEmpty()) {
            m_effective[id] = m_actions.defaultShortcuts(id);
            refreshShortcuts();
        }
    });
    connect(resetAll, &QPushButton::clicked, this, [this] {
        for (auto it = m_effective.begin(); it != m_effective.end(); ++it) {
            it.value() = m_actions.defaultShortcuts(it.key());
        }
        refreshShortcuts();
    });
    return page;
}

QString PreferencesDialog::selectedId() const
{
    const QTreeWidgetItem* item = m_tree->currentItem();
    return item ? item->data(0, Qt::UserRole).toString() : QString();
}

void PreferencesDialog::assignShortcut(const QString& actionId, const QKeySequence& key)
{
    if (!m_effective.contains(actionId)) {
        return;
    }
    // The first (primary) shortcut is replaced; alternatives stay.
    QList<QKeySequence> keys = m_effective.value(actionId);
    if (key.isEmpty()) {
        keys.clear();
    } else if (keys.isEmpty()) {
        keys << key;
    } else {
        keys[0] = key;
    }
    m_effective[actionId] = keys;
    refreshShortcuts();
}

bool PreferencesDialog::hasConflicts() const
{
    return !findShortcutConflicts(m_effective).isEmpty();
}

void PreferencesDialog::refreshShortcuts()
{
    const auto conflicts = findShortcutConflicts(m_effective);
    QSet<QString> conflicting;
    QStringList messages;
    for (auto it = conflicts.cbegin(); it != conflicts.cend(); ++it) {
        QStringList names;
        for (const QString& id : it.value()) {
            conflicting.insert(id);
            names << QStringLiteral("「%1」").arg(m_actions.displayName(id));
        }
        messages << tr("%1 が %2 で重複しています").arg(QKeySequence::fromString(it.key(), QKeySequence::PortableText)
                                                          .toString(QKeySequence::NativeText),
                                                      names.join(QStringLiteral("と")));
    }
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem* item = m_tree->topLevelItem(i);
        const QString id = item->data(0, Qt::UserRole).toString();
        const auto keys = m_effective.value(id);
        const bool changed = keys != m_actions.defaultShortcuts(id);
        item->setText(1, keysText(keys) + (changed ? tr("（変更）") : QString()));
        const QBrush brush = conflicting.contains(id) ? QBrush(QColor(0xE5, 0x5B, 0x5B)) : QBrush();
        item->setForeground(0, brush);
        item->setForeground(1, brush);
    }
    m_conflictLabel->setText(messages.isEmpty() ? QString() : messages.join(QLatin1Char('\n')) +
                                                                  tr("\n重複を解消するまで OK は押せません。"));
    m_ok->setEnabled(messages.isEmpty());
}

Preferences PreferencesDialog::preferences() const
{
    Preferences p = m_prefs;
    p.autosaveMinutes = m_autosave->value();
    p.backupCount = m_backups->value();
    p.previewQuality = m_quality->currentIndex();
    p.effectCacheMB = m_cache->value();
    p.gpuEffects = m_gpu->isChecked();
    p.shortcuts.clear();
    for (auto it = m_effective.cbegin(); it != m_effective.cend(); ++it) {
        if (it.value() != m_actions.defaultShortcuts(it.key())) {
            p.shortcuts.insert(it.key(), it.value());
        }
    }
    return p;
}

} // namespace destiny::ui
