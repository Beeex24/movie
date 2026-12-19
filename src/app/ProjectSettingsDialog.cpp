#include "ProjectSettingsDialog.h"

#include "AppSession.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QSpinBox>
#include <QVBoxLayout>
#include <algorithm>

namespace destiny::ui {

namespace {

struct RatePreset {
    const char* label;
    FrameRate (*make)();
};

const RatePreset kRates[] = {
    {"23.976 fps", &FrameRate::fps23_976}, {"24 fps", &FrameRate::fps24},       {"25 fps", &FrameRate::fps25},
    {"29.97 fps", &FrameRate::fps29_97},   {"30 fps", &FrameRate::fps30},       {"50 fps", &FrameRate::fps50},
    {"59.94 fps", &FrameRate::fps59_94},   {"60 fps", &FrameRate::fps60},
};

struct SizePreset {
    const char* label;
    int w;
    int h;
};

const SizePreset kSizes[] = {
    {"1920×1080（フルHD）", 1920, 1080}, {"1280×720（HD）", 1280, 720},     {"3840×2160（4K）", 3840, 2160},
    {"1080×1920（縦型）", 1080, 1920},    {"1080×1080（正方形）", 1080, 1080},
};

} // namespace

ProjectSettingsDialog::ProjectSettingsDialog(AppSession& session, QWidget* parent)
    : QDialog(parent), m_session(session)
{
    setWindowTitle(tr("プロジェクト設定"));
    const auto& st = session.project().settings;

    m_resolution = new QComboBox(this);
    for (const auto& s : kSizes) {
        m_resolution->addItem(QString::fromUtf8(s.label), QSize(s.w, s.h));
    }
    m_resolution->addItem(tr("カスタム"), QSize());
    m_width = new QSpinBox(this);
    m_height = new QSpinBox(this);
    for (auto* spin : {m_width, m_height}) {
        spin->setRange(16, 16384);
        spin->setSingleStep(2);
    }
    m_width->setValue(st.width);
    m_height->setValue(st.height);
    const int presetIndex = m_resolution->findData(QSize(st.width, st.height));
    m_resolution->setCurrentIndex(presetIndex >= 0 ? presetIndex : m_resolution->count() - 1);
    connect(m_resolution, &QComboBox::currentIndexChanged, this, [this] {
        const QSize s = m_resolution->currentData().toSize();
        if (s.isValid()) {
            m_width->setValue(s.width());
            m_height->setValue(s.height());
        }
    });
    auto syncPreset = [this] {
        const int i = m_resolution->findData(QSize(m_width->value(), m_height->value()));
        QSignalBlocker block(m_resolution);
        m_resolution->setCurrentIndex(i >= 0 ? i : m_resolution->count() - 1);
    };
    connect(m_width, &QSpinBox::valueChanged, this, syncPreset);
    connect(m_height, &QSpinBox::valueChanged, this, syncPreset);

    m_fps = new QComboBox(this);
    for (int i = 0; i < static_cast<int>(std::size(kRates)); ++i) {
        m_fps->addItem(QString::fromUtf8(kRates[i].label), i);
        if (kRates[i].make() == st.frameRate) {
            m_fps->setCurrentIndex(i);
        }
    }
    const bool canChangeRate = session.timeline().clipCount() == 0;
    m_fps->setEnabled(canChangeRate);

    m_sampleRate = new QComboBox(this);
    for (int hz : {44100, 48000}) {
        m_sampleRate->addItem(QStringLiteral("%1 Hz").arg(hz), hz);
    }
    m_sampleRate->setCurrentIndex(std::max(0, m_sampleRate->findData(st.sampleRate)));

    auto* sizeRow = new QHBoxLayout;
    sizeRow->addWidget(m_width);
    sizeRow->addWidget(new QLabel(QStringLiteral("×"), this));
    sizeRow->addWidget(m_height);

    auto* form = new QFormLayout;
    form->addRow(tr("解像度"), m_resolution);
    form->addRow(QString(), sizeRow);
    form->addRow(tr("フレームレート"), m_fps);
    form->addRow(tr("音声サンプルレート"), m_sampleRate);

    m_note = new QLabel(this);
    m_note->setProperty("role", QStringLiteral("muted"));
    m_note->setWordWrap(true);
    m_note->setText(canChangeRate
                        ? tr("フレームレートは、タイムラインにクリップを置く前に決めてください。")
                        : tr("タイムラインにクリップがあるため、フレームレートは変更できません"
                             "（クリップの位置はフレーム単位で保存されているため）。"));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(m_note);
    layout->addWidget(buttons);
}

void ProjectSettingsDialog::accept()
{
    model::RenderSettings st = m_session.project().settings;
    st.width = m_width->value();
    st.height = m_height->value();
    st.frameRate = kRates[m_fps->currentData().toInt()].make();
    st.sampleRate = m_sampleRate->currentData().toInt();
    const QString error = m_session.changeSettings(st);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, tr("設定を変更できません"), error);
        return;
    }
    QDialog::accept();
}

} // namespace destiny::ui
