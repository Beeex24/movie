// Catch2 main for Qt Widgets tests: a QApplication must exist before any
// widget is created. Uses the offscreen platform unless one is forced.
#include "theme/Theme.h"

#include <QApplication>
#include <QDir>

#include <catch2/catch_session.hpp>

int main(int argc, char* argv[])
{
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
    // Real-time silent audio device: tests never need (or make) sound.
    if (qEnvironmentVariableIsEmpty("DESTINY_AUDIO_BACKEND")) {
        qputenv("DESTINY_AUDIO_BACKEND", "null");
    }
    // Autosaves of the tests go to a private temporary folder.
    if (qEnvironmentVariableIsEmpty("DESTINY_AUTOSAVE_DIR")) {
        qputenv("DESTINY_AUTOSAVE_DIR",
                QDir(QDir::tempPath()).filePath(QStringLiteral("destiny-test-autosave-%1").arg(QCoreApplication::applicationPid())).toUtf8());
    }
    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("DestinyTests"));
    QApplication::setApplicationName(QStringLiteral("destiny_ui_tests"));
    destiny::ui::applyDarkTheme(app);
    return Catch::Session().run(argc, argv);
}
