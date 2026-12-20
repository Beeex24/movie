#pragma once

#include "destiny/core/Image.h"
#include "destiny/model/Project.h"
#include "destiny/render/Effects.h"
#include "destiny/render/Space3D.h"

#include <cstdint>
#include <array>
#include <optional>
#include <string>
#include <vector>

namespace destiny::render {

/// Integer rectangle in canvas pixels.
struct Rect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    friend bool operator==(const Rect&, const Rect&) = default;
};

enum class LayerKind {
    Picture,     ///< a frame of a video / an image (decoded by the renderer)
    Text,        ///< rasterized by the renderer
    Placeholder, ///< media missing or not analysed yet
    Generated,   ///< カスタムオブジェクト: drawn by its generator (the renderer looks it up by type)
};

/// What a custom object's generator knows besides its values.
struct GeneratorFrame {
    std::int64_t localFrame = 0;   ///< frames since the object's first frame
    std::int64_t duration = 1;     ///< the object's length in frames
    double fps = 30.0;
    int projectWidth = 1920;       ///< project pixels
    int projectHeight = 1080;
    double canvasScale = 1.0;      ///< canvas pixels per project pixel
    int canvasWidth = 1920;        ///< canvas pixels
    int canvasHeight = 1080;
    /// ライン(移動軌跡): the object's earlier positions relative to now
    /// (project pixels, x y z, oldest first, now last). Only for generators
    /// that ask for it (EffectInfo::generatorTrail).
    std::vector<std::array<double, 3>> trail;
    /// ランダム小物配置(カメラ制御): the generator draws through this camera
    /// onto a picture the size of the canvas (EffectInfo::generatorCamera on
    /// an extended object filmed by a camera). The layer is then drawn flat
    /// at the canvas centre.
    std::optional<Placement3D> camera;

    friend bool operator==(const GeneratorFrame&, const GeneratorFrame&) = default;
};

/// One visual object to draw at a given frame.
///
/// Geometry is in canvas pixels: the image is scaled to rect.width x
/// rect.height, then rotated by `rotation` degrees (clockwise) around
/// (centerX, centerY). `rect` is the unrotated box around that centre.
/// Text layers get their size from rasterization: only the centre, rotation,
/// style and scales are set, rect is empty.
struct Layer {
    model::ClipId clip;
    LayerKind kind = LayerKind::Picture;
    std::optional<model::AssetId> asset;
    Time sourceTime;      ///< position inside the source to show
    Rect rect;
    double centerX = 0.0;
    double centerY = 0.0;
    double rotation = 0.0;
    double opacity = 1.0; ///< 0..1, transform opacity x fades
    /// Extended drawing (拡張描画): the image is drawn as a plane in
    /// perspective (compositeProjected) instead of rotated in 2D. `rotation`
    /// is then 0 (the 3D rotation is in the placement) and centerX/Y is the
    /// object's position as standard drawing would put it at Z = 0.
    std::optional<Placement3D> space;
    std::string text;     ///< Text layers; file name for placeholders
    model::TextStyle textStyle;
    double textScaleX = 1.0; ///< object scale x canvas scale (text is drawn as vectors at this scale)
    double textScaleY = 1.0;
    bool analyzing = false; ///< Placeholder: media still being analysed (vs. missing)
    /// Enabled visual effects of the clip, in order, applied to the layer
    /// image (at rect size / rasterized text size) before it is composited.
    std::vector<model::Effect> effects;
    EffectContext effectContext;
    /// シーンチェンジ into this layer (Clip::transitionIn) while it runs: the
    /// renderer draws `transitionFrom` (0 or 1 layer: the previous clip of the
    /// track, continued past its end) and this layer into two pictures and
    /// mixes them with the transition at `transitionProgress` (0..1).
    std::optional<model::Effect> transition;
    std::vector<Layer> transitionFrom;
    double transitionProgress = 0.0;
    /// 合成モード: Normal is drawn straight onto the canvas; other modes are
    /// drawn onto a transparent picture first and combined (compositeBlended).
    model::BlendMode blendMode = model::BlendMode::Normal;
    /// Text 自動スクロール: 0 at the object's first frame, 1 at its last; the
    /// renderer moves the text from below the frame to above it.
    std::optional<double> scrollProgress;
    /// Generated layers: the generator with its values at this frame (no
    /// keyframes left), and what it needs to know. Drawn at textScaleX/Y
    /// (object scale x canvas scale) like text.
    std::optional<model::Effect> generator;
    GeneratorFrame generatorFrame;
    /// トラックマット: this layer shows only where `matteSource` (0 or 1
    /// layer: the object on the video track above; none = nothing shows) is
    /// opaque / bright (inverted: the opposite). The renderer draws both onto
    /// transparent pictures and multiplies.
    model::TrackMatte matte = model::TrackMatte::None;
    std::vector<Layer> matteSource;

    friend bool operator==(const Layer&, const Layer&) = default;
};

/// A Null object at this frame (never drawn; the preview shows a marker).
struct NullMarker {
    model::ClipId clip;
    double centerX = 0; ///< canvas pixels
    double centerY = 0;
    double rotation = 0;
    double scaleX = 1; ///< canvas pixels per project pixel (object scale x canvas scale)
    double scaleY = 1;

    friend bool operator==(const NullMarker&, const NullMarker&) = default;
};

/// Everything needed to draw one output frame, back to front. Built on the
/// UI thread from the document (cheap, pure) and handed to a renderer
/// thread, which never touches the document itself.
struct FramePlan {
    std::int64_t frame = 0;
    int width = 0;  ///< canvas size in pixels (may be reduced for preview)
    int height = 0;
    double canvasScale = 1.0; ///< canvas pixels per project pixel
    std::vector<Layer> layers;
    /// The camera control object filming this frame, if any (its view is in
    /// the placement of the extended layers below it).
    std::optional<model::ClipId> camera;
    std::vector<NullMarker> nulls; ///< Null objects showing at this frame

    friend bool operator==(const FramePlan&, const FramePlan&) = default;
};

/// Evaluates the main scene at `frame`.
///   - camera control objects are not drawn. The camera in charge and the
///     objects it films follow model::cameraAt / cameraTargetOf (target
///     layers, exclusion; docs/CAMERA.md). Everything else uses the default
///     camera
///   - video tracks only; hidden tracks and disabled clips are skipped
///   - tracks further down the list are drawn on top (AviUtl layer order)
///   - source time = clip.sourceIn + (frame - clip.start) frames
///   - size: the picture fitted into the project frame (keeping its display
///     aspect ratio) x transform scale; position: canvas centre + transform x/y
///   - the canvas may be smaller than the project (preview resolution):
///     all geometry is scaled by canvasWidth / project width
[[nodiscard]] FramePlan buildFramePlan(const model::Project& project, std::int64_t frame, int canvasWidth,
                                       int canvasHeight);

/// Size of a picture object at scale 1 in project pixels (its media fitted
/// into the project frame), or nullopt for text / unknown media.
[[nodiscard]] std::optional<Rect> pictureBaseSize(const model::Project& project, const model::Clip& clip);

/// Largest rectangle with the aspect ratio of src that fits in the box, centred.
[[nodiscard]] Rect fitRect(int srcWidth, int srcHeight, int boxWidth, int boxHeight);

/// Draws `layer` (already scaled to rect size) onto `canvas` at `rect` with
/// straight-alpha "source over" blending. Parts outside the canvas are clipped.
void compositeLayer(RgbaImage& canvas, const RgbaImage& layer, const Rect& rect, double opacity);

/// Draws `layer` centred at (centerX, centerY), rotated clockwise by
/// `rotationDegrees`, with bilinear sampling (premultiplied, so edges do not
/// darken). Falls back to compositeLayer when there is no rotation.
void compositeTransformed(RgbaImage& canvas, const RgbaImage& layer, double centerX, double centerY,
                          double rotationDegrees, double opacity);

/// Runs the layer's effects on its image. The returned offset is already
/// rotated by the layer's rotation: draw the result centred at
/// (centerX + offsetX, centerY + offsetY).
[[nodiscard]] EffectedImage applyLayerEffects(const Layer& layer, RgbaImage image);
/// The same with the offset in the image's own (unrotated) axes, which does
/// not depend on where the object is placed (cacheable; extended layers use
/// it as is in their plane). rotateOffset turns it into canvas axes.
[[nodiscard]] EffectedImage applyLayerEffectsUnrotated(const Layer& layer, RgbaImage image);
void rotateOffset(double rotationDegrees, double* offsetX, double* offsetY);

/// Marks every layer (and transition source) for draft-quality effects
/// (EffectContext::draft). For the preview only, never for export.
void setDraft(FramePlan& plan, bool draft);

/// Draws a PREMULTIPLIED picture of the canvas size over the canvas ("over").
void compositePremultiplied(RgbaImage& canvas, const RgbaImage& picture);
/// Combines `picture` (premultiplied, the size of the canvas) with the
/// canvas by `mode` (合成モード; Normal = compositePremultiplied). Per pixel
/// (W3C compositing): result = s·b·B(Cb, Cs) + s·(1−b)·Cs + (1−s)·b·Cb,
/// alpha = s + b − s·b, with s / b the picture's / canvas' alpha.
void compositeBlended(RgbaImage& canvas, const RgbaImage& picture, model::BlendMode mode);
/// トラックマット: multiplies `picture` (premultiplied, canvas size) by the
/// matte's alpha / luminance (premultiplied `matte`, same size; the
/// luminance of transparent parts is 0), or by one minus that when inverted.
void applyTrackMatte(RgbaImage& picture, const RgbaImage& matte, model::TrackMatte mode);
/// B(Cb, Cs) of a mode on straight colours 0..1 (rgb in place in `base`).
void blendColor(model::BlendMode mode, double base[3], const double source[3]);
/// Vertical offset (canvas pixels, in the picture's own axes) of an
/// auto-scrolled text picture `pictureHeight` tall on a canvas
/// `canvasHeight` tall at `progress` 0..1: from just below to just above.
[[nodiscard]] double autoScrollOffset(double progress, int canvasHeight, int pictureHeight);

/// Unrotated box of a layer image of the given size centred at (cx, cy).
[[nodiscard]] Rect centeredRect(double centerX, double centerY, int width, int height);

} // namespace destiny::render
