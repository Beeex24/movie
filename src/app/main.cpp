#include "AppSession.h"
#include "support/Log.h"
#include "MainWindow.h"
#include "panels/PanelRegistry.h"
#include "theme/Theme.h"

#include "destiny/media/FFmpegInfo.h"
#include "destiny/model/ProjectSerializer.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDockWidget>
#include <QIcon>
#include <QLibraryInfo>
#include <QTranslator>
#include <QMessageBox>
#include <QSettings>
#include <QTimer>

#include <cstdio>

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Destiny"));
    QApplication::setApplicationVersion(QStringLiteral(DESTINY_VERSION_STRING));
    QApplication::setOrganizationName(QStringLiteral("Destiny"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Destiny video editor"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption smokeTest(
        QStringLiteral("smoke-test"),
        QStringLiteral("Create and show the main window, then exit with code 0 (used by CI)."));
    const QCommandLineOption resetLayout(QStringLiteral("reset-layout"),
                                         QStringLiteral("Ignore the saved window layout."));
    parser.addPositionalArgument(QStringLiteral("files"),
                                 QStringLiteral("Media files or folders to import on startup."),
                                 QStringLiteral("[files...]"));
    parser.addOption(smokeTest);
    parser.addOption(resetLayout);
    parser.process(app);

    destiny::ui::applyDarkTheme(app);
    // Qt's own texts (OK / キャンセル, file dialogs, key names) in Japanese, like the rest of the UI.
    // windeployqt ships qtbase_ja.qm in "translations" next to the program.
    QTranslator qtTranslator;
    if (qtTranslator.load(QStringLiteral("qtbase_ja"), QLibraryInfo::path(QLibraryInfo::TranslationsPath)) ||
        qtTranslator.load(QStringLiteral("qtbase_ja"), QCoreApplication::applicationDirPath() + QStringLiteral("/translations"))) {
        QApplication::installTranslator(&qtTranslator);
    }
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/destiny-256.png")));

    if (!parser.isSet(smokeTest)) {
        destiny::ui::installLogFile(destiny::ui::defaultLogFolder());
        qInfo("Destiny %s started (Qt %s, FFmpeg %s)", DESTINY_VERSION_STRING, qVersion(),
              destiny::media::toString(destiny::media::ffmpegLicense()));
    }

#ifdef DESTINY_DISTRIBUTION_BUILD
    // A product build must never run with a GPL/nonfree FFmpeg: that would
    // make distributing the app a license violation (LICENSES.md §4).
    if (destiny::media::ffmpegLicense() != destiny::media::FFmpegLicense::LGPL) {
        QMessageBox::critical(nullptr, QStringLiteral("Destiny"),
                              QStringLiteral("FFmpeg のライセンスが LGPL ではありません（%1）。\n"
                                             "インストール先の FFmpeg の DLL が置き換えられている可能性があります。"
                                             "Destiny を再インストールしてください。")
                                  .arg(QString::fromLatin1(destiny::media::toString(destiny::media::ffmpegLicense()))));
        return 2;
    }
#endif

    // The smoke test must not read or overwrite the user's real settings.
    QSettings userSettings;
    QSettings smokeSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("Destiny"),
                            QStringLiteral("smoke-test"));
    QSettings& settings = parser.isSet(smokeTest) ? smokeSettings : userSettings;
    if (parser.isSet(resetLayout) || parser.isSet(smokeTest)) {
        settings.remove(QStringLiteral("layout"));
    }

    destiny::ui::PanelRegistry panels;
    destiny::ui::registerBuiltinPanels(panels);

    destiny::ui::AppSession session;
    destiny::ui::MainWindow window(panels, settings, session);
    // First run (no saved window geometry): use the whole screen.
    if (settings.contains(QStringLiteral("layout/geometry")) || parser.isSet(smokeTest)) {
        window.show();
    } else {
        window.showMaximized();
    }

    // A project file argument opens it; anything else is imported as media.
    QStringList media;
    for (const QString& arg : parser.positionalArguments()) {
        if (destiny::model::isProjectFileName(arg.toStdString())) {
            window.openProject(arg);
        } else {
            media << arg;
        }
    }
    if (!media.isEmpty()) {
        session.importPaths(media);
    }

    if (!parser.isSet(smokeTest)) {
        // After the window is on screen: offer to restore a crashed session.
        QTimer::singleShot(0, &window, [&window] { window.offerRecovery(); });
    }

    if (parser.isSet(smokeTest)) {
        QTimer::singleShot(0, &app, [&window, &panels] {
            int visibleDocks = 0;
            for (auto* d : window.docks()) {
                visibleDocks += d->isHidden() ? 0 : 1; // tabbed docks count too
            }
            const bool docksOk = visibleDocks == static_cast<int>(panels.panels().size());
            const bool ffmpegOk = destiny::media::ffmpegRuntimeIsCompatible();
            std::printf("smoke-test: window=%s docks=%d/%zu ffmpeg=%s license=%s\n",
                        window.isVisible() ? "visible" : "hidden", visibleDocks, panels.panels().size(),
                        ffmpegOk ? "ok" : "MISMATCH",
                        destiny::media::toString(destiny::media::ffmpegLicense()));
            std::fflush(stdout);
            QApplication::exit(window.isVisible() && docksOk && ffmpegOk ? 0 : 1);
        });
    }

    return QApplication::exec();
}
