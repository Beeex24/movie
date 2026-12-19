#include "MediaFormatting.h"

#include "Paths.h"

#include <QCoreApplication>
#include <QLocale>
#include <QStringList>
#include <algorithm>

namespace destiny::ui {

namespace {

QString tr(const char* text)
{
    return QCoreApplication::translate("MediaFormatting", text);
}

QString channelsText(const AudioStreamInfo& a)
{
    if (a.channels == 1) {
        return tr("モノラル");
    }
    if (a.channels == 2) {
        return tr("ステレオ");
    }
    if (!a.channelLayout.empty()) {
        return fromUtf8(a.channelLayout);
    }
    return tr("%1ch").arg(a.channels);
}

QString sampleRateText(int hz)
{
    if (hz % 1000 == 0) {
        return QStringLiteral("%1 kHz").arg(hz / 1000);
    }
    return QStringLiteral("%1 kHz").arg(QLocale::c().toString(hz / 1000.0, 'f', 1));
}

QString bitRateText(std::int64_t bps)
{
    if (bps <= 0) {
        return {};
    }
    if (bps >= 1'000'000) {
        return QStringLiteral("%1 Mbps").arg(QLocale::c().toString(static_cast<double>(bps) / 1e6, 'f', 1));
    }
    return QStringLiteral("%1 kbps").arg(bps / 1000);
}

} // namespace

QString formatDuration(Time duration)
{
    const std::int64_t totalSec = std::max<std::int64_t>(0, duration.ticks() / Time::kTicksPerSecond);
    const std::int64_t h = totalSec / 3600;
    const std::int64_t m = (totalSec / 60) % 60;
    const std::int64_t s = totalSec % 60;
    if (h > 0) {
        return QStringLiteral("%1:%2:%3").arg(h).arg(m, 2, 10, QLatin1Char('0')).arg(s, 2, 10, QLatin1Char('0'));
    }
    return QStringLiteral("%1:%2").arg(m).arg(s, 2, 10, QLatin1Char('0'));
}

QString formatFileSize(std::uint64_t bytes)
{
    constexpr double kUnit = 1024.0;
    if (bytes < 1024) {
        return QStringLiteral("%1 B").arg(bytes);
    }
    const char* units[] = {"KB", "MB", "GB", "TB"};
    double v = static_cast<double>(bytes) / kUnit;
    int i = 0;
    while (v >= kUnit && i < 3) {
        v /= kUnit;
        ++i;
    }
    const int decimals = v < 10 ? 2 : (v < 100 ? 1 : 0);
    return QStringLiteral("%1 %2").arg(QLocale::c().toString(v, 'f', decimals), QLatin1String(units[i]));
}

QString formatFrameRate(const FrameRate& rate)
{
    if (rate.den() == 1) {
        return QStringLiteral("%1 fps").arg(rate.num());
    }
    QString s = QLocale::c().toString(rate.rational().toDouble(), 'f', 3);
    while (s.endsWith(QLatin1Char('0'))) {
        s.chop(1);
    }
    if (s.endsWith(QLatin1Char('.'))) {
        s.chop(1);
    }
    return s + QStringLiteral(" fps");
}

QString formatSummary(const MediaInfo& info)
{
    QStringList parts;
    if (info.video) {
        parts << QStringLiteral("%1×%2").arg(info.video->displayWidth()).arg(info.video->displayHeight());
        if (info.kind == MediaKind::Video && info.video->frameRate) {
            parts << formatFrameRate(*info.video->frameRate) + (info.video->variableFrameRate ? tr("（可変）") : QString());
        }
    }
    if (info.kind == MediaKind::Audio && info.audio) {
        parts << sampleRateText(info.audio->sampleRate) << channelsText(*info.audio);
    }
    if (info.kind == MediaKind::Image) {
        parts << tr("静止画");
    }
    return parts.join(QStringLiteral(" · "));
}

QString formatDetails(const model::MediaAsset& asset)
{
    QStringList lines;
    lines << fromUtf8(asset.displayName());
    lines << toQString(asset.path);

    switch (asset.status) {
    case model::AssetStatus::Analyzing: lines << tr("解析中…"); break;
    case model::AssetStatus::Missing: lines << tr("⚠ リンク切れ：ファイルが見つかりません（右クリック →「再リンク」）"); break;
    case model::AssetStatus::Error: lines << tr("⚠ 読み込めません：%1").arg(fromUtf8(asset.error)); break;
    case model::AssetStatus::Ready: break;
    }
    if (!asset.info) {
        return lines.join(QLatin1Char('\n'));
    }

    const MediaInfo& i = *asset.info;
    lines << QString();
    lines << tr("形式：%1").arg(fromUtf8(i.containerLongName.empty() ? i.containerName : i.containerLongName));
    QString sizeLine = tr("サイズ：%1").arg(formatFileSize(i.fileSize));
    if (i.duration) {
        sizeLine += tr("　長さ：%1").arg(formatDuration(*i.duration));
    }
    lines << sizeLine;
    if (i.video) {
        const auto& v = *i.video;
        QString line = tr("映像：%1  %2×%3").arg(fromUtf8(v.codec)).arg(v.width).arg(v.height);
        if (v.frameRate && i.kind == MediaKind::Video) {
            line += QStringLiteral("  ") + formatFrameRate(*v.frameRate);
            if (v.variableFrameRate) {
                line += tr("（可変フレームレート）");
            }
        }
        if (v.rotationDegrees != 0) {
            line += tr("  回転 %1°").arg(v.rotationDegrees);
        }
        if (!v.pixelFormat.empty()) {
            line += QStringLiteral("  ") + fromUtf8(v.pixelFormat);
        }
        const QString br = bitRateText(v.bitRate);
        if (!br.isEmpty()) {
            line += QStringLiteral("  ") + br;
        }
        lines << line;
    }
    if (i.audio) {
        const auto& a = *i.audio;
        QString line = tr("音声：%1  %2  %3").arg(fromUtf8(a.codec), sampleRateText(a.sampleRate), channelsText(a));
        const QString br = bitRateText(a.bitRate);
        if (!br.isEmpty()) {
            line += QStringLiteral("  ") + br;
        }
        lines << line;
    }
    if (i.audioStreamCount > 1) {
        lines << tr("音声トラック数：%1（最初のトラックを使用）").arg(i.audioStreamCount);
    }
    return lines.join(QLatin1Char('\n'));
}

} // namespace destiny::ui
