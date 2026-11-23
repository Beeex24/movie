// Preview throughput benchmark (not part of ctest).
//   destiny_bench_preview <video file> [frames=150]
// Renders consecutive frames like playback does (decode + scale + composite
// + a text layer) at full, 1/2 and 1/4 resolution and prints frames/second.
#include "preview/LayerRasterizer.h"

#include "destiny/media/VideoDecoder.h"
#include "destiny/render/Effects.h"
#include "destiny/render/FramePlan.h"
#include "destiny/render/Parallel.h"

#include <QGuiApplication>

#include <chrono>
#include <cstdio>
#include <cstdlib>

using namespace destiny;

int main(int argc, char* argv[])
{
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <video> [frames]\n", argv[0]);
        return 2;
    }
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv); // fonts for the text layer
    const int frames = argc > 2 ? std::atoi(argv[2]) : 150;

    for (int divisor : {1, 2, 4}) {
        std::string error;
        auto decoder = media::VideoDecoder::open(argv[1], &error);
        if (!decoder) {
            std::fprintf(stderr, "cannot open: %s\n", error.c_str());
            return 1;
        }
        const int w = 1920 / divisor;
        const int h = 1080 / divisor;
        const auto rect = render::fitRect(decoder->displayWidth(), decoder->displayHeight(), w, h);
        model::TextStyle style;
        style.fontSize = 76;
        const double s = static_cast<double>(w) / 1920.0;
        const RgbaImage text = ui::rasterizeText("ベンチマーク", style, s, s);
        RgbaImage canvas(w, h);

        const auto start = std::chrono::steady_clock::now();
        for (int f = 0; f < frames; ++f) {
            const auto t = *frameToTime(f, FrameRate::fps30());
            const auto img = decoder->frameAt(t, rect.width, rect.height);
            canvas = RgbaImage(w, h);
            if (img) {
                render::compositeLayer(canvas, *img, {rect.x, rect.y, rect.width, rect.height}, 1.0);
            }
            render::compositeTransformed(canvas, text, w / 2.0, h / 2.0, 0.0, 1.0);
        }
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        std::printf("1/%d (%dx%d): %.1f fps (%.1f ms/frame), seeks=%d\n", divisor, w, h, frames / secs,
                    secs * 1000.0 / frames, decoder->stats().seeks);
    }

    // Cost of each effect on a full-frame object (what one video layer adds).
    std::printf("\neffects on a full-frame layer (ms per frame):\n");
    for (int divisor : {1, 2}) {
        const int w = 1920 / divisor;
        const int h = 1080 / divisor;
        RgbaImage base(w, h);
        for (std::size_t i = 0; i < base.pixels.size(); ++i) {
            base.pixels[i] = static_cast<std::uint8_t>((i * 2654435761u) >> 24);
        }
        render::EffectContext ctx;
        ctx.scaleX = ctx.scaleY = 1.0 / divisor;
        auto make = [](const char* type, std::initializer_list<std::pair<const char*, double>> values) {
            model::Effect e = model::makeEffect(*model::findEffectInfo(type));
            for (const auto& [k, v] : values) {
                e.params[k] = v;
            }
            return e;
        };
        const std::pair<const char*, model::Effect> cases[] = {
            {"色調補正(明るさ+彩度+色相)", make(model::effect_type::kColor, {{"brightness", 10}, {"saturation", 150}, {"hue", 20}})},
            {"ぼかし 10px", make(model::effect_type::kBlur, {{"radius", 10}})},
            {"ぼかし 50px", make(model::effect_type::kBlur, {{"radius", 50}})},
            {"シャープ", make(model::effect_type::kSharpen, {})},
            {"回転 30°", make(model::effect_type::kRotate, {{"angle", 30}})},
            {"クロップ", make(model::effect_type::kCrop, {{"left", 200}, {"top", 100}})},
        };
        for (const auto& [name, effect] : cases) {
            double ms[2] = {0, 0};
            for (int mode = 0; mode < 2; ++mode) {
                render::setMaxRenderThreads(mode == 0 ? 1 : 0);
                const int reps = 10;
                const auto t0 = std::chrono::steady_clock::now();
                for (int i = 0; i < reps; ++i) {
                    render::EffectedImage img;
                    img.image = base;
                    render::applyVideoEffects(img, {effect}, ctx);
                }
                ms[mode] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / reps;
            }
            std::printf("  1/%d %-28s %7.1f ms (1 thread) %7.1f ms (%d threads)\n", divisor, name, ms[0], ms[1],
                        render::maxRenderThreads());
        }
    }
    return 0;
}
