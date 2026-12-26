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
#include <AIS_Shape.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <Graphic3d_AspectFillArea3d.hxx>
#include <Prs3d_LineAspect.hxx>
#include <Prs3d_ShadingAspect.hxx>
#include <gp_Ax3.hxx>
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

#include <cmath>
#include <numbers>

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
std::optional<std::pair<gp_XYZ, double>> MainWindow::bodiesCentre(const std::vector<std::string>& ids) const {
    double lo[3] = {1e300, 1e300, 1e300}, hi[3] = {-1e300, -1e300, -1e300};
    bool any = false;
    for (const auto& id : ids) {
        const kernel::Body* b = model_.body(id);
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
    if (type == "box") {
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
        // Arrows on the moved bodies (where they are now), not at the pivot.
        const auto pivot = vec("pivot", {}, false);
        const auto t = vec("translate", {}, false);
        const auto box = bodiesCentre(stringList(params, "bodies"));
        if (t && box) {
            const gp_XYZ at = box->first + *t;
            const char* keys[] = {"translate.x", "translate.y", "translate.z"};
            const gp_XYZ dirs[] = {gp_XYZ(1, 0, 0), gp_XYZ(0, 1, 0), gp_XYZ(0, 0, 1)};
            for (int i = 0; i < 3; ++i) add(keys[i], at, dirs[i], t->Coord(i + 1), -1e9);
            const auto axisVec = vec("axis", gp_XYZ(0, 0, 1), true);
            if (pivot && axisVec && axisVec->Modulus() > 1e-9)
                if (const auto a = angle("angle")) {
                    const gp_XYZ axis = axisVec->Normalized();
                    addAngle("angle", *pivot + *t, axis, perpendicular(axis), box->second + 10, *a, -360, 360);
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

void MainWindow::showPlanePreview(const std::optional<kernel::Frame>& f) {
    std::vector<occ::handle<AIS_InteractiveObject>> objs;
    if (f) {
        // About the size of the model, like the helper planes already made.
        double size = 60;
        for (const auto& b : model_.bodies()) {
            auto [lo, hi] = kernel::boundingBox(b);
            size = std::max(size, std::hypot(hi.x - lo.x, hi.y - lo.y, hi.z - lo.z));
        }
        const gp_Ax3 ax(gp_Pnt(xyz(f->origin)), gp_Dir(xyz(f->normal)), gp_Dir(xyz(f->xDir)));
        const TopoDS_Shape face = BRepBuilderAPI_MakeFace(gp_Pln(ax), -size / 2, size / 2, -size / 2, size / 2).Face();
        const Quantity_Color c(0.95, 0.55, 0.10, Quantity_TOC_sRGB);
        occ::handle<AIS_Shape> a = new AIS_Shape(face);
        a->SetColor(c);
        a->SetTransparency(0.6);
        a->Attributes()->SetFaceBoundaryDraw(true);
        a->Attributes()->SetFaceBoundaryAspect(new Prs3d_LineAspect(c, Aspect_TOL_DASH, 2.0));
        a->Attributes()->SetupOwnShadingAspect();
        a->Attributes()->ShadingAspect()->Aspect()->SetShadingModel(Graphic3d_TypeOfShadingModel_Unlit);
        a->Attributes()->ShadingAspect()->SetColor(c);
        a->Attributes()->ShadingAspect()->SetTransparency(0.6);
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
