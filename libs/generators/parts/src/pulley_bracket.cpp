// Timing pulleys for a 6 mm belt with 2 mm tooth pitch, and corner brackets
// for T-slot profiles, as bodies.
//
// part_pulley params: teeth (16 | 20), bore (5 | 8), face, position,
//   rotation, points, flip. The hub rests on the face, the axis along its
//   normal: hub, flange, toothed part for the belt, flange; two set screw
//   holes in the hub.
// part_corner_bracket params: size (20 | 30 | 40: the profile it joins),
//   face, position, ... The base leg lies on the face along its x axis, the
//   other leg stands up; ribs at both sides; one bolt hole in each leg.
// SPDX-License-Identifier: MIT
#include "parts_internal.h"

#include "describe.h"
#include "support.h"

#include <gp_Ax1.hxx>

#include <cmath>

namespace modeler::generators::parts {

using namespace support;
using features::FeatureContext;
using features::FeatureError;

namespace {

struct PulleySpec {
    int teeth = 20;
    double bore = 5;
};

PulleySpec pulleyIn(const ParamReader& p) {
    PulleySpec s;
    s.teeth = p.choice("teeth", "20", {"16", "20"}, "Teeth") == "16" ? 16 : 20;
    s.bore = p.choice("bore", "5", {"5", "8"}, "Bore") == "8" ? 8 : 5;
    if (s.teeth == 16 && s.bore > 5)
        throw FeatureError("An 8 mm bore does not fit a 16-tooth pulley: choose 20 teeth or a 5 mm bore");
    return s;
}

class PulleyFeature final : public features::FeatureType {
public:
    std::string type() const override { return "part_pulley"; }
    std::string displayName() const override { return "Timing Pulley"; }
    void execute(FeatureContext& ctx) const override {
        const ParamReader p = readerOf(ctx);
        requireFlatPlacement(p);
        const PulleySpec s = pulleyIn(p);
        const double pitchD = s.teeth * 2.0 / kPi, ro = (pitchD - 0.508) / 2;
        const double flange = s.teeth == 20 ? 8.0 : 6.5, hub = s.teeth == 20 ? 6.5 : 5.0;
        const double hubH = 7, fl = 1, belt = 7;
        const double z1 = hubH, z2 = z1 + fl, z3 = z2 + belt, z4 = z3 + fl;
        TopoDS_Shape body = revolveZ({{0, 0}, {hub, 0}, {hub, z1}, {flange, z1}, {flange, z2}, {ro, z2}, {ro, z3},
                                      {flange, z3}, {flange, z4}, {0, z4}});
        std::vector<TopoDS_Shape> tools;
        for (int i = 0; i < s.teeth; ++i) {
            const double a = 2 * kPi * i / s.teeth, rc = ro - 0.2;
            tools.push_back(cylinder(gp_Pnt(rc * std::cos(a), rc * std::sin(a), z2), gp_Dir(0, 0, 1), 0.55, belt));
        }
        tools.push_back(cylinder(gp_Pnt(0, 0, -1), gp_Dir(0, 0, 1), s.bore / 2, z4 + 2));
        tools.push_back(cylinder(gp_Pnt(0, 0, hubH / 2), gp_Dir(1, 0, 0), 1.25, hub + 1));
        tools.push_back(cylinder(gp_Pnt(0, 0, hubH / 2), gp_Dir(0, 1, 0), 1.25, hub + 1));
        body = unified(cut(body, tools, "Pulley"));
        placeParts(ctx, {{"", describePulley(p).name, body}}, false, "pulley");
    }
};

struct BracketSize {
    double leg, width, thick, hole;
};

BracketSize bracketIn(const ParamReader& p) {
    const std::string s = p.choice("size", "20", {"20", "30", "40"}, "Profile size");
    if (s == "30") return {30, 30, 4, 6.5};
    if (s == "40") return {40, 40, 5, 8.5};
    return {20, 20, 3, 5.5};
}

class CornerBracketFeature final : public features::FeatureType {
public:
    std::string type() const override { return "part_corner_bracket"; }
    std::string displayName() const override { return "Corner Bracket"; }
    void execute(FeatureContext& ctx) const override {
        const ParamReader p = readerOf(ctx);
        requireFlatPlacement(p);
        const BracketSize b = bracketIn(p);
        const double L = b.leg, w = b.width / 2, t = b.thick, rib = 0.6 * t;
        std::vector<TopoDS_Shape> parts{box(0, -w, 0, L, w, t), box(0, -w, 0, t, w, L)};
        // Side ribs: triangles in the xz plane, rib thick along y.
        for (double y : {-w, w - rib}) {
            const TopoDS_Shape tri = prismZ(polygonFace({{t, t}, {L, t}, {t, L}}, 0), rib);
            gp_Trsf toXZ, shift;
            toXZ.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0)), kPi / 2);  // y -> z, z -> -y
            shift.SetTranslation(gp_Vec(0, y + rib, 0));
            parts.push_back(moved(tri, shift * toXZ));
        }
        const double c = t + (L - t) / 2;
        TopoDS_Shape shape = fuse(parts, "Bracket");
        shape = unified(cut(shape,
                            {cylinder(gp_Pnt(c, 0, -1), gp_Dir(0, 0, 1), b.hole / 2, t + 2),
                             cylinder(gp_Pnt(-1, 0, c), gp_Dir(1, 0, 0), b.hole / 2, t + 2)},
                            "Bracket holes"));
        placeParts(ctx, {{"", describeCornerBracket(p).name, shape}}, false, "bracket");
    }
};

}  // namespace

PartInfo describePulley(const ParamReader& p) {
    const PulleySpec s = pulleyIn(p);
    const std::string t = std::to_string(s.teeth);
    return {"Timing pulley " + t + " teeth, 2 mm pitch, 6 mm belt, " + num(s.bore) + " mm bore", "",
            t + "T" + kTimes + num(s.bore)};
}

PartInfo describeCornerBracket(const ParamReader& p) {
    const BracketSize b = bracketIn(p);
    const std::string size = num(b.leg) + kTimes + num(b.leg) + kTimes + num(b.width);
    return {"Corner bracket for " + num(b.width) + " mm T-slot profile", "", size};
}

std::unique_ptr<features::FeatureType> makePulleyFeature() { return std::make_unique<PulleyFeature>(); }
std::unique_ptr<features::FeatureType> makeCornerBracketFeature() { return std::make_unique<CornerBracketFeature>(); }

namespace {

using namespace describe;

std::vector<CommandInput> flatInputs(const std::string& what) {
    std::vector<CommandInput> in = placement(true);
    in.push_back(pick("points", "More copies", InputKind::Point, true, "Further places for the same " + what + "."));
    in.back().multiple = true;
    in.push_back(flag("flip", "Turn over", false, "Turns the " + what + " over on the face."));
    return in;
}

}  // namespace

features::CommandDescriptor pulleyCommand() {
    features::CommandDescriptor d;
    d.id = "parts.pulley";
    d.name = "Timing Pulley";
    d.description = "A timing pulley for a 6 mm belt with 2 mm tooth pitch, as a solid body standing on the picked face.";
    d.group = "Parts";
    d.featureType = "part_pulley";
    d.icon = icon(
        R"(<path class="accent-line" d="M61 13H27A19 19 0 0 0 27 51H61" stroke-width="7"/>)"
        R"(<path class="left" d="M44 30.9L44 33.1L40.2 34.6L39.8 36.3L42.2 39.5L41.1 41.4L37.1 40.9L35.9 42.1L36.4 46.1L34.5 47.2L31.3 44.8L29.6 45.2L28.1 49L25.9 49L24.4 45.2L22.7 44.8L19.5 47.2L17.6 46.1L18.1 42.1L16.9 40.9L12.9 41.4L11.8 39.5L14.2 36.3L13.8 34.6L10 33.1L10 30.9L13.8 29.4L14.2 27.7L11.8 24.5L12.9 22.6L16.9 23.1L18.1 21.9L17.6 17.9L19.5 16.8L22.7 19.2L24.4 18.8L25.9 15L28.1 15L29.6 18.8L31.3 19.2L34.5 16.8L36.4 17.9L35.9 21.9L37.1 23.1L41.1 22.6L42.2 24.5L39.8 27.7L40.2 29.4Z"/>)"
        R"(<circle class="top" cx="27" cy="32" r="8"/>)"
        R"(<circle class="hole" cx="27" cy="32" r="3.5"/>)");
    d.inputs = flatInputs("pulley");
    d.inputs.push_back(choice("teeth", "Teeth", "20", {{"20", "20 teeth"}, {"16", "16 teeth"}}, "Number of teeth."));
    d.inputs.push_back(choice("bore", "Bore", "5", {{"5", "5 mm"}, {"8", "8 mm"}}, "Shaft diameter the pulley fits."));
    return d;
}

features::CommandDescriptor cornerBracketCommand() {
    features::CommandDescriptor d;
    d.id = "parts.corner_bracket";
    d.name = "Corner Bracket";
    d.description = "An angle bracket that joins two T-slot profiles at a right angle, as a solid body on the picked face.";
    d.group = "Parts";
    d.featureType = "part_corner_bracket";
    d.icon = icon(
        R"(<path class="right" d="M21 7L27 3L27 37L21 43Z"/>)"
        R"(<path class="top" d="M21 43L27 37L61 37L56 43Z"/>)"
        R"(<path class="accent-left" d="M21 14L21 43L49 43Z"/>)"
        R"(<path class="left" d="M7 7H21V43H56V57H7Z"/>)"
        R"(<circle class="hole" cx="14" cy="20" r="3"/>)"
        R"(<circle class="hole" cx="43" cy="50" r="3"/>)");
    d.inputs = flatInputs("bracket");
    d.inputs.push_back(choice("size", "Profile size", "20",
                              {{"20", "20 mm profile"}, {"30", "30 mm profile"}, {"40", "40 mm profile"}},
                              "The profile series the bracket joins."));
    return d;
}

}  // namespace modeler::generators::parts
