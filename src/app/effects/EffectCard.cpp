#include "EffectCard.h"

#include "AppSession.h"
#include "media/Paths.h"
#include "theme/Icons.h"

#include "destiny/model/Effect.h"

#include <QApplication>
#include <QCheckBox>
#include <QDrag>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QSignalBlocker>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

namespace destiny::ui {

using namespace destiny::model;

namespace {

QToolButton* iconButton(QWidget* parent, IconId icon, const QString& tip, const QString& name)
{
    auto* b = new QToolButton(parent);
    b->setIcon(makeIcon(icon));
    b->setToolTip(tip);
    b->setAutoRaise(true);
    b->setObjectName(name);
    return b;
}

QString displayName(const Effect& e, const EffectInfo* info)
{
    if (!e.name.empty()) {
        return fromUtf8(e.name);
    }
    return info ? fromUtf8(info->name) : QObject::tr("不明なエフェクト");
}

} // namespace

// ---- EffectDragHandle ---------------------------------------------------------------------

EffectDragHandle::EffectDragHandle(EffectId effect, QWidget* card, QWidget* parent)
    : QLabel(parent), m_effect(effect), m_card(card)
{
    setPixmap(makeIcon(IconId::Grip).pixmap(16, 16));
    setCursor(Qt::OpenHandCursor);
    setToolTip(tr("ドラッグして処理順を変更"));
}

void EffectDragHandle::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && isEnabled()) {
        m_pressed = true;
        m_pressAt = event->position().toPoint();
    }
    QLabel::mousePressEvent(event);
}

void EffectDragHandle::mouseMoveEvent(QMouseEvent* event)
{
    if (!m_pressed || (event->position().toPoint() - m_pressAt).manhattanLength() < QApplication::startDragDistance()) {
        QLabel::mouseMoveEvent(event);
        return;
    }
    m_pressed = false;
    auto* mime = new QMimeData;
    mime->setData(QString::fromLatin1(kEffectDragMime), QByteArray::fromStdString(m_effect.toString()));
    auto* drag = new QDrag(this);
    drag->setMimeData(mime);
    QPixmap image = m_card->grab();
    if (image.width() > 280) {
        image = image.scaledToWidth(280, Qt::SmoothTransformation);
    }
    QPixmap faded(image.size());
    faded.fill(Qt::transparent);
    {
        QPainter p(&faded);
        p.setOpacity(0.75);
        p.drawPixmap(0, 0, image);
    }
    drag->setPixmap(faded);
    drag->setHotSpot(QPoint(12, 12));
    drag->exec(Qt::MoveAction); // the drop area of the stack view performs the move
}

// ---- EffectCard ---------------------------------------------------------------------------

EffectCard::EffectCard(AppSession& session, const Clip& clip, std::size_t index, const QString& prefix,
                       bool editable, bool collapsed, EffectCardActions actions, QWidget* parent)
    : QFrame(parent), m_effect(clip.effects[index].id), m_type(clip.effects[index].type),
      m_base(prefix + QStringLiteral(".%1").arg(index)), m_editable(editable), m_actions(std::move(actions))
{
    const Effect& effect = clip.effects[index];
    const EffectInfo* info = findEffectInfo(effect.type);
    setObjectName(QStringLiteral("EffectCard"));
    setProperty("effectOff", !effect.enabled);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(6, 4, 4, 6);
    v->setSpacing(4);

    // Header ------------------------------------------------------------------------------
    auto* header = new QHBoxLayout;
    header->setSpacing(2);
    auto* grip = new EffectDragHandle(m_effect, this, this);
    grip->setObjectName(m_base + QStringLiteral(".grip"));
    grip->setEnabled(editable && clip.effects.size() > 1);
    header->addWidget(grip);

    m_collapse = iconButton(this, IconId::ChevronDown, tr("折りたたむ"), m_base + QStringLiteral(".collapse"));
    connect(m_collapse, &QToolButton::clicked, this, [this] {
        setCollapsed(!m_collapsed);
        if (m_actions.setCollapsed) {
            m_actions.setCollapsed(m_collapsed);
        }
    });
    header->addWidget(m_collapse);

    auto* badge = new QLabel(QString::number(index + 1), this);
    badge->setObjectName(m_base + QStringLiteral(".badge"));
    badge->setProperty("role", QStringLiteral("phaseTag"));
    badge->setToolTip(tr("処理順（上から順に適用されます）"));
    header->addWidget(badge);

    m_enabled = new QCheckBox(this);
    m_enabled->setObjectName(m_base + QStringLiteral(".enabled"));
    m_enabled->setChecked(effect.enabled);
    m_enabled->setToolTip(tr("チェックを外すと、このエフェクトを一時的に無効にします"));
    m_enabled->setEnabled(editable);
    connect(m_enabled, &QCheckBox::toggled, this, [this](bool on) { m_actions.setEnabled(on); });
    header->addWidget(m_enabled);

    m_name = new QLabel(displayName(effect, info), this);
    m_name->setObjectName(m_base + QStringLiteral(".name"));
    m_name->setProperty("role", QStringLiteral("emptyTitle"));
    m_name->setToolTip(info ? fromUtf8(info->description) : QString());
    m_name->setMinimumWidth(40);
    header->addWidget(m_name, 1);

    auto* up = iconButton(this, IconId::ArrowUp, tr("上へ（先に処理）"), m_base + QStringLiteral(".up"));
    auto* down = iconButton(this, IconId::ArrowDown, tr("下へ（後で処理）"), m_base + QStringLiteral(".down"));
    auto* dup = iconButton(this, IconId::Duplicate, tr("複製"), m_base + QStringLiteral(".duplicate"));
    auto* remove = iconButton(this, IconId::Trash, tr("削除"), m_base + QStringLiteral(".remove"));
    auto* more = iconButton(this, IconId::More, tr("その他の操作"), m_base + QStringLiteral(".more"));
    up->setEnabled(editable && index > 0);
    down->setEnabled(editable && index + 1 < clip.effects.size());
    dup->setEnabled(editable);
    remove->setEnabled(editable);
    connect(up, &QToolButton::clicked, this, [this, index] { m_actions.moveTo(index - 1); });
    connect(down, &QToolButton::clicked, this, [this, index] { m_actions.moveTo(index + 1); });
    connect(dup, &QToolButton::clicked, this, [this] { m_actions.duplicate(); });
    connect(remove, &QToolButton::clicked, this, [this] { m_actions.remove(); });
    m_menu = new QMenu(more);
    m_menu->setToolTipsVisible(true);
    more->setMenu(m_menu);
    more->setPopupMode(QToolButton::InstantPopup);
    connect(m_menu, &QMenu::aboutToShow, this, &EffectCard::populateMenu);
    for (QToolButton* b : {up, down, dup, remove, more}) {
        header->addWidget(b);
    }
    v->addLayout(header);

    // Body --------------------------------------------------------------------------------
    m_body = new QWidget(this);
    auto* body = new QVBoxLayout(m_body);
    body->setContentsMargins(0, 0, 0, 0);
    v->addWidget(m_body);
    if (!info) {
        auto* note = new QLabel(tr("このバージョンでは処理できないエフェクトです（%1）。描画では飛ばし、保存時はそのまま残します。")
                                    .arg(fromUtf8(effect.type)),
                                m_body);
        note->setProperty("role", QStringLiteral("warning"));
        note->setWordWrap(true);
        body->addWidget(note);
    } else {
        auto* form = new QFormLayout;
        form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        form->setContentsMargins(4, 0, 0, 0);
        form->setHorizontalSpacing(10);
        form->setVerticalSpacing(4);
        for (const EffectParamInfo& p : info->params) {
            ParamEditor* editor =
                createParamEditor(session, p, clip.id, m_effect, m_base + QStringLiteral(".") + QString::fromStdString(p.key),
                                  m_actions.params, editable, m_body);
            if (p.type == EffectParamType::Bool) {
                form->addRow(QString(), editor); // the check box carries the label
            } else {
                auto* label = new QLabel(fromUtf8(p.label), m_body);
                label->setToolTip(fromUtf8(p.description));
                form->addRow(label, editor);
            }
            m_editors.push_back(editor);
        }
        body->addLayout(form);
    }
    setCollapsed(collapsed);
}

void EffectCard::setCollapsed(bool collapsed)
{
    m_collapsed = collapsed;
    m_body->setVisible(!collapsed);
    m_collapse->setIcon(makeIcon(collapsed ? IconId::ChevronRight : IconId::ChevronDown));
    m_collapse->setToolTip(collapsed ? tr("展開") : tr("折りたたむ"));
}

void EffectCard::showValues(const Effect& effect)
{
    if (m_enabled->isChecked() != effect.enabled) {
        const QSignalBlocker block(m_enabled);
        m_enabled->setChecked(effect.enabled);
    }
    if (property("effectOff").toBool() == effect.enabled) {
        setProperty("effectOff", !effect.enabled);
        style()->unpolish(this);
        style()->polish(this);
    }
    m_name->setText(displayName(effect, findEffectInfo(effect.type)));
    for (ParamEditor* editor : m_editors) {
        editor->showValues(effect);
    }
}

void EffectCard::populateMenu()
{
    m_menu->clear();
    const bool known = findEffectInfo(m_type) != nullptr;
    auto add = [this](const QString& text, const QString& name, bool enabled, const std::function<void()>& fn) {
        QAction* a = m_menu->addAction(text);
        a->setObjectName(m_base + name);
        a->setEnabled(enabled);
        // Queued: the action may rebuild the card (and this menu) when it runs.
        connect(a, &QAction::triggered, this, [this, fn] { QMetaObject::invokeMethod(this, fn, Qt::QueuedConnection); });
        return a;
    };
    add(tr("名前を変更…"), QStringLiteral(".rename"), m_editable, m_actions.rename);
    add(tr("初期値に戻す"), QStringLiteral(".reset"), m_editable && known, m_actions.reset)
        ->setToolTip(tr("すべてのパラメータを初期値に戻し、キーフレームを消します"));
    m_menu->addSeparator();
    add(tr("プリセットとして保存…"), QStringLiteral(".savePreset"), known, m_actions.savePreset);
    QMenu* apply = m_menu->addMenu(tr("プリセットを適用"));
    apply->menuAction()->setObjectName(m_base + QStringLiteral(".presets"));
    QMenu* remove = m_menu->addMenu(tr("プリセットを削除"));
    const std::vector<std::string> names = known && m_actions.presetNames ? m_actions.presetNames() : std::vector<std::string>{};
    for (const std::string& n : names) {
        QAction* a = apply->addAction(fromUtf8(n));
        a->setObjectName(m_base + QStringLiteral(".preset.") + fromUtf8(n));
        a->setEnabled(m_editable);
        connect(a, &QAction::triggered, this, [this, n] {
            QMetaObject::invokeMethod(this, [this, n] { m_actions.applyPreset(n); }, Qt::QueuedConnection);
        });
        QAction* d = remove->addAction(fromUtf8(n));
        d->setObjectName(m_base + QStringLiteral(".deletePreset.") + fromUtf8(n));
        connect(d, &QAction::triggered, this, [this, n] {
            QMetaObject::invokeMethod(this, [this, n] { m_actions.deletePreset(n); }, Qt::QueuedConnection);
        });
    }
    if (names.empty()) {
        apply->addAction(tr("（保存したプリセットはありません）"))->setEnabled(false);
        remove->setEnabled(false);
    }
}

} // namespace destiny::ui
