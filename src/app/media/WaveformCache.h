#pragma once

// See AppSession.h for why engine headers are hidden from moc.
#ifndef Q_MOC_RUN
#include "destiny/core/Uuid.h"
#include "destiny/media/AudioDecoder.h"
#endif

#include <QHash>
#include <QObject>
#include <QString>

#include <memory>

namespace destiny::ui {

/// Waveform peaks per asset (UI thread only), computed during import.
class WaveformCache final : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    void set(const Uuid& id, std::shared_ptr<const media::Waveform> waveform);
    void remove(const Uuid& id);
    void clear();
    /// nullptr when not (yet) available.
    [[nodiscard]] const media::Waveform* get(const Uuid& id) const;

signals:
    void waveformChanged(const QString& assetId);

private:
    QHash<QString, std::shared_ptr<const media::Waveform>> m_waveforms;
};

} // namespace destiny::ui
