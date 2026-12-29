// Render mode of the viewport: OCCT's path tracer on the graphics card, with a
// procedural studio environment, physically based materials, a floor and soft
// lights. Passes accumulate while the view is still; any change restarts them.
// SPDX-License-Identifier: MIT
#include "viewport.h"
#include "mesh_overlay.h"
#include "render_scenes.h"
#include "render_pose.h"
#include "theme.h"

#include "app_errors.h"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Wire.hxx>
#include <optional>
#include <gp_Circ.hxx>
#include <Bnd_Box.hxx>
#include <BRepBndLib.hxx>
#include <Graphic3d_BSDF.hxx>
#include <Graphic3d_MaterialAspect.hxx>
#include <Graphic3d_PBRMaterial.hxx>
#include <Graphic3d_TextureEnv.hxx>
#include <Image_PixMap.hxx>
#include <OpenGl_Context.hxx>
#include <OpenGl_GlCore11Fwd.hxx>
#include <OpenGl_GraphicDriver.hxx>
#include <V3d_AmbientLight.hxx>
#include <V3d_DirectionalLight.hxx>
#include <V3d_Viewer.hxx>
#include <gp_Pln.hxx>

#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <BRepGProp.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <map>
#include <TopoDS_Compound.hxx>
#include <BRep_Builder.hxx>
#include <QPolygonF>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <Poly_Triangulation.hxx>
#include <AIS_ColoredDrawer.hxx>
#include <AIS_ColoredShape.hxx>
#include <Prs3d_ShadingAspect.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <NCollection_IndexedMap.hxx>
#include <TopTools_ShapeMapHasher.hxx>

#include <QDragEnterEvent>
#include <QKeyEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>

namespace modeler::app {

namespace {

using Vec3f = NCollection_Vec3<float>;
using Vec4f = NCollection_Vec4<float>;
constexpr double kPi = std::numbers::pi;
const char* kSurfaceMime = "application/x-niveleer-surface";

Vec3f vec3(const float c[3]) { return Vec3f(c[0], c[1], c[2]); }

Graphic3d_MaterialAspect toMaterial(const Viewport::SurfaceLook& s) {
    Graphic3d_MaterialAspect m(Graphic3d_NameOfMaterial_UserDefined);
    const Quantity_Color c(s.color[0], s.color[1], s.color[2], Quantity_TOC_RGB);  // linear
    m.SetColor(c);
    m.SetSpecularColor(Quantity_Color(0.3, 0.3, 0.3, Quantity_TOC_RGB));
    m.SetShininess(float(1.0 - s.roughness));
    Graphic3d_PBRMaterial pbr;
    pbr.SetColor(c);
    pbr.SetMetallic(s.metallic);
    pbr.SetRoughness(std::max(0.02f, s.roughness));
    pbr.SetIOR(1.5f);
    m.SetPBRMaterial(pbr);

    Graphic3d_BSDF b;
    const float r = std::clamp(s.roughness, 0.0f, 1.0f);
    if (s.transmission > 0.5f) {
        b = Graphic3d_BSDF::CreateGlass(Vec3f(1.0f), vec3(s.color), 0.0f, 1.5f);
    } else if (s.metallic > 0.5f) {
        // Tinted reflection; Schlick's Fresnel with the colour as reflectance at normal incidence.
        b.Kd = Vec3f(0.0f);
        b.Ks = Vec4f(1.0f, 1.0f, 1.0f, r * r);  // the colour comes from the Fresnel term below
        b.FresnelBase = Graphic3d_Fresnel::CreateSchlick(vec3(s.color));
    } else {
        // Plastic, paint, ceramic, rubber: a coloured diffuse base under a clear dielectric coat.
        b.Kd = vec3(s.color);
        const float coat = s.clearcoat > 0.5f ? std::min(r, 0.04f) : r;
        b.Kc = Vec4f(1.0f, 1.0f, 1.0f, coat * coat);
        b.FresnelCoat = Graphic3d_Fresnel::CreateDielectric(1.5f);
    }
    b.Normalize();
    m.SetBSDF(b);
    if (s.transmission > 0.5f) m.SetTransparency(0.85f);  // rasterised fallback
    return m;
}

Viewport::SurfaceLook tinted(Viewport::SurfaceLook s, const Quantity_Color& c) {
    s.color[0] = float(c.Red()), s.color[1] = float(c.Green()), s.color[2] = float(c.Blue());  // linear
    return s;
}

// Equirectangular environment in linear HDR values, laid out the way OCCT's
// path tracer samples it: u = (atan2(y, x) + pi) / 2pi, v = acos(-z) / pi.
// `turn` is where the key soft box stands (radians around +Z).
occ::handle<Image_PixMap> makeEnvironment(const QString& kind, double turn) {
    const int W = 512, H = 256;
    occ::handle<Image_PixMap> img = new Image_PixMap();
    img->InitZero(Image_Format_RGBF, W, H);
    struct Box {
        double azimuth, elevation, halfWidth, halfHeight;  // radians
        Vec3f radiance;
    };
    Vec3f zenith, horizon, ground;
    std::vector<Box> boxes;
    if (kind == "soft") {
        zenith = Vec3f(1.25f, 1.25f, 1.28f);
        horizon = Vec3f(0.95f, 0.95f, 0.97f);
        ground = Vec3f(0.35f, 0.35f, 0.36f);
        boxes = {{0.0, 0.9, 0.9, 0.35, Vec3f(0.8f, 0.8f, 0.8f)}};
    } else if (kind == "contrast") {
        zenith = Vec3f(0.06f, 0.06f, 0.07f);
        horizon = Vec3f(0.03f, 0.03f, 0.035f);
        ground = Vec3f(0.015f, 0.015f, 0.015f);
        boxes = {{0.0, 0.45, 0.18, 0.55, Vec3f(9.0f, 9.0f, 9.0f)},
                 {kPi * 0.95, 0.35, 0.10, 0.50, Vec3f(5.0f, 5.0f, 5.5f)},
                 {kPi * 0.5, 1.25, 0.60, 0.10, Vec3f(3.0f, 3.0f, 3.0f)}};
    } else if (kind == "sunset") {
        zenith = Vec3f(0.35f, 0.50f, 0.85f);
        horizon = Vec3f(1.40f, 0.80f, 0.45f);
        ground = Vec3f(0.22f, 0.17f, 0.14f);
        boxes = {{0.0, 0.10, 0.06, 0.05, Vec3f(40.0f, 22.0f, 10.0f)}};
    } else if (kind == "product") {
        // Publication pictures: a dim room with a large soft key, a weak fill
        // and a bright rim strip, so the part's form reads in its shading.
        zenith = Vec3f(0.30f, 0.30f, 0.31f);
        horizon = Vec3f(0.20f, 0.20f, 0.21f);
        ground = Vec3f(0.06f, 0.06f, 0.06f);
        boxes = {{0.0, 0.62, 0.42, 0.32, Vec3f(7.0f, 7.0f, 6.9f)},       // key
                 {kPi * 0.55, 0.25, 0.30, 0.22, Vec3f(1.2f, 1.2f, 1.25f)},  // fill
                 {kPi * 1.1, 0.45, 0.10, 0.45, Vec3f(6.0f, 6.0f, 6.2f)}};  // rim strip
    } else {  // studio
        zenith = Vec3f(0.62f, 0.62f, 0.64f);
        horizon = Vec3f(0.36f, 0.36f, 0.37f);
        ground = Vec3f(0.14f, 0.14f, 0.14f);
        boxes = {{0.0, 0.50, 0.50, 0.34, Vec3f(5.0f, 5.0f, 5.0f)},        // key
                 {kPi * 0.62, 0.30, 0.35, 0.25, Vec3f(1.6f, 1.6f, 1.65f)},  // fill
                 {kPi * 1.15, 0.40, 0.12, 0.50, Vec3f(4.0f, 4.0f, 4.1f)},   // rim strip
                 {kPi * 0.5, 1.42, 1.60, 0.30, Vec3f(3.0f, 3.0f, 3.0f)}};  // overhead
    }
    for (int row = 0; row < H; ++row) {
        const double v = (row + 0.5) / H;
        const double psi = v * kPi;              // 0 = straight down
        const double elevation = psi - kPi / 2;  // -pi/2 .. pi/2
        float* line = reinterpret_cast<float*>(img->ChangeRow(row));
        for (int col = 0; col < W; ++col) {
            const double phi = (col + 0.5) / W * 2 * kPi - kPi;  // atan2(y, x)
            Vec3f c;
            if (elevation >= 0) {
                const float t = float(std::pow(elevation / (kPi / 2), 0.6));
                c = horizon * (1 - t) + zenith * t;
            } else {
                const float t = float(std::min(1.0, -elevation / 0.25));
                c = horizon * (1 - t) + ground * t;
            }
            for (const Box& b : boxes) {
                double da = std::remainder(phi - (turn + b.azimuth), 2 * kPi);
                const double de = elevation - b.elevation;
                // Soft-edged rectangle (in angle space, widened towards the poles).
                const double sx = std::abs(da) * std::cos(elevation) / b.halfWidth;
                const double sy = std::abs(de) / b.halfHeight;
                const double edge = std::max(sx, sy);
                if (edge < 1.15) {
                    const float w = float(std::clamp((1.15 - edge) / 0.3, 0.0, 1.0));
                    c += b.radiance * w;
                }
            }
            line[col * 3 + 0] = c.r();
            line[col * 3 + 1] = c.g();
            line[col * 3 + 2] = c.b();
        }
    }
    return img;
}

void removeAllLights(const occ::handle<V3d_Viewer>& viewer) {
    std::vector<occ::handle<Graphic3d_CLight>> all;
    for (const auto& l : viewer->DefinedLights()) all.push_back(l);
    for (const auto& l : all) viewer->DelLight(l);
}

// The backdrop of publication pictures: a mid slate grey under light parts,
// a light grey under dark ones, so the part always stands out.
Vec3f productBackdrop(float partLuminance) {
    if (partLuminance > 0.22f) return Vec3f(0.115f, 0.13f, 0.155f);
    if (partLuminance < 0.1f) return Vec3f(0.36f, 0.36f, 0.37f);  // exposed brighter, see applyRenderLook
    return Vec3f(0.62f, 0.62f, 0.63f);
}

}  // namespace

float Viewport::renderPartLuminance() const {
    // Linear luminance of the parts' colours, weighted by nothing: the average body.
    double sum = 0;
    int n = 0;
    for (const auto& s : shown_) {
        const SurfaceLook l = renderSurface(s.body.id);
        const double y = 0.2126 * l.color[0] + 0.7152 * l.color[1] + 0.0722 * l.color[2];
        sum += l.metallic > 0.5f ? std::min(y, 0.5) : (l.transmission > 0.5f ? 0.5 : y);
        ++n;
    }
    return n ? float(sum / n) : 0.6f;
}

void Viewport::setRenderMode(bool on) {
    if (!view_) initViewer();
    if (on == render_.on) return;
    render_.on = on;
    setMonitorSync(!on);
    // The navigator goes to the screen overlay while rendering: drawn after the
    // path traced picture and its tone mapping, it keeps its colours.
    for (auto& b : navBalls_) context_->SetZLayer(b.ais, on ? Graphic3d_ZLayerId_TopOSD : Graphic3d_ZLayerId_Topmost);
    for (auto& d : navDecor_) context_->SetZLayer(d, on ? Graphic3d_ZLayerId_TopOSD : Graphic3d_ZLayerId_Topmost);
    if (on) {
        clearSelection();
        render_.savedParams = view_->RenderingParams();
        render_.savedLights.clear();
        for (const auto& l : viewer_->DefinedLights())
            render_.savedLights.push_back(l);
        viewer_->DeactivateGrid();
        for (auto& a : scenery_) context_->Erase(a, false);
        context_->SetAutomaticHilight(false);  // a highlight would show up in the picture
        if (!render_.timer) {
            render_.timer = new QTimer(this);
            render_.timer->setInterval(0);
            connect(render_.timer, &QTimer::timeout, this, &Viewport::renderTick);
        }
        if (!render_.tool) render_.tool = makeSceneTool();
        if (!tool_) setTool(render_.tool);
        render_.frame = !render_.look.scene.isEmpty() || render_.look.placed;
        applyRenderLook();
        applySurfaces();
        updateRenderFloor();
        render_.timer->start();
    } else {
        if (render_.timer) render_.timer->stop();
        if (!render_.floor.IsNull()) context_->Remove(render_.floor, false);
        render_.floor.Nullify();
        for (auto& o : render_.scene) context_->Remove(o, false);
        render_.scene.clear();
        render_.sceneKey.clear();
        render_.picking = false;
        if (tool_ && tool_ == render_.tool) setTool(nullptr);
        if (!render_.savedCamera.IsNull()) {
            // The model goes back to where it is in the design, and so does the camera:
            // the user's last orbit when they moved it, else the modelling camera.
            const occ::handle<Graphic3d_Camera>& cam = view_->Camera();
            const occ::handle<Graphic3d_Camera>& aim = render_.aimedCamera;
            const double eps = 1e-6 * std::max(1.0, cam->Distance());
            const bool orbited = !aim.IsNull() && (cam->Eye().Distance(aim->Eye()) > eps || cam->Center().Distance(aim->Center()) > eps ||
                                                   cam->Up().Angle(aim->Up()) > 1e-6);
            if (orbited) {
                occ::handle<Graphic3d_Camera> c = new Graphic3d_Camera(cam);
                c->Transform(render_.placement.Inverted());
                const double height = c->ViewDimensions().Y();
                c->SetProjectionType(render_.savedCamera->ProjectionType());
                c->SetFOVy(render_.savedCamera->FOVy());
                if (c->IsOrthographic()) c->SetScale(height);
                cam->Copy(c);
            } else {
                cam->Copy(render_.savedCamera);
            }
            render_.savedCamera.Nullify();
        }
        render_.aimedCamera.Nullify();
        render_.placement = gp_Trsf();
        view_->ChangeRenderingParams() = render_.savedParams;
        view_->SetTextureEnv(occ::handle<Graphic3d_TextureEnv>());
        removeAllLights(viewer_);
        context_->SetAutomaticHilight(true);
        for (const auto& l : render_.savedLights) {
            viewer_->AddLight(l);
            viewer_->SetLightOn(l);
        }
        applyBackground();
        restoreSurfaces();
        applyGrid();
        render_.frames = 0;
    }
    view_->Invalidate();
    update();
}

void Viewport::setRenderLook(const RenderLook& look) {
    const RenderLook& old = render_.look;
    const ScenePlacement &a = old.placement, &b = look.placement;
    if (look.scene != old.scene || look.placed != old.placed || a.hasSide != b.hasSide ||
        (b.hasSide && (a.side[0] != b.side[0] || a.side[1] != b.side[1] || a.side[2] != b.side[2])))
        render_.frame = !look.scene.isEmpty() || look.placed;
    render_.look = look;
    if (!render_.on) return;
    applyRenderLook();
    updateRenderFloor();
    render_.frames = 0;
    if (render_.timer && !render_.timer->isActive()) render_.timer->start();
    view_->Invalidate();
    update();
}

void Viewport::setSurfaceLooks(const std::map<std::string, SurfaceLook>& looks) {
    render_.surfaces = looks;
    if (!render_.on) return;
    applySurfaces();
    render_.frames = 0;
    if (render_.timer && !render_.timer->isActive()) render_.timer->start();
    view_->Invalidate();
    update();
}

void Viewport::applyRenderLook() {
    const RenderLook& look = render_.look;
    const scenes::Info* sceneInfo = scenes::find(look.scene);
    Graphic3d_RenderingParams& rp = view_->ChangeRenderingParams();
    rp.Method = Graphic3d_RM_RAYTRACING;
    rp.IsGlobalIlluminationEnabled = true;
    rp.SamplesPerPixel = 1;
    rp.RaytracingDepth = 10;
    rp.IsShadowEnabled = true;
    rp.IsReflectionEnabled = true;
    rp.IsAntialiasingEnabled = true;
    rp.IsTransparentShadowEnabled = true;
    rp.UseEnvironmentMapBackground = qEnvironmentVariableIsSet("NIVELEER_ENV_BACKGROUND");  // the camera sees the backdrop gradient
    rp.CoherentPathTracingMode = false;
    rp.AdaptiveScreenSampling = false;
    rp.RadianceClampingValue = 12.0f;  // tames fireflies from the small bright boxes
    rp.ToneMappingMethod = Graphic3d_ToneMappingMethod_Filmic;
    rp.Exposure = float(look.exposure + 0.9 + (sceneInfo ? sceneInfo->exposure : 0.0));
    // A very dark part in a product shot: more light, so its faces still part from each other.
    if (look.environment == "product" && renderPartLuminance() < 0.1f) rp.Exposure += 1.0f;  // the slider is centred on a bright studio exposure
    rp.WhitePoint = 3.0f;
    rp.NbMsaaSamples = 0;

    // The key light stands to the left of the camera and above, turned by lightTurn.
    const gp_Dir viewDir = view_->Camera()->Direction();
    const double camAzimuth = std::atan2(-viewDir.Y(), -viewDir.X());  // from the target towards the camera
    const double turn = camAzimuth - 0.75 + look.lightTurn * kPi / 180.0;
    view_->SetTextureEnv(new Graphic3d_TextureEnv(makeEnvironment(look.environment, turn)));

    removeAllLights(viewer_);
    // Ambient light scales the environment for secondary rays (OCCT's convention).
    occ::handle<V3d_AmbientLight> ambient = new V3d_AmbientLight(Quantity_NOC_WHITE);
    ambient->SetIntensity(1.0f);
    viewer_->AddLight(ambient);
    // A sun-like key light gives crisp but soft-edged shadows on the floor.
    double elevation = 0.75, intensity = 2.8, smooth = 0.10;
    Quantity_Color sunColor(1.0, 0.98, 0.95, Quantity_TOC_RGB);
    if (look.environment == "soft") intensity = 0.6, smooth = 0.5;
    else if (look.environment == "contrast") intensity = 1.6, smooth = 0.06, elevation = 0.6;
    else if (look.environment == "sunset") intensity = 3.0, smooth = 0.03, elevation = 0.12,
                                           sunColor = Quantity_Color(1.0, 0.62, 0.32, Quantity_TOC_RGB);
    if (look.environment == "product") intensity = 4.5, smooth = 0.22, elevation = 0.85;  // a soft contact shadow
    if (sceneInfo && look.environment != "sunset" && look.environment != "contrast") {
        // A room blocks much of the sky: a stronger sun through a window gives the part its shadow.
        intensity = sceneInfo->sun;
        smooth = 0.07;
        elevation = sceneInfo->wall ? 0.85 : 0.75;
        if (look.environment == "soft") sunColor = Quantity_Color(1.0, 0.93, 0.84, Quantity_TOC_RGB);
    }
    const gp_Dir toLight(std::cos(turn) * std::cos(elevation), std::sin(turn) * std::cos(elevation), std::sin(elevation));
    occ::handle<V3d_DirectionalLight> sun = new V3d_DirectionalLight(toLight.Reversed(), sunColor);
    sun->SetIntensity(float(intensity));
    sun->SetSmoothAngle(float(smooth));
    sun->SetCastShadows(true);
    viewer_->AddLight(sun);
    viewer_->SetLightOn();

    // Backdrop seen by the camera: matches the environment's horizon.
    if (look.environment == "product") {
        const Vec3f b = productBackdrop(renderPartLuminance());
        const auto lin = [](float c, double k) { return std::clamp(double(c) * k, 0.0, 1.0); };
        view_->SetBgGradientColors(Quantity_Color(lin(b.r(), 1.15), lin(b.g(), 1.15), lin(b.b(), 1.15), Quantity_TOC_RGB),
                                   Quantity_Color(lin(b.r(), 0.8), lin(b.g(), 0.8), lin(b.b(), 0.8), Quantity_TOC_RGB),
                                   Aspect_GradientFillMethod_Vertical);
    } else if (look.environment == "contrast")
        view_->SetBgGradientColors(Quantity_Color(0.10, 0.10, 0.11, Quantity_TOC_sRGB),
                                   Quantity_Color(0.02, 0.02, 0.025, Quantity_TOC_sRGB), Aspect_GradientFillMethod_Vertical);
    else if (look.environment == "sunset")
        view_->SetBgGradientColors(Quantity_Color(0.45, 0.58, 0.80, Quantity_TOC_sRGB),
                                   Quantity_Color(0.98, 0.78, 0.60, Quantity_TOC_sRGB), Aspect_GradientFillMethod_Vertical);
    else
        view_->SetBgGradientColors(Quantity_Color(0.93, 0.93, 0.94, Quantity_TOC_sRGB),
                                   Quantity_Color(0.80, 0.80, 0.81, Quantity_TOC_sRGB), Aspect_GradientFillMethod_Vertical);
}

Viewport::SurfaceLook Viewport::renderSurface(const std::string& bodyId, const std::string& face) const {
    SurfaceLook look;
    look.tintable = true;  // the default plastic
    if (auto it = render_.surfaces.find(bodyId); it != render_.surfaces.end()) look = it->second;
    const auto model = looks_.find(bodyId);
    if (!look.tintable || model == looks_.end()) return look;
    const auto own = model->second.faceColors.find(face);
    if (own != model->second.faceColors.end()) return tinted(look, own->second);
    return model->second.hasColor ? tinted(look, model->second.color) : look;
}

void Viewport::applySurfaces() {
    for (auto& s : shown_) {
        const SurfaceLook look = renderSurface(s.body.id);
        s.ais->Attributes()->SetFaceBoundaryDraw(false);
        s.ais->SetMaterial(toMaterial(look));
        s.ais->SetTransparency(look.transmission > 0.5f ? 0.85 : 0.0);
        const auto model = looks_.find(s.body.id);
        if (auto cs = occ::handle<AIS_ColoredShape>::DownCast(s.ais); !cs.IsNull() && model != looks_.end())
            for (TopExp_Explorer ex(s.body.shape, TopAbs_FACE); ex.More(); ex.Next()) {
                const std::string name = kernel::nameOf(s.body, ex.Current());
                if (!model->second.hasColor && !model->second.faceColors.count(name)) continue;
                // Such a face draws with an aspect of its own (applyBodyLooks).
                const SurfaceLook own = renderSurface(s.body.id, name);
                const auto drawer = cs->CustomAspects(ex.Current());
                drawer->SetupOwnShadingAspect();
                drawer->ShadingAspect()->SetMaterial(toMaterial(own));
                drawer->ShadingAspect()->SetColor(Quantity_Color(own.color[0], own.color[1], own.color[2], Quantity_TOC_RGB));
            }
        context_->Redisplay(s.ais, false);
    }
    applyDecorationSurfaces();
}

void Viewport::applyDecorationSurfaces() {
    if (!context_) return;
    auto layer = decorations_.find("texture");
    if (layer == decorations_.end()) return;
    for (auto& [bodyId, list] : layer->second) {
        std::optional<Graphic3d_MaterialAspect> material;
        MeshOverlay::Tinted faces;
        if (render_.on) {
            const SurfaceLook look = renderSurface(bodyId);
            material = toMaterial(look);
            if (look.tintable) faces = [look](const Quantity_Color& c) { return toMaterial(tinted(look, c)); };
        }
        for (auto& o : list) {
            auto mesh = occ::handle<MeshOverlay>::DownCast(o);
            if (mesh.IsNull() || (!material && !mesh->hasSurfaceMaterial())) continue;
            mesh->setSurfaceMaterial(material, faces);
            if (context_->IsDisplayed(mesh)) context_->Redisplay(mesh, false);
        }
    }
}

std::size_t Viewport::decorationsWithMaterial(const std::string& layer) const {
    std::size_t n = 0;
    auto it = decorationsShown_.find(layer);
    if (it == decorationsShown_.end()) return 0;
    for (const auto& o : it->second) {
        auto mesh = occ::handle<MeshOverlay>::DownCast(o);
        if (!mesh.IsNull() && mesh->hasSurfaceMaterial()) ++n;
    }
    return n;
}

void Viewport::restoreSurfaces() {
    // Fresh presentations with the modelling look (colour, edges, selection modes).
    for (auto& s : shown_) {
        context_->Remove(s.ais, false);
        s.ais = makeBodyPresentation(s.body.shape);
        context_->Display(s.ais, wireframe_ ? AIS_WireFrame : AIS_Shaded, 0, false);
        applySelectionMode(s.ais);
    }
    for (auto& [id, s] : erasedBodies_) s.ais = makeBodyPresentation(s.body.shape);
    applyBodyLooks();  // fresh presentations: hide the textured faces again
    applyDecorationSurfaces();
}

void Viewport::updateRenderFloor() {
    if (!render_.floor.IsNull()) context_->Remove(render_.floor, false);
    render_.floor.Nullify();
    applyScenePlacement();
    updateRenderScene();
    // Aiming the camera (from updateRenderScene) may have built a sweep already:
    // drop it, or its handle would be lost and the sweep would stay in the view.
    if (!render_.floor.IsNull()) context_->Remove(render_.floor, false);
    render_.floor.Nullify();
    if (!render_.on || !render_.look.floor || shown_.empty() || qEnvironmentVariableIsSet("NIVELEER_ENV_BACKGROUND") ||
        scenes::find(render_.look.scene))
        return;
    const auto [x0, y0, z0, x1, y1, z1] = render_.box;
    if (x1 < x0) return;
    const double size = std::max({x1 - x0, y1 - y0, z1 - z0, 1.0});
    const gp_Pnt centre((x0 + x1) / 2, (y0 + y1) / 2, z0 - size * 0.0005);
    if (render_.look.environment == "product") {
        // A seamless sweep: the floor curves up into a wall behind the part,
        // turned to stand behind it whichever way the camera looks.
        const double d = 0.5 * std::hypot(x1 - x0, y1 - y0) + 1.2 * size, r = 2.5 * size, F = 14 * size, H = 14 * size,
                     W = 40 * size;
        const gp_Dir viewDir = view_->Camera()->Direction();
        double toCamera = std::atan2(-viewDir.Y(), -viewDir.X());
        if (std::hypot(viewDir.X(), viewDir.Y()) < 1e-3) toCamera = -kPi / 2;  // straight down: the wall stays at the back
        // Profile in the plane (u, z), u towards the camera.
        const gp_Pnt a(F, -W / 2, 0), b(-d, -W / 2, 0), m(-d - r * std::cos(kPi / 4), -W / 2, r * (1 - std::sin(kPi / 4))),
            c(-d - r, -W / 2, r), e(-d - r, -W / 2, H);
        BRepBuilderAPI_MakeWire wire;
        wire.Add(BRepBuilderAPI_MakeEdge(a, b).Edge());
        const GC_MakeArcOfCircle arc(b, m, c);
        if (!arc.IsDone()) return;
        wire.Add(BRepBuilderAPI_MakeEdge(arc.Value()).Edge());
        wire.Add(BRepBuilderAPI_MakeEdge(c, e).Edge());
        TopoDS_Shape sweep = BRepPrimAPI_MakePrism(wire.Wire(), gp_Vec(0, W, 0)).Shape();
        gp_Trsf turnT, moveT;
        turnT.SetRotation(gp::OZ(), toCamera);
        moveT.SetTranslation(gp_Vec(centre.XYZ()));
        sweep = BRepBuilderAPI_Transform(sweep, moveT * turnT, true).Shape();
        render_.floor = new AIS_Shape(sweep);
        SurfaceLook paper;
        const Vec3f tone = productBackdrop(renderPartLuminance());
        paper.color[0] = tone.r(), paper.color[1] = tone.g(), paper.color[2] = tone.b();
        paper.roughness = 0.95f;
        render_.floor->SetMaterial(toMaterial(paper));
        render_.floor->Attributes()->SetFaceBoundaryDraw(false);
        context_->Display(render_.floor, AIS_Shaded, -1, false);
        context_->Deactivate(render_.floor);
        return;
    }
    // A round floor 24 model sizes across: wide enough for the shadow and a far
    // horizon, small enough to keep the camera's depth range sane in close-ups.
    const gp_Circ rim(gp_Ax2(centre, gp::DZ()), size * 12);
    const TopoDS_Edge rimEdge = BRepBuilderAPI_MakeEdge(rim).Edge();
    const TopoDS_Wire rimWire = BRepBuilderAPI_MakeWire(rimEdge).Wire();
    const TopoDS_Face face = BRepBuilderAPI_MakeFace(rimWire, true).Face();
    render_.floor = new AIS_Shape(face);
    SurfaceLook floor;
    floor.color[0] = floor.color[1] = floor.color[2] = render_.look.environment == "contrast" ? 0.03f : 0.78f;
    floor.roughness = render_.look.environment == "contrast" ? 0.25f : 0.9f;
    render_.floor->SetMaterial(toMaterial(floor));
    render_.floor->Attributes()->SetFaceBoundaryDraw(false);
    context_->Display(render_.floor, AIS_Shaded, -1, false);
    context_->Deactivate(render_.floor);  // never picked
}

std::array<double, 12> Viewport::renderCameraKey() const {
    const occ::handle<Graphic3d_Camera>& cam = view_->Camera();
    const gp_Pnt e = cam->Eye(), c = cam->Center();
    const gp_Dir u = cam->Up();
    return {e.X(), e.Y(), e.Z(), c.X(), c.Y(), c.Z(), u.X(), u.Y(), u.Z(), cam->Scale(), double(width()), double(height())};
}

void Viewport::renderKick() {
    if (!render_.on || !view_) return;
    const auto key = renderCameraKey();
    if (key == render_.cameraKey && (!render_.timer || render_.timer->isActive())) return;
    if (key != render_.cameraKey) {
        render_.cameraKey = key;
        render_.frames = 0;
    }
    if (render_.timer && !render_.timer->isActive() && render_.frames < render_.look.maxFrames) render_.timer->start();
}

void Viewport::setMonitorSync(bool on) {
    const auto driver = occ::down_cast<OpenGl_GraphicDriver>(viewer_->Driver());
    if (!driver.IsNull()) driver->ChangeOptions().swapInterval = on ? 1 : 0;  // the window takes it at its next redraw
}

void Viewport::finishDrawing() {
    const auto driver = occ::down_cast<OpenGl_GraphicDriver>(viewer_->Driver());
    if (driver.IsNull()) return;
    const occ::handle<OpenGl_Context>& gl = driver->GetSharedContext(true);
    if (!gl.IsNull() && gl->core11fwd) gl->core11fwd->glFinish();
}

void Viewport::renderTick() {
    if (!render_.on || !view_) return;
    const auto key = renderCameraKey();
    if (key != render_.cameraKey) {
        render_.cameraKey = key;
        render_.frames = 0;
    }
    if (render_.frames >= render_.look.maxFrames) {
        render_.timer->stop();
        emit renderProgress(render_.frames, render_.look.maxFrames);
        return;
    }
    // As many passes as the graphics card manages in a short slice, then back to the
    // window's events, so orbiting and the panel stay quick. Each pass is waited for:
    // otherwise the driver queues them up and the view lags behind the mouse.
    constexpr qint64 kSliceMs = 12;
    QElapsedTimer slice;
    slice.start();
    try {
        do {
            ++render_.frames;
            view_->Invalidate();
            view_->Redraw();
            finishDrawing();
        } while (render_.frames < render_.look.maxFrames && slice.elapsed() < kSliceMs);
    } catch (const Standard_Failure& e) {
        // A degenerate camera step (extreme zoom): skip this pass instead of
        // raising an error box for every frame; the next camera move fixes it.
        render_.frames = 0;
        if (!render_.failed) logError(QStringLiteral("Render pass skipped: %1").arg(QString::fromUtf8(e.what())));
        render_.failed = true;
        return;
    }
    render_.failed = false;
    if (render_.frames >= render_.look.maxFrames || !render_.sinceProgress.isValid() || render_.sinceProgress.elapsed() >= 100) {
        render_.sinceProgress.start();
        emit renderProgress(render_.frames, render_.look.maxFrames);
    }
}

QImage Viewport::renderImage(int width, int height, int frames, const std::function<bool(int)>& progress) {
    if (!view_ || width <= 0 || height <= 0) return {};
    const bool wasOn = render_.on;
    if (!wasOn) setRenderMode(true);
    if (render_.timer) render_.timer->stop();
    occ::handle<Graphic3d_CView> cview = view_->View();
    occ::handle<Standard_Transient> fbo = cview->FBOCreate(width, height);
    if (fbo.IsNull()) {
        if (!wasOn) setRenderMode(false);
        return {};
    }
    // The picture shows the model only: the axis navigator stays out.
    for (auto& b : navBalls_) context_->Erase(b.ais, false);
    for (auto& a : navDecor_) context_->Erase(a, false);
    for (auto& l : navLabels_) context_->Erase(l.ais, false);
    const double aspect = view_->Camera()->Aspect();
    view_->Camera()->SetAspect(double(width) / height);
    cview->SetFBO(fbo);
    // Few passes (quick sets, tests): more samples in each, so the picture is
    // still lit through instead of a few bright specks on black.
    const int samplesBefore = view_->RenderingParams().SamplesPerPixel;
    view_->ChangeRenderingParams().SamplesPerPixel = std::clamp(64 / std::max(1, frames), 1, 16);
    bool failed = false;
    for (int i = 0; i < frames && !failed; ++i) {
        try {
            view_->Invalidate();
            view_->Redraw();
        } catch (const Standard_Failure& e) {
            logError(QStringLiteral("Render picture failed: %1").arg(QString::fromUtf8(e.what())));
            failed = true;
        }
        if (progress && !progress(i + 1)) break;
    }
    Image_PixMap pix;
    pix.InitZero(Image_Format_RGB, width, height);
    const bool ok = !failed && cview->BufferDump(pix, Graphic3d_BT_RGB);
    view_->ChangeRenderingParams().SamplesPerPixel = samplesBefore;
    cview->SetFBO(occ::handle<Standard_Transient>());
    cview->FBORelease(fbo);
    view_->Camera()->SetAspect(aspect);
    for (auto& b : navBalls_) context_->Display(b.ais, AIS_Shaded, 0, false);
    for (auto& a : navDecor_) context_->Display(a, AIS_Shaded, -1, false);
    for (auto& l : navLabels_) {
        context_->Display(l.ais, 0, -1, false);
        context_->SetDisplayPriority(l.ais, Graphic3d_DisplayPriority_Topmost);
    }
    render_.frames = 0;
    if (!wasOn) setRenderMode(false);
    else if (render_.timer) render_.timer->start();
    view_->Invalidate();
    update();
    if (!ok) return {};
    QImage img(width, height, QImage::Format_RGB888);
    for (int y = 0; y < height; ++y)
        std::memcpy(img.scanLine(y), pix.Row(std::size_t(y)), std::min<std::size_t>(pix.SizeRowBytes(), img.bytesPerLine()));
    return img;
}

std::string Viewport::bodyAt(const QPoint& pos) {
    if (!view_) return {};
    const double r = devicePixelRatioF();
    pickAt(NCollection_Vec2<int>(int(pos.x() * r), int(pos.y() * r)));
    std::string id;
    if (context_->HasDetected()) {
        const occ::handle<AIS_InteractiveObject> obj = context_->DetectedInteractive();
        for (const auto& s : shown_)
            if (s.ais == obj) id = s.body.id;
    }
    context_->ClearDetected(false);
    return id;
}

void Viewport::dragEnterEvent(QDragEnterEvent* e) {
    if (e->mimeData()->hasFormat(kSurfaceMime)) e->acceptProposedAction();
    else QWidget::dragEnterEvent(e);
}

void Viewport::dragMoveEvent(QDragMoveEvent* e) {
    if (!e->mimeData()->hasFormat(kSurfaceMime)) return QWidget::dragMoveEvent(e);
    // Accept only over a body, so the cursor tells where the material lands.
    if (!bodyAt(e->position().toPoint()).empty()) e->acceptProposedAction();
    else e->ignore();
}

void Viewport::dropEvent(QDropEvent* e) {
    if (!e->mimeData()->hasFormat(kSurfaceMime)) return QWidget::dropEvent(e);
    const std::string id = bodyAt(e->position().toPoint());
    if (id.empty()) return;
    e->acceptProposedAction();
    emit surfaceDropped(QString::fromUtf8(e->mimeData()->data(kSurfaceMime)), id);
}


void Viewport::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    // Back from a minimized window: the accumulated passes may be gone, so the
    // picture is built up again.
    if (render_.on) {
        render_.frames = 0;
        render_.cameraKey = {};
        renderKick();
    }
}

// ----- Demo scenes: the model placed on a table or a wall at its true size -----

namespace {

// The outward normal of a planar face, or nothing for a curved face.
std::optional<gp_Dir> planeNormal(const TopoDS_Face& face) {
    BRepAdaptor_Surface s(face, false);
    if (s.GetType() != GeomAbs_Plane) return std::nullopt;
    gp_Dir n = s.Plane().Axis().Direction();
    if (face.Orientation() == TopAbs_REVERSED) n.Reverse();
    return n;
}

// The side a model rests on when none was picked: the design's own pose when it
// stands, otherwise a stable face of the group's hull (render_pose.h). Cached:
// the placement is redone on every camera aim.
gp_Dir autoSide(const std::vector<TopoDS_Shape>& shapes, bool wall) {
    static std::vector<const void*> lastKey;
    static gp_Dir last = -gp::DZ();
    std::vector<const void*> key;
    for (const auto& sh : shapes) key.push_back(sh.TShape().get());
    key.push_back(wall ? &last : nullptr);
    if (key != lastKey) {
        last = pose::restingSide(shapes, wall).side;
        lastKey = key;
    }
    return last;
}

}  // namespace

void Viewport::applyScenePlacement() {
    const scenes::Info* info = scenes::find(render_.look.scene);
    const bool active = render_.on && (info || render_.look.placed) && !shown_.empty();
    std::vector<TopoDS_Shape> shapes;
    for (const auto& s : shown_)
        if (!s.body.shape.IsNull()) shapes.push_back(s.body.shape);
    gp_Trsf T;
    if (active && !shapes.empty()) {
        const ScenePlacement& p = render_.look.placement;
        const bool wall = info && info->wall;
        gp_Dir side = -gp::DZ();
        if (p.hasSide && gp_Vec(p.side[0], p.side[1], p.side[2]).Magnitude() > 1e-9) side = gp_Dir(p.side[0], p.side[1], p.side[2]);
        else side = autoSide(shapes, wall);
        // Turn the design so the side faces down (tables) or into the wall (+y),
        // keeping the design's own up (or +y) as up where it can.
        gp_Trsf R;
        if (!wall) {
            const gp_Dir up = side.Reversed();
            gp_Vec ref = gp_Vec(gp::DX()) - gp_Vec(up) * gp_Vec(gp::DX()).Dot(gp_Vec(up));
            if (ref.Magnitude() < 1e-6) ref = gp_Vec(gp::DY()) - gp_Vec(up) * gp_Vec(gp::DY()).Dot(gp_Vec(up));
            R.SetDisplacement(gp_Ax3(gp::Origin(), up, gp_Dir(ref)), gp_Ax3(gp::Origin(), gp::DZ(), gp::DX()));
            gp_Trsf spin;
            spin.SetRotation(gp::OZ(), p.turn * kPi / 180);
            R = spin * R;
        } else {
            gp_Vec up = gp_Vec(gp::DZ()) - gp_Vec(side) * gp_Vec(gp::DZ()).Dot(gp_Vec(side));
            if (up.Magnitude() < 1e-6) up = gp_Vec(gp::DY()) - gp_Vec(side) * gp_Vec(gp::DY()).Dot(gp_Vec(side));
            R.SetDisplacement(gp_Ax3(gp::Origin(), side, gp_Dir(up)), gp_Ax3(gp::Origin(), gp::DY(), gp::DZ()));
            gp_Trsf spin;
            spin.SetRotation(gp_Ax1(gp::Origin(), -gp::DY()), p.turn * kPi / 180);
            R = spin * R;
        }
        Bnd_Box b;
        const TopLoc_Location rl(R);
        for (const auto& sh : shapes) BRepBndLib::AddOptimal(sh.Moved(rl), b, true, false);
        double x0, y0, z0, x1, y1, z1;
        b.Get(x0, y0, z0, x1, y1, z1);
        const double hx = (x1 - x0) / 2, hy = (y1 - y0) / 2, hz = (z1 - z0) / 2;
        auto within = [](double v, double lo, double hi, double half) {
            return lo + half > hi - half ? (lo + hi) / 2 : std::clamp(v, lo + half, hi - half);
        };
        gp_Vec move;
        if (!info) {  // studio floor: centred over the origin, standing on z = 0
            move = gp_Vec(-(x0 + x1) / 2, -(y0 + y1) / 2, -z0);
        } else if (!wall) {
            const double cx = within(p.shiftX, info->x0, info->x1, hx);
            const double cy = within(-40 + p.shiftY, info->y0, info->y1, hy);
            move = gp_Vec(cx - (x0 + x1) / 2, cy - (y0 + y1) / 2, info->surfaceZ - z0);
        } else {
            const double cx = within(p.shiftX, info->x0, info->x1, hx);
            const double cz = within(info->mountZ + p.shiftY, info->y0, info->y1, hz);
            move = gp_Vec(cx - (x0 + x1) / 2, -y1, cz - (z0 + z1) / 2);
        }
        gp_Trsf M;
        M.SetTranslation(move);
        T = M * R;
    }
    render_.placement = T;
    Bnd_Box box;
    const TopLoc_Location loc(T);
    for (auto& s : shown_) {
        if (render_.on) {
            context_->SetLocation(s.ais, loc);
            placeDecorations(s.body.id);  // textured faces go with their body
        }
        if (!s.body.shape.IsNull()) {
            if (active) BRepBndLib::AddOptimal(s.body.shape.Moved(loc), box, true, false);
            else BRepBndLib::Add(s.body.shape, box);
        }
    }
    if (box.IsVoid()) render_.box = {0, 0, 0, -1, -1, -1};
    else {
        double x0, y0, z0, x1, y1, z1;
        box.Get(x0, y0, z0, x1, y1, z1);
        render_.box = {x0, y0, z0, x1, y1, z1};
    }
}

void Viewport::updateRenderScene() {
    const scenes::Info* info = render_.on ? scenes::find(render_.look.scene) : nullptr;
    const bool marks = render_.on && render_.look.overhangs && !shown_.empty();
    QString key;
    if (info || marks) {
        key = QStringLiteral("%1|%2|%3|%4|%5").arg(info ? info->id : QString()).arg(render_.look.references).arg(marks).arg(render_.look.overhangAngle).arg(renderPartLuminance() > 0.35f);
        for (double v : render_.box) key += QStringLiteral("|%1").arg(v, 0, 'f', 2);
        for (const auto& s : shown_) key += QString::fromStdString("|" + s.body.id) + QString::number(qulonglong(reinterpret_cast<quintptr>(s.body.shape.TShape().get())));
    }
    if (key.toStdString() != render_.sceneKey) {
        for (auto& o : render_.scene) context_->Remove(o, false);
        render_.scene.clear();
        render_.sceneKey = key.toStdString();
        if (info) {
            Bnd_Box model;
            const auto [x0, y0, z0, x1, y1, z1] = render_.box;
            if (x1 >= x0) model.Update(x0, y0, z0, x1, y1, z1);
            for (const auto& part : scenes::build(*info, model, render_.look.references, renderPartLuminance())) {
                occ::handle<AIS_Shape> ais = new AIS_Shape(part.shape);
                ais->SetMaterial(toMaterial(part.look));
                ais->Attributes()->SetFaceBoundaryDraw(false);
                context_->Display(ais, AIS_Shaded, -1, false);
                context_->Deactivate(ais);  // never picked
                render_.scene.push_back(ais);
            }
        }
        if (marks) {
            // Faces that look down more steeply than the overhang angle, off the
            // print bed: those are the parts that need support printed this way up.
            OverlayMesh mesh;
            const double limit = -std::sin(render_.look.overhangAngle * kPi / 180);
            const double bed = render_.box[2];
            const double size = std::max({render_.box[3] - render_.box[0], render_.box[4] - render_.box[1], render_.box[5] - render_.box[2], 1.0});
            const double lift = 0.03 + size * 2e-4, onBed = 0.2 + size * 1e-3;
            for (const auto& s : shown_) {
                if (s.body.shape.IsNull()) continue;
                for (TopExp_Explorer e(s.body.shape, TopAbs_FACE); e.More(); e.Next()) {
                    const TopoDS_Face f = TopoDS::Face(e.Current());
                    TopLoc_Location fl;
                    const occ::handle<Poly_Triangulation> tri = BRep_Tool::Triangulation(f, fl);
                    if (tri.IsNull()) continue;
                    const gp_Trsf t = render_.placement * fl.Transformation();
                    const bool reversed = f.Orientation() == TopAbs_REVERSED;
                    for (int i = 1; i <= tri->NbTriangles(); ++i) {
                        int n1, n2, n3;
                        tri->Triangle(i).Get(n1, n2, n3);
                        if (reversed) std::swap(n2, n3);
                        const gp_Pnt p1 = tri->Node(n1).Transformed(t), p2 = tri->Node(n2).Transformed(t), p3 = tri->Node(n3).Transformed(t);
                        gp_Vec n = gp_Vec(p1, p2).Crossed(gp_Vec(p1, p3));
                        if (n.Magnitude() < 1e-12) continue;
                        n.Normalize();
                        if (n.Z() > limit) continue;
                        if (p1.Z() < bed + onBed && p2.Z() < bed + onBed && p3.Z() < bed + onBed) continue;
                        const auto base = std::uint32_t(mesh.positions.size() / 3);
                        for (const gp_Pnt& p : {p1, p2, p3}) {
                            const gp_Pnt q = p.Translated(n * lift);
                            mesh.positions.insert(mesh.positions.end(), {float(q.X()), float(q.Y()), float(q.Z())});
                            mesh.normals.insert(mesh.normals.end(), {float(n.X()), float(n.Y()), float(n.Z())});
                        }
                        mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2});
                    }
                }
            }
            if (!mesh.empty()) {
                SurfaceLook red;
                red.color[0] = 0.75f, red.color[1] = 0.03f, red.color[2] = 0.02f;
                red.roughness = 0.5f;
                occ::handle<MeshOverlay> m = new MeshOverlay(std::move(mesh), Quantity_Color(0.85, 0.1, 0.08, Quantity_TOC_sRGB), 0.0, true);
                Graphic3d_MaterialAspect mark = toMaterial(red);
                // Self-lit, so the marks stay red on undersides in the shade.
                Graphic3d_BSDF glow = mark.BSDF();
                glow.Le = Vec3f(0.55f, 0.03f, 0.02f);
                mark.SetBSDF(glow);
                m->setSurfaceMaterial(mark);
                context_->Display(m, 1, -1, false);
                context_->Deactivate(m);
                render_.scene.push_back(m);
            }
        }
    }
    if (render_.on && render_.frame) {
        render_.frame = false;
        aimRenderCamera(RenderShot::Scene);
    }
}

void Viewport::fitModel() {
    const auto [x0, y0, z0, x1, y1, z1] = render_.box;
    if (!render_.on || x1 < x0) return fitAll();
    fitBox(gp_Pnt(x0, y0, z0), gp_Pnt(x1, y1, z1));
}

void Viewport::aimRenderCamera(RenderShot shot, double aspect, double turn) {
    if (!view_) return;
    if (render_.savedCamera.IsNull()) render_.savedCamera = new Graphic3d_Camera(view_->Camera());
    const auto [x0, y0, z0, x1, y1, z1] = render_.box;
    if (x1 < x0) return;
    const gp_Pnt c((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2);
    const double radius = std::max(0.5 * std::sqrt((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0) + (z1 - z0) * (z1 - z0)), 12.0);
    const scenes::Info* info = scenes::find(render_.look.scene);
    auto dirFrom = [](double azimuthDeg, double elevationDeg) {
        // Azimuth 0 looks from the front (-y); positive moves the camera to the left (-x).
        const double a = azimuthDeg * kPi / 180, e = elevationDeg * kPi / 180;
        return gp_Vec(-std::sin(a) * std::cos(e), -std::cos(a) * std::cos(e), std::sin(e));
    };
    gp_Vec toEye;
    gp_Dir up = gp::DZ();
    double fill = 0.62;
    switch (shot) {
    case RenderShot::Scene:
        if (info && info->wall) toEye = dirFrom(24, 9), fill = 0.55;
        else if (info) toEye = dirFrom(32, 27), fill = 0.55;
        else toEye = dirFrom(35, 24);
        break;
    case RenderShot::Iso: toEye = dirFrom(40, 30); break;
    case RenderShot::Front: toEye = dirFrom(0, 8); break;
    case RenderShot::Back: toEye = dirFrom(180, 8); break;
    case RenderShot::Top: toEye = gp_Vec(0, -1e-3, 1); up = gp::DY(); break;
    case RenderShot::Low: toEye = dirFrom(35, 2); break;
    }
    if (turn != 0) toEye.Rotate(gp::OZ(), turn * kPi / 180);
    const occ::handle<Graphic3d_Camera>& cam = view_->Camera();
    const double fov = 30;
    const double a = aspect > 0 ? aspect : (height() > 0 ? double(width()) / height() : 1.0);
    const double halfV = fov / 2 * kPi / 180, halfH = std::atan(std::tan(halfV) * a);
    const double dist = radius / (fill * std::tan(std::min(halfV, halfH)));
    cam->SetProjectionType(Graphic3d_Camera::Projection_Perspective);
    cam->SetFOVy(fov);
    cam->SetCenter(c);
    gp_Pnt eye = c.Translated(gp_Vec(toEye).Normalized() * dist);
    if (shot == RenderShot::Low) eye.SetZ(z0 + std::max(1.0, 0.03 * (z1 - z0)));  // looks up at the undersides
    cam->SetEye(eye);
    cam->SetUp(up);
    cam->OrthogonalizeUp();
    view_->AutoZFit();
    render_.aimedCamera = new Graphic3d_Camera(cam);
    if (render_.on) {
        applyRenderLook();  // the light follows the camera
        if (render_.look.environment == "product") updateRenderFloor();  // and so does the sweep
    }
    render_.frames = 0;
    view_->Invalidate();
    update();
}

void Viewport::startScenePick(bool on) {
    render_.picking = on && render_.on;
    if (render_.picking) setCursor(Qt::CrossCursor);
    else unsetCursor();
}

bool Viewport::pickSceneSide(const QPointF& pos) {
    if (!view_ || !render_.on) return false;
    const double r = devicePixelRatioF();
    double x, y, z, dx, dy, dz;
    view_->ConvertWithProj(int(pos.x() * r), int(pos.y() * r), x, y, z, dx, dy, dz);
    // The ray in design coordinates: the model is shown moved by the placement.
    const gp_Trsf back = render_.placement.Inverted();
    const gp_Lin ray(gp_Pnt(x, y, z).Transformed(back), gp_Dir(dx, dy, dz).Transformed(back));
    double best = std::numeric_limits<double>::max();
    std::optional<gp_Dir> side;
    for (const auto& s : shown_) {
        IntCurvesFace_ShapeIntersector hit;
        hit.Load(s.body.shape, 1e-4);
        hit.Perform(ray, -1e9, 1e9);
        if (!hit.IsDone()) continue;
        for (int i = 1; i <= hit.NbPnt(); ++i) {
            if (hit.WParameter(i) >= best) continue;
            best = hit.WParameter(i);
            side = planeNormal(hit.Face(i));  // nothing for a curved face: it cannot stand on it
        }
    }
    startScenePick(false);
    if (!side) return false;
    ScenePlacement& p = render_.look.placement;
    p.hasSide = true;
    p.side[0] = side->X(), p.side[1] = side->Y(), p.side[2] = side->Z();
    p.turn = 0;
    p.shiftX = p.shiftY = 0;
    render_.frame = true;
    updateRenderFloor();
    render_.frames = 0;
    if (render_.timer && !render_.timer->isActive()) render_.timer->start();
    if (scenePlacementEdited) scenePlacementEdited(p, true);
    view_->Invalidate();
    update();
    return true;
}

// Mouse input in render mode: a click while picking chooses the side the
// model stands on; dragging the model moves it over the table or up the wall,
// Shift+drag turns it. A press released in place is an ordinary click.
class SceneDragTool final : public QObject, public ViewportTool {
public:
    explicit SceneDragTool(Viewport* v) : QObject(v), v_(v) {}

    bool mousePress(const QPointF& pos, Qt::MouseButton button, Qt::KeyboardModifiers mods) override {
        if (!v_->render_.on || button != Qt::LeftButton) return false;
        if (v_->render_.picking) {
            if (!v_->pickSceneSide(pos) && v_->scenePlacementEdited) v_->scenePlacementEdited(v_->render_.look.placement, true);
            return true;
        }
        if (!scenes::find(v_->render_.look.scene) || (mods & Qt::ControlModifier)) return false;
        if (v_->bodyAt(pos.toPoint()).empty()) return false;
        pressed_ = true;
        dragging_ = false;
        press_ = pos;
        mods_ = mods;
        start_ = v_->render_.look.placement;
        planePoint(pos, from_);
        return true;
    }

    bool mouseMove(const QPointF& pos, Qt::MouseButtons buttons, Qt::KeyboardModifiers) override {
        if (!pressed_) return false;
        if (!(buttons & Qt::LeftButton)) {
            pressed_ = dragging_ = false;
            return false;
        }
        if (!dragging_ && (pos - press_).manhattanLength() < 5) return true;
        if (!dragging_) {
            dragging_ = true;
            v_->setCursor(mods_ & Qt::ShiftModifier ? Qt::SizeHorCursor : Qt::ClosedHandCursor);
        }
        Viewport::ScenePlacement p = start_;
        if (mods_ & Qt::ShiftModifier) {
            p.turn = std::remainder(start_.turn + (pos.x() - press_.x()) * 0.6, 360.0);
        } else {
            gp_Pnt to;
            if (!planePoint(pos, to)) return true;
            const bool wall = scenes::find(v_->render_.look.scene)->wall;
            p.shiftX = start_.shiftX + (to.X() - from_.X());
            p.shiftY = start_.shiftY + (wall ? to.Z() - from_.Z() : to.Y() - from_.Y());
        }
        v_->render_.look.placement = p;
        v_->applyScenePlacement();  // the scene follows on release
        v_->render_.frames = 0;
        if (v_->render_.timer && !v_->render_.timer->isActive()) v_->render_.timer->start();
        if (v_->scenePlacementEdited) v_->scenePlacementEdited(p, false);
        v_->view_->Invalidate();
        v_->update();
        return true;
    }

    bool mouseRelease(const QPointF& pos, Qt::MouseButton button, Qt::KeyboardModifiers) override {
        if (!pressed_ || button != Qt::LeftButton) return false;
        pressed_ = false;
        if (dragging_) {
            dragging_ = false;
            v_->unsetCursor();
            // The shift as the model really stands (kept on the table or the wall).
            v_->updateRenderFloor();
            if (v_->scenePlacementEdited) v_->scenePlacementEdited(v_->render_.look.placement, true);
            v_->view_->Invalidate();
            v_->update();
        } else {
            v_->replayClick(press_, mods_);
        }
        (void)pos;
        return true;
    }

    bool keyPress(QKeyEvent* e) override {
        if (e->key() != Qt::Key_Escape || !v_->render_.picking) return false;
        v_->startScenePick(false);
        if (v_->scenePlacementEdited) v_->scenePlacementEdited(v_->render_.look.placement, true);
        return true;
    }

private:
    // The point under the mouse on the table top, or on the wall.
    bool planePoint(const QPointF& pos, gp_Pnt& out) const {
        const scenes::Info* info = scenes::find(v_->render_.look.scene);
        if (!info) return false;
        const double r = v_->devicePixelRatioF();
        double x, y, z, dx, dy, dz;
        v_->view_->ConvertWithProj(int(pos.x() * r), int(pos.y() * r), x, y, z, dx, dy, dz);
        const gp_Vec d(dx, dy, dz);
        const gp_Pnt o(x, y, z);
        const gp_Vec n = info->wall ? gp_Vec(0, 1, 0) : gp_Vec(0, 0, 1);
        const double level = info->wall ? 0.0 : info->surfaceZ;
        const double denom = d.Dot(n);
        if (std::abs(denom) < 1e-9) return false;
        const double t = (level - gp_Vec(o.XYZ()).Dot(n)) / denom;
        out = o.Translated(d * t);
        return true;
    }

    Viewport* v_;
    bool pressed_ = false, dragging_ = false;
    QPointF press_;
    Qt::KeyboardModifiers mods_;
    Viewport::ScenePlacement start_;
    gp_Pnt from_;
};

ViewportTool* Viewport::makeSceneTool() { return new SceneDragTool(this); }

void Viewport::restoreCamera(const occ::handle<Graphic3d_Camera>& camera, const occ::handle<Graphic3d_Camera>& aimed) {
    if (!view_ || camera.IsNull()) return;
    view_->Camera()->Copy(camera);
    if (!aimed.IsNull()) render_.aimedCamera = new Graphic3d_Camera(aimed);
    render_.frames = 0;
    view_->Invalidate();
    update();
}

std::vector<QPolygonF> Viewport::renderEdgeLines(const QSize& size) const {
    std::vector<QPolygonF> lines;
    if (!view_ || shown_.empty() || size.isEmpty()) return lines;
    // The camera as it took the picture (renderImage sets the picture's aspect).
    occ::handle<Graphic3d_Camera> cam = new Graphic3d_Camera(view_->Camera());
    cam->SetAspect(double(size.width()) / size.height());
    const gp_Pnt eye = cam->Eye();
    BRep_Builder bb;
    TopoDS_Compound all;
    bb.MakeCompound(all);
    const TopLoc_Location loc(render_.placement);
    for (const auto& s : shown_)
        if (!s.body.shape.IsNull()) bb.Add(all, s.body.shape.Moved(loc));
    Bnd_Box box;
    BRepBndLib::Add(all, box);
    if (box.IsVoid()) return lines;
    const double tol = 2e-3 * std::sqrt(box.SquareExtent());
    // Faces the view has not meshed yet (outlines come from the mesh).
    BRepMesh_IncrementalMesh(all, 1e-3 * std::sqrt(box.SquareExtent()), false, 0.3);
    IntCurvesFace_ShapeIntersector hit;
    hit.Load(all, 1e-4);
    // Seen from the eye when nothing of the model lies in between.
    const double slack = tol;
    auto visible = [&](const gp_Pnt& p) {
        const gp_Vec d(eye, p);
        const double len = d.Magnitude();
        if (len <= slack) return true;
        hit.Perform(gp_Lin(eye, gp_Dir(d)), 0, len - tol);
        if (!hit.IsDone()) return true;
        for (int i = 1; i <= hit.NbPnt(); ++i)
            if (hit.Pnt(i).Distance(p) > slack) return false;
        return true;
    };
    auto px = [&](const gp_Pnt& p) {
        const gp_Pnt n = cam->Project(p);
        return QPointF((n.X() + 1) / 2 * size.width(), (1 - n.Y()) / 2 * size.height());
    };
    // A 3D polyline drawn where it is seen, cut where it goes behind the model.
    auto add = [&](const std::vector<gp_Pnt>& pts) {
        QPolygonF cur;
        auto flush = [&] {
            if (cur.size() >= 2) lines.push_back(cur);
            cur.clear();
        };
        for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
            const QPointF a = px(pts[i]), b = px(pts[i + 1]);
            const int steps = std::clamp(int(std::hypot(b.x() - a.x(), b.y() - a.y()) / 6), 1, 64);
            for (int k = (i == 0 ? 0 : 1); k <= steps; ++k) {
                const double t = double(k) / steps;
                const gp_Pnt p(pts[i].XYZ() * (1 - t) + pts[i + 1].XYZ() * t);
                if (visible(p)) cur << px(p);
                else flush();
            }
        }
        flush();
    };
    // Sharp edges: where two faces meet at an angle, and free edges.
    NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher> edgeFaces;
    TopExp::MapShapesAndAncestors(all, TopAbs_EDGE, TopAbs_FACE, edgeFaces);
    for (int i = 1; i <= edgeFaces.Extent(); ++i) {
        const TopoDS_Edge e = TopoDS::Edge(edgeFaces.FindKey(i));
        if (BRep_Tool::Degenerated(e)) continue;
        const auto& faces = edgeFaces(i);
        if (faces.Extent() == 2) {
            const TopoDS_Face f1 = TopoDS::Face(faces.First()), f2 = TopoDS::Face(faces.Last());
            if (f1.IsSame(f2)) continue;  // a seam
            if (BRep_Tool::Continuity(e, f1, f2) >= GeomAbs_G1) continue;  // a smooth join
        }
        try {
            BRepAdaptor_Curve c(e);
            const double a = c.FirstParameter(), b = c.LastParameter();
            const int n = c.GetType() == GeomAbs_Line ? 1 : 32;
            std::vector<gp_Pnt> pts;
            for (int k = 0; k <= n; ++k) pts.push_back(c.Value(a + (b - a) * k / n));
            add(pts);
        } catch (const Standard_Failure&) {
        }
    }
    // Outlines of curved faces: mesh edges between triangles turned towards and away from the eye.
    for (TopExp_Explorer ex(all, TopAbs_FACE); ex.More(); ex.Next()) {
        const TopoDS_Face f = TopoDS::Face(ex.Current());
        if (BRepAdaptor_Surface(f, false).GetType() == GeomAbs_Plane) continue;
        TopLoc_Location fl;
        const auto tri = BRep_Tool::Triangulation(f, fl);
        if (tri.IsNull()) continue;
        const gp_Trsf t = fl.Transformation();
        const bool flip = f.Orientation() == TopAbs_REVERSED;
        const BRepAdaptor_Surface surf(f, false);
        std::map<std::pair<int, int>, std::pair<int, gp_Vec>> seen;  // edge -> facing and normal of its first triangle
        // Nodes at the same place count as one (some meshes repeat them per triangle).
        std::vector<int> same(tri->NbNodes() + 1);
        {
            std::map<std::array<long long, 3>, int> at;
            const double q = 1e-5 * std::sqrt(box.SquareExtent());
            for (int k = 1; k <= tri->NbNodes(); ++k) {
                const gp_Pnt p = tri->Node(k);
                same[k] = at.emplace(std::array<long long, 3>{std::llround(p.X() / q), std::llround(p.Y() / q), std::llround(p.Z() / q)}, k).first->second;
            }
        }
        for (int k = 1; k <= tri->NbTriangles(); ++k) {
            int n1, n2, n3;
            tri->Triangle(k).Get(n1, n2, n3);
            n1 = same[n1], n2 = same[n2], n3 = same[n3];
            const gp_Pnt p1 = tri->Node(n1).Transformed(t), p2 = tri->Node(n2).Transformed(t), p3 = tri->Node(n3).Transformed(t);
            gp_Vec nrm = gp_Vec(p1, p2).Crossed(gp_Vec(p1, p3));
            if (flip) nrm.Reverse();
            const gp_Pnt mid((p1.XYZ() + p2.XYZ() + p3.XYZ()) / 3);
            const int facing = nrm.Dot(gp_Vec(mid, eye)) > 0 ? 1 : -1;
            for (auto [u, v] : {std::pair{n1, n2}, std::pair{n2, n3}, std::pair{n3, n1}}) {
                const std::pair<int, int> key(std::min(u, v), std::max(u, v));
                auto it = seen.find(key);
                if (it == seen.end()) {
                    seen.emplace(key, std::pair{facing, nrm});
                } else {
                    if (it->second.first != facing) {
                        // Tested a little off the surface: the mesh edge lies just behind the
                        // true outline, so a ray to the edge itself would graze the part.
                        // Off the material side (the face's true normal): an outline of an inner
                        // wall then stays hidden behind the wall.
                        const gp_Pnt a = tri->Node(key.first).Transformed(t), b = tri->Node(key.second).Transformed(t);
                        auto offSurface = [&](int node, const gp_Pnt& p) {
                            gp_Vec n;
                            if (tri->HasUVNodes()) {
                                gp_Pnt q;
                                gp_Vec du, dv;
                                const gp_Pnt2d uv = tri->UVNode(node);
                                surf.D1(uv.X(), uv.Y(), q, du, dv);
                                n = du.Crossed(dv);  // the adaptor already applies the face's place
                                if (f.Orientation() == TopAbs_REVERSED) n.Reverse();
                            }
                            if (n.Magnitude() < 1e-12) return p;
                            return p.Translated(n.Normalized() * (6 * tol));
                        };
                        const bool va = visible(offSurface(key.first, a)), vb = va && visible(offSurface(key.second, b));
                        if (va && vb) lines.push_back(QPolygonF{px(a), px(b)});
                    }
                    seen.erase(it);
                }
            }
        }
    }
    return lines;
}

}  // namespace modeler::app
