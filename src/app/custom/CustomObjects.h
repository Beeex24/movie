#pragma once

// カスタムオブジェクト: generators that draw custom objects (focus lines,
// snow, a counter, Lua scripts ...). Each generator is an EffectInfo with
// target Generator in the model's registry (its values, keyframes and
// settings UI work like effect parameters) plus a drawing function here.
// See docs/CUSTOM_OBJECTS.md.

#include "destiny/core/Image.h"
#include "destiny/model/Effect.h"
#include "destiny/render/FramePlan.h"

#include <QImage>
#include <QPainter>

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace destiny::ui {

/// Everything a generator draws from.
struct GeneratorInput {
    const model::Effect& values;          ///< the generator's values at this frame
    const render::GeneratorFrame& frame;  ///< time, length, project size, trail, camera
    double scaleX = 1.0;                  ///< image pixels per project pixel (object scale x canvas scale)
    double scaleY = 1.0;
    std::uint64_t seed = 0;               ///< stable per object
    bool draft = false;                   ///< preview while playing: cheaper where it matters

    [[nodiscard]] double number(const char* key, double fallback = 0.0) const { return values.value(key, fallback); }
    [[nodiscard]] double seconds() const { return static_cast<double>(frame.localFrame) / frame.fps; }
};

/// Draws the custom object. The image's centre is the object's position.
using GeneratorFunction = std::function<RgbaImage(const GeneratorInput&)>;

/// Registers a generator: its descriptor (target Generator) in the model's
/// effect registry and its drawing function. Returns an error or empty.
std::string registerGenerator(model::EffectInfo info, GeneratorFunction draw);
/// Adds the drawing of a generator whose descriptor is already registered
/// (by the engine, e.g. シェイプ). Returns an error or empty.
std::string registerGeneratorDrawing(const std::string& type, GeneratorFunction draw);
/// The drawing function of a registered generator, or nullptr.
[[nodiscard]] const GeneratorFunction* findGenerator(std::string_view type);
/// All registered generators' descriptors, in registration order (menus).
[[nodiscard]] std::vector<const model::EffectInfo*> generatorCatalog();

/// The built-in custom objects (AviUtl's list). Safe to call more than once.
void registerBuiltinCustomObjects();

/// Draws a Generated layer (FrameRenderer): an error card when the
/// generator is unknown (e.g. a missing script) or fails.
[[nodiscard]] RgbaImage generateLayer(const render::Layer& layer);

/// A card with an error message (scripts that fail), `width` x `height`.
[[nodiscard]] RgbaImage errorCard(const std::string& title, const std::string& message, int width, int height);

/// Painting helper: an image of half-size `halfW` x `halfH` project pixels at
/// scale (sx, sy), with the painter's origin at the image centre and its
/// units project pixels.
class GeneratorCanvas {
public:
    GeneratorCanvas(double halfW, double halfH, double sx, double sy);
    QPainter& painter() { return m_painter; }
    [[nodiscard]] int width() const { return m_image.width(); }
    [[nodiscard]] int height() const { return m_image.height(); }
    /// Ends painting; straight-alpha RGBA.
    RgbaImage finish();

private:
    QImage m_image;
    QPainter m_painter;
};

/// Deterministic random value in [0, 1) for (seed, a, b).
[[nodiscard]] double hash01(std::uint64_t seed, std::int64_t a, std::int64_t b = 0) noexcept;
/// Smooth value noise in [0, 1] (2D / 3D).
[[nodiscard]] double valueNoise(double x, double y, double z, std::uint64_t seed) noexcept;
/// Qt colour from a model colour 0xRRGGBBAA, times `alpha`.
[[nodiscard]] QColor modelColor(double rgba, double alpha = 1.0);

} // namespace destiny::ui
