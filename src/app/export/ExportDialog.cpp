#include "ExportDialog.h"

#include "AppSession.h"
#include "media/Paths.h"

#include "destiny/core/Timecode.h"
#include "destiny/media/FFmpegInfo.h"
#include "destiny/media/MediaWriter.h"

#include <QApplication>
#include <QCheckBox>
#include <QSize>
#include <QStandardItemModel>
#include <QVariantList>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <tuple>

namespace destiny::ui {

namespace {

int even(double v)
{
    return std::max(2, static_cast<int>(std::lround(v / 2.0)) * 2);
}

QString duration(double seconds)
{
    const int s = static_cast<int>(std::ceil(seconds));
    return QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
}

} // namespace

int ExportDialog::suggestedVideoKbps(int width, int height, double fps)
{
    const double pixels = static_cast<double>(width) * height / (1920.0 * 1080.0);
    const double kbps = 12000.0 * pixels * std::max(0.5, fps / 30.0);
    return std::clamp(static_cast<int>(std::lround(kbps / 500.0)) * 500, 1000, 100000);
}

ExportDialog::ExportDialog(AppSession& session, QWidget* parent) : QDialog(parent), m_session(session)
{
    setWindowTitle(tr("動画を書き出し"));
    setMinimumWidth(520);
    auto* outer = new QVBoxLayout(this);
    m_pages = new QStackedWidget(this);
    outer->addWidget(m_pages);
    buildSettingsPage();
    buildProgressPage();
    connect(&m_exporter, &Exporter::progress, this, &ExportDialog::onProgress);
    connect(&m_exporter, &Exporter::finished, this, &ExportDialog::onFinished);
    updateSummary();
}

void ExportDialog::buildSettingsPage()
{
    auto* page = new QWidget(m_pages);
    auto* v = new QVBoxLayout(page);
    auto* form = new QFormLayout;
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);

    // File
    const auto& st = m_session.project().settings;
    QString dir = QFileInfo(m_session.projectPath()).absolutePath();
    if (m_session.projectPath().isEmpty()) {
        dir = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    }
    m_path = new QLineEdit(QDir(dir).filePath(m_session.projectName() + QStringLiteral(".mp4")), page);
    m_path->setObjectName(QStringLiteral("export.path"));
    auto* browse = new QPushButton(tr("参照..."), page);
    connect(browse, &QPushButton::clicked, this, [this] {
        const QString file = QFileDialog::getSaveFileName(this, tr("書き出し先"), m_path->text(), tr("MP4 動画 (*.mp4)"));
        if (!file.isEmpty()) {
            m_path->setText(file.endsWith(QStringLiteral(".mp4"), Qt::CaseInsensitive) ? file : file + QStringLiteral(".mp4"));
        }
    });
    auto* pathRow = new QHBoxLayout;
    pathRow->addWidget(m_path, 1);
    pathRow->addWidget(browse);
    form->addRow(tr("保存先"), pathRow);

    // Format (fixed in this version)
    auto* format = new QLabel(tr("MP4（H.264 / AAC）"), page);
    form->addRow(tr("形式"), format);

    // Preset
    m_preset = new QComboBox(page);
    m_preset->setObjectName(QStringLiteral("export.preset"));
    m_preset->addItem(tr("カスタム"), -1);
    const double projectAspect = static_cast<double>(st.width) / st.height;
    const auto all = presets();
    for (std::size_t i = 0; i < all.size(); ++i) {
        m_preset->addItem(all[i].name, static_cast<int>(i));
        const bool sameAspect = std::abs(static_cast<double>(all[i].width) / all[i].height - projectAspect) < 0.01;
        if (!sameAspect) { // a different shape would need letterboxing (not supported yet)
            auto* model = qobject_cast<QStandardItemModel*>(m_preset->model());
            if (QStandardItem* item = model ? model->item(m_preset->count() - 1) : nullptr) {
                item->setEnabled(false);
                item->setToolTip(tr("プロジェクトと縦横比が違うため使えません"));
            }
        }
    }
    form->addRow(tr("プリセット"), m_preset);

    // Size: the project size scaled, plus standard sizes of the same shape.
    m_size = new QComboBox(page);
    m_size->setObjectName(QStringLiteral("export.size"));
    for (int percent : {100, 75, 50, 25}) {
        const int w = even(st.width * percent / 100.0);
        const int h = even(st.height * percent / 100.0);
        m_size->addItem(percent == 100 ? tr("%1 × %2（プロジェクトと同じ）").arg(w).arg(h) : tr("%1 × %2（%3%）").arg(w).arg(h).arg(percent),
                        QSize(w, h));
    }
    for (const auto& p : all) {
        const QSize size(p.width, p.height);
        const bool sameAspect = std::abs(static_cast<double>(p.width) / p.height - projectAspect) < 0.01;
        if (sameAspect && m_size->findData(size) < 0) {
            m_size->addItem(tr("%1 × %2").arg(p.width).arg(p.height), size);
        }
    }
    form->addRow(tr("解像度"), m_size);

    // Frame rate
    m_fps = new QComboBox(page);
    m_fps->setObjectName(QStringLiteral("export.fps"));
    m_fps->addItem(tr("%1 fps（プロジェクトと同じ）").arg(st.frameRate.rational().toDouble(), 0, 'f', 3),
                   QVariantList{QVariant::fromValue<qlonglong>(st.frameRate.num()), QVariant::fromValue<qlonglong>(st.frameRate.den())});
    for (const auto& [num, den, label] : {std::tuple{24, 1, "24"}, {25, 1, "25"}, {30000, 1001, "29.97"}, {30, 1, "30"},
                                          {50, 1, "50"}, {60000, 1001, "59.94"}, {60, 1, "60"}}) {
        if (num == st.frameRate.num() && den == st.frameRate.den()) {
            continue;
        }
        m_fps->addItem(tr("%1 fps").arg(QString::fromLatin1(label)), QVariantList{QVariant::fromValue<qlonglong>(num), QVariant::fromValue<qlonglong>(den)});
    }
    form->addRow(tr("フレームレート"), m_fps);
    m_fpsNote = new QLabel(page);
    m_fpsNote->setProperty("role", QStringLiteral("muted"));
    m_fpsNote->setWordWrap(true);
    form->addRow(QString(), m_fpsNote);

    // Quality
    m_quality = new QComboBox(page);
    m_quality->setObjectName(QStringLiteral("export.quality"));
    m_quality->addItem(tr("高画質"), 1.6);
    m_quality->addItem(tr("標準"), 1.0);
    m_quality->addItem(tr("軽量（ファイルを小さく）"), 0.5);
    m_quality->addItem(tr("ビットレートを指定"), 0.0);
    m_quality->setCurrentIndex(1);
    m_videoKbps = new QSpinBox(page);
    m_videoKbps->setObjectName(QStringLiteral("export.videoKbps"));
    m_videoKbps->setRange(500, 200000);
    m_videoKbps->setSingleStep(500);
    m_videoKbps->setSuffix(QStringLiteral(" kbps"));
    auto* qualityRow = new QHBoxLayout;
    qualityRow->addWidget(m_quality, 1);
    qualityRow->addWidget(m_videoKbps);
    form->addRow(tr("画質"), qualityRow);

    // Audio
    m_audio = new QCheckBox(tr("音声を含める"), page);
    m_audio->setObjectName(QStringLiteral("export.audio"));
    m_audio->setChecked(true);
    m_audioKbps = new QComboBox(page);
    for (int k : {128, 192, 256, 320}) {
        m_audioKbps->addItem(QStringLiteral("AAC %1 kbps").arg(k), k);
    }
    m_audioKbps->setCurrentIndex(1);
    auto* audioRow = new QHBoxLayout;
    audioRow->addWidget(m_audio);
    audioRow->addWidget(m_audioKbps, 1);
    form->addRow(tr("音声"), audioRow);

    // Encoder
    m_encoder = new QComboBox(page);
    m_encoder->setObjectName(QStringLiteral("export.encoder"));
    m_encoder->addItem(tr("自動（GPU → Windows 標準 の順に試す）"), QString());
    for (const auto& e : media::availableH264Encoders()) {
        m_encoder->addItem(fromUtf8(e.label), QString::fromStdString(e.name));
    }
    form->addRow(tr("エンコーダ"), m_encoder);
    v->addLayout(form);
    m_nvencBox = buildNvencBox(page);
    v->addWidget(m_nvencBox);

    m_summary = new QLabel(page);
    m_summary->setProperty("role", QStringLiteral("muted"));
    m_summary->setWordWrap(true);
    v->addWidget(m_summary);
    m_licenseNote = new QLabel(page);
    m_licenseNote->setProperty("role", QStringLiteral("warning"));
    m_licenseNote->setWordWrap(true);
    if (media::availableH264Encoders().empty()) {
        m_licenseNote->setText(tr("この環境の FFmpeg には使える H.264 エンコーダがありません。"));
    } else if (media::ffmpegLicense() == media::FFmpegLicense::GPL) {
        m_licenseNote->setText(tr("開発用（GPL 版）の FFmpeg で動いています。配布版では x264 は使われません。"));
    }
    m_licenseNote->setVisible(!m_licenseNote->text().isEmpty());
    v->addWidget(m_licenseNote);
    v->addStretch(1);

    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    auto* cancel = new QPushButton(tr("キャンセル"), page);
    m_start = new QPushButton(tr("書き出し"), page);
    m_start->setObjectName(QStringLiteral("export.start"));
    m_start->setDefault(true);
    buttons->addWidget(cancel);
    buttons->addWidget(m_start);
    v->addLayout(buttons);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_start, &QPushButton::clicked, this, &ExportDialog::startExport);

    auto refresh = [this] { updateSummary(); };
    auto toCustom = [this] {
        // Changing size or rate by hand leaves the preset.
        if (m_preset->currentIndex() > 0 && !m_applyingPreset) {
            const QSignalBlocker block(m_preset);
            m_preset->setCurrentIndex(0);
        }
    };
    connect(m_preset, &QComboBox::currentIndexChanged, this, [this](int i) { applyPreset(m_preset->itemData(i).toInt()); });
    connect(m_size, &QComboBox::currentIndexChanged, this, toCustom);
    connect(m_fps, &QComboBox::currentIndexChanged, this, toCustom);
    connect(m_fps, &QComboBox::currentIndexChanged, this, refresh);
    connect(m_size, &QComboBox::currentIndexChanged, this, refresh);
    connect(m_quality, &QComboBox::currentIndexChanged, this, refresh);
    connect(m_videoKbps, &QSpinBox::valueChanged, this, refresh);
    connect(m_audio, &QCheckBox::toggled, this, refresh);
    connect(m_audioKbps, &QComboBox::currentIndexChanged, this, refresh);
    m_pages->addWidget(page);
}

QWidget* ExportDialog::buildNvencBox(QWidget* parent)
{
    auto* box = new QGroupBox(tr("NVENC の設定（NVIDIA の GPU で書き出すとき）"), parent);
    box->setObjectName(QStringLiteral("export.nvenc"));
    auto* form = new QFormLayout(box);
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);

    m_nvPreset = new QComboBox(box);
    m_nvPreset->setObjectName(QStringLiteral("export.nvPreset"));
    for (int p = 1; p <= 7; ++p) {
        const QString hint = p == 1 ? tr("（最速）") : p == 5 ? tr("（おすすめ）") : p == 7 ? tr("（最高画質・遅い）") : QString();
        m_nvPreset->addItem(QStringLiteral("P%1%2").arg(p).arg(hint), p);
    }
    m_nvPreset->setCurrentIndex(4);
    form->addRow(tr("プリセット"), m_nvPreset);

    m_nvRate = new QComboBox(box);
    m_nvRate->setObjectName(QStringLiteral("export.nvRate"));
    m_nvRate->addItem(tr("ビットレート指定（ファイルサイズが読める）"), 0);
    m_nvRate->addItem(tr("固定品質 CQ（画質が一定）"), 1);
    m_nvQuality = new QSpinBox(box);
    m_nvQuality->setObjectName(QStringLiteral("export.nvQuality"));
    m_nvQuality->setRange(1, 51);
    m_nvQuality->setValue(23);
    m_nvQuality->setToolTip(tr("小さいほど高画質・大きいファイル。目安：18（高画質）〜 28（軽量）"));
    auto* rateRow = new QHBoxLayout;
    rateRow->addWidget(m_nvRate, 1);
    rateRow->addWidget(new QLabel(tr("CQ"), box));
    rateRow->addWidget(m_nvQuality);
    form->addRow(tr("レート制御"), rateRow);

    m_nvBFrames = new QSpinBox(box);
    m_nvBFrames->setObjectName(QStringLiteral("export.nvBFrames"));
    m_nvBFrames->setRange(0, 4);
    m_nvBFrames->setValue(2);
    m_nvBFrames->setToolTip(tr("圧縮効率が上がります。古い GPU（GTX 10 シリーズ以前）では 0 にすると安定する場合があります"));
    form->addRow(tr("B フレーム"), m_nvBFrames);

    m_nvMultipass = new QComboBox(box);
    m_nvMultipass->setObjectName(QStringLiteral("export.nvMultipass"));
    m_nvMultipass->addItem(tr("なし（速い）"), 0);
    m_nvMultipass->addItem(tr("1/4 解像度で下見（おすすめ）"), 1);
    m_nvMultipass->addItem(tr("フル解像度で下見（高画質・遅い）"), 2);
    m_nvMultipass->setCurrentIndex(1);
    form->addRow(tr("2パス"), m_nvMultipass);

    m_nvAq = new QCheckBox(tr("適応量子化（平坦な部分の画質を保つ）"), box);
    m_nvAq->setChecked(true);
    form->addRow(QString(), m_nvAq);

    auto update = [this] {
        const QString enc = m_encoder->currentData().toString();
        m_nvencBox->setEnabled(enc.isEmpty() || enc == QStringLiteral("h264_nvenc"));
        m_nvQuality->setEnabled(m_nvRate->currentData().toInt() == 1);
        updateSummary();
    };
    connect(m_nvRate, &QComboBox::currentIndexChanged, this, update);
    connect(m_encoder, &QComboBox::currentIndexChanged, this, update);
    m_nvQuality->setEnabled(false);
    // Shown only when this FFmpeg build has NVENC at all.
    bool hasNvenc = false;
    for (const auto& e : media::availableH264Encoders()) {
        hasNvenc = hasNvenc || e.name == "h264_nvenc";
    }
    box->setVisible(hasNvenc);
    return box;
}

media::NvencSettings ExportDialog::nvencSettings() const
{
    media::NvencSettings s;
    s.preset = m_nvPreset->currentData().toInt();
    s.rateControl = m_nvRate->currentData().toInt() == 1 ? media::NvencSettings::RateControl::ConstantQuality
                                                         : media::NvencSettings::RateControl::Bitrate;
    s.quality = m_nvQuality->value();
    s.bFrames = m_nvBFrames->value();
    const int mp = m_nvMultipass->currentData().toInt();
    s.multipass = mp == 0   ? media::NvencSettings::Multipass::Off
                  : mp == 1 ? media::NvencSettings::Multipass::QuarterResolution
                            : media::NvencSettings::Multipass::FullResolution;
    s.spatialAq = m_nvAq->isChecked();
    return s;
}

void ExportDialog::buildProgressPage()
{
    auto* page = new QWidget(m_pages);
    auto* v = new QVBoxLayout(page);
    m_progressLabel = new QLabel(tr("準備しています..."), page);
    m_progress = new QProgressBar(page);
    m_progress->setObjectName(QStringLiteral("export.progress"));
    m_resultLabel = new QLabel(page);
    m_resultLabel->setWordWrap(true);
    m_resultLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_resultLabel->hide();
    v->addWidget(m_progressLabel);
    v->addWidget(m_progress);
    v->addWidget(m_resultLabel);
    v->addStretch(1);
    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    m_openFolder = new QPushButton(tr("フォルダを開く"), page);
    m_openFolder->hide();
    m_cancel = new QPushButton(tr("中止"), page);
    m_cancel->setObjectName(QStringLiteral("export.cancel"));
    m_close = new QPushButton(tr("閉じる"), page);
    m_close->hide();
    buttons->addWidget(m_openFolder);
    buttons->addWidget(m_cancel);
    buttons->addWidget(m_close);
    v->addLayout(buttons);
    connect(m_cancel, &QPushButton::clicked, this, [this] {
        m_cancel->setEnabled(false);
        m_progressLabel->setText(tr("中止しています..."));
        m_exporter.cancel();
    });
    connect(m_close, &QPushButton::clicked, this, &QDialog::accept);
    connect(m_openFolder, &QPushButton::clicked, this, [this] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(m_path->text()).absolutePath()));
    });
    m_pages->addWidget(page);
}

std::pair<int, int> ExportDialog::outputSize() const
{
    const QSize s = m_size->currentData().toSize();
    return {s.width(), s.height()};
}

FrameRate ExportDialog::outputRate() const
{
    const QVariantList v = m_fps->currentData().toList();
    if (v.size() == 2) {
        if (auto r = FrameRate::create(v[0].toLongLong(), v[1].toLongLong())) {
            return *r;
        }
    }
    return m_session.project().settings.frameRate;
}

std::vector<ExportDialog::Preset> ExportDialog::presets()
{
    return {{tr("1920 × 1080 / 60 fps"), 1920, 1080, FrameRate::fps60()},
            {tr("1920 × 1080 / 30 fps"), 1920, 1080, FrameRate::fps30()},
            {tr("1280 × 720 / 30 fps"), 1280, 720, FrameRate::fps30()}};
}

void ExportDialog::applyPreset(int index)
{
    const auto all = presets();
    if (index < 0 || index >= static_cast<int>(all.size())) {
        return;
    }
    const Preset& p = all[static_cast<std::size_t>(index)];
    m_applyingPreset = true;
    if (const int s = m_size->findData(QSize(p.width, p.height)); s >= 0) {
        m_size->setCurrentIndex(s);
    }
    for (int i = 0; i < m_fps->count(); ++i) {
        const QVariantList v = m_fps->itemData(i).toList();
        if (v.size() == 2 && v[0].toLongLong() == p.rate.num() && v[1].toLongLong() == p.rate.den()) {
            m_fps->setCurrentIndex(i);
            break;
        }
    }
    m_applyingPreset = false;
    updateSummary();
}

bool ExportDialog::selectPreset(int index)
{
    const int item = m_preset->findData(index);
    auto* model = qobject_cast<QStandardItemModel*>(m_preset->model());
    if (item < 0 || (model && model->item(item) && !model->item(item)->isEnabled())) {
        return false;
    }
    m_preset->setCurrentIndex(item);
    return true;
}

void ExportDialog::updateSummary()
{
    const auto& st = m_session.project().settings;
    const auto [w, h] = outputSize();
    const double fps = outputRate().rational().toDouble();
    const double factor = m_quality->currentData().toDouble();
    const double projectFps = st.frameRate.rational().toDouble();
    m_fpsNote->setText(fps > projectFps + 1e-9 ? tr("プロジェクト（%1 fps）より高いため、同じ画像のフレームが繰り返されます（動きは滑らかになりません）")
                                                       .arg(projectFps, 0, 'f', 3)
                       : fps < projectFps - 1e-9 ? tr("プロジェクト（%1 fps）より低いため、一部のフレームを間引きます").arg(projectFps, 0, 'f', 3)
                                                 : QString());
    m_fpsNote->setVisible(!m_fpsNote->text().isEmpty());
    m_videoKbps->setEnabled(factor == 0.0);
    if (factor > 0.0) {
        const QSignalBlocker block(m_videoKbps);
        m_videoKbps->setValue(static_cast<int>(std::lround(suggestedVideoKbps(w, h, fps) * factor / 500.0)) * 500);
    }
    m_audioKbps->setEnabled(m_audio->isChecked());
    const std::int64_t frames = exportLength(m_session.project());
    const double seconds = static_cast<double>(frames) / projectFps;
    const double kbps = m_videoKbps->value() + (m_audio->isChecked() ? m_audioKbps->currentData().toInt() : 0);
    const double megabytes = kbps * seconds / 8.0 / 1000.0;
    m_summary->setText(frames > 0 ? tr("長さ %1（%2 フレーム）・ファイルサイズの目安 約 %3 MB")
                                        .arg(duration(seconds))
                                        .arg(frames)
                                        .arg(std::max(0.1, megabytes), 0, 'f', 1)
                                  : tr("タイムラインにクリップがありません"));
    m_start->setEnabled(frames > 0);
}

ExportOptions ExportDialog::options() const
{
    ExportOptions o;
    o.path = m_path->text().trimmed();
    std::tie(o.width, o.height) = outputSize();
    o.videoBitrateKbps = m_videoKbps->value();
    o.audio = m_audio->isChecked();
    o.audioBitrateKbps = m_audioKbps->currentData().toInt();
    o.encoder = m_encoder->currentData().toString().toStdString();
    o.startFrame = 0;
    o.endFrame = exportLength(m_session.project());
    o.frameRate = outputRate();
    o.nvenc = nvencSettings();
    return o;
}

void ExportDialog::startExport()
{
    ExportOptions o = options();
    if (!o.path.endsWith(QStringLiteral(".mp4"), Qt::CaseInsensitive)) {
        o.path += QStringLiteral(".mp4");
        m_path->setText(o.path);
    }
    if (QFileInfo::exists(o.path) && isVisible()) {
        const auto answer = QMessageBox::question(this, tr("上書きの確認"),
                                                  tr("%1 はすでにあります。上書きしますか？").arg(QFileInfo(o.path).fileName()));
        if (answer != QMessageBox::Yes) {
            return;
        }
    }
    m_result.clear();
    m_ok = false;
    const QString error = m_exporter.start(m_session.project(), o);
    if (!error.isEmpty()) {
        m_result = error;
        if (isVisible()) {
            QMessageBox::warning(this, tr("書き出せません"), error);
        }
        return;
    }
    m_progress->setRange(0, static_cast<int>(outputFrameCount(o.endFrame - o.startFrame, m_session.project().settings.frameRate,
                                                               o.frameRate.value_or(m_session.project().settings.frameRate))));
    m_progress->setValue(0);
    m_progressLabel->setText(tr("書き出しています..."));
    m_resultLabel->hide();
    m_cancel->show();
    m_cancel->setEnabled(true);
    m_close->hide();
    m_openFolder->hide();
    m_pages->setCurrentIndex(1);
}

void ExportDialog::onProgress(qint64 done, qint64 total, double fps)
{
    m_progress->setValue(static_cast<int>(done));
    const double remaining = fps > 0 ? static_cast<double>(total - done) / fps : 0.0;
    m_progressLabel->setText(tr("%1 / %2 フレーム · %3 fps · 残り約 %4")
                                 .arg(done)
                                 .arg(total)
                                 .arg(fps, 0, 'f', 1)
                                 .arg(duration(remaining)));
}

void ExportDialog::onFinished(bool ok, bool cancelled, const QString& message, const QString& encoder)
{
    m_ok = ok;
    m_cancel->hide();
    m_close->show();
    m_resultLabel->show();
    if (ok) {
        m_progress->setValue(m_progress->maximum());
        m_progressLabel->setText(tr("書き出しが完了しました"));
        m_result = tr("%1 に保存しました（エンコーダ：%2）").arg(QDir::toNativeSeparators(m_path->text()), encoder);
        if (!message.isEmpty()) {
            m_result += QStringLiteral("\n") + message;
        }
        m_openFolder->show();
        QApplication::alert(window()); // taskbar flash when the user switched to another app
        emit m_session.statusMessage(tr("書き出しが完了しました：%1").arg(QFileInfo(m_path->text()).fileName()), 8000);
    } else if (cancelled) {
        m_progressLabel->setText(tr("中止しました"));
        m_result = tr("書き出しを中止しました。途中までのファイルは残していません。");
    } else {
        m_progressLabel->setText(tr("書き出しに失敗しました"));
        m_result = message;
        QApplication::alert(window());
    }
    m_resultLabel->setText(m_result);
}

void ExportDialog::reject()
{
    if (m_exporter.isRunning()) {
        m_exporter.cancel(); // finished() then shows the result; closing waits for it
        return;
    }
    QDialog::reject();
}

} // namespace destiny::ui
