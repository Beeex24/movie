#include "EffectBrowser.h"

#include "media/Paths.h"
#include "theme/Icons.h"

#include "destiny/model/EffectRegistry.h"

#include <QDialogButtonBox>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSplitter>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <map>
#include <vector>

namespace destiny::ui {

using namespace destiny::model;

namespace {

constexpr int kTypeRole = Qt::UserRole + 1;

QString describe(const EffectInfo& info)
{
    QString html = QStringLiteral("<b>%1</b><br><span style='color:gray'>%2 ・ %3</span>")
                       .arg(fromUtf8(info.name).toHtmlEscaped(), fromUtf8(categoryName(info.category)),
                            fromUtf8(info.type).toHtmlEscaped());
    if (!info.description.empty()) {
        html += QStringLiteral("<p>%1</p>").arg(fromUtf8(info.description).toHtmlEscaped());
    }
    if (!info.params.empty()) {
        html += QStringLiteral("<p><b>%1</b></p><ul style='margin-left:-20px'>").arg(QObject::tr("パラメータ"));
        for (const auto& p : info.params) {
            html += QStringLiteral("<li>%1").arg(fromUtf8(p.label).toHtmlEscaped());
            if (!p.description.empty()) {
                html += QStringLiteral("：%1").arg(fromUtf8(p.description).toHtmlEscaped());
            }
            html += QStringLiteral("</li>");
        }
        html += QStringLiteral("</ul>");
    }
    return html;
}

} // namespace

EffectBrowser::EffectBrowser(ClipKind kind, QWidget* parent) : QDialog(parent), m_kind(kind)
{
    setWindowTitle(tr("エフェクトを追加"));
    resize(640, 440);
    auto* v = new QVBoxLayout(this);

    m_search = new QLineEdit(this);
    m_search->setObjectName(QStringLiteral("fxbrowser.search"));
    m_search->setPlaceholderText(tr("名前・説明・カテゴリで検索"));
    m_search->setClearButtonEnabled(true);
    m_search->addAction(makeIcon(IconId::Search), QLineEdit::LeadingPosition);
    m_search->installEventFilter(this);
    v->addWidget(m_search);

    auto* split = new QSplitter(Qt::Horizontal, this);
    m_tree = new QTreeWidget(split);
    m_tree->setObjectName(QStringLiteral("fxbrowser.tree"));
    m_tree->setHeaderHidden(true);
    m_tree->setRootIsDecorated(true);
    m_description = new QLabel(split);
    m_description->setObjectName(QStringLiteral("fxbrowser.description"));
    m_description->setWordWrap(true);
    m_description->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_description->setTextFormat(Qt::RichText);
    m_description->setMargin(8);
    split->addWidget(m_tree);
    split->addWidget(m_description);
    split->setStretchFactor(0, 2);
    split->setStretchFactor(1, 3);
    v->addWidget(split, 1);

    auto* buttons = new QDialogButtonBox(this);
    m_add = buttons->addButton(tr("追加"), QDialogButtonBox::AcceptRole);
    m_add->setObjectName(QStringLiteral("fxbrowser.add"));
    buttons->addButton(QDialogButtonBox::Cancel)->setText(tr("キャンセル"));
    v->addWidget(buttons);

    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        if (!selectedType().empty()) {
            accept();
        }
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_search, &QLineEdit::textChanged, this, &EffectBrowser::rebuild);
    connect(m_search, &QLineEdit::returnPressed, this, [this] {
        if (!selectedType().empty()) {
            accept();
        }
    });
    connect(m_tree, &QTreeWidget::currentItemChanged, this, &EffectBrowser::showDescription);
    connect(m_tree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        if (item && !item->data(0, kTypeRole).toString().isEmpty()) {
            accept();
        }
    });
    rebuild();
    m_search->setFocus();
}

void EffectBrowser::setQuery(const QString& query)
{
    m_search->setText(query); // rebuilds
}

void EffectBrowser::rebuild()
{
    const QByteArray q = m_search->text().trimmed().toUtf8();
    const std::string query(q.constData(), static_cast<std::size_t>(q.size()));
    const std::vector<const EffectInfo*> found = effectRegistry().search(query);

    const std::string keep = selectedType();
    m_tree->clear();
    std::map<EffectCategory, QTreeWidgetItem*> groups;
    for (const EffectCategory cat : allCategories()) { // categories in their fixed order
        auto* g = new QTreeWidgetItem(m_tree, {fromUtf8(categoryName(cat))});
        g->setFlags(Qt::ItemIsEnabled);
        groups[cat] = g;
    }
    QTreeWidgetItem* first = nullptr;
    QTreeWidgetItem* kept = nullptr;
    for (const EffectInfo* info : found) { // search order: name matches first
        if (!info->appliesTo(m_kind)) {
            continue;
        }
        auto* item = new QTreeWidgetItem(groups[info->category], {fromUtf8(info->name)});
        item->setData(0, kTypeRole, QString::fromStdString(info->type));
        item->setToolTip(0, fromUtf8(info->description));
        first = first ? first : item;
        kept = info->type == keep ? item : kept;
    }
    for (auto& [cat, g] : groups) {
        if (g->childCount() == 0) {
            delete g; // hide empty categories
        } else {
            g->setText(0, QStringLiteral("%1 (%2)").arg(fromUtf8(categoryName(cat))).arg(g->childCount()));
            g->setExpanded(true);
        }
    }
    QTreeWidgetItem* current = kept ? kept : first;
    m_tree->setCurrentItem(current);
    if (!current) {
        m_description->setText(m_tree->topLevelItemCount() == 0 && !query.empty()
                                   ? tr("「%1」に一致するエフェクトはありません").arg(m_search->text().toHtmlEscaped())
                                   : QString());
    }
    showDescription();
}

void EffectBrowser::showDescription()
{
    const std::string type = selectedType();
    m_add->setEnabled(!type.empty());
    if (const EffectInfo* info = type.empty() ? nullptr : findEffectInfo(type)) {
        m_description->setText(describe(*info));
    }
}

bool EffectBrowser::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_search && event->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent*>(event)->key();
        if (key == Qt::Key_Up || key == Qt::Key_Down) {
            // Step over category rows: only effects can be chosen.
            std::vector<QTreeWidgetItem*> items;
            for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
                for (int j = 0; j < m_tree->topLevelItem(i)->childCount(); ++j) {
                    items.push_back(m_tree->topLevelItem(i)->child(j));
                }
            }
            if (!items.empty()) {
                const auto it = std::find(items.begin(), items.end(), m_tree->currentItem());
                std::ptrdiff_t at = it == items.end() ? -1 : it - items.begin();
                at = key == Qt::Key_Down ? std::min<std::ptrdiff_t>(at + 1, std::ssize(items) - 1)
                                         : std::max<std::ptrdiff_t>(at - 1, 0);
                m_tree->setCurrentItem(items[static_cast<std::size_t>(at)]);
            }
            return true;
        }
    }
    return QDialog::eventFilter(watched, event);
}

bool EffectBrowser::select(const std::string& type)
{
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem* g = m_tree->topLevelItem(i);
        for (int j = 0; j < g->childCount(); ++j) {
            if (g->child(j)->data(0, kTypeRole).toString().toStdString() == type) {
                m_tree->setCurrentItem(g->child(j));
                return true;
            }
        }
    }
    return false;
}

std::string EffectBrowser::selectedType() const
{
    const QTreeWidgetItem* item = m_tree->currentItem();
    return item ? item->data(0, kTypeRole).toString().toStdString() : std::string();
}

int EffectBrowser::visibleCount() const
{
    int n = 0;
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        n += m_tree->topLevelItem(i)->childCount();
    }
    return n;
}

} // namespace destiny::ui
