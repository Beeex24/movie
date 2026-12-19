#include "AppSession.h"
#include "MainWindow.h"
#include "actions/ActionManager.h"
#include "actions/AppActions.h"
#include "panels/DockLayout.h"
#include "panels/PanelRegistry.h"
#include "theme/Icons.h"
#include "theme/Theme.h"

#include <QAction>
#include <QApplication>
#include <QDockWidget>
#include <QImage>
#include <QLabel>
#include <QMenuBar>
#include <QStatusBar>
#include <QToolBar>
#include <QPainter>
#include <QSet>
#include <QSettings>
#include <QTemporaryDir>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>

using namespace destiny::ui;

namespace {

struct Fixture {
    QTemporaryDir dir;
    std::unique_ptr<QSettings> settings;
    PanelRegistry panels;
    AppSession session;

    Fixture()
    {
        settings = std::make_unique<QSettings>(dir.filePath(QStringLiteral("test.ini")), QSettings::IniFormat);
        registerBuiltinPanels(panels);
    }
};

bool hasVisiblePixels(const QImage& img)
{
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            if (qAlpha(img.pixel(x, y)) > 0) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

TEST_CASE("all eight main-screen areas exist", "[ui]")
{
    Fixture f;
    MainWindow w(f.panels, *f.settings, f.session);
    w.show();
    QApplication::processEvents();

    CHECK(w.menuBar() != nullptr);
    CHECK(w.findChild<QToolBar*>(QStringLiteral("toolbar.main")) != nullptr);
    CHECK(w.statusBar() != nullptr);
    for (const QString& id : {panel_ids::Media, panel_ids::Preview, panel_ids::Timeline,
                              panel_ids::Properties, panel_ids::Effects}) {
        INFO(id.toStdString());
        QDockWidget* d = w.dock(id);
        REQUIRE(d);
        CHECK_FALSE(d->isHidden()); // present (tabbed docks may be behind another tab)
        CHECK_FALSE(d->isFloating());
        CHECK(d->widget() != nullptr);
        CHECK(d->features().testFlag(QDockWidget::DockWidgetFloatable));
        CHECK(d->features().testFlag(QDockWidget::DockWidgetClosable));
    }
}

TEST_CASE("default layout places panels in the expected areas", "[ui]")
{
    Fixture f;
    MainWindow w(f.panels, *f.settings, f.session);
    w.resize(1440, 860);
    w.show();
    // Default panel sizes are applied right after the first layout pass.
    for (int i = 0; i < 3; ++i) {
        QApplication::processEvents();
    }

    CHECK(w.dockWidgetArea(w.dock(panel_ids::Media)) == Qt::LeftDockWidgetArea);
    CHECK(w.dockWidgetArea(w.dock(panel_ids::Properties)) == Qt::RightDockWidgetArea);
    CHECK(w.dockWidgetArea(w.dock(panel_ids::Timeline)) == Qt::BottomDockWidgetArea);

    const QRect media = w.dock(panel_ids::Media)->geometry();
    const QRect preview = w.dock(panel_ids::Preview)->geometry();
    const QRect props = w.dock(panel_ids::Properties)->geometry();
    const QRect effects = w.dock(panel_ids::Effects)->geometry();
    const QRect timeline = w.dock(panel_ids::Timeline)->geometry();
    CHECK(media.right() < preview.left());
    CHECK(preview.right() < props.left());
    // Properties and effects share the right column as tabs.
    CHECK(w.tabifiedDockWidgets(w.dock(panel_ids::Properties)).contains(w.dock(panel_ids::Effects)));
    (void)effects;
    CHECK(timeline.top() > preview.bottom());
    // Timeline spans (nearly) the whole width.
    CHECK(timeline.width() > w.width() * 9 / 10);
    // Preview is the largest panel.
    CHECK(preview.width() > media.width());
    CHECK(preview.width() > props.width());
}

TEST_CASE("layout is saved and restored", "[ui][layout]")
{
    Fixture f;
    {
        MainWindow w(f.panels, *f.settings, f.session);
        w.show();
        QApplication::processEvents();
        w.dock(panel_ids::Effects)->close();
        QApplication::processEvents();
        w.saveLayout();
    }
    CHECK(f.settings->value(QStringLiteral("layout/version")).toInt() == LayoutStore::kLayoutVersion);
    {
        MainWindow w(f.panels, *f.settings, f.session);
        w.show();
        QApplication::processEvents();
        CHECK_FALSE(w.dock(panel_ids::Effects)->isVisible());
        CHECK(w.dock(panel_ids::Timeline)->isVisible());

        w.resetLayout();
        QApplication::processEvents();
        for (auto* d : w.docks()) {
            INFO(d->objectName().toStdString());
            CHECK_FALSE(d->isHidden()); // tabbed docks may be behind another tab
        }
    }
}

TEST_CASE("an outdated saved layout is ignored", "[ui][layout]")
{
    Fixture f;
    {
        MainWindow w(f.panels, *f.settings, f.session);
        w.show();
        w.dock(panel_ids::Media)->close();
        w.saveLayout();
    }
    f.settings->setValue(QStringLiteral("layout/version"), LayoutStore::kLayoutVersion - 1);
    MainWindow w(f.panels, *f.settings, f.session);
    w.show();
    QApplication::processEvents();
    CHECK(w.dock(panel_ids::Media)->isVisible());
}

TEST_CASE("panel registry rejects invalid and duplicate panels", "[ui]")
{
    PanelRegistry r;
    auto factory = [](const PanelContext&) -> QWidget* { return new QWidget; };
    CHECK(r.add({QStringLiteral("x"), QStringLiteral("X"), IconId::Info, Qt::RightDockWidgetArea, factory}));
    CHECK_FALSE(r.add({QStringLiteral("x"), QStringLiteral("X2"), IconId::Info, Qt::RightDockWidgetArea, factory}));
    CHECK_FALSE(r.add({QString(), QStringLiteral("Y"), IconId::Info, Qt::RightDockWidgetArea, factory}));
    CHECK_FALSE(r.add({QStringLiteral("z"), QStringLiteral("Z"), IconId::Info, Qt::RightDockWidgetArea, {}}));
    CHECK(r.panels().size() == 1);
}

TEST_CASE("a new panel can be added without changing MainWindow", "[ui]")
{
    Fixture f;
    f.panels.add({QStringLiteral("test.extra"), QStringLiteral("追加パネル"), IconId::Info,
                  Qt::RightDockWidgetArea, [](const PanelContext&) -> QWidget* { return new QLabel; }});
    MainWindow w(f.panels, *f.settings, f.session);
    w.show();
    QApplication::processEvents();
    QDockWidget* d = w.dock(QStringLiteral("test.extra"));
    REQUIRE(d);
    CHECK(d->isVisible());
    CHECK(w.dockWidgetArea(d) == Qt::RightDockWidgetArea);
}

TEST_CASE("actions: tooltips, shortcuts and placeholder state", "[ui][actions]")
{
    ActionManager m;
    registerAppActions(m);
    REQUIRE(m.actions().size() > 15);

    QSet<QString> ids;
    QSet<QString> shortcuts;
    for (QAction* a : m.actions()) {
        INFO(a->objectName().toStdString());
        CHECK_FALSE(a->objectName().isEmpty());
        CHECK_FALSE(ids.contains(a->objectName()));
        ids.insert(a->objectName());

        CHECK_FALSE(a->toolTip().isEmpty());
        CHECK_FALSE(a->toolTip().contains(QLatin1Char('&')));
        for (const QKeySequence& ks : a->shortcuts()) {
            const QString s = ks.toString(QKeySequence::PortableText);
            CHECK(a->toolTip().contains(a->shortcuts().first().toString(QKeySequence::NativeText)));
            CHECK_FALSE(shortcuts.contains(s)); // no shortcut assigned twice
            shortcuts.insert(s);
        }
        // Placeholders are disabled and say so; working actions are enabled.
        if (m.isImplemented(a->objectName())) {
            CHECK(a->isEnabled());
        } else {
            CHECK_FALSE(a->isEnabled());
            CHECK(a->toolTip().contains(QStringLiteral("Phase")));
        }
    }
    CHECK(m.isImplemented(action_ids::FileQuit));
    CHECK(m.isImplemented(action_ids::ViewResetLayout));
    CHECK(m.isImplemented(action_ids::EditUndo));
    CHECK(m.isImplemented(action_ids::FileSave));
    CHECK(m.isImplemented(action_ids::PlaybackPlayPause));
    CHECK(m.isImplemented(action_ids::FileExport));
    CHECK(m.isImplemented(action_ids::MediaImport));
}

TEST_CASE("tooltip format", "[ui][actions]")
{
    ActionSpec spec{QStringLiteral("t"), QStringLiteral("保存(&S)..."), {QKeySequence(QStringLiteral("Ctrl+S"))},
                    std::nullopt, {}, QStringLiteral("Phase 3")};
    const QString tip = ActionManager::buildToolTip(spec);
    CHECK(tip.startsWith(QStringLiteral("保存 (")));
    CHECK(tip.contains(QStringLiteral("Phase 3")));
}

TEST_CASE("every icon renders at 1x and 2x", "[ui][icons]")
{
    for (int i = 0; i < static_cast<int>(IconId::Count_); ++i) {
        INFO("icon " << i);
        const QIcon icon = makeIcon(static_cast<IconId>(i));
        for (qreal dpr : {1.0, 2.0}) {
            const QPixmap pm = icon.pixmap(QSize(16, 16), dpr);
            REQUIRE_FALSE(pm.isNull());
            CHECK(pm.width() == static_cast<int>(16 * dpr));
            CHECK(hasVisiblePixels(pm.toImage()));
        }
        // Disabled icons use a different (dimmer) colour.
        const QImage normal = icon.pixmap(QSize(24, 24), 1.0, QIcon::Normal).toImage();
        const QImage disabled = icon.pixmap(QSize(24, 24), 1.0, QIcon::Disabled).toImage();
        CHECK(normal != disabled);
    }
}

TEST_CASE("theme palette and style sheet use the tokens", "[ui][theme]")
{
    const auto& c = darkColors();
    CHECK(QApplication::palette().color(QPalette::Window) == c.base);
    CHECK(QApplication::palette().color(QPalette::Highlight) == c.accent);
    const QString sheet = buildStyleSheet(c);
    CHECK_FALSE(sheet.contains(QLatin1Char('@'))); // every token replaced
    CHECK(sheet.contains(QStringLiteral("rgba(227,166,81,255)")));
    // Text must be readable on panel backgrounds (WCAG AA: >= 4.5:1).
    auto luminance = [](const QColor& col) {
        auto ch = [](double v) { v /= 255.0; return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
        return 0.2126 * ch(col.red()) + 0.7152 * ch(col.green()) + 0.0722 * ch(col.blue());
    };
    auto contrast = [&](const QColor& a, const QColor& b) {
        const double la = luminance(a), lb = luminance(b);
        return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
    };
    CHECK(contrast(c.text, c.panel) >= 4.5);
    CHECK(contrast(c.text, c.raised) >= 4.5);
    CHECK(contrast(c.textMuted, c.panel) >= 4.5);
    CHECK(contrast(c.accentText, c.accent) >= 4.5);
}
