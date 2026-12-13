// SPDX-License-Identifier: AGPL-3.0-or-later
#include "OffscreenRenderer.h"
#include <QSettings>

#include "Renderer.h"
#include "core/Components.h"
#include "io/ImageUtil.h"

#include <QCoreApplication>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QSurfaceFormat>

#include <cmath>
#include <cstring>
#include <map>
#include <tuple>

namespace forma {

namespace {

// A smooth sphere whose texture is projected along the viewing direction, so a
// tile shows on it without seams.
Mesh ballMesh(const Vec3& towardsCamera) {
    constexpr int kRings = 24, kSegs = 40;
    Mesh m;
    std::vector<std::vector<Id>> vs(kRings + 1, std::vector<Id>(kSegs));
    for (int r = 0; r <= kRings; ++r)
        for (int s = 0; s < kSegs; ++s) {
            const double th = kPi * r / kRings, ph = 2 * kPi * s / kSegs;
            if ((r == 0 || r == kRings) && s > 0) {
                vs[r][s] = vs[r][0];
                continue;
            }
            vs[r][s] = m.addVertexRaw(Vec3(std::sin(th) * std::cos(ph), std::sin(th) * std::sin(ph), std::cos(th)));
        }
    for (int r = 0; r < kRings; ++r)
        for (int s = 0; s < kSegs; ++s) {
            const int s2 = (s + 1) % kSegs;
            std::vector<Id> loop;
            if (r == 0) loop = {vs[0][0], vs[1][s], vs[1][s2]};
            else if (r == kRings - 1) loop = {vs[r][s], vs[kRings][0], vs[r][s2]};
            else loop = {vs[r][s], vs[r + 1][s], vs[r + 1][s2], vs[r][s2]};
            for (size_t i = 0; i < loop.size(); ++i) {
                const Id e = m.addEdgeRaw(loop[i], loop[(i + 1) % loop.size()]);
                m.edges[e].soft = m.edges[e].smooth = true;
            }
            Vec3 c;
            for (Id v : loop) c += m.pos(v);
            const Id f = m.addFaceRaw(loop, {}, (c / (double)loop.size()).normalized());
            if (f != kNone) {
                m.faces[f].front.material = 0;
                m.faces[f].back.material = 0;
                m.faces[f].front.axis = towardsCamera;
                m.faces[f].back.axis = towardsCamera;
            }
        }
    m.touch();
    return m;
}

// A face's planar texture map that puts uv[i] at corner p[i] (the first three corners decide; quads come close).
TexMap mapThrough(const Vec3 p[3], const Vec2 uv[3]) {
    TexMap t;
    const Vec3 e1 = p[1] - p[0], e2 = p[2] - p[0];
    const Vec2 d1{uv[1].x - uv[0].x, uv[1].y - uv[0].y}, d2{uv[2].x - uv[0].x, uv[2].y - uv[0].y};
    const double a = e1.dot(e1), b = e1.dot(e2), c = e2.dot(e2);
    const double det = a * c - b * b;
    if (std::fabs(det) < 1e-18) return t;
    // U = x e1 + y e2 with e1.U = d1.x, e2.U = d2.x (and V the same for .y)
    auto solve = [&](double r1, double r2) {
        const double x = (r1 * c - r2 * b) / det, y = (a * r2 - b * r1) / det;
        return e1 * x + e2 * y;
    };
    t.u = solve(d1.x, d2.x);
    t.v = solve(d1.y, d2.y);
    // the origin: (p0 - o).U = uv0.x and (p0 - o).V = uv0.y, with p0 - o = al e1 + be e2
    const double det2 = d1.x * d2.y - d2.x * d1.y;
    if (std::fabs(det2) < 1e-18) return t;
    const double al = (uv[0].x * d2.y - d2.x * uv[0].y) / det2, be = (d1.x * uv[0].y - uv[0].x * d1.y) / det2;
    t.origin = p[0] - (e1 * al + e2 * be);
    t.valid = true;
    return t;
}

// The preview shape: quads (or triangles) with their uv per corner, turned by `rot`.
Mesh previewMesh(const MaterialView& view) {
    struct Quad {
        std::vector<Vec3> p;
        std::vector<Vec2> uv;
        bool smooth = true;
    };
    std::vector<Quad> quads;
    const double T = std::max(view.tiles, 0.01);
    if (view.shape == MaterialView::Sphere || view.shape == MaterialView::Cylinder) {
        const bool cyl = view.shape == MaterialView::Cylinder;
        const int rings = cyl ? 1 : 32, segs = 48;
        auto at = [&](int r, int s) {
            const double ph = 2 * kPi * s / segs;
            if (cyl) return Vec3(0.8 * std::cos(ph), 0.8 * std::sin(ph), r == 0 ? 0.9 : -0.9);
            const double th = kPi * r / rings;
            return Vec3(std::sin(th) * std::cos(ph), std::sin(th) * std::sin(ph), std::cos(th));
        };
        for (int r = 0; r < rings; ++r)
            for (int s = 0; s < segs; ++s) {
                Quad q;
                const double u0 = T * s / segs, u1 = T * (s + 1) / segs;
                const double v0 = cyl ? T * 0.5 : T * 0.5 * (1.0 - double(r) / rings), v1 = cyl ? 0 : T * 0.5 * (1.0 - double(r + 1) / rings);
                if (!cyl && r == 0) q.p = {at(0, 0), at(1, s), at(1, s + 1)}, q.uv = {{(u0 + u1) / 2, v0}, {u0, v1}, {u1, v1}};
                else if (!cyl && r == rings - 1) q.p = {at(r, s), at(rings, 0), at(r, s + 1)}, q.uv = {{u0, v0}, {(u0 + u1) / 2, v1}, {u1, v0}};
                else q.p = {at(r, s), at(r + 1, s), at(r + 1, s + 1), at(r, s + 1)}, q.uv = {{u0, v0}, {u0, v1}, {u1, v1}, {u1, v0}};
                quads.push_back(q);
            }
        if (cyl)   // the caps
            for (int top = 0; top < 2; ++top) {
                Quad q;
                q.smooth = false;
                for (int s = 0; s < segs; ++s) {
                    const int k = top ? s : segs - 1 - s;
                    const Vec3 p = at(top ? 0 : 1, k);
                    q.p.push_back(p);
                    q.uv.push_back({(p.x / 1.6 + 0.5) * T * 0.5, (p.y / 1.6 + 0.5) * T * 0.5});
                }
                quads.push_back(q);
            }
    } else if (view.shape == MaterialView::Cube) {
        const double h = 0.7;
        for (int axis = 0; axis < 3; ++axis)
            for (int sign = -1; sign <= 1; sign += 2) {
                Vec3 n, u, v;
                n[axis] = sign;
                u[(axis + 1) % 3] = 1;
                v[(axis + 2) % 3] = 1;
                if (sign < 0) std::swap(u, v);
                Quad q;
                q.smooth = false;
                const double c[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
                for (auto& k : c) {
                    q.p.push_back((n + u * k[0] + v * k[1]) * h);
                    q.uv.push_back({(k[0] + 1) * 0.5 * T * 0.5, (k[1] + 1) * 0.5 * T * 0.5});
                }
                quads.push_back(q);
            }
    } else {   // a square, upright before the camera
        const int n = 12;
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j) {
                auto at = [&](int a, int b) {
                    const double x = -1.1 + 2.2 * a / n, y = -1.1 + 2.2 * b / n;
                    return Vec3(x, 0.0, y);   // (upright, facing the camera)
                };
                Quad q;
                q.p = {at(i, j), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)};
                const double s = T * 0.5 / n;
                q.uv = {{i * s, j * s}, {(i + 1) * s, j * s}, {(i + 1) * s, (j + 1) * s}, {i * s, (j + 1) * s}};
                quads.push_back(q);
            }
    }

    // turned: yaw about Z, then pitch about the camera's sideways axis
    const double yaw = view.yaw * kPi / 180, pitch = view.pitch * kPi / 180;
    const Vec3 side = Vec3(1, -0.45, 0).normalized();
    auto turn = [&](Vec3 p) {
        p = Vec3(p.x * std::cos(yaw) - p.y * std::sin(yaw), p.x * std::sin(yaw) + p.y * std::cos(yaw), p.z);
        // Rodrigues about `side`
        const double c = std::cos(pitch), s = std::sin(pitch);
        return p * c + side.cross(p) * s + side * (side.dot(p) * (1 - c));
    };

    Mesh m;
    std::map<std::tuple<long long, long long, long long>, Id> verts;   // (shared corners: smooth edges between quads)
    auto vert = [&](const Vec3& p) {
        const auto key = std::make_tuple(std::llround(p.x * 1e6), std::llround(p.y * 1e6), std::llround(p.z * 1e6));
        if (auto it = verts.find(key); it != verts.end()) return it->second;
        const Id v = m.addVertexRaw(p);
        verts[key] = v;
        return v;
    };
    for (const Quad& q : quads) {
        std::vector<Vec3> P;
        for (const Vec3& p : q.p) P.push_back(turn(p));
        std::vector<Id> loop;
        for (const Vec3& p : P) loop.push_back(vert(p));
        for (size_t i = 0; i < loop.size(); ++i) {
            const Id e = m.addEdgeRaw(loop[i], loop[(i + 1) % loop.size()]);
            if (e != kNone) m.edges[e].soft = m.edges[e].smooth = q.smooth;   // (a cap's rim stays sharp)
        }
        Vec3 normal = (P[1] - P[0]).cross(P[2] - P[0]);
        if (normal.length2() < 1e-20) normal = (P[2] - P[0]).cross(P.back() - P[0]);
        const Id f = m.addFaceRaw(loop, {}, normal.normalized());
        if (f == kNone) continue;
        const Vec3 p3[3] = {P[0], P[1], P[2]};
        const Vec2 uv3[3] = {q.uv[0], q.uv[1], q.uv[2]};
        const TexMap t = mapThrough(p3, uv3);
        for (FaceSide* side : {&m.faces[f].front, &m.faces[f].back}) {
            side->material = 0;
            side->tex = t;
        }
    }
    m.touch();
    return m;
}

void cleanStyle(RenderStyle& s) {
    s.showAxes = s.showGuides = s.showObjects = s.showHidden = false;
    s.edges = false;
    s.profiles = false;
    s.sky = s.ground = false;
    s.shadows = false;
    s.background = Color::rgb8(236, 236, 236);
}

} // namespace

OffscreenRenderer& OffscreenRenderer::instance() {
    static OffscreenRenderer* self = new OffscreenRenderer; // lives as long as the application
    return *self;
}

OffscreenRenderer::OffscreenRenderer() {
    // Earlier than ~QApplication: GL objects need the platform plugin alive.
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] { shutdown(); });
}

OffscreenRenderer::~OffscreenRenderer() = default;

bool OffscreenRenderer::ensure() {
    if (failed_) return false;
    if (renderer_) return !context_ || context_->makeCurrent(surface_.get());
    QString log;
    // Vulkan without a window first (FORMA_RENDERER=opengl: OpenGL), then OpenGL on an offscreen surface
    if (qgetenv("FORMA_RENDERER").toLower() != "opengl" && gpu::vulkanBuilt()) {
        gpu::VulkanSetup s;
        s.software = qgetenv("FORMA_RENDERER").toLower() == "llvmpipe";
        s.size = [](int& w, int& h) { w = h = 1; };
        std::string err;
        device_ = gpu::createVulkan(s, err);
        if (device_) {
            renderer_ = std::make_unique<Renderer>();
            if (renderer_->initialize(*device_, &log)) return true;
            qWarning("Offscreen renderer (Vulkan): %s", qPrintable(log));
            renderer_.reset();
            device_.reset();
        }
    }
    context_ = std::make_unique<QOpenGLContext>();
    context_->setFormat(QSurfaceFormat::defaultFormat());
    surface_ = std::make_unique<QOffscreenSurface>();
    if (!context_->create()) {
        failed_ = true;
        return false;
    }
    surface_->setFormat(context_->format());
    surface_->create();
    if (!context_->makeCurrent(surface_.get())) {
        failed_ = true;
        return false;
    }
    QOpenGLContext* ctx = context_.get();
    gpu::GLSetup gs;
    gs.getProc = [ctx](const char* name) { return reinterpret_cast<void*>(ctx->getProcAddress(name)); };
    gs.size = [](int& w, int& h) { w = h = 1; };
    std::string err;
    device_ = gpu::createOpenGL(gs, err);
    renderer_ = std::make_unique<Renderer>();
    if (!device_ || !renderer_->initialize(*device_, &log)) {
        qWarning("Offscreen renderer: %s", device_ ? qPrintable(log) : err.c_str());
        renderer_.reset();
        device_.reset();
        failed_ = true;
        return false;
    }
    return true;
}

void OffscreenRenderer::release() {
    if (context_) context_->doneCurrent();
}

void OffscreenRenderer::shutdown() {
    if (renderer_ && (!context_ || context_->makeCurrent(surface_.get()))) {
        if (device_) {
            if (color_) device_->destroy(color_);
            if (depth_) device_->destroy(depth_);
        }
        renderer_->cleanup();
        renderer_.reset();
        device_.reset();
        release();
    }
    renderer_.reset();
    device_.reset();
    context_.reset();
    surface_.reset();
    failed_ = true;
}

QImage OffscreenRenderer::renderDocument(Document& doc, const Camera& cam, int size) {
    if (!ensure()) return {};
    QImage out;
    const int px = std::max(1, size) * 2;   // (drawn twice the size, smoothed down: edges without steps)
    if (targetSize_ != px) {
        if (color_) device_->destroy(color_);
        if (depth_) device_->destroy(depth_);
        gpu::TextureDesc d;
        d.width = d.height = px;
        d.target = true;
        color_ = device_->createTexture(d);
        d.format = gpu::Format::Depth32F;
        depth_ = device_->createTexture(d);
        targetSize_ = px;
    }
    if (color_ && depth_) {
        Camera c = cam;
        c.setViewport(size, size);
        renderer_->invalidate();
        renderer_->setReflections(QSettings().value(QStringLiteral("view/reflections"), true).toBool() ? 128 : 0);
        renderer_->render(doc, c, Preview(), 2.0, {color_, depth_});
        // (drawn once: again till the light probes are all taken, a face of one a frame)
        for (int i = 0; i < 200 && !renderer_->probesSettled(); ++i) renderer_->render(doc, c, Preview(), 2.0, {color_, depth_});
        animated_ = renderer_->animated();
        device_->finish();
        std::vector<uint8_t> rgba;
        int w = 0, h = 0;
        if (device_->readPixels(color_, rgba, w, h) && w == px && h == px) {
            QImage img(w, h, QImage::Format_RGBA8888);
            for (int y = 0; y < h; ++y) std::memcpy(img.scanLine(h - 1 - y), rgba.data() + size_t(y) * w * 4, size_t(w) * 4);
            out = img.scaled(size, size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        }
    }
    release();
    return out;
}

QImage OffscreenRenderer::materialBall(const Material& m, int size) {
    const Vec3 toCam = Vec3(-0.45, -1, 0.35).normalized();
    Document doc;
    cleanStyle(doc.style);
    doc.style.sunAzimuth = 250;
    doc.style.sunAltitude = 40;
    Material prev = m;
    prev.setTileSize(1.2, 1.2); // about two tiles across the ball, whatever its real size
    doc.state.materials.push_back(prev);
    doc.state.mesh = ballMesh(toCam);
    if (prev.opacity < 0.999f || prev.blended()) {
        // A checker behind it, or glass would be invisible.
        QImage check(64, 64, QImage::Format_RGB32);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x) check.setPixel(x, y, ((x / 32 + y / 32) & 1) ? qRgb(255, 255, 255) : qRgb(120, 120, 120));
        Material backdrop;
        backdrop.name = "backdrop";
        backdrop.texture = textureFromImage(check);
        backdrop.setTileSize(1.0, 1.0);
        doc.state.materials.push_back(backdrop);
        Vec3 u, v;
        planeBasis(toCam, u, v);
        const Vec3 c = toCam * -3.0;
        Mesh& mm = doc.state.mesh;
        const Id q[4] = {mm.addVertexRaw(c - u * 5 - v * 5), mm.addVertexRaw(c + u * 5 - v * 5), mm.addVertexRaw(c + u * 5 + v * 5), mm.addVertexRaw(c - u * 5 + v * 5)};
        for (int i = 0; i < 4; ++i) mm.addEdgeRaw(q[i], q[(i + 1) % 4]);
        const Id f = mm.addFaceRaw({q[0], q[1], q[2], q[3]}, {}, toCam);
        if (f != kNone) mm.faces[f].front.material = 1;
        mm.touch();
    }
    Camera cam;
    cam.target = Vec3();
    cam.fovY = 26;
    cam.eye = toCam * (1.08 / std::sin(cam.fovY * 0.5 * kPi / 180));
    cam.setViewport(size, size);
    cam.setSceneRadius(Vec3(), 1);
    return renderDocument(doc, cam, size);
}

QImage OffscreenRenderer::materialPreview(const Material& m, int size, const MaterialView& view) {
    const Vec3 toCam = Vec3(-0.45, -1, 0.35).normalized();
    Document doc;
    cleanStyle(doc.style);
    doc.style.sunAzimuth = 250;
    doc.style.sunAltitude = 40;
    doc.style.shadows = view.shadows;
    switch (view.backdrop) {
    case MaterialView::Dark: doc.style.background = Color::rgb8(38, 40, 44); break;
    case MaterialView::Sky: doc.style.sky = true; break;
    default: doc.style.background = Color::rgb8(236, 236, 236); break;
    }
    doc.state.materials.push_back(m);
    doc.state.mesh = previewMesh(view);
    if (view.backdrop == MaterialView::Checker || m.opacity < 0.999f || m.blended()) {
        QImage check(64, 64, QImage::Format_RGB32);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x) check.setPixel(x, y, ((x / 32 + y / 32) & 1) ? qRgb(255, 255, 255) : qRgb(120, 120, 120));
        Material backdrop;
        backdrop.name = "backdrop";
        backdrop.texture = textureFromImage(check);
        backdrop.setTileSize(1.0, 1.0);
        doc.state.materials.push_back(backdrop);
        Vec3 u, v;
        planeBasis(toCam, u, v);
        const Vec3 c = toCam * -3.0;
        Mesh& mm = doc.state.mesh;
        const Id q[4] = {mm.addVertexRaw(c - u * 5 - v * 5), mm.addVertexRaw(c + u * 5 - v * 5), mm.addVertexRaw(c + u * 5 + v * 5), mm.addVertexRaw(c - u * 5 + v * 5)};
        for (int i = 0; i < 4; ++i) mm.addEdgeRaw(q[i], q[(i + 1) % 4]);
        const Id f = mm.addFaceRaw({q[0], q[1], q[2], q[3]}, {}, toCam);
        if (f != kNone) mm.faces[f].front.material = 1;
        mm.touch();
    }
    Camera cam;
    cam.target = Vec3();
    cam.fovY = 26;
    cam.eye = toCam * (1.2 / std::sin(cam.fovY * 0.5 * kPi / 180));
    cam.setViewport(size, size);
    cam.setSceneRadius(Vec3(), 1.5);
    return renderDocument(doc, cam, size);
}

QImage OffscreenRenderer::modelThumbnail(const ModelState& state, int size) {
    Document doc;
    doc.state = closedState(state);
    doc.state.objects.clear();
    doc.state.mesh.touch();
    for (ComponentDef& d : doc.state.defs) d.mesh.touch();
    cleanStyle(doc.style);
    doc.style.edges = true;
    doc.style.profiles = true;
    Vec3 mn, mx;
    bool any = false;
    modelBounds(doc.state, mn, mx, any);
    if (!any) mn = Vec3(-1, -1, -1), mx = Vec3(1, 1, 1);
    Camera cam;
    cam.setViewport(size, size);
    cam.setSceneRadius((mn + mx) * 0.5, std::max((mx - mn).length() * 0.5, 0.01));
    cam.zoomExtents(mn, mx);
    return renderDocument(doc, cam, size);
}

QImage OffscreenRenderer::modelView(const ModelState& state, const Vec3& eye, const Vec3& target, int size, const RenderStyle* style) {
    Document doc;
    doc.state = closedState(state);
    doc.state.mesh.touch();
    for (ComponentDef& d : doc.state.defs) d.mesh.touch();
    if (style) {
        doc.style = *style;
        doc.style.showAxes = doc.style.showGuides = doc.style.showObjects = false;
        doc.style.faceStyle = RenderStyle::Shaded;
        doc.style.colors = doc.style.textures = doc.style.shaders = true;
    } else {
        cleanStyle(doc.style);
    }
    Vec3 mn, mx;
    bool any = false;
    modelBounds(doc.state, mn, mx, any);
    Camera cam;
    cam.setViewport(size, size);
    if (any) cam.setSceneRadius((mn + mx) * 0.5, std::max((mx - mn).length() * 0.5, 0.01));
    cam.eye = eye;
    cam.target = target;
    return renderDocument(doc, cam, size);
}

bool OffscreenRenderer::compileShader(const std::string& source, QString* log) {
    if (!ensure()) {
        if (log) *log = QStringLiteral("No GPU is available (Vulkan or OpenGL 3.3).");
        return false;
    }
    const bool ok = renderer_->compileSurfaceShader(source, log);
    release();
    return ok;
}

} // namespace forma
