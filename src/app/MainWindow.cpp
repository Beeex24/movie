#include "MainWindow.h"

#include "AppSession.h"
#include "actions/ActionManager.h"
#include "actions/AppActions.h"
#include "actions/EditBindings.h"
#include "panels/DockLayout.h"
#include "panels/DockTitleBar.h"
#include "panels/MediaPanel.h"
#include "ProjectSettingsDialog.h"
#include "export/ExportDialog.h"
#include "project/Autosave.h"
#include "settings/PreferencesDialog.h"
#include "gpu/GlEffectBackend.h"

#include "destiny/model/Effect.h"
#include "destiny/render/EffectDefinition.h"

#include <QSet>
#include <mutex>
#include "support/Log.h"
#include "panels/PanelRegistry.h"

#include "destiny/media/FFmpegInfo.h"
#include "destiny/model/ProjectSerializer.h"

#include <QAction>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTextBrowser>
#include <QTimer>
#include <QToolBar>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

namespace destiny::ui {

MainWindow::MainWindow(const PanelRegistry& panels, QSettings& settings, AppSession& session, QWidget* parent)
    : QMainWindow(parent), m_settings(settings), m_session(session), m_actions(new ActionManager(this))
{
    setObjectName(QStringLiteral("MainWindow"));
    resize(1440, 860);

    // Every panel is a dock so any of them (including the preview, e.g. on a
    // second monitor) can be moved or floated. QMainWindow requires a central
    // widget; a hidden one gives all space to the docks.
    auto* central = new QWidget(this);
    central->hide();
    setCentralWidget(central);
    setDockOptions(QMainWindow::AllowNestedDocks | QMainWindow::AllowTabbedDocks);

    registerAppActions(*m_actions);
    bindEditActions(*m_actions, m_session);
    createDocks(panels);
    createMenus();
    createToolBar();
    createStatusBar();

    applyDefaultLayout(*this, m_docks);
    // First run: panels are sized once the window is on screen (showEvent).
    m_needsDefaultSizes = !LayoutStore::restore(*this, m_settings);

    connect(&m_session, &AppSession::historyChanged, this, &MainWindow::updateTitle);
    updateTitle();
    // Opened or saved projects go to "最近使ったファイル".
    auto remember = [this] {
        if (!m_session.isModified()) {
            addRecentFile(m_session.projectPath());
        }
    };
    connect(&m_session, &AppSession::projectReplaced, this, remember);
    connect(&m_session, &AppSession::historyChanged, this, remember);

    // Preferences: shortcuts, backups, autosave.
    const QString autosaveDir = qEnvironmentVariableIsSet("DESTINY_AUTOSAVE_DIR")
                                    ? qEnvironmentVariable("DESTINY_AUTOSAVE_DIR")
                                    : AutosaveController::defaultFolder();
    m_autosave = new AutosaveController(m_session, autosaveDir, this);

    // Effects that fail (out of memory, GPU trouble) are left out of that
    // frame; tell the user once per problem and keep it in the log.
    auto reported = std::make_shared<std::pair<std::mutex, QSet<QString>>>();
    render::setEffectErrorHandler([this, reported](const std::string& type, const std::string& message) {
        const QString text = QStringLiteral("%1: %2").arg(QString::fromStdString(type), QString::fromStdString(message));
        {
            const std::lock_guard lock(reported->first);
            if (reported->second.contains(text)) {
                return;
            }
            reported->second.insert(text);
        }
        qWarning("effect error: %s", qPrintable(text));
        QMetaObject::invokeMethod(
            this, [this, text] { emit m_session.statusMessage(tr("エフェクトの処理に失敗しました（%1）").arg(text), 10000); },
            Qt::QueuedConnection);
    });
    applyPreferences(Preferences::load(m_settings));
}

QStringList MainWindow::recentFiles() const
{
    return m_settings.value(QStringLiteral("recentFiles")).toStringList();
}

void MainWindow::addRecentFile(const QString& path)
{
    if (path.isEmpty()) {
        return;
    }
    const QString file = QFileInfo(path).absoluteFilePath();
    QStringList list = recentFiles();
    list.removeIf([&](const QString& p) { return QFileInfo(p).absoluteFilePath() == file; });
    list.prepend(file);
    while (list.size() > kMaxRecentFiles) {
        list.removeLast();
    }
    m_settings.setValue(QStringLiteral("recentFiles"), list);
}

void MainWindow::rebuildRecentMenu()
{
    m_recentMenu->clear();
    const QStringList list = recentFiles();
    for (int i = 0; i < list.size(); ++i) {
        const QString path = list[i];
        QAction* act = m_recentMenu->addAction(QStringLiteral("&%1  %2").arg(i + 1).arg(QFileInfo(path).fileName()));
        act->setToolTip(QDir::toNativeSeparators(path));
        act->setStatusTip(QDir::toNativeSeparators(path));
        connect(act, &QAction::triggered, this, [this, path] {
            if (!QFileInfo::exists(path)) {
                QMessageBox::warning(this, tr("開けません"), tr("ファイルが見つかりません：\n%1").arg(QDir::toNativeSeparators(path)));
                QStringList l = recentFiles();
                l.removeAll(path);
                m_settings.setValue(QStringLiteral("recentFiles"), l);
                return;
            }
            openProject(path);
        });
    }
    if (list.isEmpty()) {
        m_recentMenu->addAction(tr("（なし）"))->setEnabled(false);
    } else {
        m_recentMenu->addSeparator();
        connect(m_recentMenu->addAction(tr("履歴を消去")), &QAction::triggered, this,
                [this] { m_settings.remove(QStringLiteral("recentFiles")); });
    }
}

void MainWindow::showLicenses()
{
    // Installed next to the program; in a development build, from the sources.
    QString file = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("licenses/THIRD_PARTY_NOTICES.md"));
    if (!QFileInfo::exists(file)) {
        file = QDir(QStringLiteral(DESTINY_SOURCE_DIR)).filePath(QStringLiteral("THIRD_PARTY_NOTICES.md"));
    }
    QFile f(file);
    QString text = f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll())
                                               : tr("ライセンス表記のファイルが見つかりません：%1").arg(QDir::toNativeSeparators(file));
    text += tr("\n\n---\n実行中の FFmpeg：%1\n%2")
                .arg(QString::fromLatin1(media::toString(media::ffmpegLicense())),
                     QString::fromStdString(media::ffmpegConfiguration()));
    QDialog dialog(this);
    dialog.setWindowTitle(tr("ライセンス情報"));
    dialog.resize(720, 640);
    auto* layout = new QVBoxLayout(&dialog);
    auto* view = new QTextBrowser(&dialog);
    view->setMarkdown(text);
    view->setOpenExternalLinks(true);
    layout->addWidget(view);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.exec();
}

void MainWindow::applyPreferences(const Preferences& prefs)
{
    m_prefs = prefs;
    m_actions->applyShortcutOverrides(prefs.shortcuts);
    m_session.setBackupCount(prefs.backupCount);
    m_autosave->setIntervalMinutes(prefs.autosaveMinutes);
    AppSession::RenderSettings rs;
    rs.previewQuality = static_cast<AppSession::RenderSettings::Quality>(std::clamp(prefs.previewQuality, 0, 2));
    rs.effectCacheBytes = static_cast<std::size_t>(std::max(0, prefs.effectCacheMB)) * 1024u * 1024u;
    m_session.setRenderSettings(rs);
    applyGpu(prefs.gpuEffects);
}

void MainWindow::showPreferences()
{
    PreferencesDialog dialog(m_prefs, *m_actions, this, m_gpuStatus);
    if (dialog.exec() == QDialog::Accepted) {
        const Preferences prefs = dialog.preferences();
        prefs.save(m_settings);
        applyPreferences(prefs);
    }
}

void MainWindow::offerRecovery()
{
    const auto entries = AutosaveController::findRecoverable(m_autosave ? QFileInfo(m_autosave->autosaveFile()).absolutePath()
                                                                         : AutosaveController::defaultFolder());
    for (const RecoveryEntry& e : entries) {
        QMessageBox box(QMessageBox::Warning, tr("自動保存からの復元"),
                        tr("前回 Destiny が正常に終了しなかったため、保存されていない変更が残っています。\n\n"
                           "プロジェクト：%1\n自動保存した時刻：%2\n\n復元しますか？")
                            .arg(e.originalPath.isEmpty() ? e.name : QDir::toNativeSeparators(e.originalPath),
                                 QLocale().toString(e.savedAt, QLocale::ShortFormat)),
                        QMessageBox::NoButton, this);
        QPushButton* restore = box.addButton(tr("復元する"), QMessageBox::AcceptRole);
        QPushButton* discard = box.addButton(tr("破棄する"), QMessageBox::DestructiveRole);
        box.addButton(tr("あとで"), QMessageBox::RejectRole);
        box.setDefaultButton(restore);
        box.exec();
        if (box.clickedButton() == discard) {
            AutosaveController::removeEntry(e);
            continue;
        }
        if (box.clickedButton() != restore) {
            continue; // kept for the next start
        }
        if (const QString err = m_session.openRecovered(e.autosaveFile, e.originalPath); !err.isEmpty()) {
            QMessageBox::critical(this, tr("復元できませんでした"), err);
            continue;
        }
        AutosaveController::removeEntry(e); // this session autosaves it again from now on
        return; // one project per window; others stay for later
    }
}

void MainWindow::updateTitle()
{
    // "[*]" is replaced by Qt with "*" while the window is modified.
    setWindowTitle(QStringLiteral("%1[*] - Destiny %2").arg(m_session.projectName(), QStringLiteral(DESTINY_VERSION_STRING)));
    setWindowModified(m_session.isModified());
}

namespace {
QString projectFilter()
{
    return QCoreApplication::translate("MainWindow", "Destiny プロジェクト (*%1 *%2)")
        .arg(QString::fromLatin1(model::kProjectFileExtension), QString::fromLatin1(model::kLegacyProjectFileExtension));
}
} // namespace

bool MainWindow::maybeSave()
{
    if (!m_session.isModified()) {
        return true;
    }
    const auto answer = QMessageBox::warning(
        this, tr("未保存の変更"), tr("「%1」への変更を保存しますか？").arg(m_session.projectName()),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Save) {
        return saveProject();
    }
    return answer == QMessageBox::Discard;
}

bool MainWindow::newProject()
{
    if (!maybeSave()) {
        return false;
    }
    m_session.newProject();
    return true;
}

bool MainWindow::openProject(const QString& path)
{
    if (!maybeSave()) {
        return false;
    }
    QString file = path;
    if (file.isEmpty()) {
        file = QFileDialog::getOpenFileName(this, tr("プロジェクトを開く"), QString(), projectFilter());
        if (file.isEmpty()) {
            return false;
        }
    }
    const QString error = m_session.openProject(file);
    if (!error.isEmpty()) {
        QMessageBox::critical(this, tr("開けませんでした"), tr("%1\n\n%2").arg(QFileInfo(file).fileName(), error));
        return false;
    }
    return true;
}

bool MainWindow::saveProject()
{
    if (m_session.projectPath().isEmpty()) {
        return saveProjectAs();
    }
    const QString error = m_session.saveProject(m_session.projectPath());
    if (!error.isEmpty()) {
        QMessageBox::critical(this, tr("保存できませんでした"), error);
        return false;
    }
    return true;
}

bool MainWindow::saveProjectAs()
{
    QString start = m_session.projectPath();
    if (start.isEmpty()) {
        start = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QStringLiteral("/") +
                m_session.projectName() + QString::fromLatin1(model::kProjectFileExtension);
    }
    QString file = QFileDialog::getSaveFileName(this, tr("名前を付けて保存"), start, projectFilter());
    if (file.isEmpty()) {
        return false;
    }
    const QString legacy = QString::fromLatin1(model::kLegacyProjectFileExtension);
    if (file.endsWith(legacy, Qt::CaseInsensitive)) {
        file.chop(legacy.size()); // "Save as" an old file writes the new extension
    }
    if (!file.endsWith(QString::fromLatin1(model::kProjectFileExtension), Qt::CaseInsensitive)) {
        file += QString::fromLatin1(model::kProjectFileExtension);
    }
    const QString error = m_session.saveProject(file);
    if (!error.isEmpty()) {
        QMessageBox::critical(this, tr("保存できませんでした"), error);
        return false;
    }
    return true;
}

MainWindow::~MainWindow()
{
    render::setEffectErrorHandler(nullptr);
    // The OpenGL thread must stop while the application (display connection) still exists.
    render::setGpuBackend(nullptr);
    m_gpu.reset();
}

void MainWindow::applyGpu(bool enabled)
{
    if (!enabled) {
        render::setGpuBackend(nullptr);
        m_gpu.reset();
        m_gpuStatus.clear();
        return;
    }
    if (m_gpu) {
        return;
    }
    QString why;
    m_gpu = GlEffectBackend::create(&why);
    if (!m_gpu) {
        m_gpuStatus = tr("GPU は使えません：%1（CPU で処理します）").arg(why);
        qWarning("GPU effects off: %s", qPrintable(why));
        emit m_session.statusMessage(m_gpuStatus, 10000);
        return;
    }
    render::setGpuBackend(m_gpu);
    QStringList names;
    for (const auto& type : m_gpu->enabledEffects()) {
        if (const auto* info = model::findEffectInfo(type)) {
            names << QString::fromStdString(info->name);
        }
    }
    m_gpuStatus = tr("使用中：%1。GPU で処理するエフェクト：%2").arg(m_gpu->rendererName(), names.join(QStringLiteral("・")));
    if (!m_gpu->selfTestNotes().isEmpty()) {
        m_gpuStatus += tr("（CPU のまま：%1）").arg(m_gpu->selfTestNotes().join(QStringLiteral("、")));
    }
    qInfo("GPU effects: %s", qPrintable(m_gpuStatus));
}

QDockWidget* MainWindow::dock(const QString& panelId) const
{
    const QString name = dockObjectName(panelId);
    for (auto* d : m_docks) {
        if (d->objectName() == name) {
            return d;
        }
    }
    return nullptr;
}

void MainWindow::createDocks(const PanelRegistry& panels)
{
    const PanelContext ctx{*m_actions, m_session};
    for (const auto& desc : panels.panels()) {
        QWidget* content = desc.create(ctx);
        if (!content) {
            qWarning("MainWindow: panel '%s' factory returned null", qPrintable(desc.id));
            continue;
        }
        auto* dock = new QDockWidget(desc.title, this);
        dock->setObjectName(dockObjectName(desc.id));
        dock->setProperty("defaultArea", static_cast<int>(desc.defaultArea));
        dock->setWidget(content);
        dock->setTitleBarWidget(new DockTitleBar(dock, desc.icon));
        dock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable |
                          QDockWidget::DockWidgetFloatable);
        dock->toggleViewAction()->setIcon(makeIcon(desc.icon));
        m_docks.push_back(dock);
    }
}

void MainWindow::createMenus()
{
    using namespace action_ids;
    auto& a = *m_actions;
    auto addAll = [&a](QMenu* menu, std::initializer_list<QString> ids) {
        for (const QString& id : ids) {
            if (id.isEmpty()) {
                menu->addSeparator();
            } else {
                menu->addAction(a.get(id));
            }
        }
    };

    QMenu* fileMenu = menuBar()->addMenu(tr("ファイル(&F)"));
    addAll(fileMenu, {FileNew, FileOpen});
    m_recentMenu = fileMenu->addMenu(tr("最近使ったファイル(&R)"));
    m_recentMenu->setObjectName(QStringLiteral("menu.recent"));
    connect(m_recentMenu, &QMenu::aboutToShow, this, &MainWindow::rebuildRecentMenu);
    rebuildRecentMenu();
    addAll(fileMenu, {{}, FileSave, FileSaveAs, {}, FileSettings, {}, MediaImport, FileExport, {}, FileQuit});
    addAll(menuBar()->addMenu(tr("編集(&E)")),
           {EditUndo, EditRedo, {}, EditCut, EditCopy, EditPaste, EditDelete, {}, EditSplit, {}, EditPreferences});

    auto* view = menuBar()->addMenu(tr("表示(&V)"));
    auto* panelsMenu = view->addMenu(tr("パネル"));
    for (auto* d : m_docks) {
        panelsMenu->addAction(d->toggleViewAction());
    }
    view->addAction(a.get(ViewResetLayout));
    view->addSeparator();
    addAll(view, {TimelineZoomIn, TimelineZoomOut, TimelineSnap});

    addAll(menuBar()->addMenu(tr("再生(&P)")),
           {PlaybackPlayPause, PlaybackStop, {}, PlaybackPrevFrame, PlaybackNextFrame});
    addAll(menuBar()->addMenu(tr("ヘルプ(&H)")), {HelpLicenses, HelpLogFolder, {}, HelpAbout});

    connect(a.get(FileQuit), &QAction::triggered, this, &QWidget::close);
    connect(a.get(FileNew), &QAction::triggered, this, [this] { newProject(); });
    connect(a.get(FileOpen), &QAction::triggered, this, [this] { openProject(); });
    connect(a.get(FileSave), &QAction::triggered, this, [this] { saveProject(); });
    connect(a.get(FileSaveAs), &QAction::triggered, this, [this] { saveProjectAs(); });
    connect(a.get(FileSettings), &QAction::triggered, this, [this] {
        ProjectSettingsDialog dialog(m_session, this);
        dialog.exec();
    });
    connect(a.get(FileExport), &QAction::triggered, this, [this] {
        ExportDialog dialog(m_session, this);
        dialog.exec();
    });
    connect(a.get(ViewResetLayout), &QAction::triggered, this, &MainWindow::resetLayout);
    connect(a.get(EditPreferences), &QAction::triggered, this, &MainWindow::showPreferences);
    connect(a.get(HelpLogFolder), &QAction::triggered, this, [] {
        QString folder = QFileInfo(logFilePath()).absolutePath();
        if (logFilePath().isEmpty()) {
            folder = defaultLogFolder();
        }
        QDir().mkpath(folder);
        QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
    });
    connect(a.get(HelpLicenses), &QAction::triggered, this, &MainWindow::showLicenses);
    connect(a.get(HelpAbout), &QAction::triggered, this, &MainWindow::showAboutDialog);
    connect(a.get(MediaImport), &QAction::triggered, this, [this] {
        if (auto* d = dock(panel_ids::Media)) {
            d->show();
            d->raise();
        }
        MediaPanel::openImportDialog(this, m_session);
    });
}

void MainWindow::createToolBar()
{
    using namespace action_ids;
    auto* bar = addToolBar(tr("メインツールバー"));
    bar->setObjectName(QStringLiteral("toolbar.main"));
    bar->setMovable(false);
    bar->setIconSize(QSize(18, 18));
    for (const QString& id : {FileNew, FileOpen, FileSave, QString(), EditUndo, EditRedo, QString(),
                              MediaImport, FileExport}) {
        if (id.isEmpty()) {
            bar->addSeparator();
        } else {
            bar->addAction(m_actions->get(id));
        }
    }
}

void MainWindow::createStatusBar()
{
    statusBar()->setSizeGripEnabled(false);
    statusBar()->showMessage(tr("準備完了"));
    connect(&m_session, &AppSession::statusMessage, statusBar(), &QStatusBar::showMessage);

    auto* project = new QLabel(this);
    project->setProperty("role", QStringLiteral("muted"));
    project->setToolTip(tr("プロジェクトの解像度とフレームレート"));
    auto updateProjectInfo = [this, project] {
        const auto& st = m_session.project().settings;
        const auto& fr = st.frameRate;
        const QString fps = fr.den() == 1 ? QString::number(fr.num())
                                          : QString::number(fr.rational().toDouble(), 'f', 2);
        project->setText(tr("%1×%2 · %3 fps").arg(st.width).arg(st.height).arg(fps));
    };
    updateProjectInfo();
    connect(&m_session, &AppSession::settingsChanged, project, updateProjectInfo);
    statusBar()->addPermanentWidget(project);

    const auto license = media::ffmpegLicense();
    const bool ok = license == media::FFmpegLicense::LGPL && media::ffmpegRuntimeIsCompatible();
    auto* ffmpeg = new QLabel(this);
    ffmpeg->setText(tr("FFmpeg %1%2").arg(QString::fromUtf8(media::toString(license)),
                                          ok ? QString() : QStringLiteral(" ⚠")));
    ffmpeg->setProperty("role", ok ? QStringLiteral("muted") : QStringLiteral("warning"));
    QString tip = QString::fromStdString(media::ffmpegLicenseText());
    if (license != media::FFmpegLicense::LGPL) {
        tip += tr("\nこのFFmpegビルドは配布に使用できません（LICENSES.md参照）");
    }
    if (!media::ffmpegRuntimeIsCompatible()) {
        tip += tr("\nFFmpeg DLLのバージョンがビルド時と一致しません");
    }
    ffmpeg->setToolTip(tip);
    statusBar()->addPermanentWidget(ffmpeg);
}

void MainWindow::resetLayout()
{
    applyDefaultLayout(*this, m_docks);
    statusBar()->showMessage(tr("レイアウトを初期状態に戻しました"), 3000);
}

void MainWindow::saveLayout()
{
    LayoutStore::save(*this, m_settings);
    m_settings.sync();
}

void MainWindow::showEvent(QShowEvent* event)
{
    QMainWindow::showEvent(event);
    if (m_needsDefaultSizes) {
        m_needsDefaultSizes = false;
        // Deferred: QMainWindow ignores resizeDocks until its first layout pass.
        QTimer::singleShot(0, this, [this] { applyDefaultDockSizes(*this, m_docks); });
    }
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    if (!maybeSave()) {
        event->ignore();
        return;
    }
    saveLayout();
    event->accept();
}

void MainWindow::showAboutDialog()
{
    QMessageBox::about(
        this, tr("Destinyについて"),
        tr("<b>Destiny</b> %1<br>オブジェクトベースのマルチトラック動画編集ソフト（開発中）<br><br>"
           "Qt %2 / FFmpeg（%3）を使用しています。<br>"
           "各ライブラリのライセンスは同梱の LICENSES.md を参照してください。")
            .arg(QStringLiteral(DESTINY_VERSION_STRING), QString::fromUtf8(qVersion()),
                 QString::fromUtf8(media::toString(media::ffmpegLicense()))));
}

} // namespace destiny::ui
