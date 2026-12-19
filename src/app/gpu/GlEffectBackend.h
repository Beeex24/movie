#pragma once

#ifndef Q_MOC_RUN
#include "destiny/render/EffectDefinition.h"
#include "destiny/render/GpuProgram.h"
#endif

#include <QString>
#include <QStringList>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

class QOffscreenSurface;

namespace destiny::ui {

/// Runs effect GPU plans (render/GpuProgram.h) with OpenGL 3.3.
///
/// One dedicated thread owns the OpenGL context: the preview and the export
/// hand their work to it and wait (the GPU is used by one at a time). Every
/// failure falls back to the CPU for that frame; after three failures in a
/// row the backend switches itself off and says so (reportEffectError).
/// When it starts, each GPU effect is checked against its CPU version on a
/// test picture; effects that differ by more than a few 8-bit steps stay on
/// the CPU.
class GlEffectBackend final : public render::GpuEffectBackend {
public:
    /// GUI thread only (the offscreen surface must be created there).
    /// nullptr and the reason when OpenGL 3.3 cannot be used.
    [[nodiscard]] static std::shared_ptr<GlEffectBackend> create(QString* error = nullptr);
    ~GlEffectBackend() override;

    [[nodiscard]] bool supports(std::string_view type) const override;
    bool process(render::EffectedImage& img, const model::Effect& effect, const render::EffectContext& ctx) override;

    /// e.g. "NVIDIA GeForce RTX 3060/PCIe/SSE2 (4.6.0 NVIDIA 551.23)".
    [[nodiscard]] QString rendererName() const { return m_renderer; }
    /// Effect types running on the GPU / left on the CPU by the self-test (with the reason).
    [[nodiscard]] std::vector<std::string> enabledEffects() const;
    [[nodiscard]] QStringList selfTestNotes() const { return m_notes; }
    [[nodiscard]] bool active() const noexcept { return !m_disabled.load(); }
    [[nodiscard]] std::uint64_t framesProcessed() const noexcept { return m_processed.load(); }

    /// Runs a plan on premultiplied float pixels (tests, self-test).
    [[nodiscard]] std::optional<std::vector<float>> run(const render::GpuPlan& plan, const std::vector<float>& input,
                                                        int width, int height);

private:
    struct Job;
    struct Gl;
    GlEffectBackend() = default;
    bool start(QString* error);
    void loop();
    void selfTest();

    QOffscreenSurface* m_surface = nullptr;
    std::thread m_thread;
    std::mutex m_mutex;
    std::condition_variable m_wake;
    std::deque<std::shared_ptr<Job>> m_jobs;
    bool m_stop = false;

    QString m_renderer;
    int m_maxTexture = 0;
    std::set<std::string, std::less<>> m_enabled;
    QStringList m_notes;
    std::atomic<bool> m_disabled{false};
    std::atomic<int> m_failuresInRow{0};
    std::atomic<std::uint64_t> m_processed{0};
};

} // namespace destiny::ui
