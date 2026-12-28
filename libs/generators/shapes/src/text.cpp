// Text on a flat face in the built-in stroke font: embossed (joined to the
// body), engraved (cut into it) or a separate body (e.g. for a second colour).
//
// Each stroke is drawn as a band with round ends; the bands of a glyph are
// merged into one flat region, so a glyph whose strokes touch becomes one
// solid. The text runs along the face x axis turned by `rotation`.
//
// params: face (optional for mode "body"), position, rotation, text (UTF-8,
//         "\n" starts a new line), height (capital height), depth, mode
//         ("emboss" | "engrave" | "body"), align ("left" | "center" |
//         "right"), valign ("bottom" | "middle" | "top"), weight (stroke
//         width as a fraction of the height), spacing (extra space between
//         letters, in mm)
// SPDX-License-Identifier: MIT
#include "shapes_internal.h"

#include "describe.h"
#include "font.h"
#include "modeler/generators/shapes.h"
#include "support.h"

#include <gp_Ax1.hxx>

#include <algorithm>
#include <cmath>

namespace modeler::generators {

std::u32string decodeUtf8(const std::string& text) {
    std::u32string out;
    for (std::size_t i = 0; i < text.size();) {
        const auto b = static_cast<unsigned char>(text[i]);
        int len = b < 0x80 ? 1 : (b >> 5) == 0x6 ? 2 : (b >> 4) == 0xE ? 3 : (b >> 3) == 0x1E ? 4 : 0;
        if (len == 0 || i + static_cast<std::size_t>(len) > text.size()) {
            out.push_back(0xFFFD);
            ++i;
            continue;
        }
        char32_t c = len == 1 ? b : len == 2 ? (b & 0x1F) : len == 3 ? (b & 0x0F) : (b & 0x07);
        bool ok = true;
        for (int k = 1; k < len; ++k) {
            const auto cb = static_cast<unsigned char>(text[i + static_cast<std::size_t>(k)]);
            if ((cb >> 6) != 0x2) ok = false;
            c = (c << 6) | (cb & 0x3F);
        }
        out.push_back(ok ? c : 0xFFFD);
        i += ok ? static_cast<std::size_t>(len) : 1;
    }
    return out;
}

bool fontHasGlyph(char32_t codePoint) {
    bool small = false;
    return codePoint == U' ' || font::glyph(codePoint, small) != nullptr;
}

namespace {

using namespace support;
using features::FeatureContext;
using features::FeatureError;

// A band of width `w` with round ends from a to b (a dot when a == b).
TopoDS_Shape strokeFace(const gp_Pnt2d& a, const gp_Pnt2d& b, double w) {
    const double len = a.Distance(b);
    if (len < 1e-6) return circleFace(a.X(), a.Y(), 0.6 * w);
    TopoDS_Shape band = faceOf(roundedRectWire(len + w, w, w / 2 - 1e-5));
    gp_Trsf rot, move;
    rot.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)), std::atan2(b.Y() - a.Y(), b.X() - a.X()));
    move.SetTranslation(gp_Vec((a.X() + b.X()) / 2, (a.Y() + b.Y()) / 2, 0));
    return moved(band, move * rot);
}

struct Layout {
    std::vector<TopoDS_Shape> glyphFaces;  // one flat region per glyph
    std::size_t unknown = 0;
};

Layout layoutText(const std::u32string& text, double height, double weight, double spacing, const std::string& align,
                  const std::string& valign) {
    const double sw = weight * height;                 // stroke width
    const double unit = (height - sw) / font::kCapHeight;  // grid unit
    const double lineHeight = 1.5 * height;

    // Split into lines.
    std::vector<std::u32string> lines(1);
    for (char32_t c : text) {
        if (c == U'\n') lines.emplace_back();
        else if (c != U'\r') lines.back().push_back(c);
    }

    Layout out;
    const double blockHeight = height + (static_cast<double>(lines.size()) - 1) * lineHeight;
    const double top = valign == "top" ? 0.0 : valign == "middle" ? blockHeight / 2 : blockHeight;
    for (std::size_t li = 0; li < lines.size(); ++li) {
        // Glyphs of the line with their x offsets.
        struct Placed {
            const font::Glyph* g;
            double scale, x;
        };
        std::vector<Placed> placed;
        double x = 0;
        bool firstGlyph = true;
        for (char32_t c : lines[li]) {
            if (c == U' ' || c == U'\t') {
                x += font::kSpaceWidth * unit * (c == U'\t' ? 4 : 1) + spacing;
                continue;
            }
            bool small = false;
            const font::Glyph* g = font::glyph(c, small);
            if (!g) {
                ++out.unknown;
                g = font::glyph(U'?', small);
            }
            const double scale = small ? font::kSmallCapScale : 1.0;
            if (!firstGlyph) x += sw + spacing + 0.8 * unit;  // gap between glyph outlines
            placed.push_back({g, scale, x - g->minX * unit * scale});
            x += (g->maxX - g->minX) * unit * scale;
            firstGlyph = false;
        }
        const double width = x + sw;  // outline width of the line
        const double shiftX = align == "center" ? -width / 2 : align == "right" ? -width : 0.0;
        // Baseline of the line: outlines start sw/2 below the stroke centre lines.
        const double baseline = top - height - static_cast<double>(li) * lineHeight + sw / 2;
        for (const auto& p : placed) {
            std::vector<TopoDS_Shape> bands;
            for (const auto& stroke : p.g->strokes) {
                auto at = [&](const gp_Pnt2d& q) {
                    return gp_Pnt2d(shiftX + sw / 2 + p.x + q.X() * unit * p.scale, baseline + q.Y() * unit * p.scale);
                };
                if (stroke.size() == 1) bands.push_back(strokeFace(at(stroke[0]), at(stroke[0]), sw));
                for (std::size_t k = 0; k + 1 < stroke.size(); ++k)
                    bands.push_back(strokeFace(at(stroke[k]), at(stroke[k + 1]), sw));
            }
            if (!bands.empty()) out.glyphFaces.push_back(unified(fuse(bands, "Text glyph")));
        }
    }
    return out;
}

class TextFeature final : public features::FeatureType {
public:
    std::string type() const override { return "text"; }
    std::string displayName() const override { return "Text"; }
    void execute(FeatureContext& ctx) const override {
        const std::string mode = choiceIn(ctx, "mode", "emboss", {"emboss", "engrave", "body"}, "Mode");
        const Placement place = placeOnFace(ctx, mode != "body");
        const std::u32string text = decodeUtf8(ctx.string("text", "Text"));
        const double height = lengthIn(ctx, "height", 8, 0.5, 2000, "Text height");
        const double depth = lengthIn(ctx, "depth", 1, 0.05, 1000, "Depth");
        const std::string align = choiceIn(ctx, "align", "center", {"left", "center", "right"}, "Alignment");
        const std::string valign = choiceIn(ctx, "valign", "middle", {"bottom", "middle", "top"}, "Vertical alignment");
        const double weight = ctx.has("weight") ? ctx.number("weight") : 0.15;
        if (weight < 0.05 || weight > 0.3) throw FeatureError("Stroke weight must be between 0.05 and 0.3 of the height");
        const double spacing = lengthIn(ctx, "spacing", 0, -height / 2, 10 * height, "Letter spacing");

        bool any = false;
        for (char32_t c : text) any |= c != U' ' && c != U'\n' && c != U'\t' && c != U'\r';
        if (!any) throw FeatureError("Type some text");
        if (text.size() > 2000) throw FeatureError("The text is too long (at most 2000 characters)");

        const Layout layout = layoutText(text, height, weight, spacing, align, valign);
        if (layout.unknown > 0)
            ctx.warn(std::to_string(layout.unknown) + " character(s) are not in the font and are shown as '?'");
        if (weight * height < 0.8) ctx.warn("The strokes are thinner than two nozzle widths; make the text larger or bolder");

        const TopoDS_Shape region = compound(layout.glyphFaces);
        TopoDS_Shape solid;
        if (mode == "engrave") {
            gp_Trsf lift;
            lift.SetTranslation(gp_Vec(0, 0, 0.01));
            solid = prismZ(moved(region, lift), -(depth + 0.01));
        } else {
            solid = prismZ(region, depth);
        }
        auto role = [mode](const TopoDS_Face& f) {
            const gp_Vec n = localNormal(f);
            if (n.Magnitude() > 0.5 && std::abs(n.Z()) > 0.99) {
                if (mode == "engrave") return std::string("text.floor");
                return std::string(n.Z() > 0 ? "text.top" : "text.bottom");
            }
            return std::string("text.side");
        };
        const std::string fid = ctx.featureId();
        kernel::Body tool = placedBody(fid, mode == "body" ? "Text" : "", solid, toWorld(place.frame), fid, role);
        if (mode == "emboss") joinInto(ctx, place.bodyId, tool);
        else if (mode == "engrave") cutFrom(ctx, place.bodyId, tool);
        else ctx.state().add(tool);  // one body holding a solid per glyph
    }
};

}  // namespace

std::unique_ptr<features::FeatureType> makeTextFeature() { return std::make_unique<TextFeature>(); }

features::CommandDescriptor textCommand() {
    using namespace describe;
    features::CommandDescriptor d;
    d.id = "shapes.text";
    d.name = "Text";
    d.description = "Raised or engraved lettering on a flat face, Latin and Cyrillic, in the built-in stencil font.";
    d.group = "Shapes";
    d.featureType = "text";
    d.icon = icon(
        R"(<rect class="left" x="4" y="7" width="56" height="50" rx="5"/>)"
        R"(<path class="accent-left" d="M14 17H50V28H38V49H26V28H14Z"/>)");
    d.inputs = placement();
    d.inputs.push_back(text("text", "Text", "Text", "The words to write; a new line starts a second line."));
    d.inputs.push_back(length("height", "Height", 8, 0.5, 2000, "Height of the capital letters."));
    d.inputs.push_back(length("depth", "Depth", 1, 0.05, 1000, "How high the letters stand, or how deep they go."));
    d.inputs.push_back(choice("mode", "Mode", "emboss", {{"emboss", "Raised"}, {"engrave", "Engraved"}, {"body", "Separate body"}},
                              "Raise the letters, cut them in, or make them a body of their own."));
    d.inputs.push_back(choice("align", "Alignment", "center", {{"left", "Left"}, {"center", "Centre"}, {"right", "Right"}},
                              "Where the text sits relative to the position."));
    d.inputs.push_back(choice("valign", "Vertical alignment", "middle", {{"bottom", "Bottom"}, {"middle", "Middle"}, {"top", "Top"}},
                              "Where the text sits above or below the position."));
    CommandInput weight;
    weight.key = "weight";
    weight.label = "Weight";
    weight.kind = features::InputKind::Number;
    weight.defaultValue = 0.15;
    weight.min = 0.05;
    weight.max = 0.3;
    weight.tooltip = "Stroke width as a fraction of the height.";
    d.inputs.push_back(weight);
    d.inputs.push_back(length("spacing", "Spacing", 0, -100, 1000, "Extra space between letters."));
    d.arrows = {arrow("depth", "face-center:face", "normal"), arrow("height", "face-center:face", "y")};
    return d;
}

}  // namespace modeler::generators
