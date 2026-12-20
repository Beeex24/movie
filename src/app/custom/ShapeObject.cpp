#include "custom/ShapeObject.h"

#include "destiny/render/EffectDefinition.h"
#include "destiny/render/ShapeGeometry.h"

#include <QPainterPath>
#include <QPen>

#include <algorithm>
#include <cmath>
#include <mutex>

namespace destiny::ui {

namespace {

QPainterPath toPath(const render::ShapePath& p)
{
    QPainterPath path;
    if (p.points.empty()) {
        return path;
    }
    path.moveTo(p.points[0][0], p.points[0][1]);
    for (std::size_t i = 1; i < p.points.size(); ++i) {
        path.lineTo(p.points[i][0], p.points[i][1]);
    }
    if (p.closed) {
        path.closeSubpath();
    }
    return path;
}

QTransform toQt(const std::array<double, 6>& m)
{
    return QTransform(m[0], m[1], m[2], m[3], m[4], m[5]);
}

} // namespace

RgbaImage drawShapeObject(const GeneratorInput& in)
{
    const model::Effect& v = in.values;
    const render::ShapePath outline = render::shapeOutline(v);
    const std::vector<render::ShapePath> pieces =
        render::trimShape(outline, in.number("trimStart", 0), in.number("trimEnd", 100), in.number("trimOffset", 0));
    const bool fill = in.number("fill", 1) >= 0.5;
    const bool stroke = in.number("stroke", 0) >= 0.5 && in.number("strokeWidth", 12) > 0;
    const int copies = std::clamp(static_cast<int>(in.number("copies", 1)), 1, 500);
    QPainterPath shape;
    for (const auto& piece : pieces) {
        shape.addPath(toPath(piece));
    }
    // Bounds of every copy (plus the stroke and its corners) decide the picture size.
    const double half = stroke ? in.number("strokeWidth", 12) / 2.0 * (in.number("join", 1) == 0 ? 4.0 : 1.5) : 0.0;
    const QRectF own = shape.boundingRect().adjusted(-half - 2, -half - 2, half + 2, half + 2);
    double hw = 1, hh = 1;
    for (int i = 0; i < copies; ++i) {
        const QRectF r = toQt(render::repeaterMatrix(v, i)).mapRect(own);
        hw = std::max({hw, std::abs(r.left()), std::abs(r.right())});
        hh = std::max({hh, std::abs(r.top()), std::abs(r.bottom())});
    }
    // Keep pictures bounded (very long repeats).
    hw = std::min(hw, 16384.0 / std::max(1e-6, 2 * in.scaleX));
    hh = std::min(hh, 16384.0 / std::max(1e-6, 2 * in.scaleY));
    GeneratorCanvas canvas(hw, hh, in.scaleX, in.scaleY);
    QPainter& p = canvas.painter();
    QPen pen(modelColor(in.number("strokeColor", 0xFFFFFFFF)), in.number("strokeWidth", 12));
    const int join = static_cast<int>(in.number("join", 1));
    pen.setJoinStyle(join == 0 ? Qt::MiterJoin : join == 2 ? Qt::BevelJoin : Qt::RoundJoin);
    const int cap = static_cast<int>(in.number("cap", 1));
    pen.setCapStyle(cap == 0 ? Qt::FlatCap : cap == 2 ? Qt::SquareCap : Qt::RoundCap);
    const double dash = in.number("dash", 0);
    if (dash > 0 && pen.widthF() > 0) {
        // Qt measures dashes in pen widths.
        pen.setDashPattern({dash / pen.widthF(), std::max(0.01, in.number("gap", 20)) / pen.widthF()});
    }
    const QColor fillColor = modelColor(in.number("fillColor", 0x3A8EE6FF));
    // Copies further along are drawn below the earlier ones (the original on top).
    for (int i = copies - 1; i >= 0; --i) {
        p.save();
        p.setTransform(toQt(render::repeaterMatrix(v, i)), true);
        p.setOpacity(render::repeaterOpacity(v, i, copies));
        if (fill) {
            QPainterPath closedShape;
            for (const auto& piece : pieces) {
                QPainterPath sub = toPath(piece);
                sub.closeSubpath(); // trimmed fills close straight across
                closedShape.addPath(sub);
            }
            closedShape.setFillRule(Qt::WindingFill);
            p.fillPath(closedShape, fillColor);
        }
        if (stroke) {
            p.strokePath(shape, pen);
        }
        p.restore();
    }
    return canvas.finish();
}

void registerShapeObject()
{
    static std::once_flag once;
    std::call_once(once, [] {
        render::registerBuiltinEffects(); // the descriptor lives in the engine
        registerGeneratorDrawing(model::effect_type::kShape, &drawShapeObject);
    });
}

} // namespace destiny::ui
