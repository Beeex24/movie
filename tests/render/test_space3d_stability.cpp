// Camera phase 8: mipmapping of far objects and stability of the 3D
// compositing with extreme and random values.

#include "destiny/render/Space3D.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>

using namespace destiny;
using namespace destiny::model;
using namespace destiny::render;

namespace {

RgbaImage checkerboard(int w, int h)
{
    RgbaImage img(w, h, 0, 0, 0, 255);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::uint8_t v = (x + y) % 2 ? 255 : 0;
            std::uint8_t* p = img.pixel(x, y);
            p[0] = p[1] = p[2] = v;
        }
    }
    return img;
}

/// Mean and standard deviation of the red channel inside a box.
std::pair<double, double> stats(const RgbaImage& img, int x0, int y0, int x1, int y1)
{
    double sum = 0, sq = 0;
    int n = 0;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            const double v = img.pixel(x, y)[0];
            sum += v;
            sq += v * v;
            ++n;
        }
    }
    const double mean = sum / n;
    return {mean, std::sqrt(std::max(0.0, sq / n - mean * mean))};
}

/// True when row y has any drawn (non-black) pixel.
bool img_has(const RgbaImage& img, int y)
{
    for (int x = 0; x < img.width; ++x) {
        if (img.pixel(x, y)[0] > 0) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("halving a picture averages in premultiplied form", "[camera][space3d][phase8]")
{
    RgbaImage img(3, 2, 0, 0, 0, 0);
    // One opaque red pixel next to transparent ones: the average stays pure red (not darkened).
    std::uint8_t* p = img.pixel(0, 0);
    p[0] = 255;
    p[3] = 255;
    const RgbaImage half = halveImage(img);
    CHECK(half.width == 2);
    CHECK(half.height == 1);
    CHECK(half.pixel(0, 0)[0] == 255);
    CHECK(half.pixel(0, 0)[3] == 64);
    CHECK(half.pixel(1, 0)[3] == 0);
    // A 1x1 picture stays 1x1.
    const RgbaImage one = halveImage(RgbaImage(1, 1, 10, 20, 30, 255));
    CHECK(one.width == 1);
    CHECK(one.pixel(0, 0)[1] == 20);
    // A fine checkerboard becomes even grey.
    const RgbaImage grey = halveImage(checkerboard(8, 8));
    CHECK(std::abs(int(grey.pixel(2, 2)[0]) - 128) <= 1);
}

TEST_CASE("mipmap level follows the size on screen", "[camera][space3d][phase8]")
{
    Transform t;
    CHECK(minificationLevel(defaultPlacement(t, 1.0, 1920, 1080), 400, 300) == 0); // 1:1
    t.z = 1024; // half size
    CHECK(minificationLevel(defaultPlacement(t, 1.0, 1920, 1080), 400, 300) == 1);
    t.z = 3 * 1024; // a quarter
    CHECK(minificationLevel(defaultPlacement(t, 1.0, 1920, 1080), 400, 300) == 2);
    t.z = 1e6; // tiny: capped
    CHECK(minificationLevel(defaultPlacement(t, 1.0, 1920, 1080), 400, 300) == kMaxMipLevels);
    // A plane reaching the camera (a floor): its far part may need any reduction.
    Transform floor;
    floor.rotationX = 90;
    floor.y = 100;
    CHECK(minificationLevel(defaultPlacement(floor, 1.0, 1920, 1080), 4000, 4000) == kMaxMipLevels);
    // Turned away: the far edge is reduced, so reduced copies are prepared
    // (each pixel then picks its own level).
    Transform turned;
    turned.rotationY = 70;
    turned.z = 300;
    CHECK(minificationLevel(defaultPlacement(turned, 1.0, 1920, 1080), 400, 300) >= 1);
}

TEST_CASE("oblique planes: the near part stays sharp, the far part does not shimmer", "[camera][space3d][phase8]")
{
    // A floor of 2-pixel squares going into the distance.
    RgbaImage board(1600, 4000, 0, 0, 0, 255);
    for (int y = 0; y < board.height; ++y) {
        for (int x = 0; x < board.width; ++x) {
            const std::uint8_t v = ((x / 2) + (y / 2)) % 2 ? 255 : 0;
            std::uint8_t* p = board.pixel(x, y);
            p[0] = p[1] = p[2] = v;
        }
    }
    auto draw = [&](double z) {
        Transform t;
        t.rotationX = 80;
        t.y = 300;
        t.z = z;
        RgbaImage canvas(480, 270, 0, 0, 0, 255);
        compositeProjected(canvas, board, defaultPlacement(t, 0.5, 480, 270), 0, 0, 1.0);
        return canvas;
    };
    const RgbaImage a = draw(1500.0);
    const RgbaImage b = draw(1503.0); // moved back a little
    // The floor tilts its top edge towards the camera (positive X rotation):
    // near at the top of the screen, far at the bottom of the drawn part.
    // Far rows: even grey that does not flicker.
    auto rowStats = [&](const RgbaImage& img, int y0, int y1) { return stats(img, 120, y0, 360, y1); };
    int farBottom = 0;
    for (int y = 0; y < 270; ++y) {
        farBottom = img_has(a, y) ? y : farBottom;
    }
    REQUIRE(farBottom > 40);
    const auto [farMean, farDev] = rowStats(a, farBottom - 14, farBottom - 4);
    CHECK(std::abs(farMean - 127.5) < 25);
    CHECK(farDev < 30);
    double change = 0;
    for (int y = farBottom - 14; y < farBottom - 4; ++y) {
        for (int x = 120; x < 360; ++x) {
            change += std::abs(int(a.pixel(x, y)[0]) - int(b.pixel(x, y)[0]));
        }
    }
    CHECK(change / (10.0 * 240.0) < 20);
    // Near rows (top of the screen): the squares are still black and white.
    const auto [nearMean, nearDev] = rowStats(a, 0, 10);
    CHECK(nearDev > 60); // a blurred (wrongly reduced) floor would be grey here
}

TEST_CASE("far fine detail does not shimmer", "[camera][space3d][phase8]")
{
    // A 1-pixel checkerboard about 3.4 times smaller than drawn: without mipmapping every screen pixel
    // would pick a random black or white texel and the picture would flicker as it moves.
    const RgbaImage board = checkerboard(512, 512);
    auto draw = [&](double x) {
        Transform t;
        t.z = 2.37 * 1024; // about 0.3x: screen pixels fall at uneven places between texels
        t.x = x;
        RgbaImage canvas(480, 270, 0, 0, 0, 255);
        compositeProjected(canvas, board, defaultPlacement(t, 1.0, 480, 270), 0, 0, 1.0);
        return canvas;
    };
    const RgbaImage a = draw(0.0);
    const RgbaImage b = draw(1.3); // moved by a third of a screen pixel
    const auto [meanA, devA] = stats(a, 210, 105, 270, 165);
    const auto [meanB, devB] = stats(b, 210, 105, 270, 165);
    // Frame to frame, pixel by pixel.
    double change = 0;
    for (int y = 105; y < 165; ++y) {
        for (int x = 210; x < 270; ++x) {
            change += std::abs(int(a.pixel(x, y)[0]) - int(b.pixel(x, y)[0]));
        }
    }
    change /= 60.0 * 60.0;
    INFO("mean " << meanA << " dev " << devA << " change " << change);
    CHECK(change < 12);
    CHECK(std::abs(meanA - 127.5) < 6);
    CHECK(devA < 12); // even grey, not black and white
    CHECK(std::abs(meanA - meanB) < 3);
    CHECK(devB < 12);
}

TEST_CASE("3D compositing survives extreme and random values", "[camera][space3d][phase8][stability]")
{
    std::mt19937 rng(20261124);
    auto uniform = [&](double lo, double hi) { return std::uniform_real_distribution<double>(lo, hi)(rng); };
    const RgbaImage pictures[] = {RgbaImage(1, 1, 255, 0, 0, 255), RgbaImage(3, 900, 0, 255, 0, 200),
                                  RgbaImage(640, 2, 0, 0, 255, 128), checkerboard(257, 129)};
    int drawn = 0;
    for (int round = 0; round < 300; ++round) {
        RgbaImage canvas(160, 90, 10, 20, 30, 255);
        std::vector<ScenePlane> planes;
        const int count = 1 + round % 7;
        for (int i = 0; i < count; ++i) {
            Transform t;
            // Mostly ordinary values, sometimes extreme ones (at the eye, huge, far).
            const bool extreme = round % 5 == 0;
            t.x = uniform(-1, 1) * (extreme ? 1e5 : 800);
            t.y = uniform(-1, 1) * (extreme ? 1e5 : 500);
            t.z = extreme ? (round % 2 ? uniform(-1030, -1018) : uniform(-1e6, 1e6)) : uniform(-900, 3000);
            t.rotationX = uniform(-720, 720);
            t.rotationY = uniform(-720, 720);
            t.rotation = uniform(-720, 720);
            t.scaleX = extreme ? uniform(0.001, 100) : uniform(0.1, 3);
            t.scaleY = extreme ? uniform(0.001, 100) : uniform(0.1, 3);
            t.anchorX = uniform(-300, 300);
            t.anchorZ = uniform(-300, 300);
            CameraSettings c;
            c.x = uniform(-2000, 2000);
            c.y = uniform(-2000, 2000);
            c.z = uniform(-3000, 1000);
            c.rotationX = uniform(-180, 180);
            c.rotationY = uniform(-180, 180);
            c.rotationZ = uniform(-180, 180);
            c.zoom = extreme ? uniform(0.01, 100) : uniform(0.5, 2);
            c.focalLength = extreme ? uniform(1, 100000) : uniform(300, 3000);
            c.useTarget = round % 3 == 0;
            if (round % 11 == 0) {
                c.targetX = c.x; // target at the camera: falls back to the rotation
                c.targetY = c.y;
                c.targetZ = c.z;
            }
            const double scale = round % 4 == 0 ? 0.25 : 1.0 / 12.0;
            Placement3D pl = defaultPlacement(t, scale, 160, 90);
            const CameraView view = cameraViewFor(c, scale, 160, 90);
            pl.view = view.view;
            pl.projection = view.projection;
            planes.push_back({&pictures[(round + i) % 4], pl, uniform(-50, 50), uniform(-50, 50), uniform(0.0, 1.0)});
        }
        compositeScene(canvas, planes);
        // Always a valid, opaque canvas (nothing written outside it: AddressSanitizer checks that).
        bool opaque = true;
        for (std::size_t k = 3; k < canvas.pixels.size(); k += 4) {
            opaque = opaque && canvas.pixels[k] == 255;
        }
        REQUIRE(opaque);
        drawn += canvas.pixels != RgbaImage(160, 90, 10, 20, 30, 255).pixels ? 1 : 0;
    }
    CHECK(drawn > 100); // the test does draw things, it is not all off screen

    // A depth buffer of the wrong size is ignored instead of read out of bounds.
    RgbaImage canvas(64, 64, 0, 0, 0, 255);
    DepthBuffer wrong(10, 10);
    compositeProjected(canvas, pictures[3], defaultPlacement(Transform{}, 0.25, 64, 64), 0, 0, 1.0, &wrong);
    CHECK(canvas.pixel(32, 32)[0] > 0);

    // Many objects in one 3D space.
    std::vector<ScenePlane> many;
    for (int i = 0; i < 200; ++i) {
        Transform t;
        t.x = (i % 20 - 10) * 60;
        t.y = (i / 20 - 5) * 60;
        t.z = (i * 37) % 2000;
        t.rotationY = i * 13;
        many.push_back({&pictures[3], defaultPlacement(t, 0.25, 480, 270), 0, 0, 1.0});
    }
    RgbaImage big(480, 270, 0, 0, 0, 255);
    CHECK(compositeScene(big, many).size() == 200);
}
