// MainWindow: drag handles in the viewport for the values of the active
// command. Every handle mirrors a field of the command panel: pulling it types
// the new value into that field, and typing moves the handle. Where it makes
// sense the geometry itself is a grip too: an extrude profile, the edges of a
// fillet, the faces of a shell.
// SPDX-License-Identifier: MIT
#include "main_window.h"

#include "command_panel.h"
#include "viewport.h"

#include <AIS_Point.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepLProp_SLProps.hxx>
#include <BRep_Tool.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <TopoDS.hxx>
#include <AIS_Shape.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <Graphic3d_AspectFillArea3d.hxx>
#include <Prs3d_LineAspect.hxx>
#include <Prs3d_ShadingAspect.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax3.hxx>
#include <gp_Quaternion.hxx>
#include <gp_Pln.hxx>
#include <algorithm>
#include <AIS_TextLabel.hxx>
#include <BRepGProp.hxx>
#include <Geom_CartesianPoint.hxx>
#include <Prs3d_Drawer.hxx>
#include <Prs3d_PointAspect.hxx>
#include <TCollection_ExtendedString.hxx>
#include <GProp_GProps.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_XYZ.hxx>

#include <QTimer>

#include <cctype>
#include <cmath>
#include <cstring>
#include <numbers>
#include <tuple>

namespace modeler::app {

using core::Json;

namespace {

constexpr double kDeg = 180.0 / std::numbers::pi;

gp_XYZ xyz(const kernel::Vec3& v) { return {v.x, v.y, v.z}; }

// A unit vector perpendicular to `axis`, towards +X (or +Y) when possible.
gp_XYZ perpendicular(const gp_XYZ& axis) {
    gp_XYZ u = gp_XYZ(1, 0, 0) - axis * axis.Dot(gp_XYZ(1, 0, 0));
    if (u.Modulus() < 1e-6) u = gp_XYZ(0, 1, 0) - axis * axis.Dot(gp_XYZ(0, 1, 0));
    return u.Normalized();
}

std::pair<std::string, std::string> splitRef(const std::string& ref) {
    const auto bar = ref.find('|');
    if (bar == std::string::npos) return {ref, {}};
    return {ref.substr(0, bar), ref.substr(bar + 1)};
}

// "<body>|<name>" refs of edge and face fields (bare names belong to `body`).
std::vector<std::pair<std::string, std::string>> subRefs(const Json& params, const char* key) {
    std::vector<std::pair<std::string, std::string>> out;
    if (!params.contains(key) || !params[key].is_array()) return out;
    const std::string body = params.value("body", std::string());
    for (const auto& e : params[key]) {
        if (!e.is_string()) continue;
        const std::string r = e.get<std::string>();
        const auto bar = r.find('|');
        if (bar != std::string::npos && r.substr(0, bar).find(':') == std::string::npos)
            out.emplace_back(r.substr(0, bar), r.substr(bar + 1));
        else if (!body.empty())
            out.emplace_back(body, r);
    }
    return out;
}

std::vector<std::string> stringList(const Json& params, const char* key) {
    std::vector<std::string> out;
    if (params.contains(key) && params[key].is_array())
        for (const auto& e : params[key])
            if (e.is_string()) out.push_back(e.get<std::string>());
    return out;
}

}  // namespace

std::optional<double> MainWindow::evalAngleDeg(const std::string& text) const {
    try {
        return core::evaluateExpression(text, core::ValueKind::Angle, core::makeResolver(doc_.parameters().evaluate())) *
               kDeg;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

// Centre of the bounding box of some bodies; nullopt when none exists.
std::optional<std::pair<gp_XYZ, double>> MainWindow::bodiesCentre(const std::vector<std::string>& ids,
                                                                    const features::ModelState* in) const {
    double lo[3] = {1e300, 1e300, 1e300}, hi[3] = {-1e300, -1e300, -1e300};
    bool any = false;
    for (const auto& id : ids) {
        const kernel::Body* b = in ? in->find(id) : model_.body(id);
        if (!b) continue;
        auto [a, c] = kernel::boundingBox(*b);
        lo[0] = std::min(lo[0], a.x), lo[1] = std::min(lo[1], a.y), lo[2] = std::min(lo[2], a.z);
        hi[0] = std::max(hi[0], c.x), hi[1] = std::max(hi[1], c.y), hi[2] = std::max(hi[2], c.z);
        any = true;
    }
    if (!any) return std::nullopt;
    const gp_XYZ l(lo[0], lo[1], lo[2]), h(hi[0], hi[1], hi[2]);
    return std::pair{(l + h) / 2, (h - l).Modulus() / 2};
}

// Drag arrows of a command described as data: each arrow of the descriptor is
// bound to a Length or Angle input and sits at its anchor (the picked face, a
// point input, a plane or the origin), pointing along its direction.
template <class AddLength, class AddAngle>
void MainWindow::addDescriptorArrows(const features::CommandDescriptor& d, const Json& params, AddLength& add,
                                     AddAngle& addAngle) {
    genHandleKeys_.clear();
    const features::ModelState& state = model_.current();
    const auto pl = generatedPlacement(params);
    auto evalPoint = [&](const Json& v) -> std::optional<gp_XYZ> {
        if (!v.is_array() || v.size() != 3) return std::nullopt;
        double c[3];
        for (int i = 0; i < 3; ++i) {
            const Json& e = v[static_cast<std::size_t>(i)];
            const auto r = evalLength(e.is_string() ? e.get<std::string>() : e.dump());
            if (!r) return std::nullopt;
            c[i] = *r;
        }
        return gp_XYZ(c[0], c[1], c[2]);
    };
    auto lower = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    };
    for (const auto& a : d.arrows) {
        const features::CommandInput* in = nullptr;
        for (const auto& i : d.inputs)
            if (i.key == a.input) in = &i;
        if (!in || (in->kind != features::InputKind::Length && in->kind != features::InputKind::Angle)) continue;
        if (!panel_->isFieldVisible(a.input)) continue;

        // The anchor: a point, the normal there and two axes across it.
        std::optional<gp_XYZ> at;
        gp_XYZ n(0, 0, 1), xd(1, 0, 0), yd(0, 1, 0);
        bool onFace = false, planarFace = false;
        std::string faceBody;
        const auto colon = a.anchor.find(':');
        const std::string kind = a.anchor.substr(0, colon);
        const std::string ref = colon == std::string::npos ? std::string() : a.anchor.substr(colon + 1);
        if ((kind == "face-center" || kind == "face-normal") && pl && ref == pl->faceKey) {
            at = xyz(pl->frame.origin);
            n = xyz(pl->frame.normal), xd = xyz(pl->frame.xDir), yd = xyz(pl->frame.yDir);
            onFace = planarFace = true;
            faceBody = pl->bodyId;
        } else if (kind == "face-center" || kind == "face-normal") {
            // Another face input (several faces: the first), flat or curved.
            std::string faceRef;
            if (params.contains(ref)) {
                const Json& v = params[ref];
                if (v.is_string()) faceRef = v.get<std::string>();
                else if (v.is_array() && !v.empty() && v[0].is_string()) faceRef = v[0].get<std::string>();
            }
            auto [owner, name] = splitRef(faceRef);
            if (const kernel::Body* b = name.empty() ? nullptr : state.find(owner)) {
                if (auto fr = kernel::planeOfFace(*b, name)) {
                    const kernel::Frame f = kernel::alignedFrame(*fr);
                    at = xyz(f.origin), n = xyz(f.normal), xd = xyz(f.xDir), yd = xyz(f.yDir);
                    planarFace = true;
                } else if (const TopoDS_Shape s = kernel::findByName(*b, name); !s.IsNull() && s.ShapeType() == TopAbs_FACE) {
                    // A round face: the point of the surface nearest its centre and the normal there.
                    GProp_GProps g;
                    BRepGProp::SurfaceProperties(s, g);
                    BRepAdaptor_Surface surf(TopoDS::Face(s));
                    GeomAPI_ProjectPointOnSurf proj(g.CentreOfMass(), BRep_Tool::Surface(TopoDS::Face(s)));
                    if (proj.NbPoints() > 0) {
                        double u = 0, v = 0;
                        proj.LowerDistanceParameters(u, v);
                        BRepLProp_SLProps props(surf, u, v, 1, 1e-6);
                        if (props.IsNormalDefined()) {
                            gp_Dir nd = props.Normal();
                            if (s.Orientation() == TopAbs_REVERSED) nd.Reverse();
                            at = props.Value().XYZ();
                            n = nd.XYZ();
                            xd = perpendicular(n);
                            yd = n.Crossed(xd);
                        }
                    }
                }
                onFace = at.has_value();
                faceBody = owner;
            }
        } else if (kind == "point") {
            if (params.contains(ref)) at = evalPoint(params[ref]);
            if (!at && pl) at = xyz(pl->frame.origin);
            if (!at) at = gp_XYZ(0, 0, 0);
        } else {
            // "origin": on the placement face when one is picked, else at a
            // point input (position, origin), else at the world origin.
            if (pl) {
                at = xyz(pl->frame.origin);
                n = xyz(pl->frame.normal), xd = xyz(pl->frame.xDir), yd = xyz(pl->frame.yDir);
                onFace = planarFace = true;
            } else {
                for (const auto& i : d.inputs)
                    if (!at && i.kind == features::InputKind::Point && !i.multiple && params.contains(i.key))
                        at = evalPoint(params[i.key]);
                if (!at) at = gp_XYZ(0, 0, 0);
            }
            // A plane input: the arrow stands on the plane, next to the body it cuts.
            for (const auto& i : d.inputs) {
                if (i.kind != features::InputKind::Plane || !params.contains(i.key) || !params[i.key].is_string()) continue;
                try {
                    const kernel::Frame f = features::resolvePlane(params[i.key].get<std::string>(), state);
                    n = xyz(f.normal), xd = xyz(f.xDir), yd = xyz(f.yDir);
                    gp_XYZ base = xyz(f.origin);
                    std::vector<std::string> ids;
                    for (const auto& b : d.inputs)
                        if (b.kind == features::InputKind::Body && params.contains(b.key)) {
                            const Json& v = params[b.key];
                            if (v.is_string()) ids.push_back(v.get<std::string>());
                            else if (v.is_array())
                                for (const auto& e : v)
                                    if (e.is_string()) ids.push_back(e.get<std::string>());
                        }
                    if (const auto box = bodiesCentre(ids)) base = box->first - n * (box->first - base).Dot(n);
                    at = base;
                } catch (const std::exception&) {
                }
                break;
            }
        }
        if (!at) continue;

        gp_XYZ dir = n;
        if (a.direction == "x") dir = xd;
        else if (a.direction == "y") dir = yd;
        else if (a.direction == "z") dir = onFace ? n : gp_XYZ(0, 0, 1);
        else if (a.direction == "radial") dir = planarFace || !onFace ? xd : n;
        else if (a.direction == "-normal") dir = n.Reversed();  // into the face: a screw shank, a depth below
        const bool alongNormal = a.direction == "normal" || (a.direction == "z" && onFace);
        if (alongNormal && onFace && genCuts_ && faceBody == (pl ? pl->bodyId : faceBody)) dir.Reverse();  // into the body

        if (in->kind == features::InputKind::Angle) {
            const auto deg = evalAngleDeg(params.contains(a.input) && params[a.input].is_string() ? params[a.input].get<std::string>()
                                                                                                  : std::string("0 deg"));
            addAngle(a.input, *at, n, xd, 15.0, deg.value_or(0.0), in->min.value_or(-360.0), in->max.value_or(360.0));
            genHandleKeys_.push_back(a.input);
            continue;
        }
        // A length left empty uses the feature's default: the arrow starts at a
        // plausible size and the first drag writes a value.
        double value = panel_->lengthValue(a.input).value_or(std::clamp(5.0, in->min.value_or(0.0), in->max.value_or(1e9)));
        // Sizes across a centred feature: the arrow sits at half the size.
        const std::string k = lower(a.input);
        const bool across = a.direction == "x" || a.direction == "y" || a.direction == "radial";
        const double scale = across && (onFace || a.direction == "radial") &&
                                     (k.find("diameter") != std::string::npos || k.find("width") != std::string::npos ||
                                      k.find("length") != std::string::npos || k == "height" || k == "cellsize")
                                 ? 0.5
                                 : 1.0;
        const double minValue = in->min ? *in->min : 0.0;
        auto& h = add(a.input, *at + dir * (value * scale), dir, value, minValue, scale);
        if (in->max) h.maxValue = *in->max;
        genHandleKeys_.push_back(a.input);
    }
    // A placed generator turns about the face normal: a ring handle for its
    // rotation, whether or not the descriptor names an arrow for it.
    if (pl && panel_->hasAngle("rotation") && panel_->isFieldVisible("rotation") &&
        std::find(genHandleKeys_.begin(), genHandleKeys_.end(), "rotation") == genHandleKeys_.end()) {
        const features::CommandInput* in = nullptr;
        for (const auto& i : d.inputs)
            if (i.key == "rotation") in = &i;
        const Json& r = params.contains("rotation") ? params["rotation"] : Json("0 deg");
        const auto deg = evalAngleDeg(r.is_string() ? r.get<std::string>() : r.dump());
        // The ring starts from the face's own x axis, before the rotation.
        const kernel::Body* b = state.find(pl->bodyId);
        const auto plane = b ? kernel::planeOfFace(*b, pl->faceName) : std::nullopt;
        const gp_XYZ zero = plane ? xyz(kernel::alignedFrame(*plane).xDir) : xyz(pl->frame.xDir);
        double radius = 12.0;
        if (b) {
            const auto [lo, hi] = kernel::boundingBox(*b);
            radius = std::clamp(gp_XYZ(hi.x - lo.x, hi.y - lo.y, hi.z - lo.z).Modulus() * 0.25, 6.0, 40.0);
        }
        addAngle("rotation", xyz(pl->frame.origin), xyz(pl->frame.normal), zero, radius, deg.value_or(0.0),
                 in && in->min ? *in->min : -360.0, in && in->max ? *in->max : 360.0);
        genHandleKeys_.push_back("rotation");
    }
}

void MainWindow::updateHandles() {
    handleSetters_.clear();
    if (!commandActive()) {
        viewport_->clearHandles();
        return;
    }
    Json params;
    QString err;
    if (!panel_->currentParams(params, err)) return;  // keep the last handles
    const features::ModelState& state = model_.current();
    auto len = [&](const char* key) { return panel_->lengthValue(key); };
    auto text = [&](const char* key) -> std::string {
        if (!params.contains(key)) return {};
        const Json& v = params[key];
        return v.is_string() ? v.get<std::string>() : v.dump();
    };
    auto angle = [&](const char* key) { return evalAngleDeg(text(key)); };
    auto number = [&](const char* key) { return evalNumber(text(key)); };
    auto vec = [&](const char* key, gp_XYZ fallback, bool unitless) -> std::optional<gp_XYZ> {
        if (!params.contains(key)) return fallback;
        const Json& v = params[key];
        if (!v.is_array() || v.size() != 3) return std::nullopt;
        double c[3];
        for (int i = 0; i < 3; ++i) {
            const Json& e = v[static_cast<std::size_t>(i)];
            const std::string s = e.is_string() ? e.get<std::string>() : e.dump();
            auto r = unitless ? evalNumber(s) : evalLength(s);
            if (!r) return std::nullopt;
            c[i] = *r;
        }
        return gp_XYZ(c[0], c[1], c[2]);
    };

    std::vector<Viewport::DragHandle> handles;
    // A length arrow; `set` defaults to writing the length field `key`.
    auto add = [&](const std::string& key, const gp_XYZ& origin, const gp_XYZ& dir, double value, double minValue = 0.01,
                   double scale = 1.0) -> Viewport::DragHandle& {
        Viewport::DragHandle h;
        h.key = key;
        h.origin = gp_Pnt(origin);
        h.direction = gp_Dir(dir);
        h.value = value;
        h.minValue = minValue;
        h.scale = scale;
        handles.push_back(h);
        return handles.back();
    };
    // An angle handle turning around `axis`; writes "<value> deg" into `key`.
    auto addAngle = [&](const std::string& key, const gp_XYZ& center, const gp_XYZ& axis, const gp_XYZ& zero,
                        double radius, double degrees, double minDeg, double maxDeg) -> Viewport::DragHandle& {
        Viewport::DragHandle h;
        h.key = key;
        h.angular = true;
        h.center = gp_Pnt(center);
        h.axis = gp_Dir(axis);
        h.zeroDir = gp_Dir(zero);
        h.radius = std::max(radius, 5.0);
        h.value = degrees;
        h.minValue = minDeg;
        h.maxValue = maxDeg;
        handles.push_back(h);
        handleSetters_[key] = [this, key](double v) {
            panel_->setFieldText(key, QString::number(v, 'g', 6) + " deg", false);
        };
        return handles.back();
    };
    // Moves a vector field along a direction: the handle value is the
    // distance of the point from the world origin along `n`.
    auto addPointAlong = [&](const std::string& key, const gp_XYZ& point, const gp_XYZ& n) {
        const double d = point.Dot(n);
        add(key + ".along", point, n, d, -1e9);
        handleSetters_[key + ".along"] = [this, key, point, n](double v) {
            const gp_XYZ p = point + n * (v - point.Dot(n));
            for (int i = 0; i < 3; ++i) panel_->setVectorText(key, i, QString::number(p.Coord(i + 1), 'g', 6) + " mm");
        };
    };

    const std::string& type = cmd_.type;
    if (const features::CommandDescriptor* gd = activeDescriptor()) {
        addDescriptorArrows(*gd, params, add, addAngle);
        // Where the generator sits on its face: a dot that drags over the face.
        const auto pl = generatedPlacement(params);
        showPointMarker(pl ? std::optional<gp_XYZ>(xyz(pl->frame.origin)) : std::nullopt);
    } else if (type == "box") {
        const auto c = vec("corner", {}, false);
        const auto w = len("width"), d = len("depth"), h = len("height");
        if (c && w && d && h) {
            add("width", *c + gp_XYZ(*w, *d / 2, *h / 2), gp_XYZ(1, 0, 0), *w);
            add("depth", *c + gp_XYZ(*w / 2, *d, *h / 2), gp_XYZ(0, 1, 0), *d);
            add("height", *c + gp_XYZ(*w / 2, *d / 2, *h), gp_XYZ(0, 0, 1), *h);
        }
    } else if (type == "cylinder" || type == "cone") {
        const auto c = vec("center", {}, false);
        const auto a = vec("axis", gp_XYZ(0, 0, 1), true);
        const auto r = len("radius"), h = len("height");
        if (c && a && r && h && a->Modulus() > 1e-9) {
            const gp_XYZ axis = a->Normalized(), u = perpendicular(axis);
            add("height", *c + axis * *h, axis, *h);
            add("radius", *c + axis * (type == "cone" ? 0.0 : *h / 2) + u * *r, u, *r);
            if (type == "cone")
                if (const auto r2 = len("topRadius")) add("topRadius", *c + axis * *h + u * *r2, u, *r2, 0.0);
        }
    } else if (type == "sphere") {
        const auto c = vec("center", {}, false);
        if (const auto r = len("radius"); c && r) add("radius", *c + gp_XYZ(*r, 0, 0), gp_XYZ(1, 0, 0), *r);
    } else if (type == "torus") {
        const auto c = vec("center", {}, false);
        const auto r = len("radius"), t = len("tubeRadius");
        if (c && r && t) {
            add("radius", *c + gp_XYZ(*r, 0, 0), gp_XYZ(1, 0, 0), *r);
            add("tubeRadius", *c + gp_XYZ(*r, 0, *t), gp_XYZ(0, 0, 1), *t);
        }
    } else if (type == "extrude" || type == "revolve") {
        // Centre and normal of the first profile; every picked profile is a grip.
        const auto refs = stringList(params, "profiles");
        std::optional<gp_XYZ> centre, normal;
        std::vector<std::pair<std::string, std::string>> grips;
        for (const auto& ref : refs) {
            auto [owner, key] = splitRef(ref);
            grips.emplace_back(owner, key);
            if (centre) continue;
            if (const features::SketchObject* s = state.sketch(owner)) {
                for (const auto& p : s->shapes.profiles)
                    if (p.key == key) {
                        GProp_GProps g;
                        BRepGProp::SurfaceProperties(p.face, g);
                        centre = g.CentreOfMass().XYZ();
                    }
                normal = xyz(s->frame.normal);
            } else if (const kernel::Body* b = state.find(owner)) {
                if (auto fr = kernel::planeOfFace(*b, key)) {
                    centre = xyz(fr->origin);
                    normal = xyz(fr->normal);
                }
            }
        }
        if (type == "extrude" && centre && normal) {
            const std::string extent = params.value("extent", std::string("one"));
            const auto d = len("distance");
            if (extent != "to" && d) {
                const double shown = extent == "symmetric" ? *d / 2 : *d;
                auto& h = add("distance", *centre + *normal * shown, *normal, *d, -1e6);
                h.grips = grips;  // pull the profile itself
                if (extent == "symmetric") h.scale = 0.5, h.minValue = 0.01;  // the end moves half the distance
            }
            if (extent == "two")
                if (const auto d2 = len("distance2")) add("distance2", *centre - *normal * *d2, normal->Reversed(), *d2, 0.0);
        }
        if (type == "revolve" && centre) {
            try {
                const auto [o, dir] = features::resolveAxis(params.value("axis", std::string()), state);
                const gp_XYZ axis = xyz(dir).Normalized(), origin = xyz(o);
                const gp_XYZ foot = origin + axis * (*centre - origin).Dot(axis);
                const gp_XYZ radial = *centre - foot;
                if (const auto a = angle("angle"); a && radial.Modulus() > 1e-6)
                    addAngle("angle", foot, axis, radial.Normalized(), radial.Modulus(), *a, -360, 360).grips = grips;
            } catch (const std::exception&) {
                // No axis yet.
            }
        }
    } else if (type == "fillet" || type == "chamfer") {
        // The arrow sits where the new surface crosses the bisector of the first
        // edge, so it moves with the rounding; every picked edge is a grip.
        const auto refs = subRefs(params, "edges");
        const char* key = type == "fillet" ? "radius" : "distance";
        const auto r = len(key);
        if (!refs.empty() && r) {
            const kernel::Body* b = state.find(refs.front().first);
            if (auto corner = b ? kernel::edgeCorner(*b, refs.front().second) : std::nullopt) {
                const double half = corner->normalAngle / 2;
                double k = type == "fillet" ? 1.0 / std::cos(half) - 1.0 : std::sin(half);
                if (!(k > 0.15)) k = 0.15;
                const gp_XYZ in = xyz(corner->inward);
                auto& h = add(key, xyz(corner->point) + in * (*r * k), in, *r, 0.01, k);
                h.grips = refs;
            }
        }
    } else if (type == "draft") {
        // An arm along the first face that turns about the line where the face
        // meets the neutral plane; every picked face is a grip.
        const auto refs = subRefs(params, "faces");
        const auto pull = vec("pull", gp_XYZ(0, 0, 1), true);
        const auto neutral = vec("neutral", gp_XYZ(0, 0, 0), false);
        const auto a = angle("angle");
        if (!refs.empty() && pull && neutral && a && pull->Modulus() > 1e-9)
            if (const kernel::Body* b = state.find(refs.front().first))
                if (auto fr = kernel::planeOfFace(*b, refs.front().second)) {
                    const gp_XYZ p = pull->Normalized(), n = xyz(fr->normal), c = xyz(fr->origin);
                    const gp_XYZ hingeAxis = n.Crossed(p);  // positive angles tilt the face inwards
                    const double up = (c - *neutral).Dot(p);
                    const gp_XYZ hinge = c - p * up;
                    if (hingeAxis.Modulus() > 1e-6) {
                        const gp_XYZ zero = up >= 0 ? p : p.Reversed();
                        addAngle("angle", hinge, hingeAxis.Normalized(), zero, std::max(std::abs(up), 15.0), *a, -60, 60)
                            .grips = refs;
                    }
                }
    } else if (type == "shell") {
        const auto refs = subRefs(params, "faces");
        if (const auto t = len("thickness"); t && !refs.empty())
            if (const kernel::Body* b = state.find(refs.front().first))
                if (auto fr = kernel::planeOfFace(*b, refs.front().second)) {
                    const gp_XYZ in = xyz(fr->normal).Reversed();
                    add("thickness", xyz(fr->origin) + in * *t, in, *t).grips = refs;
                }
    } else if (type == "hole") {
        const auto c = vec("center", {}, false);
        const auto a = vec("direction", gp_XYZ(0, 0, -1), true);
        const auto depth = len("depth"), dia = len("diameter");
        std::optional<gp_XYZ> centre = c;
        if (const std::string at = params.value("centerRef", std::string()); !at.empty()) {
            try {
                centre = xyz(features::resolvePoint(at, state));
            } catch (const std::exception&) {
                centre.reset();
            }
        }
        if (centre && a && a->Modulus() > 1e-9) {
            const gp_XYZ dir = a->Normalized(), u = perpendicular(dir);
            if (depth) add("depth", *centre + dir * *depth, dir, *depth);
            if (dia) add("diameter", *centre + u * (*dia / 2), u, *dia, 0.1, 0.5);
            // Slide the centre over the face along the world axes across the drill.
            if (params.value("centerRef", std::string()).empty()) {
                const char* keys[] = {"center.x", "center.y", "center.z"};
                for (int i = 0; i < 3; ++i) {
                    gp_XYZ axis(i == 0, i == 1, i == 2);
                    if (std::abs(axis.Dot(dir)) > 0.1) continue;
                    add(keys[i], *centre, axis, centre->Coord(i + 1), -1e9);
                }
            }
        }
    } else if (type == "move") {
        // Around the middle of the bodies where they are now: arrows along the
        // axes, squares between them for the planes, arcs around the turn centre.
        const auto pivot = vec("pivot", {}, false);
        const auto t = vec("translate", {}, false);
        const auto ids = stringList(params, "bodies");
        const auto shift = moveTransform(params);
        // Editing a move: the model shows its result, the arrows start before it.
        const features::ModelState* before = cmd_.featureId.empty() ? nullptr : model_.stateBefore(cmd_.featureId);
        const auto box = bodiesCentre(ids, before);
        if (t && box && shift) {
            gp_XYZ at = box->first;
            shift->Transforms(at);
            const char* keys[] = {"translate.x", "translate.y", "translate.z"};
            const gp_XYZ dirs[] = {gp_XYZ(1, 0, 0), gp_XYZ(0, 1, 0), gp_XYZ(0, 0, 1)};
            for (int i = 0; i < 3; ++i) add(keys[i], at, dirs[i], t->Coord(i + 1), -1e9).gizmo = true;
            for (const auto& [key, u, v] : {std::tuple{"translate.xy", 0, 1}, std::tuple{"translate.xz", 0, 2}, std::tuple{"translate.yz", 1, 2}}) {
                auto& h = add(key, at, dirs[u], t->Coord(u + 1), -1e9);
                h.planar = h.gizmo = h.pullsBodies = true;
                h.vDirection = gp_Dir(dirs[v]);
                h.vValue = t->Coord(v + 1);
                for (const auto& id : ids) h.grips.emplace_back(id, std::string());
            }
            const auto axis = vec("axis", gp_XYZ(0, 0, 1), true);
            const auto a = angle("angle");
            if (pivot && axis && a && axis->Modulus() > 1e-9)
                for (int i = 0; i < 3; ++i) {
                    const std::string key = std::string("turn.") + "xyz"[i];
                    // The angle about this axis, when the turn is about it alone.
                    const double along = axis->Normalized().Dot(dirs[i]);
                    double value = std::abs(along) > 1 - 1e-9 ? (along > 0 ? *a : -*a) : 0.0;
                    if (move_.turnKey == key) value = move_.turnNow;
                    // Between the two other arrows; the one about Y on the other side of
                    // Z, or the Y arrow would run across it in the usual view.
                    const gp_XYZ side = i == 1 ? dirs[2] - dirs[0] : dirs[(i + 1) % 3] + dirs[(i + 2) % 3];
                    auto& h = addAngle(key, *pivot + *t, dirs[i], side.Normalized(), 10, value, -3600, 3600);
                    h.gizmo = true;
                    handleSetters_[key] = [this, key](double v) { turnBodies(key, v); };
                }
        }
    } else if (type == "pattern_rect") {
        // The arrow sits on the last copy: dragging it spreads all of them.
        const auto box = bodiesCentre(stringList(params, "bodies"));
        for (int dirIndex = 0; dirIndex < 2 && box; ++dirIndex) {
            const char* dk = dirIndex ? "direction2" : "direction";
            const char* sk = dirIndex ? "spacing2" : "spacing";
            const char* ck = dirIndex ? "count2" : "count";
            const auto d = vec(dk, gp_XYZ(dirIndex ? 0 : 1, dirIndex ? 1 : 0, 0), true);
            const auto s = len(sk);
            const auto n = number(ck);
            if (!d || !s || !n || *n < 2 || d->Modulus() < 1e-9) continue;
            const double steps = std::round(*n) - 1;
            add(sk, box->first + d->Normalized() * (*s * steps), d->Normalized(), *s, 0.01, steps);
        }
    } else if (type == "pattern_circ") {
        const auto box = bodiesCentre(stringList(params, "bodies"));
        if (box) {
            try {
                const auto [o, dir] = features::resolveAxis(params.value("axis", std::string("Z")), state);
                const gp_XYZ axis = xyz(dir).Normalized(), origin = xyz(o);
                const gp_XYZ foot = origin + axis * (box->first - origin).Dot(axis);
                const gp_XYZ radial = box->first - foot;
                if (const auto a = angle("angle"); a && radial.Modulus() > 1e-6)
                    addAngle("angle", foot, axis, radial.Normalized(), radial.Modulus(), *a, 1, 360);
            } catch (const std::exception&) {
            }
        }
    } else if (type == "construction_plane" || type == "split_face") {
        if (const auto off = len("offset")) {
            try {
                const kernel::Frame f = features::resolvePlane(params.value("plane", std::string("XY")), state);
                const gp_XYZ n = xyz(f.normal);
                gp_XYZ o = xyz(f.origin);
                if (type == "split_face") {
                    // Next to the faces being split.
                    const auto refs = subRefs(params, "faces");
                    if (!refs.empty())
                        if (const kernel::Body* b = state.find(refs.front().first))
                            if (auto p = kernel::pointOfShape(kernel::findByName(*b, refs.front().second)))
                                o = xyz(*p) - n * (xyz(*p) - o).Dot(n);
                }
                // A plane command: the handles sit on the plane being made, which
                // may be tilted, across a curve or on a face (see updatePreview).
                const bool onPlane = type == "construction_plane" && cmdPlane_;
                const gp_XYZ at = onPlane ? xyz(cmdPlane_->origin) : o + n * *off;
                const gp_XYZ along = onPlane ? xyz(cmdPlane_->normal) : n;
                add("offset", at, along, *off, -1e9);
                if (type == "construction_plane")
                    if (const auto a = angle("angle")) {
                        const bool aboutY = params.value("hinge", std::string("x")) == "y";
                        // The hinge does not turn with the plane: it is its own axis.
                        const gp_XYZ hinge = onPlane ? xyz(aboutY ? cmdPlane_->yDir : cmdPlane_->xDir)
                                                     : xyz(aboutY ? f.yDir : f.xDir);
                        addAngle("angle", at, hinge, n, 25, *a, -180, 180);
                    }
            } catch (const std::exception&) {
            }
        }
    } else if (type == "construction_point") {
        // Where the point is (shown while the command runs), with an arrow per
        // world axis: pulling one moves the point, from the picked circle,
        // edge or face when there is one, otherwise its typed position.
        const std::string ref = params.value("ref", std::string());
        std::optional<gp_XYZ> base;
        if (ref.empty()) base = vec("position", gp_XYZ(0, 0, 0), false);
        else try {
                base = xyz(features::resolvePoint(ref, state));
            } catch (const std::exception&) {
            }
        const auto t = vec("translate", gp_XYZ(0, 0, 0), false);
        if (base && t) {
            const gp_XYZ at = *base + (ref.empty() ? gp_XYZ(0, 0, 0) : *t);
            const char* moveKeys[] = {"translate.x", "translate.y", "translate.z"};
            const char* posKeys[] = {"position.x", "position.y", "position.z"};
            for (int i = 0; i < 3; ++i) {
                const gp_XYZ axis(i == 0, i == 1, i == 2);
                const double v = ref.empty() ? at.Coord(i + 1) : t->Coord(i + 1);
                add(ref.empty() ? posKeys[i] : moveKeys[i], at, axis, v, -1e9);
            }
            showPointMarker(at);
        } else {
            showPointMarker(std::nullopt);
        }
    } else if (type == "split_body") {
        const auto o = vec("origin", {}, false);
        const auto n = vec("normal", gp_XYZ(0, 0, 1), true);
        if (o && n && n->Modulus() > 1e-9 && params.value("tool", std::string()).empty())
            addPointAlong("origin", *o, n->Normalized());
    }
    viewport_->setHandles(handles);
}

// ----- Move -----

std::optional<gp_Trsf> MainWindow::moveTransform(const Json& params) const {
    auto coords = [&](const char* key, bool unitless, gp_XYZ fallback) -> std::optional<gp_XYZ> {
        if (!params.contains(key)) return fallback;
        const Json& v = params[key];
        if (!v.is_array() || v.size() != 3) return std::nullopt;
        for (std::size_t i = 0; i < 3; ++i) {
            const std::string s = v[i].is_string() ? v[i].get<std::string>() : v[i].dump();
            const auto r = unitless ? evalNumber(s) : evalLength(s);
            if (!r) return std::nullopt;
            fallback.SetCoord(static_cast<int>(i) + 1, *r);
        }
        return fallback;
    };
    const auto t = coords("translate", false, {}), pivot = coords("pivot", false, {}), axis = coords("axis", true, {0, 0, 1});
    double degrees = 0;
    if (params.contains("angle")) {
        const auto a = evalAngleDeg(params["angle"].is_string() ? params["angle"].get<std::string>() : params["angle"].dump());
        if (!a) return std::nullopt;
        degrees = *a;
    }
    if (!t || !pivot || !axis) return std::nullopt;
    gp_Trsf turn, shift;
    if (std::abs(degrees) > 1e-10) {
        if (axis->Modulus() < 1e-9) return std::nullopt;
        turn.SetRotation(gp_Ax1(gp_Pnt(*pivot), gp_Dir(*axis)), degrees / kDeg);
    }
    shift.SetTranslation(gp_Vec(*t));
    return shift * turn;
}

// The sketches that go with bodies: what they were made from, and what is drawn
// on their faces. Not one that a body staying in place was made from too.
std::vector<std::string> MainWindow::sketchesOfBodies(const std::vector<std::string>& bodies) const {
    auto moves = [&](const std::string& id) { return std::find(bodies.begin(), bodies.end(), id) != bodies.end(); };
    // Is `id` in `text` as a whole word, followed by one of `ends`?
    auto mentions = [](const std::string& text, const std::string& id, const char* ends) {
        for (auto at = text.find(id); at != std::string::npos; at = text.find(id, at + 1)) {
            const bool starts = at == 0 || !std::isalnum(static_cast<unsigned char>(text[at - 1]));
            const auto end = at + id.size();
            if (starts && end < text.size() && std::strchr(ends, text[end])) return true;
        }
        return false;
    };
    std::vector<std::string> out;
    for (const auto& s : model_.sketches()) {
        bool made = false, elsewhere = false, onFace = false;
        for (const auto& f : doc_.features()) {
            if (f.id == cmd_.featureId) break;  // editing: what comes later is not made yet
            const std::string text = f.params.dump();
            if (f.id == s.id) {
                const std::string plane = f.params.value("plane", std::string());
                for (const auto& b : bodies) onFace = onFace || plane.rfind(b + "|", 0) == 0;
                continue;
            }
            if (f.type == "sketch" || f.type == "move" || !mentions(text, s.id, "|\"")) continue;
            for (const auto& b : model_.bodies())
                if (std::any_of(b.faceNames.begin(), b.faceNames.end(), [&](const std::string& n) { return mentions(n, f.id, ":"); }))
                    (moves(b.id) ? made : elsewhere) = true;
        }
        if (made ? !elsewhere : onFace && !elsewhere) out.push_back(s.id);
    }
    return out;
}

void MainWindow::addMovedSketches(Json& params) {
    if (cmd_.type != "move") return;
    move_.sketches.clear();
    const bool copy = params.contains("copy") && params["copy"].is_boolean() && params["copy"].get<bool>();
    if (!copy) move_.sketches = sketchesOfBodies(stringList(params, "bodies"));
    // Editing a move: a sketch that something after it uses stays as it was.
    if (!cmd_.featureId.empty()) {
        const auto had = stringList(params, "sketches");
        bool after = false;
        std::string later;
        for (const auto& f : doc_.features()) {
            if (after) later += f.params.dump();
            after = after || f.id == cmd_.featureId;
        }
        std::erase_if(move_.sketches, [&](const std::string& id) {
            const bool used = later.find('"' + id + '|') != std::string::npos || later.find('"' + id + '"') != std::string::npos;
            return used && std::find(had.begin(), had.end(), id) == had.end();
        });
    }
    if (move_.sketches.empty()) params.erase("sketches");
    else params["sketches"] = move_.sketches;
}

void MainWindow::centreTurnOnBodies() {
    Json params;
    QString err;
    if (cmd_.type != "move" || !panel_->currentParams(params, err) || !params.contains("bodies") || !params.contains("pivot")) return;
    const std::string bodies = params["bodies"].dump();
    if (bodies == move_.bodies) return;
    const bool first = move_.bodies.empty();
    move_.bodies = bodies;
    if (first) move_.pivot = params["pivot"];
    // Bodies picked after the command started: they turn about their own middle,
    // unless a centre was typed or they are turned already.
    if (first || !cmd_.featureId.empty() || params["pivot"] != move_.pivot) return;
    if (params.contains("angle") && params["angle"].is_string() && std::abs(evalAngleDeg(params["angle"].get<std::string>()).value_or(1)) > 1e-9) return;
    const auto box = bodiesCentre(stringList(params, "bodies"));
    if (!box) return;
    for (int i = 0; i < 3; ++i)
        panel_->setVectorText("pivot", i, QString::number(std::round(box->first.Coord(i + 1) * 1e6) / 1e6 + 0.0, 'g', 9) + " mm");
    if (panel_->currentParams(params, err)) move_.pivot = params["pivot"];
}

void MainWindow::movePreviewed(const Json& params) {
    move_.previewAt = params.is_object() ? moveTransform(params) : std::nullopt;
    if (!move_.previewAt) {
        viewport_->moveSketches({}, gp_Trsf());
        return;
    }
    // Editing: the shown sketches may have moved with the feature already.
    move_.sketchesAt = gp_Trsf();
    if (const core::FeatureRecord* f = cmd_.featureId.empty() ? nullptr : doc_.feature(cmd_.featureId); f && f->params.contains("sketches"))
        move_.sketchesAt = moveTransform(f->params).value_or(gp_Trsf());
    viewport_->moveSketches(move_.sketches, *move_.previewAt * move_.sketchesAt.Inverted());
}

void MainWindow::dragMove() {
    previewTimer_->stop();  // started by the fields just written
    Json params;
    QString err;
    const bool last = cmd_.featureId.empty() || (!doc_.features().empty() && doc_.features().back().id == cmd_.featureId);
    const auto t = panel_->currentParams(params, err) ? moveTransform(params) : std::nullopt;
    if (!t || !last || !move_.previewAt || viewport_->previewBodies() == 0) {
        updatePreview();  // the first step makes the preview, and later features follow by computing
    } else {
        viewport_->movePreview(*t * move_.previewAt->Inverted());
        viewport_->moveSketches(move_.sketches, *t * move_.sketchesAt.Inverted());
        updateHandles();
    }
    showMovePlane();
}

// The plane the bodies slide in, while they do.
void MainWindow::showMovePlane() {
    if (move_.plane.empty() || viewport_->overlaySize("cmd-plane")) return;
    Json params;
    QString err;
    if (!panel_->currentParams(params, err)) return;
    const auto t = moveTransform(params);
    const auto box = bodiesCentre(stringList(params, "bodies"), cmd_.featureId.empty() ? nullptr : model_.stateBefore(cmd_.featureId));
    if (!t || !box) return;
    gp_XYZ at = box->first;
    t->Transforms(at);
    const int u = move_.plane[move_.plane.size() - 2] - 'x', v = move_.plane.back() - 'x';
    auto unit = [](int i) { return kernel::Vec3{i == 0 ? 1.0 : 0.0, i == 1 ? 1.0 : 0.0, i == 2 ? 1.0 : 0.0}; };
    kernel::Frame f;
    f.origin = {at.X(), at.Y(), at.Z()};
    f.xDir = unit(u), f.yDir = unit(v);
    const gp_XYZ n = xyz(f.xDir).Crossed(xyz(f.yDir));
    f.normal = {n.X(), n.Y(), n.Z()};
    showPlanePreview(f, 3.0 * std::max(box->second, 5.0));
}

// Turns the bodies about a world axis, on top of the turn they had when the arc
// was grabbed. `degrees` is the value of the arc.
void MainWindow::turnBodies(const std::string& key, double degrees) {
    Json params;
    QString err;
    if (!panel_->currentParams(params, err)) return;
    const gp_XYZ about(key.back() == 'x', key.back() == 'y', key.back() == 'z');
    if (move_.turnKey != key) {
        gp_XYZ axis(0, 0, 1);
        for (std::size_t i = 0; i < 3 && params.contains("axis"); ++i)
            axis.SetCoord(static_cast<int>(i) + 1, evalNumber(params["axis"][i].is_string() ? params["axis"][i].get<std::string>() : params["axis"][i].dump()).value_or(0));
        if (axis.Modulus() < 1e-9) axis = gp_XYZ(0, 0, 1);
        move_.turnKey = key;
        move_.turnAxis = axis.Normalized();
        move_.turnAngle = evalAngleDeg(params.value("angle", std::string("0 deg"))).value_or(0);
        const double along = move_.turnAxis.Dot(about);
        move_.turnFrom = std::abs(along) > 1 - 1e-9 ? (along > 0 ? move_.turnAngle : -move_.turnAngle) : 0;
    }
    move_.turnNow = degrees;
    gp_XYZ axis = about;
    double angle = degrees;
    if (std::abs(move_.turnAngle) > 1e-9 && std::abs(move_.turnAxis.Dot(about)) < 1 - 1e-9) {
        const gp_Quaternion q = gp_Quaternion(gp_Vec(about), (degrees - move_.turnFrom) / kDeg) *
                                gp_Quaternion(gp_Vec(move_.turnAxis), move_.turnAngle / kDeg);
        gp_Vec v;
        q.GetVectorAndAngle(v, angle);
        angle *= kDeg;
        if (v.Magnitude() > 1e-9) axis = v.Normalized().XYZ();
    }
    for (int i = 0; i < 3; ++i) panel_->setVectorText("axis", i, QString::number(std::round(axis.Coord(i + 1) * 1e9) / 1e9 + 0.0, 'g', 9));
    panel_->setFieldText("angle", QString::number(std::round(angle * 1e6) / 1e6 + 0.0, 'g', 9) + " deg", false);
}

void MainWindow::showPointMarker(const std::optional<gp_XYZ>& at) {
    std::vector<occ::handle<AIS_InteractiveObject>> objs;
    if (at) {
        const Quantity_Color c(0.95, 0.45, 0.05, Quantity_TOC_sRGB);
        occ::handle<AIS_Point> p = new AIS_Point(new Geom_CartesianPoint(gp_Pnt(*at)));
        p->SetMarker(Aspect_TOM_BALL);
        p->SetColor(c);
        p->Attributes()->SetPointAspect(new Prs3d_PointAspect(Aspect_TOM_BALL, c, 3.0));
        p->SetZLayer(Graphic3d_ZLayerId_Topmost);
        objs.push_back(p);
        // Its coordinates beside it.
        occ::handle<AIS_TextLabel> l = new AIS_TextLabel();
        const QString text = QString("  %1; %2; %3 mm")
                                 .arg(QString::number(at->X(), 'f', 2), QString::number(at->Y(), 'f', 2),
                                      QString::number(at->Z(), 'f', 2));
        l->SetText(TCollection_ExtendedString(text.toUtf8().constData(), true));
        l->SetPosition(gp_Pnt(*at));
        l->SetColor(Quantity_Color(0.15, 0.2, 0.28, Quantity_TOC_sRGB));
        l->SetHeight(12 * viewport_->devicePixelRatioF());
        l->SetFont("Segoe UI");
        l->SetHJustification(Graphic3d_HTA_LEFT);
        l->SetVJustification(Graphic3d_VTA_BOTTOM);
        l->SetDisplayType(Aspect_TODT_SUBTITLE);
        l->SetColorSubTitle(Quantity_Color(1, 1, 1, Quantity_TOC_sRGB));
        l->SetZLayer(Graphic3d_ZLayerId_Topmost);
        objs.push_back(l);
    }
    viewport_->setOverlay("cmd-point", objs);
}

void MainWindow::showPlanePreview(const std::optional<kernel::Frame>& f, double size) {
    std::vector<occ::handle<AIS_InteractiveObject>> objs;
    if (f) {
        // About the size of the model, like the helper planes already made.
        if (size <= 0) {
            size = 60;
            for (const auto& b : model_.bodies()) {
                auto [lo, hi] = kernel::boundingBox(b);
                size = std::max(size, std::hypot(hi.x - lo.x, hi.y - lo.y, hi.z - lo.z));
            }
        }
        const gp_Ax3 ax(gp_Pnt(xyz(f->origin)), gp_Dir(xyz(f->normal)), gp_Dir(xyz(f->xDir)));
        const TopoDS_Shape face = BRepBuilderAPI_MakeFace(gp_Pln(ax), -size / 2, size / 2, -size / 2, size / 2).Face();
        const Quantity_Color c(0.95, 0.55, 0.10, Quantity_TOC_sRGB);
        occ::handle<AIS_Shape> a = new AIS_Shape(face);
        a->SetColor(c);
        const double clear = size > 0 && cmd_.type != "construction_plane" ? 0.82 : 0.6;  // a cutting plane lets the parts through
        a->SetTransparency(clear);
        a->Attributes()->SetFaceBoundaryDraw(true);
        a->Attributes()->SetFaceBoundaryAspect(new Prs3d_LineAspect(c, Aspect_TOL_DASH, 2.0));
        a->Attributes()->SetupOwnShadingAspect();
        a->Attributes()->ShadingAspect()->Aspect()->SetShadingModel(Graphic3d_TypeOfShadingModel_Unlit);
        a->Attributes()->ShadingAspect()->SetColor(c);
        a->Attributes()->ShadingAspect()->SetTransparency(clear);
        a->Attributes()->ShadingAspect()->Aspect()->SetPolygonOffsets(Aspect_POM_Fill, -1.0f, -4.0f);
        a->SetDisplayMode(AIS_Shaded);
        objs.push_back(a);
    }
    viewport_->setOverlay("cmd-plane", objs);
}

void MainWindow::applyHandleValue(const std::string& key, double value) {
    if (auto it = handleSetters_.find(key); it != handleSetters_.end()) {
        it->second(value);
        return;
    }
    if (auto dot = key.find('.'); dot != std::string::npos) {
        // A vector component, e.g. "translate.x".
        const int comp = key[dot + 1] - 'x';
        panel_->setVectorText(key.substr(0, dot), comp, QString::number(value, 'g', 6) + " mm");
    } else {
        panel_->setLengthValue(key, value);
    }
}

}  // namespace modeler::app
