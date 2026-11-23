#include "WaveformCache.h"

#include "Paths.h"

namespace destiny::ui {

void WaveformCache::set(const Uuid& id, std::shared_ptr<const media::Waveform> waveform)
{
    const QString key = fromUtf8(id.toString());
    m_waveforms.insert(key, std::move(waveform));
    emit waveformChanged(key);
}

void WaveformCache::remove(const Uuid& id)
{
    const QString key = fromUtf8(id.toString());
    if (m_waveforms.remove(key) > 0) {
        emit waveformChanged(key);
    }
}

void WaveformCache::clear()
{
    const auto keys = m_waveforms.keys();
    m_waveforms.clear();
    for (const auto& k : keys) {
        emit waveformChanged(k);
    }
}

const media::Waveform* WaveformCache::get(const Uuid& id) const
{
    const auto it = m_waveforms.constFind(fromUtf8(id.toString()));
    return it == m_waveforms.cend() ? nullptr : it->get();
}

} // namespace destiny::ui
