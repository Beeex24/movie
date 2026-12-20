#include "ExpressionDialog.h"

#include "AppSession.h"
#include "keyframes/KeyframeButton.h"
#include "timeline/TimelineController.h"

#include "destiny/model/Animate.h"
#include "destiny/model/TimelineEdit.h"
#include "destiny/render/Placement.h"

#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

namespace destiny::ui {

using namespace destiny::model;

ExpressionDialog::ExpressionDialog(AppSession& session, ClipId clip, std::string path, QWidget* parent)
    : QDialog(parent), m_session(session), m_clip(clip), m_path(std::move(path))
{
    setObjectName(QStringLiteral("ExpressionDialog"));
    const Clip* c = session.timeline().findClip(clip);
    const auto info = c ? animatableInfo(*c, m_path) : std::nullopt;
    setWindowTitle(tr("エクスプレッション：%1").arg(QString::fromStdString(info ? info->label : m_path)));
    auto* v = new QVBoxLayout(this);
    auto* help = new QLabel(
        tr("値を計算する式（Lua）。例：<code>wiggle(2, 30)</code>　<code>time * 90</code>　<code>loopOut()</code>　"
           "<code>value + sin(time * 3) * 50</code><br>"
           "使えるもの：value（キーフレームの値）、time（秒）、frame、fps、duration、wiggle(速さ, 量)（value を揺らした値）、"
           "loopOut / loopIn(\"cycle\" | \"pingpong\" | \"offset\" | \"continue\")、valueAtTime(秒)、"
           "linear / ease / easeIn / easeOut、clamp、random、noise、get(\"x\")、sin・cos・abs・min・max・pi など。"
           "複数行のときは最後に return を書きます。"),
        this);
    help->setWordWrap(true);
    help->setTextFormat(Qt::RichText);
    m_edit = new QPlainTextEdit(this);
    m_edit->setObjectName(QStringLiteral("expression.code"));
    m_edit->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_edit->setMinimumSize(460, 140);
    if (c) {
        if (const auto it = c->expressions.find(m_path); it != c->expressions.end()) {
            m_edit->setPlainText(QString::fromStdString(it->second));
        }
    }
    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("expression.status"));
    m_status->setWordWrap(true);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    QPushButton* remove = buttons->addButton(tr("削除"), QDialogButtonBox::DestructiveRole);
    remove->setObjectName(QStringLiteral("expression.remove"));
    v->addWidget(help);
    v->addWidget(m_edit, 1);
    v->addWidget(m_status);
    v->addWidget(buttons);
    connect(m_edit, &QPlainTextEdit::textChanged, this, &ExpressionDialog::check);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        if (apply()) {
            accept();
        }
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(remove, &QPushButton::clicked, this, [this] {
        m_edit->clear();
        if (apply()) {
            accept();
        }
    });
    check();
}

QString ExpressionDialog::code() const
{
    return m_edit->toPlainText();
}

void ExpressionDialog::setCode(const QString& code)
{
    m_edit->setPlainText(code);
}

QString ExpressionDialog::status() const
{
    return m_status->text();
}

void ExpressionDialog::check()
{
    const std::string src = code().toStdString();
    const Clip* c = m_session.timeline().findClip(m_clip);
    if (src.find_first_not_of(" \t\r\n") == std::string::npos || !c) {
        m_status->setText(tr("式がありません（キーフレームの値をそのまま使います）"));
        m_status->setProperty("role", QStringLiteral("muted"));
        return;
    }
    // Run it on a copy of the object at the playhead.
    Clip trial = *c;
    trial.expressions[m_path] = src;
    const double local = static_cast<double>(clipLocalFrame(*c, m_session.timelineController().playhead()));
    const double base = valueAt(*c, m_path, local);
    std::string error;
    const double v = render::expressedValue(trial, m_path, base, local, m_session.frameRate().rational().toDouble(),
                                            &error);
    if (!error.empty()) {
        m_status->setText(tr("エラー：%1").arg(QString::fromStdString(error)));
        m_status->setProperty("role", QStringLiteral("warning"));
    } else {
        m_status->setText(tr("再生位置での値：%1（キーフレームの値 %2）").arg(v, 0, 'g', 8).arg(base, 0, 'g', 8));
        m_status->setProperty("role", QStringLiteral("muted"));
    }
    m_status->style()->unpolish(m_status);
    m_status->style()->polish(m_status);
}

bool ExpressionDialog::apply()
{
    const std::string src = code().toStdString();
    const ClipId id = m_clip;
    const std::string path = m_path;
    const auto r = m_session.editTimeline(src.empty() ? tr("エクスプレッションの削除") : tr("エクスプレッションの設定"),
                                          [&](Timeline& tl) { return edit::setExpression(tl, id, path, src); });
    if (!r) {
        m_status->setText(tr("設定できません：%1").arg(QString::fromStdString(r.error)));
    }
    return r.ok;
}

} // namespace destiny::ui
