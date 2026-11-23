#pragma once

#include <QString>

namespace destiny::ui {

/// Writes Qt messages (qDebug/qWarning/...) and FFmpeg warnings/errors to
/// "<folder>/destiny.log" with a time stamp, in addition to stderr. When the
/// file grows beyond maxBytes it is renamed to destiny.1.log (destiny.1 ->
/// destiny.2, ... up to `keep` old files). For bug reports on Windows, where
/// there is no console.
void installLogFile(const QString& folder, qint64 maxBytes = 1024 * 1024, int keep = 4);

/// The current log file ("" before installLogFile()).
[[nodiscard]] QString logFilePath();

/// Default folder: <app data>/logs.
[[nodiscard]] QString defaultLogFolder();

} // namespace destiny::ui
