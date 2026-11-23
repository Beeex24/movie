#include "Log.h"

#include "destiny/media/FFmpegInfo.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>

#include <cstdio>
#include <mutex>

namespace destiny::ui {

namespace {

std::mutex g_mutex;
QString g_path;
qint64 g_maxBytes = 1024 * 1024;
int g_keep = 4;
QtMessageHandler g_previous = nullptr;

void rotateLocked()
{
    if (QFileInfo(g_path).size() < g_maxBytes) {
        return;
    }
    const QString base = g_path.left(g_path.size() - 4); // without ".log"
    QFile::remove(base + QStringLiteral(".%1.log").arg(g_keep));
    for (int i = g_keep - 1; i >= 1; --i) {
        QFile::rename(base + QStringLiteral(".%1.log").arg(i), base + QStringLiteral(".%1.log").arg(i + 1));
    }
    QFile::rename(g_path, base + QStringLiteral(".1.log"));
}

void writeLine(const char* level, const QString& text)
{
    const std::lock_guard lock(g_mutex);
    if (g_path.isEmpty()) {
        return;
    }
    rotateLocked();
    QFile f(g_path);
    if (!f.open(QIODevice::Append | QIODevice::Text)) {
        return;
    }
    const QString line = QStringLiteral("%1 [%2] %3\n")
                             .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")),
                                  QString::fromLatin1(level), text);
    f.write(line.toUtf8());
}

void qtHandler(QtMsgType type, const QMessageLogContext& ctx, const QString& msg)
{
    const char* level = "debug";
    switch (type) {
    case QtDebugMsg: level = "debug"; break;
    case QtInfoMsg: level = "info"; break;
    case QtWarningMsg: level = "warning"; break;
    case QtCriticalMsg: level = "critical"; break;
    case QtFatalMsg: level = "fatal"; break;
    }
    writeLine(level, msg);
    if (g_previous) {
        g_previous(type, ctx, msg); // keep the console output
    }
}

void ffmpegHandler(int level, const char* message)
{
    writeLine(level == 0 ? "ffmpeg-error" : "ffmpeg-warning", QString::fromUtf8(message));
}

} // namespace

void installLogFile(const QString& folder, qint64 maxBytes, int keep)
{
    QDir().mkpath(folder);
    {
        const std::lock_guard lock(g_mutex);
        g_path = QDir(folder).filePath(QStringLiteral("destiny.log"));
        g_maxBytes = maxBytes;
        g_keep = keep;
    }
    g_previous = qInstallMessageHandler(qtHandler);
    media::setFFmpegLogHandler(&ffmpegHandler);
}

QString logFilePath()
{
    const std::lock_guard lock(g_mutex);
    return g_path;
}

QString defaultLogFolder()
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)).filePath(QStringLiteral("logs"));
}

} // namespace destiny::ui
