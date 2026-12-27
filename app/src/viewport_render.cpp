// Render mode of the viewport: OCCT's path tracer on the graphics card, with a
// procedural studio environment, physically based materials, a floor and soft
// lights. Passes accumulate while the view is still; any change restarts them.
// SPDX-License-Identifier: MIT
#include "viewport.h"
#include "mesh_overlay.h"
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
#include <V3d_AmbientLight.hxx>
#include <V3d_DirectionalLight.hxx>
#include <V3d_Viewer.hxx>
#include <gp_Pln.hxx>

#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <cstring>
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

}  // namespace

void Viewport::setRenderMode(bool on) {
    if (!view_) initViewer();
    if (on == render_.on) return;
    render_.on = on;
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
        setAcceptDrops(true);
        if (!render_.timer) {
            render_.timer = new QTimer(this);
            render_.timer->setInterval(0);
            connect(render_.timer, &QTimer::timeout, this, &Viewport::renderTick);
        }
        applyRenderLook();
        applySurfaces();
        updateRenderFloor();
        render_.timer->start();
    } else {
        if (render_.timer) render_.timer->stop();
        if (!render_.floor.IsNull()) context_->Remove(render_.floor, false);
        render_.floor.Nullify();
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
    rp.Exposure = float(look.exposure + 0.9);  // the slider is centred on a bright studio exposure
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
    const gp_Dir toLight(std::cos(turn) * std::cos(elevation), std::sin(turn) * std::cos(elevation), std::sin(elevation));
    occ::handle<V3d_DirectionalLight> sun = new V3d_DirectionalLight(toLight.Reversed(), sunColor);
    sun->SetIntensity(float(intensity));
    sun->SetSmoothAngle(float(smooth));
    sun->SetCastShadows(true);
    viewer_->AddLight(sun);
    viewer_->SetLightOn();

    // Backdrop seen by the camera: matches the environment's horizon.
    if (look.environment == "contrast")
        view_->SetBgGradientColors(Quantity_Color(0.10, 0.10, 0.11, Quantity_TOC_sRGB),
                                   Quantity_Color(0.02, 0.02, 0.025, Quantity_TOC_sRGB), Aspect_GradientFillMethod_Vertical);
    else if (look.environment == "sunset")
        view_->SetBgGradientColors(Quantity_Color(0.45, 0.58, 0.80, Quantity_TOC_sRGB),
                                   Quantity_Color(0.98, 0.78, 0.60, Quantity_TOC_sRGB), Aspect_GradientFillMethod_Vertical);
    else
        view_->SetBgGradientColors(Quantity_Color(0.93, 0.93, 0.94, Quantity_TOC_sRGB),
                                   Quantity_Color(0.80, 0.80, 0.81, Quantity_TOC_sRGB), Aspect_GradientFillMethod_Vertical);
}

void Viewport::applySurfaces() {
    const SurfaceLook plastic;
    for (auto& s : shown_) {
        auto it = render_.surfaces.find(s.body.id);
        const SurfaceLook& look = it != render_.surfaces.end() ? it->second : plastic;
        s.ais->Attributes()->SetFaceBoundaryDraw(false);
        s.ais->SetMaterial(toMaterial(look));
        s.ais->SetTransparency(look.transmission > 0.5f ? 0.85 : 0.0);
        context_->Redisplay(s.ais, false);
    }
    applyDecorationSurfaces();
}

void Viewport::applyDecorationSurfaces() {
    if (!context_) return;
    auto layer = decorations_.find("texture");
    if (layer == decorations_.end()) return;
    const SurfaceLook plastic;
    for (auto& [bodyId, list] : layer->second) {
        std::optional<Graphic3d_MaterialAspect> material;
        if (render_.on) {
            auto it = render_.surfaces.find(bodyId);
            material = toMaterial(it != render_.surfaces.end() ? it->second : plastic);
        }
        for (auto& o : list) {
            auto mesh = occ::handle<MeshOverlay>::DownCast(o);
            if (mesh.IsNull() || (!material && !mesh->hasSurfaceMaterial())) continue;
            mesh->setSurfaceMaterial(material);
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
        s.ais = makeBodyPresentation(s.body.shape, false);
        context_->Display(s.ais, wireframe_ ? AIS_WireFrame : AIS_Shaded, 0, false);
        applySelectionMode(s.ais);
    }
    for (auto& [id, s] : erasedBodies_) s.ais = makeBodyPresentation(s.body.shape, false);
    applyBodyLooks();  // fresh presentations: hide the textured faces again
    applyDecorationSurfaces();
}

void Viewport::updateRenderFloor() {
    if (!render_.floor.IsNull()) context_->Remove(render_.floor, false);
    render_.floor.Nullify();
    if (!render_.on || !render_.look.floor || shown_.empty() || qEnvironmentVariableIsSet("NIVELEER_ENV_BACKGROUND")) return;
    Bnd_Box box;
    for (const auto& s : shown_) BRepBndLib::Add(s.body.shape, box);
    if (box.IsVoid()) return;
    double x0, y0, z0, x1, y1, z1;
    box.Get(x0, y0, z0, x1, y1, z1);
    const double size = std::max({x1 - x0, y1 - y0, z1 - z0, 1.0});
    const gp_Pnt centre((x0 + x1) / 2, (y0 + y1) / 2, z0 - size * 0.0005);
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
    ++render_.frames;
    try {
        view_->Invalidate();
        view_->Redraw();
    } catch (const Standard_Failure& e) {
        // A degenerate camera step (extreme zoom): skip this pass instead of
        // raising an error box for every frame; the next camera move fixes it.
        render_.frames = 0;
        if (!render_.failed) logError(QStringLiteral("Render pass skipped: %1").arg(QString::fromUtf8(e.what())));
        render_.failed = true;
        return;
    }
    render_.failed = false;
    if (render_.frames % 8 == 0 || render_.frames == render_.look.maxFrames)
        emit renderProgress(render_.frames, render_.look.maxFrames);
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

}  // namespace modeler::app
