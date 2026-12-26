// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - renders the pictures of the README (`--screenshots DIR`): a small
// house built with the real tools' kernel calls, the window with its panels,
// cinematic lighting, and frame sequences for animated GIFs (tools/readme-media.sh
// runs it on a virtual screen and assembles the GIFs).
#include "SelfTest.h"

#include "Animator.h"
#include "BonesPanel.h"
#include <QTreeWidget>
#include "MainWindow.h"
#include "Viewport.h"
#include "core/GearNotch.h"
#include "core/GearAdapt.h"
#include "core/MechParts.h"
#include "core/ScrewThread.h"
#include "core/Slicer.h"
#include "core/Components.h"
#include "core/Effects.h"
#include "core/Primitives.h"
#include "core/FollowMe.h"
#include "core/RoundCorners.h"
#include "core/Solids.h"
#include "core/Stairs.h"
#include "core/Terrain.h"
#include "GameMode.h"
#include "io/NativeFormat.h"
#include "io/ArchMaterials.h"
#include "io/GearTag.h"
#include <QTemporaryDir>
#include <QDialog>
#include <QComboBox>
#include <QSpinBox>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QSpinBox>
#include <QTimer>

#include <QApplication>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QImage>
#include <QPainter>
#include <QThread>

#include <cstdio>
#include <tuple>

namespace forma {

namespace {

void pump(int ms = 60) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) QApplication::processEvents(QEventLoop::AllEvents, 20);
}

Id facesWhere(const Mesh& m, const std::function<bool(Id)>& pick) {
    for (Id f = 0; f < (Id)m.faces.size(); ++f)
        if (m.faces[f].alive && pick(f)) return f;
    return kNone;
}

Id addColor(Document& doc, const char* name, Color c) {
    Material m;
    m.name = name;
    m.color = c;
    return doc.addMaterial(m);
}

// A small house as a component: walls, a gable roof, a door and windows.
void buildHouse(Document& doc) {
    const Id walls = addColor(doc, "Walls", Color::rgb8(232, 222, 200));
    const Id roof = addColor(doc, "Roof", Color::rgb8(170, 70, 55));
    const Id door = addColor(doc, "Door", Color::rgb8(110, 75, 50));
    const Id glass = addColor(doc, "Glass", Color::rgb8(120, 170, 210));
    Mesh m;
    m.viewHint = Vec3(5, -10, 8);
    m.groundFacesDown = false;
    // Up from the ground (whichever way the new face points).
    for (double sign : {1.0, -1.0}) {
        m = Mesh();
        m.viewHint = Vec3(5, -10, 8);
        m.groundFacesDown = false;
        m.drawPolyline({{0, 0, 0}, {6, 0, 0}, {6, 4, 0}, {0, 4, 0}}, true);
        const Id base = facesWhere(m, [&](Id) { return true; });
        m.pushPull(base, 3 * sign);
        Vec3 mn, mx;
        bool any = false;
        m.bounds(mn, mx, any);
        if (mx.z > 2.9) break;
    }
    // Gable: the ridge line across the top, lifted.
    m.drawLine({0, 2, 3}, {6, 2, 3});
    std::set<Id> ridge = {m.findVertex({0, 2, 3}), m.findVertex({6, 2, 3})};
    m.transformVertices(ridge, Mat4::translation({0, 0, 1.6}), true);
    // Door and windows on the front wall (y = 0), pushed in.
    auto opening = [&](double x0, double z0, double x1, double z1, Id mat, double depth) {
        m.drawPolyline({{x0, 0, z0}, {x1, 0, z0}, {x1, 0, z1}, {x0, 0, z1}}, true);
        const Id f = facesWhere(m, [&](Id g) { return std::fabs(m.faces[g].normal.y) > 0.99 && m.pointInFace(g, {(x0 + x1) / 2, 0, (z0 + z1) / 2}, false); });
        if (f == kNone) return;
        const Id moved = m.pushPull(f, -depth);
        if (moved != kNone) m.faces[moved].front.material = m.faces[moved].back.material = mat;
    };
    for (Id f = 0; f < (Id)m.faces.size(); ++f)
        if (m.faces[f].alive) m.faces[f].front.material = m.faces[f].back.material = walls;
    opening(2.6, 0.01, 3.6, 2.1, door, 0.08);
    opening(0.7, 1.0, 1.9, 2.1, glass, 0.12);
    opening(4.3, 1.0, 5.5, 2.1, glass, 0.12);
    for (Id f = 0; f < (Id)m.faces.size(); ++f)
        if (m.faces[f].alive && m.faceInteriorPoint(f).z > 3 && std::fabs(m.faces[f].normal.z) > 0.2)
            m.faces[f].front.material = m.faces[f].back.material = roof;
    Selection sel;
    appendMesh(doc.mesh(), m, Mat4(), nullptr, nullptr, false, &sel);
    makeComponent(doc.state, sel, "House");
    ++doc.materialsRevision;
}


// ---- small builders for the documentation scenes ------------------------------

std::set<Id> allFaces(const Mesh& m) {
    std::set<Id> f;
    for (Id i = 0; i < (Id)m.faces.size(); ++i)
        if (m.faces[i].alive) f.insert(i);
    return f;
}

void paintAll(Mesh& m, Id mat, const std::set<Id>* only = nullptr) {
    for (Id f = 0; f < (Id)m.faces.size(); ++f)
        if (m.faces[f].alive && (!only || only->count(f))) m.faces[f].front.material = m.faces[f].back.material = mat;
}

// A box standing on z = lo.z (push/pull upwards whichever way the face points).
Mesh boxMesh(const Vec3& lo, const Vec3& hi) {
    Mesh m;
    m.groundFacesDown = false;
    m.drawPolyline({{lo.x, lo.y, lo.z}, {hi.x, lo.y, lo.z}, {hi.x, hi.y, lo.z}, {lo.x, hi.y, lo.z}}, true);
    Id f = kNone;
    for (Id i = 0; i < (Id)m.faces.size(); ++i)
        if (m.faces[i].alive) f = i;
    const double h = hi.z - lo.z;
    Mesh up = m;
    up.pushPull(f, h);
    Vec3 mn, mx;
    bool any;
    up.bounds(mn, mx, any);
    if (mx.z > hi.z - 1e-6) return up;
    m.pushPull(f, -h);
    return m;
}

Mesh primitive(PrimitiveKind k, double r, double r2 = 0.3) {
    PrimitiveParams p;
    p.kind = k;
    p.radius = r;
    p.radius2 = r2;
    p.width = p.depth = p.height = r * 2;
    p.segments = 32;
    p.rings = 16;
    p.frequency = 3;
    Mesh m;
    buildPrimitive(p, m);
    return m;
}

void place(Mesh& dst, const Mesh& src, const Mat4& xf) { appendMesh(dst, src, xf); }

Mesh bentStairs() {
    Document tmp;
    QString err;
    if (!loadNative(tmp, QStringLiteral(FORMA_SOURCE_DIR "/samples/stairs.forma"), nullptr, &err)) return Mesh();
    Mesh m = flattenModel(tmp.state);
    Vec3 mn, mx;
    bool any;
    m.bounds(mn, mx, any);
    BendParams bp;
    // Along the longer side, around the vertical.
    const bool alongX = mx.x - mn.x >= mx.y - mn.y;
    const Vec3 a(mn.x, mn.y, mn.z), b = alongX ? Vec3(mx.x, mn.y, mn.z) : Vec3(mn.x, mx.y, mn.z);
    if (makeBend(a, b, Vec3(0, 0, 1), kPi / 2, 24, bp)) effectBend(m, allFaces(m), nullptr, bp);
    m.bounds(mn, mx, any);
    Mesh out;
    appendMesh(out, m, Mat4::translation(-Vec3(mn.x, mn.y, mn.z)));
    return out;
}

Mesh pipe() {
    Mesh m;
    m.groundFacesDown = false;
    std::vector<Vec3> circle;
    for (int i = 0; i < 24; ++i) circle.push_back(Vec3(0.25 * std::cos(i * kPi / 12), 0, 0.5 + 0.25 * std::sin(i * kPi / 12)));
    m.drawPolyline(circle, true);
    const Id profile = *allFaces(m).begin();
    const std::vector<Id> path = m.drawPolyline({{0, 0, 0.5}, {0, 3, 0.5}, {2.5, 3, 0.5}, {2.5, 3, 2.5}}, false);
    followMe(m, profile, std::set<Id>(path.begin(), path.end()));
    return m;
}

Mesh roundedBox() {
    Mesh m = boxMesh({0, 0, 0}, {1.6, 1.6, 1.2});
    std::set<Id> edges;
    for (Id e = 0; e < (Id)m.edges.size(); ++e)
        if (m.edges[e].alive) edges.insert(e);
    roundCorners(m, edges, 0.25, 6);
    return m;
}

Mesh noisyGround(double size) {
    Mesh m;
    m.groundFacesDown = false;
    m.drawPolyline({{0, 0, 0}, {size, 0, 0}, {size, size, 0}, {0, size, 0}}, true);
    NoiseParams np;
    np.x = np.y = false;
    np.amount = 0.6;
    np.scale = 2.5;
    np.detail = 0.3;
    effectNoise(m, allFaces(m), np);
    return m;
}


// A material from the built-in PBR library, added to the model.
Id libMaterial(Document& doc, const char* name) {
    for (int i = 0; i < architecturalMaterialCount(); ++i)
        if (architecturalMaterialName(i) == name) return doc.addMaterial(architecturalMaterial(i));
    return kNone;
}

// An H beam (I section) swept along a rising curve, built up to `upTo` of it.
Mesh hBeam(double upTo) {
    Mesh m;
    m.groundFacesDown = false;
    const double R = 3, rise = 2.2, turn = kPi * 0.9;
    const int n = 32;
    auto at = [&](double t) { return Vec3(R * std::cos(t * turn), R * std::sin(t * turn), 0.6 + rise * t * t); };
    const int count = std::max(1, (int)std::lround(n * upTo));
    std::vector<Vec3> path;
    for (int i = 0; i <= count; ++i) path.push_back(at(i / double(n)));
    // The profile at the start, square to the first piece of the path.
    const Vec3 d = (path[1] - path[0]).normalized();
    const Vec3 u = Vec3(1, 0, 0) - d * d.x;
    const Vec3 un = u.normalized(), vn = d.cross(un).normalized();
    const double w = 0.22, h = 0.3, tw = 0.035, tf = 0.04; // half width/height, web and flange
    const double pts[12][2] = {{-w, -h}, {w, -h}, {w, -h + tf}, {tw, -h + tf}, {tw, h - tf}, {w, h - tf},
                               {w, h}, {-w, h}, {-w, h - tf}, {-tw, h - tf}, {-tw, -h + tf}, {-w, -h + tf}};
    std::vector<Vec3> prof;
    for (const auto& q : pts) prof.push_back(path[0] + un * q[1] + vn * q[0]); // web upright
    m.drawPolyline(prof, true);
    const Id face = *allFaces(m).begin();
    const std::vector<Id> pe = m.drawPolyline(path, false);
    followMe(m, face, std::set<Id>(pe.begin(), pe.end()));
    return m;
}

void save(const QImage& img, const QString& path) {
    img.save(path);
    std::printf("screenshots: %s (%dx%d)\n", qPrintable(path), img.width(), img.height());
}

// ---- gears (GEARS.md) ----------------------------------------------------------
// Animated scenes of meshing gears as components, each turning by its own
// ratio: two teeth per loop, so every GIF loops without a jump.
void gearShots(Viewport* vp, Document& doc, const QDir& dir) {
    auto frame = [&](const QString& name) {
        vp->update();
        pump(40);
        save(vp->grabFramebuffer(), dir.filePath(name + QStringLiteral(".png")));
    };
    auto seq = [&](const QString& name, int i) { frame(QStringLiteral("%1_%2").arg(name).arg(i, 3, 10, QLatin1Char('0'))); };
    auto fresh = [&] {
        doc.reset();
        doc.style = RenderStyle();
        doc.style.sun = true;
        doc.style.shadows = true;
        doc.style.ambientOcclusion = true;
        doc.style.sunAzimuth = 230;
        doc.style.sunAltitude = 50;
        doc.style.showAxes = false;
    };
    auto look = [&](const Vec3& d, double closer) {
        doc.notifyChanged();
        vp->setStandardView(d.normalized());
        vp->zoomExtents();
        Camera& c = vp->camera();
        c.eye = c.target + (c.eye - c.target) * closer;
        pump(80);
    };
    struct Part {
        Id inst;
        Mat4 base;
        GearParams p;
    };
    auto colors = [&] {
        return std::vector<Id>{addColor(doc, "Steel", Color::rgb8(95, 140, 205)), addColor(doc, "Brass", Color::rgb8(214, 172, 72)),
                               addColor(doc, "Red", Color::rgb8(200, 85, 70)), addColor(doc, "Green", Color::rgb8(95, 170, 105)),
                               addColor(doc, "Grey", Color::rgb8(170, 170, 165))};
    };
    // A gear as a component at `xf` (meters; the scenes use millimetre gears).
    auto add = [&](GearParams p, const Mat4& xf, Id mat) {
        Mesh m;
        std::string name;
        if (!buildGear(p, m, &name)) std::printf("screenshots: gear failed\n");
        paintAll(m, mat);
        ComponentDef d;
        d.name = name;
        d.mesh = std::move(m);
        d.mesh.touch();
        doc.state.defs.push_back(std::move(d));
        Instance in;
        in.def = (Id)doc.state.defs.size() - 1;
        in.xf = xf;
        doc.state.instances.push_back(in);
        ++doc.materialsRevision;
        return Part{(Id)doc.state.instances.size() - 1, xf, p};
    };
    auto spin = [&](const Part& g, double a) { doc.state.instances[g.inst].xf = g.base * Mat4::rotation({0, 0, 1}, a); };
    auto slide = [&](const Part& g, double x) { doc.state.instances[g.inst].xf = g.base * Mat4::translation({x, 0, 0}); };
    auto meshWith = [&](const Part& a, GearParams b, Id mat, double around = 0) {
        Mat4 rel;
        gearMeshPlacement(a.p, b, rel);
        // Turned about a's axis by whole teeth of a: a looks the same.
        const double step = 2 * kPi / a.p.teeth;
        const double turn = std::round(around / step) * step;
        return add(b, a.base * Mat4::rotation({0, 0, 1}, turn) * rel, mat);
    };
    // Shown 20× life size: the camera frames half a metre at least.
    constexpr double S = 20;
    auto spur = [](int z, double m = 0.001, double w = 0.008) {
        GearParams p;
        p.module = m * S;
        p.teeth = z;
        p.faceWidth = w * S;
        p.bore = std::min(0.005, m * z * 0.3) * S;
        return p;
    };
    auto bevel = [](int z, int z2, double m = 0.001) {
        GearParams p;
        p.kind = GearKind::Bevel;
        p.module = m * S;
        p.teeth = z;
        p.mateTeeth = z2;
        p.faceWidth = 0;
        p.bore = 0.004 * S;
        return p;
    };
    const int N = 36;
    // Angle of the driver at frame i: two of its teeth per loop.
    auto drive = [&](const Part& a, int i) { return 2 * 2 * kPi / a.p.teeth * i / N; };
    const Vec3 above(-0.25, 0.45, -1), iso(-0.55, 1, -0.75);

    // 1. Two spur gears, 16 and 28 teeth: the small one turns 1.75× as fast, the other way.
    {
        fresh();
        auto c = colors();
        const Part a = add(spur(16), Mat4(), c[0]);
        const Part b = meshWith(a, spur(28), c[1]);
        look(above, 0.8);
        for (int i = 0; i < N; ++i) {
            const double t = drive(a, i);
            spin(a, t);
            spin(b, -t * 16 / 28);
            seq(QStringLiteral("gears_spur_pair"), i);
        }
    }
    // 2. A train: driver, idler, output; and a fourth gear off to the side.
    {
        fresh();
        auto c = colors();
        const Part a = add(spur(12), Mat4(), c[2]);
        const Part b = meshWith(a, spur(24), c[0]);
        const Part d = meshWith(b, spur(18), c[1], -kPi / 3);
        const Part e = meshWith(b, spur(30), c[3], kPi / 2.2);
        look(above, 0.75);
        for (int i = 0; i < N; ++i) {
            const double t = drive(a, i), tb = -t * 12 / 24;
            spin(a, t);
            spin(b, tb);
            spin(d, -tb * 24 / 18);
            spin(e, -tb * 24 / 30);
            seq(QStringLiteral("gears_train"), i);
        }
    }
    // 3. Rack and pinion: turning becomes sliding.
    {
        fresh();
        auto c = colors();
        const Part a = add(spur(14, 0.0015), Mat4(), c[0]);
        GearParams rp;
        rp.kind = GearKind::Rack;
        rp.module = 0.0015 * S;
        rp.teeth = 16;
        rp.faceWidth = 0.008 * S;
        Mat4 rel;
        gearMeshPlacement(a.p, rp, rel);
        const Part r = add(rp, rel, c[4]);
        look(Vec3(-0.1, 0.35, -1), 0.8);
        const double rr = a.p.module * a.p.teeth / 2;
        for (int i = 0; i < N; ++i) {
            const double t = drive(a, i);
            spin(a, t);
            slide(r, t * rr);
            seq(QStringLiteral("gears_rack"), i);
        }
    }
    // 4. Bevel gears, 1:1 (miter, teeth at 45°), shafts at right angles.
    // 5. Bevel gears, 15 to 30: half the speed, turned through 90°.
    for (auto [name, z1, z2] : {std::tuple<const char*, int, int>{"gears_bevel_miter", 20, 20}, {"gears_bevel_reduction", 15, 30}}) {
        fresh();
        auto c = colors();
        const Part a = add(bevel(z1, z2, 0.0015), Mat4(), c[1]);
        GearParams bp = bevel(z2, z1, 0.0015);
        const Part b = meshWith(a, bp, c[0]);
        look(Vec3(0.8, 1, -0.6), 0.85);
        for (int i = 0; i < N; ++i) {
            const double t = drive(a, i);
            spin(a, t);
            spin(b, -t * z1 / z2);
            seq(QString::fromLatin1(name), i);
        }
    }
    // 6. A drivetrain: a motor pinion drives a big spur gear; a bevel gear on
    // the same shaft turns the drive through 90° to a shaft along X.
    {
        fresh();
        auto c = colors();
        const Part a = add(spur(12), Mat4(), c[2]);
        GearParams big = spur(36);
        big.bore = 0.004 * S;
        const Part b = meshWith(a, big, c[0], -kPi / 2);
        // On b's shaft, above it: a bevel gear turning with it.
        const GearParams cp = bevel(20, 20, 0.001);
        const Part cB = add(cp, b.base * Mat4::translation({0, 0, big.faceWidth + 0.002 * S}), c[1]);
        const Part d = meshWith(cB, bevel(20, 20, 0.001), c[3]);
        // From behind the output gear's teeth: looking the way its shaft points.
        // Seen from between the pinion's side and the output gear's teeth
        // (the output's back faces along its shaft, v).
        const Vec3 v = cB.base.transformDir({1, 0, 0}).normalized();
        const Vec3 toPinion = (a.base.transformPoint({0, 0, 0}) - b.base.transformPoint({0, 0, 0})).normalized();
        const Vec3 side = (Vec3(toPinion.x, toPinion.y, 0) - Vec3(v.x, v.y, 0)).normalized();
        look(Vec3(-side.x, -side.y, -0.8), 0.8);
        for (int i = 0; i < N; ++i) {
            const double t = drive(a, i), tb = -t * 12 / 36;
            spin(a, t);
            spin(b, tb);
            spin(cB, tb);
            spin(d, -tb);
            seq(QStringLiteral("gears_drivetrain"), i);
        }
    }
    // 7. Fitting by size: the right gear grows and its teeth follow; it keeps
    // meshing with the left one at every size.
    {
        fresh();
        auto c = colors();
        const Part a = add(spur(18), Mat4(), c[0]);
        int shown = 0;
        Vec3 camEye, camTarget;
        for (int z = 10; z <= 40; z += 2, ++shown) {
            while (doc.state.instances.size() > 1) doc.state.instances.pop_back();
            const Part b = meshWith(a, spur(z), c[1]);
            (void)b;
            if (shown == 0) {
                // Framed for the largest one, kept still.
                const Part big = meshWith(a, spur(40), c[1]);
                (void)big;
                look(above, 0.8);
                camEye = vp->camera().eye;
                camTarget = vp->camera().target;
                doc.state.instances.pop_back();
            }
            vp->camera().eye = camEye;
            vp->camera().target = camTarget;
            doc.notifyChanged();
            seq(QStringLiteral("gears_fit"), shown);
        }
    }
    // 8. Gear Notches with a standard tooth size: a drawn circle became the
    // gear on the left, a plate's edge became a rack; a Draw > Spur Gear of the
    // same module meshes with the circle.
    {
        fresh();
        auto c = colors();
        Mesh& m = doc.mesh();
        m.groundFacesDown = false;
        m.viewHint = Vec3(0, 0, 10);
        std::vector<Vec3> ring;
        for (int i = 0; i < 48; ++i) ring.push_back(Vec3(0.0105 * S * std::cos(2 * kPi * i / 48), 0.0105 * S * std::sin(2 * kPi * i / 48), 0));
        m.drawPolyline(ring, true, m.newCurveId());
        GearNotchParams gp;
        gp.module = 0.001 * S;
        gearNotch(m, allFaces(m), {}, gp);
        for (Id f : allFaces(m))
            if (std::fabs(m.faces[f].normal.z) > 0.99) {
                m.pushPull(f, 0.008 * S * m.faces[f].normal.z);
                break;
            }
        paintAll(m, c[3]);
        GearParams p = spur(21);
        const Part notched{kNone, Mat4(), p};
        meshWith(notched, spur(13), c[1]);
        Mesh plate;
        plate.groundFacesDown = false;
        plate.viewHint = Vec3(0, 0, 10);
        plate.drawPolyline({{-0.03 * S, -0.034 * S, 0}, {0.03 * S, -0.034 * S, 0}, {0.03 * S, -0.022 * S, 0}, {-0.03 * S, -0.022 * S, 0}}, true);
        const Id edge = plate.findEdge(plate.findVertex({-0.03 * S, -0.022 * S, 0}), plate.findVertex({0.03 * S, -0.022 * S, 0}));
        GearNotchParams rp;
        rp.module = 0.001 * S;
        gearNotch(plate, {}, {edge}, rp);
        for (Id f : allFaces(plate))
            if (std::fabs(plate.faces[f].normal.z) > 0.99) {
                plate.pushPull(f, 0.006 * S * plate.faces[f].normal.z);
                break;
            }
        paintAll(plate, c[4]);
        place(m, plate, Mat4());
        m.touch();
        ++doc.materialsRevision;
        look(above, 0.8);
        frame(QStringLiteral("gears_notches"));
    }
    doc.reset();
}

// Make Gears from Selected (GEARS.md "The easy way"): a disc between two rods, as drawn; selected; the dialog,
// its gears shown in the model; the result close up; and turning at their speeds. At life size (millimetres).
// A tube (or a rod, with no hole) along Z: a circle pushed/pulled, as a component placed at xf.
Id roundPart(Document& doc, const char* name, double r, double hole, double len, int sides, Id mat, const Mat4& xf) {
    Mesh m;
    std::vector<Id> o0, o1, i0, i1;
    for (int k = 0; k < sides; ++k) {
        const double a = 2 * kPi * k / sides;
        o0.push_back(m.addVertex({r * std::cos(a), r * std::sin(a), 0}));
        o1.push_back(m.addVertex({r * std::cos(a), r * std::sin(a), len}));
        if (hole > 0) {
            i0.push_back(m.addVertex({hole * std::cos(a), hole * std::sin(a), 0}));
            i1.push_back(m.addVertex({hole * std::cos(a), hole * std::sin(a), len}));
        }
    }
    m.addFaceRaw(o0, hole > 0 ? std::vector<std::vector<Id>>{i0} : std::vector<std::vector<Id>>{}, {0, 0, -1});
    m.addFaceRaw(o1, hole > 0 ? std::vector<std::vector<Id>>{i1} : std::vector<std::vector<Id>>{}, {0, 0, 1});
    std::vector<std::pair<Id, Id>> soft;
    for (int k = 0; k < sides; ++k) {
        const int j = (k + 1) % sides;
        const double a = 2 * kPi * (k + 0.5) / sides;
        m.addFaceRaw({o0[k], o0[j], o1[j], o1[k]}, {}, {std::cos(a), std::sin(a), 0});
        soft.push_back({o0[k], o1[k]});
        if (hole > 0) {
            m.addFaceRaw({i0[k], i0[j], i1[j], i1[k]}, {}, {-std::cos(a), -std::sin(a), 0});
            soft.push_back({i0[k], i1[k]});
        }
    }
    for (auto [a, b] : soft)
        if (Id e = m.findEdge(a, b); e != kNone) m.edges[e].soft = m.edges[e].smooth = true;
    paintAll(m, mat);
    m.touch();
    ComponentDef d;
    d.name = name;
    d.mesh = std::move(m);
    doc.state.defs.push_back(std::move(d));
    Instance in;
    in.def = (Id)doc.state.defs.size() - 1;
    in.xf = xf;
    doc.state.instances.push_back(in);
    return (Id)doc.state.instances.size() - 1;
}

// The pictures of the stairs: the kinds side by side, a ramp and the stairs in its place, the dialog.
void stairShots(MainWindow& w, Viewport* vp, Document& doc, const QDir& dir) {
    auto pump = [](int ms) {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < ms) QApplication::processEvents(QEventLoop::AllEvents, 20);
    };
    auto place = [&](const Mesh& m, const Vec3& at) {
        ComponentDef def;
        def.name = "Stairs", def.mesh = m;
        doc.state.defs.push_back(std::move(def));
        Instance in;
        in.def = (Id)doc.state.defs.size() - 1;
        in.xf = Mat4::translation(at);
        doc.state.instances.push_back(in);
    };
    auto view = [&](const Vec3& eye, const Vec3& target, const char* name) {
        doc.selection.clear();
        doc.notifySelection();
        doc.notifyChanged();
        Camera& c = vp->camera();
        c.perspective = true, c.target = target, c.eye = target + eye;
        vp->update();
        pump(500);
        vp->grabFramebuffer().save(dir.filePath(QString::fromLatin1(name)));
    };
    auto fresh = [&] {
        doc.reset();
        doc.style.sun = doc.style.shadows = doc.style.ambientOcclusion = true;
        doc.style.sunAzimuth = 220, doc.style.sunAltitude = 45;
    };
    fresh();
    for (int k = 0; k < kStairKindCount; ++k)
        for (int row = 0; row < 2; ++row) {
            StairParams p;
            p.kind = StairKind(k);
            p.rail = k % 2 ? StairRail::Balusters : row ? StairRail::Panel : StairRail::Handrail;
            p.build = row ? StairBuild::Stringers : k == 0 ? StairBuild::Solid : StairBuild::Slab;
            p.turn = row ? StairTurn::Winders : StairTurn::Landing;
            p.closedRisers = k % 2, p.roundRail = k >= 4;
            if (p.kind == StairKind::Spiral) p.innerRadius = 0.06, p.width = 0.8, p.build = row ? StairBuild::Floating : StairBuild::Slab;
            Mesh m;
            if (buildStairs(p, m)) place(m, Vec3(k * 4.5, row * 7.5, 0));
        }
    view(Vec3(-9, -17, 15), Vec3(11, 5, 0), "stairs_kinds.png");
    view(Vec3(2.5, -5, 4), Vec3(4, 1.6, 1.2), "stairs_l.png");
    view(Vec3(-1.5, -6, 3.5), Vec3(3.6, 10, 1.2), "stairs_l_winders.png");
    view(Vec3(3, -5, 1.5), Vec3(8.5, 1.8, 1.2), "stairs_u_slab.png");
    view(Vec3(1, -5, 5), Vec3(8.5, 9.5, 1.2), "stairs_u_winders.png");
    view(Vec3(1, -5, 3), Vec3(17.4, 7.5, 1.5), "stairs_spiral.png");
    view(Vec3(4, -5, 3), Vec3(21, 8.5, 1.4), "stairs_curved.png");
    // a ramp, and what is made of it
    fresh();
    Mesh& m = doc.mesh();
    const Vec3 pts[6] = {{0, 0, 0}, {1.2, 0, 0}, {1.2, 3, 0}, {0, 3, 0}, {0, 3, 1.7}, {1.2, 3, 1.7}};
    for (const Vec3& q : pts) m.addVertex(q);
    for (const std::vector<Id>& f : std::vector<std::vector<Id>>{{0, 3, 2, 1}, {0, 1, 5, 4}, {2, 3, 4, 5}, {0, 4, 3}, {1, 2, 5}}) m.addFaceRaw(f, {});
    m.touch();
    Selection s;
    s.faces = {1};
    RampShape ramp;
    StairParams p;
    p.build = StairBuild::Solid, p.topTread = true;
    Mesh made;
    if (findRamps(doc.state, s, ramp) && buildRampStairs(ramp, p, made)) place(made, Vec3(2.2, 0, 0));
    view(Vec3(-3, -5, 3), Vec3(1.7, 1.4, 0.7), "stairs_ramp.png");
    // the dialog
    for (const char* act : {"stairs", "stairsramp"}) {
        fresh();
        QTimer::singleShot(900, &w, [&, act] {
            auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dlg) return;
            if (!act[6]) {
                dlg->findChild<QComboBox*>(QStringLiteral("stairKind"))->setCurrentIndex(1);
                dlg->findChild<QComboBox*>(QStringLiteral("stairBuild"))->setCurrentIndex(2);
                dlg->findChild<QComboBox*>(QStringLiteral("stairRail"))->setCurrentIndex(2);
            }
            pump(900);
            dlg->grab().save(dir.filePath(QStringLiteral("stairs_dialog%1.png").arg(act[6] ? "_ramp" : "")));
            dlg->reject();
        });
        if (act[6]) {
            fresh();
            Mesh& r = doc.mesh();
            for (const Vec3& q : pts) r.addVertex(q);
            for (const std::vector<Id>& f : std::vector<std::vector<Id>>{{0, 3, 2, 1}, {0, 1, 5, 4}, {2, 3, 4, 5}, {0, 4, 3}, {1, 2, 5}}) r.addFaceRaw(f, {});
            r.touch();
            doc.selection.faces = {1};
        }
        if (QAction* a = w.findChild<QAction*>(QString::fromLatin1(act))) a->trigger();
    }
}

void gearUpShots(MainWindow& w, Viewport* vp, Document& doc, const QDir& dir) {
    auto frame = [&](const QString& name) {
        vp->update();
        pump(60);
        save(vp->grabFramebuffer(), dir.filePath(name + QStringLiteral(".png")));
    };
    doc.reset();
    doc.style = RenderStyle();
    doc.style.sun = true;
    doc.style.shadows = true;
    doc.style.ambientOcclusion = true;
    doc.style.sunAzimuth = 230;
    doc.style.sunAltitude = 50;
    doc.style.showAxes = false;
    const Id brass = addColor(doc, "Brass", Color::rgb8(214, 172, 72)), steel = addColor(doc, "Steel", Color::rgb8(120, 150, 190));
    const double mm = 0.001;
    auto round = [&](const char* name, double r, double hole, double len, int sides, Id mat, const Mat4& xf) {
        return roundPart(doc, name, r, hole, len, sides, mat, xf);
    };
    // Axes along Y, 26.5 mm up: the disc (25 mm, a 5 mm hole, 5 mm thick) between two 7 mm rods 52 mm long.
    const Mat4 alongY = Mat4::rotation({1, 0, 0}, -kPi / 2);
    const double h = 26.5 * mm;
    const Id cog = round("Cog", 12.5 * mm, 2.5 * mm, 5 * mm, 48, brass, Mat4::translation({0, 0, h}) * alongY);
    const Id left = round("Rod", 3.5 * mm, 0, 52 * mm, 24, steel, Mat4::translation({-16 * mm, -23.5 * mm, h}) * alongY);
    round("Rod", 3.5 * mm, 0, 52 * mm, 24, steel, Mat4::translation({16 * mm, -23.5 * mm, h}) * alongY);
    // (the two rods: one component, placed twice)
    doc.state.instances.back().def = doc.state.instances[left].def;
    doc.state.defs.pop_back();
    ++doc.materialsRevision;
    doc.notifyChanged();
    auto view = [&](const Vec3& eye, const Vec3& target) {
        Camera& c = vp->camera();
        c.perspective = true;
        c.target = target;
        c.eye = target + eye;
        vp->update();
        pump(120);
    };
    const Vec3 middle(0, 2 * mm, h);
    view(Vec3(-60, -85, 55) * mm, middle);
    frame(QStringLiteral("gears_adapt_1_parts"));
    doc.selection.clear();
    for (Id i = 0; i < (Id)doc.state.instances.size(); ++i) doc.selection.instances.insert(i);
    doc.notifySelection();
    frame(QStringLiteral("gears_adapt_2_selected"));

    // The dialog over the window, its gears in the model.
    QAction* act = w.findChild<QAction*>(QStringLiteral("gearup"));
    QTimer::singleShot(700, &w, [&] {
        auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dlg) return;
        if (auto* pro = dlg->findChild<QCheckBox*>(QStringLiteral("gearUpEngineering"))) pro->setChecked(false);
        dlg->adjustSize();
        // (over the panels on the right: the gears in the view stay in sight)
        dlg->move(w.mapToGlobal(QPoint(w.width() - dlg->width() - 12, 96)));
        pump(300);
        QImage shot = w.grab().toImage();
        {
            // (the window's grab leaves the 3D view out while a dialog is up: its own frame goes in)
            QPainter p(&shot);
            const QImage view = vp->grabFramebuffer();
            p.drawImage(QRect(vp->mapToGlobal(QPoint(0, 0)) - w.mapToGlobal(QPoint(0, 0)), vp->size()), view);
            const QPoint at = dlg->mapToGlobal(QPoint(0, 0)) - w.mapToGlobal(QPoint(0, 0));
            p.drawImage(at, dlg->grab().toImage());
            p.setPen(QPen(QColor(90, 90, 90), 1));
            p.drawRect(QRect(at, dlg->size()).adjusted(0, 0, -1, -1));
        }
        save(shot, dir.filePath(QStringLiteral("gears_adapt_3_dialog.png")));
        if (auto* pro = dlg->findChild<QCheckBox*>(QStringLiteral("gearUpEngineering"))) pro->setChecked(true);
        pump(200);
        save(dlg->grab().toImage(), dir.filePath(QStringLiteral("gears_adapt_4_engineering.png")));
        if (auto* pro = dlg->findChild<QCheckBox*>(QStringLiteral("gearUpEngineering"))) pro->setChecked(false);
        dlg->accept();
    });
    if (act) act->trigger();
    pump(100);
    doc.selection.clear();
    doc.notifySelection();
    // Close up, looking along the axes: every tooth in a gap.
    view(Vec3(-22, -105, 38) * mm, Vec3(0, -2 * mm, h));
    frame(QStringLiteral("gears_adapt_5_result"));
    // Turning: the disc two of its teeth a loop, the rods at their speeds (each about its own axis).
    {
        // (the speeds from the teeth the gears now remember)
        int zc = 0, zr = 0;
        GearParams g;
        if (gearFromComponent(doc.state.defs[doc.state.instances[cog].def].extra, "", g)) zc = g.teeth;
        if (gearFromComponent(doc.state.defs[doc.state.instances[left].def].extra, "", g)) zr = g.teeth;
        std::vector<Mat4> base;
        for (const Instance& in : doc.state.instances) base.push_back(in.xf);
        view(Vec3(-60, -85, 55) * mm * 0.9, middle);
        const int N = 36;
        for (int i = 0; zc && zr && i < N; ++i) {
            const double t = 2 * 2 * kPi / zc * i / N;
            for (Id k = 0; k < (Id)doc.state.instances.size(); ++k) {
                const Vec3 c = base[k].transformPoint({0, 0, 0});
                const double a = k == cog ? t : -t * zc / zr;
                doc.state.instances[k].xf = Mat4::translation(c) * Mat4::rotation({0, 1, 0}, a) * Mat4::translation(c * -1.0) * base[k];
            }
            doc.notifyChanged();
            frame(QStringLiteral("gears_adapt_turn_%1").arg(i, 3, 10, QLatin1Char('0')));
        }
    }
    doc.reset();
}

// Make Gears from Selected, roles (GEARS.md): a rod across a wheel's rim becomes a worm and its wheel; a rod beside a
// gear, made a lead screw, drives a carriage along it.
void gearRoleShots(MainWindow& w, Viewport* vp, Document& doc, const QDir& dir) {
    auto frame = [&](const QString& name) {
        vp->update();
        pump(60);
        save(vp->grabFramebuffer(), dir.filePath(name + QStringLiteral(".png")));
    };
    auto view = [&](const Vec3& eye, const Vec3& target) {
        Camera& c = vp->camera();
        c.perspective = true;
        c.target = target;
        c.eye = target + eye;
        vp->update();
        pump(120);
    };
    auto setup = [&] {
        doc.reset();
        doc.style = RenderStyle();
        doc.style.sun = true;
        doc.style.shadows = true;
        doc.style.ambientOcclusion = true;
        doc.style.sunAzimuth = 230;
        doc.style.sunAltitude = 50;
        doc.style.showAxes = false;
    };
    // The dialog over the window (its parts in the model), then what `then` does in it, then Make Gears.
    QAction* act = w.findChild<QAction*>(QStringLiteral("gearup"));
    auto dialogShot = [&](const QString& name, const std::function<void(QDialog*)>& then) {
        QTimer::singleShot(700, &w, [&, name, then] {
            auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dlg) return;
            if (auto* pro = dlg->findChild<QCheckBox*>(QStringLiteral("gearUpEngineering"))) pro->setChecked(false);
            if (then) then(dlg);
            pump(400);
            dlg->adjustSize();
            dlg->move(w.mapToGlobal(QPoint(w.width() - dlg->width() - 12, 96)));
            pump(300);
            QImage shot = w.grab().toImage();
            {
                QPainter p(&shot);
                p.drawImage(QRect(vp->mapToGlobal(QPoint(0, 0)) - w.mapToGlobal(QPoint(0, 0)), vp->size()), vp->grabFramebuffer());
                const QPoint at = dlg->mapToGlobal(QPoint(0, 0)) - w.mapToGlobal(QPoint(0, 0));
                p.drawImage(at, dlg->grab().toImage());
                p.setPen(QPen(QColor(90, 90, 90), 1));
                p.drawRect(QRect(at, dlg->size()).adjusted(0, 0, -1, -1));
            }
            save(shot, dir.filePath(name + QStringLiteral(".png")));
            dlg->accept();
        });
        if (act) act->trigger();
        pump(100);
    };
    const double mm = 0.001;
    // Each part turned at its planned speed (t: turns of the part that stays put, in radians), from where it was made.
    auto turnAll = [&](const GearUpPlan& plan, const std::vector<Mat4>& base, double t) {
        for (const GearUpPart& P : plan.parts) {
            if (P.group < 0) continue;
            const Vec3 c = P.base + P.move;
            doc.state.instances[P.instance].xf =
                Mat4::translation(c) * Mat4::rotation(P.axis, t * P.speed) * Mat4::translation(c * -1.0) * base[P.instance];
        }
    };
    auto speedOf = [](const GearUpPlan& plan, Id inst) {
        for (const GearUpPart& P : plan.parts)
            if (P.instance == inst) return P.speed;
        return 1.0;
    };

    // ---- a worm and its wheel ----------------------------------------------------------------------------------
    setup();
    Id brass = addColor(doc, "Brass", Color::rgb8(214, 172, 72)), steel = addColor(doc, "Steel", Color::rgb8(120, 150, 190));
    const double h = 22 * mm;
    // The wheel standing up (axis along Y), 30 mm across; the rod (10 mm, 44 long) lying along X on its rim, by eye.
    const Mat4 alongY = Mat4::rotation({1, 0, 0}, -kPi / 2), alongX = Mat4::rotation({0, 1, 0}, kPi / 2);
    const Id wheel = roundPart(doc, "Wheel", 15 * mm, 2.5 * mm, 6 * mm, 64, brass, Mat4::translation({0, -3 * mm, h}) * alongY);
    const Id worm = roundPart(doc, "Worm", 5 * mm, 0, 44 * mm, 32, steel, Mat4::translation({-22 * mm, 0, h + 20.2 * mm}) * alongX);
    ++doc.materialsRevision;
    doc.notifyChanged();
    const Vec3 mid(0, 0, h + 8 * mm);
    view(Vec3(-50, -80, 40) * mm, mid);
    doc.selection.clear();
    doc.selection.instances = {wheel, worm};
    doc.notifySelection();
    frame(QStringLiteral("gears_roles_1_worm_parts"));
    GearUpPlan wormPlan; // (what the dialog makes, with its first settings)
    planGears(doc.state, {wheel, worm}, GearUpOptions(), wormPlan);
    dialogShot(QStringLiteral("gears_roles_2_worm_dialog"), nullptr);
    doc.selection.clear();
    doc.notifySelection();
    view(Vec3(-34, -62, 26) * mm, Vec3(0, 0, h + 14 * mm));
    frame(QStringLiteral("gears_roles_3_worm"));
    {
        // Turning: the worm a whole turn, the wheel one tooth.
        std::vector<Mat4> base;
        for (const Instance& in : doc.state.instances) base.push_back(in.xf);
        const int N = 36;
        for (int i = 0; i < N; ++i) {
            turnAll(wormPlan, base, 2 * kPi * i / N / std::fabs(speedOf(wormPlan, worm)));
            doc.notifyChanged();
            frame(QStringLiteral("gears_roles_worm_turn_%1").arg(i, 3, 10, QLatin1Char('0')));
        }
    }

    // ---- a gear turning a lead screw, a carriage on it -----------------------------------------------------------
    setup();
    brass = addColor(doc, "Brass", Color::rgb8(214, 172, 72));
    steel = addColor(doc, "Steel", Color::rgb8(120, 150, 190));
    const Id blue = addColor(doc, "Carriage", Color::rgb8(70, 110, 170));
    // Standing up: a 24 mm gear at the bottom, an 8 mm rod 70 long beside it; a carriage (a block with a hole) on it.
    const Id gear = roundPart(doc, "Gear", 12 * mm, 2.5 * mm, 8 * mm, 64, brass, Mat4::translation({0, 0, 4 * mm}));
    const Id rod = roundPart(doc, "Rod", 4 * mm, 0, 70 * mm, 32, steel, Mat4::translation({16 * mm, 0, 2 * mm}));
    Id carriage = kNone;
    {
        Mesh m;
        m.drawPolyline({{-7 * mm, -7 * mm, 0}, {7 * mm, -7 * mm, 0}, {7 * mm, 7 * mm, 0}, {-7 * mm, 7 * mm, 0}}, true);
        std::vector<Vec3> c;
        for (int k = 0; k < 32; ++k) c.push_back({4.2 * mm * std::cos(2 * kPi * k / 32), 4.2 * mm * std::sin(2 * kPi * k / 32), 0});
        m.drawPolyline(c, true);
        for (Id f = 0; f < (Id)m.faces.size(); ++f)
            if (m.faces[f].alive && !m.faces[f].holes.empty()) {
                m.pushPull(f, 8 * mm);
                break;
            }
        for (Id f = 0; f < (Id)m.faces.size(); ++f) // (the disc left in the hole)
            if (m.faces[f].alive && m.faces[f].holes.empty() && m.faces[f].outer.size() == 32) m.eraseFace(f);
        paintAll(m, blue);
        m.touch();
        ComponentDef d;
        d.name = "Carriage";
        d.mesh = std::move(m);
        doc.state.defs.push_back(std::move(d));
        Instance in;
        in.def = (Id)doc.state.defs.size() - 1;
        in.xf = Mat4::translation({16 * mm, 0, 46 * mm});
        doc.state.instances.push_back(in);
        carriage = (Id)doc.state.instances.size() - 1;
    }
    ++doc.materialsRevision;
    doc.notifyChanged();
    const Vec3 mid2(8 * mm, 0, 30 * mm);
    view(Vec3(-75, -95, 45) * mm, mid2);
    doc.selection.clear();
    doc.selection.instances = {gear, rod};
    doc.notifySelection();
    GearUpPlan leadPlan;
    {
        GearUpOptions o;
        o.helixAngle = 20;
        o.roles[rod] = GearRole::LeadScrew;
        planGears(doc.state, {gear, rod}, o, leadPlan);
    }
    dialogShot(QStringLiteral("gears_roles_4_leadscrew_dialog"), [&](QDialog* dlg) {
        if (auto* role = dlg->findChild<QComboBox*>(QStringLiteral("gearUpRole_%1").arg(rod)))
            role->setCurrentIndex(role->findData(int(GearRole::LeadScrew)));
        if (auto* hx = dlg->findChild<QSpinBox*>(QStringLiteral("gearUpHelix"))) hx->setValue(20);
    });
    doc.selection.clear();
    doc.notifySelection();
    view(Vec3(-36, -62, 14) * mm, Vec3(10 * mm, 0, 22 * mm));
    frame(QStringLiteral("gears_roles_5_leadscrew"));
    {
        // Turning: the rod three turns, the gear (three times its teeth) one: the carriage 3 leads (4.5 mm) up.
        std::vector<Mat4> base;
        for (const Instance& in : doc.state.instances) base.push_back(in.xf);
        view(Vec3(-75, -95, 45) * mm * 0.85, mid2);
        const int N = 36;
        const double rodSpeed = speedOf(leadPlan, rod);
        for (int i = 0; i < N; ++i) {
            const double turns = 3.0 * i / N; // of the rod
            turnAll(leadPlan, base, 2 * kPi * turns / std::fabs(rodSpeed));
            // (a right-hand thread turning the right-hand way about +Z pushes a held nut down: it climbs the other way)
            doc.state.instances[carriage].xf = Mat4::translation({0, 0, -(rodSpeed > 0 ? 1 : -1) * 1.5 * mm * turns}) * base[carriage];
            doc.notifyChanged();
            frame(QStringLiteral("gears_roles_lead_turn_%1").arg(i, 3, 10, QLatin1Char('0')));
        }
    }
    doc.reset();
}

} // namespace

int runScreenshots(MainWindow& w, const QString& dirPath) {
    QDir dir(dirPath);
    dir.mkpath(QStringLiteral("."));
    auto* vp = w.findChild<Viewport*>();
    if (!vp || !vp->renderOk()) return 1;
    Document& doc = vp->doc();
    w.resize(1500, 920);
    pump(300);
    // GS_SHOTS=bones: only the Bones panel's picture (Spatia's default avatar, its hand picked)
    if (qEnvironmentVariable("GS_SHOTS") == QLatin1String("bones")) {
        if (!w.openFile(QStringLiteral(FORMA_SOURCE_DIR "/samples/avatar_default.forma"))) return 1;
        // (the Bones settings are in Properties while the Bone tool is equipped)
        vp->setTool(ToolId::Bone);
        if (auto* dk = w.findChild<QDockWidget*>(QStringLiteral("PropertiesPanel"))) dk->show(), dk->raise();
        pump(100);
        if (auto* bones = w.findChild<BonesPanel*>())
            if (auto* tree = bones->findChild<QTreeWidget*>())
                for (QTreeWidgetItemIterator it(tree); *it; ++it)
                    if ((*it)->text(0) == QLatin1String("hand.R")) tree->setCurrentItem(*it);
        vp->setStandardView(Vec3(-0.7, -1, 0.45).normalized());
        vp->zoomExtents();
        pump(400);
        save(w.grab().toImage(), dir.filePath(QStringLiteral("bones.png")));
        doc.modified = false;
        return 0;
    }
    // GS_SHOTS=blueprint: the window (the view icons, the Render menu's model), then Render > Selection > Create
    // Blueprint of every component of GS_SHOTS_FILE (else the default avatar), its preview dialog open.
    if (qEnvironmentVariable("GS_SHOTS") == QLatin1String("blueprint")) {
        const QString file = qEnvironmentVariable("GS_SHOTS_FILE", QStringLiteral(FORMA_SOURCE_DIR "/samples/avatar_default.forma"));
        if (!w.openFile(file)) return 1;
        vp->setStandardView(Vec3(1, 1, -0.8).normalized());
        vp->zoomExtents();
        for (Id i = 0; i < (Id)doc.state.instances.size(); ++i)
            if (doc.state.instances[i].alive) doc.selection.instances.insert(i);
        vp->update();
        pump(400);
        save(w.grab().toImage(), dir.filePath(QStringLiteral("window.png")));
        QTimer::singleShot(900, &w, [&] {
            if (auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
                save(dlg->grab().toImage(), dir.filePath(QStringLiteral("blueprint_dialog.png")));
                dlg->reject();
            }
        });
        w.createBlueprint(false);
        doc.modified = false;
        return 0;
    }
    // GS_SHOTS=rig: the four views, a column with two bones, its upper bone's weights as a heat map, Weight Paint in hand
    if (qEnvironmentVariable("GS_SHOTS") == QLatin1String("rig")) {
        doc.reset();
        Mesh& m = doc.state.mesh;
        std::vector<std::vector<Id>> rings;
        for (int k = 0; k <= 12; ++k) {
            std::vector<Id> r;
            for (int i = 0; i < 12; ++i) {
                const double a = 2 * kPi * i / 12;
                r.push_back(m.addVertexRaw(Vec3(0.25 * std::cos(a), 0.25 * std::sin(a), 0.2 * k)));
            }
            rings.push_back(r);
        }
        for (int k = 0; k < 12; ++k)
            for (int i = 0; i < 12; ++i) m.addFaceRaw({rings[k][i], rings[k][(i + 1) % 12], rings[k + 1][(i + 1) % 12], rings[k + 1][i]}, {});
        m.touch();
        Skeleton& sk = doc.state.skeleton;
        Bone lo, hi;
        lo.name = "upper_arm", lo.head = Vec3(0, 0, 0), lo.tail = Vec3(0, 0, 1.2);
        hi.name = "forearm", hi.head = Vec3(0, 0, 1.2), hi.tail = Vec3(0, 0, 2.4);
        const Id bl = sk.add(lo), bh = sk.add(hi);
        sk.bones[bh].parent = bl;
        for (int k = 0; k <= 12; ++k) {   // (a soft joint: the forearm's share rising through the elbow)
            const double t = std::clamp((0.2 * k - 0.8) / 0.8, 0.0, 1.0), wv = t * t * (3 - 2 * t);
            for (Id v : rings[k]) sk.setWeight(v, bl, 1), sk.setWeight(v, bh, float(wv));
        }
        doc.notifyChanged();
        for (QAction* a : w.findChildren<QAction*>())
            if (a->text().startsWith(QStringLiteral("&Four Views"))) a->setChecked(true);
        pump(200);
        vp->setTool(ToolId::WeightPaint);
        for (Viewport* v : w.findChildren<Viewport*>()) v->setActiveBone(bh), v->zoomExtents();
        vp->setStandardView(Vec3(-0.7, -1, -0.45).normalized());
        vp->zoomExtents();
        pump(500);
        // (the window's picture, each view's own laid over it: a window grab leaves out what is painted over the 3D)
        QImage img = w.grab().toImage();
        {
            QPainter pt(&img);
            const double k = img.width() / double(std::max(1, w.width()));
            for (Viewport* v : w.findChildren<Viewport*>()) {
                const QPoint at = v->mapTo(&w, QPoint(0, 0));
                pt.drawImage(QRectF(at.x() * k, at.y() * k, v->width() * k, v->height() * k), v->grabFramebuffer());
            }
        }
        save(img, dir.filePath(QStringLiteral("rig.png")));
        doc.modified = false;
        return 0;
    }
    // GS_SHOTS=stairs: only the pictures of the stairs (DOCUMENTATION.md, Stairs).
    if (qEnvironmentVariable("GS_SHOTS") == QLatin1String("stairs")) {
        stairShots(w, vp, doc, dir);
        doc.modified = false;
        return 0;
    }
    // GS_SHOTS=gearup: only the pictures of Make Gears from Selected (GEARS.md, The easy way, and roles).
    if (qEnvironmentVariable("GS_SHOTS") == QLatin1String("gearup")) {
        gearUpShots(w, vp, doc, dir);
        gearRoleShots(w, vp, doc, dir);
        doc.modified = false;
        return 0;
    }
    // GS_SHOTS=gears: only the pictures of GEARS.md.
    if (qEnvironmentVariable("GS_SHOTS") == QLatin1String("gears")) {
        gearShots(vp, doc, dir);
        gearUpShots(w, vp, doc, dir);
        gearRoleShots(w, vp, doc, dir);
        doc.modified = false;
        return 0;
    }

    // 1. The window: the house, its panels and the Animator.
    doc.reset();
    buildHouse(doc);
    doc.style.sun = true;
    doc.style.shadows = true;
    doc.style.ambientOcclusion = true;
    doc.style.sunAzimuth = 220;
    doc.style.sunAltitude = 38;
    doc.notifyChanged();
    vp->setStandardView(Vec3(-0.55, 1, -0.6).normalized());
    vp->zoomExtents();
    if (auto* animDock = w.findChild<QDockWidget*>(QStringLiteral("AnimatorPanel"))) animDock->show();
    // A component to animate: a box rolling across the lawn.
    {
        Mesh crate;
        PrimitiveParams bp;
        bp.kind = PrimitiveKind::Box;
        bp.width = bp.depth = bp.height = 0.8;
        buildPrimitive(bp, crate);
        Selection sel;
        Mesh& m = doc.mesh();
        appendMesh(m, crate, Mat4::translation({8, -2.5, 0}), nullptr, nullptr, false, &sel);
        doc.beginOp("Crate");
        const Id inst = makeComponent(doc.state, sel, "Crate");
        doc.commitOp();
        doc.selection.clear();
        doc.selection.instances.insert(inst);
        doc.notifySelection();
        if (auto* anim = w.findChild<AnimatorPanel*>()) {
            anim->modelReplaced();
            anim->addLayersFromSelection();
            anim->setFrame(40);
            doc.beginOp("Move");
            const Vec3 c(8, -2.5, 0.4);
            doc.state.instances[inst].xf = Mat4::translation({0, 6, 0}) * Mat4::translation(c) * Mat4::rotation({1, 0, 0}, -kPi) *
                                           Mat4::translation(-c) * doc.state.instances[inst].xf;
            doc.commitOp();
            anim->setFrame(18);
        }
    }
    pump(400);
    save(w.grab().toImage(), dir.filePath(QStringLiteral("window.png")));

    // 2. Animator frames (the viewport) for animator.gif.
    if (auto* anim = w.findChild<AnimatorPanel*>()) {
        for (int f = 1; f <= 40; f += 1) {
            anim->setFrame(f);
            pump(30);
            save(vp->grabFramebuffer(), dir.filePath(QStringLiteral("animator_%1.png").arg(f, 3, 10, QLatin1Char('0'))));
        }
        anim->setFrame(1);
    }
    if (auto* animDock = w.findChild<QDockWidget*>(QStringLiteral("AnimatorPanel"))) animDock->hide();

    // 3. Cinematic lighting: ray traced shadows and light rays.
    doc.style.cinematic = true;
    doc.style.lightRays = 0.8;
    doc.style.sunAltitude = 24;
    doc.style.sunAzimuth = 250;
    doc.selection.clear();
    doc.notifySelection();
    vp->setStandardView(Vec3(-0.9, 1, -0.35).normalized());
    vp->zoomExtents();
    pump(600);
    save(vp->grabFramebuffer(), dir.filePath(QStringLiteral("cinematic.png")));
    doc.style.cinematic = false;

    // 4. Push/Pull frames: a rectangle grows into a tower next to the house.
    {
        Mesh& m = doc.mesh();
        m.drawPolyline({{8, 3, 0}, {10, 3, 0}, {10, 6, 0}, {8, 6, 0}}, true);
        doc.state.timeline.layers.clear();
        doc.notifyChanged();
        vp->setStandardView(Vec3(-0.55, 1, -0.6).normalized());
        vp->zoomExtents();
        pump(200);
        for (int i = 0; i <= 24; ++i) {
            const double h = 0.2 * i;
            doc.beginOp("Push/Pull");
            Mesh& mm = doc.mesh();
            const Id f = facesWhere(mm, [&](Id g) { return mm.pointInFace(g, {9, 4.5, 0}, false) && std::fabs(mm.faces[g].normal.z) > 0.99; });
            if (f != kNone && h > 0) {
                const Id moved = mm.pushPull(f, h);
                Vec3 mn, mx;
                bool any = false;
                mm.bounds(mn, mx, any);
                if (moved == kNone || mn.z < -0.01) { // went down: the other way
                    doc.cancelOp();
                    doc.beginOp("Push/Pull");
                    Mesh& m2 = doc.mesh();
                    const Id g = facesWhere(m2, [&](Id x) { return m2.pointInFace(x, {9, 4.5, 0}, false) && std::fabs(m2.faces[x].normal.z) > 0.99; });
                    if (g != kNone) m2.pushPull(g, -h);
                }
            }
            vp->update();
            pump(40);
            save(vp->grabFramebuffer(), dir.filePath(QStringLiteral("pushpull_%1.png").arg(i, 3, 10, QLatin1Char('0'))));
            doc.cancelOp();
        }
    }

    // 5. Hollow: a cut-away sphere for 3D printing.
    {
        doc.reset();
        Mesh& m = doc.mesh();
        PrimitiveParams sp;
        sp.kind = PrimitiveKind::Sphere;
        sp.radius = 1;
        sp.segments = 48;
        sp.rings = 24;
        buildPrimitive(sp, m);
        std::set<Id> all;
        for (Id f = 0; f < (Id)m.faces.size(); ++f)
            if (m.faces[f].alive) all.insert(f);
        HollowParams hp;
        hp.thickness = 0.15;
        hp.detail = 64;
        effectHollow(m, all, hp);
        // Cut the front half away to show the wall.
        for (Id f = 0; f < (Id)m.faces.size(); ++f)
            if (m.faces[f].alive && m.faceInteriorPoint(f).y < -0.02) m.eraseFace(f);
        m.touch();
        doc.style = RenderStyle();
        doc.style.sun = true;
        doc.style.shadows = true;
        doc.notifyChanged();
        vp->setStandardView(Vec3(-0.5, 1, -0.55).normalized());
        vp->zoomExtents();
        pump(300);
        save(vp->grabFramebuffer(), dir.filePath(QStringLiteral("hollow.png")));
    }
    // ---- Documentation scenes -----------------------------------------------
    // A wide viewport: no panels.
    for (QDockWidget* dk : w.findChildren<QDockWidget*>()) dk->hide();
    w.resize(1500, 900);
    pump(300);
    auto frame = [&](const QString& name) {
        vp->update();
        pump(40);
        save(vp->grabFramebuffer(), dir.filePath(name + QStringLiteral(".png")));
    };
    auto seq = [&](const QString& name, int i) { frame(QStringLiteral("%1_%2").arg(name).arg(i, 3, 10, QLatin1Char('0'))); };
    auto fresh = [&](bool shadows = true) {
        doc.reset();
        doc.style = RenderStyle();
        doc.style.sun = true;
        doc.style.shadows = shadows;
        doc.style.sunAzimuth = 230;
        doc.style.sunAltitude = 40;
        doc.style.showAxes = false;
        doc.mesh().groundFacesDown = false;
        doc.mesh().viewHint = Vec3(-5, -10, 8);
    };
    auto look = [&](const Vec3& dir, double closer = 0.72) {
        doc.notifyChanged();
        vp->setStandardView(dir.normalized());
        vp->zoomExtents();
        Camera& c = vp->camera();
        c.eye = c.target + (c.eye - c.target) * closer;
        pump(80);
    };
    const Vec3 iso(-0.55, 1, -0.6);

    // Hero: a little of everything, cinematic light.
    {
        fresh();
        Mesh& m = doc.mesh();
        const Id stone = addColor(doc, "Stone", Color::rgb8(190, 185, 175));
        const Id grass = addColor(doc, "Grass", Color::rgb8(105, 150, 75));
        const Id metal = addColor(doc, "Copper", Color::rgb8(196, 120, 70));
        const Id blue = addColor(doc, "Blue", Color::rgb8(70, 120, 200));
        const Id gold = addColor(doc, "Gold", Color::rgb8(230, 180, 60));
        const Id white = addColor(doc, "White", Color::rgb8(240, 240, 235));
        buildHouse(doc);
        Mesh part;
        part = bentStairs();
        paintAll(part, stone);
        place(m, part, Mat4::translation({8, 1, 0}));
        part = noisyGround(7);
        paintAll(part, grass);
        place(m, part, Mat4::translation({-9, -1, 0}));
        part = pipe();
        paintAll(part, metal);
        place(m, part, Mat4::translation({-1, -6, 0}));
        part = roundedBox();
        paintAll(part, white);
        place(m, part, Mat4::translation({3, -6.5, 0}));
        const struct { PrimitiveKind k; Id mat; double r; } prims[] = {
            {PrimitiveKind::Sphere, blue, 0.7}, {PrimitiveKind::Torus, gold, 0.7}, {PrimitiveKind::Dodecahedron, stone, 0.7},
            {PrimitiveKind::Cone, metal, 0.7}, {PrimitiveKind::GeoSphere, white, 0.7}};
        for (int i = 0; i < 5; ++i) {
            part = primitive(prims[i].k, prims[i].r, 0.25);
            paintAll(part, prims[i].mat);
            place(m, part, Mat4::translation({6.5 + i * 1.9, -6, 0}));
        }
        part = primitive(PrimitiveKind::Sphere, 1.0);
        VoxelateParams vx;
        vx.size = 0.25;
        effectVoxelate(part, allFaces(part), vx);
        paintAll(part, gold);
        place(m, part, Mat4::translation({-5.5, -7, 0}));
        m.touch();
        ++doc.materialsRevision;
        doc.style.cinematic = true;
        doc.style.lightRays = 0.4;
        doc.style.ambientOcclusion = true;
        doc.style.sunAltitude = 30;
        look(Vec3(-0.35, 1, -0.5), 0.62);
        frame(QStringLiteral("hero"));
        doc.style.cinematic = false;
    }

    // Line: a closed outline becomes a face.
    {
        fresh(false);
        const std::vector<Vec3> pts = {{0, 0, 0}, {3, 0, 0}, {3, 2, 0}, {1.5, 3, 0}, {0, 2, 0}, {0, 0, 0}};
        doc.mesh().drawLine(pts[0], pts[1]);
        look(iso);
        doc.mesh() = Mesh();
        doc.mesh().groundFacesDown = false;
        for (int i = 0; i + 1 < (int)pts.size(); ++i)
            for (int k = 1; k <= 6; ++k) {
                Mesh& m = doc.mesh();
                const Vec3 b = pts[i] + (pts[i + 1] - pts[i]) * (k / 6.0);
                Mesh before = m;
                m.drawLine(pts[i], b);
                seq(QStringLiteral("line"), i * 6 + k);
                if (k < 6) m = before;
            }
    }
    // Rectangle, then Circle and Polygon growing.
    {
        fresh(false);
        doc.mesh().drawPolyline({{0, 0, 0}, {3, 0, 0}, {3, 2, 0}, {0, 2, 0}}, true);
        look(iso);
        for (int i = 1; i <= 20; ++i) {
            doc.mesh() = Mesh();
            const double t = i / 20.0;
            doc.mesh().drawPolyline({{0, 0, 0}, {3 * t, 0, 0}, {3 * t, 2 * t, 0}, {0, 2 * t, 0}}, true);
            seq(QStringLiteral("rectangle"), i);
        }
        for (int i = 1; i <= 20; ++i) {
            doc.mesh() = Mesh();
            const double r = 1.2 * i / 20.0;
            std::vector<Vec3> c, h;
            for (int k = 0; k < 32; ++k) c.push_back(Vec3(1.5 + r * std::cos(k * kPi / 16), 1 + r * std::sin(k * kPi / 16), 0));
            for (int k = 0; k < 6; ++k) h.push_back(Vec3(4.5 + r * std::cos(k * kPi / 3), 1 + r * std::sin(k * kPi / 3), 0));
            doc.mesh().drawPolyline(c, true);
            doc.mesh().drawPolyline(h, true);
            seq(QStringLiteral("circle"), i);
        }
    }
    // Move (with a copy), Rotate and Scale a box.
    {
        fresh();
        const Id red = addColor(doc, "Red", Color::rgb8(200, 80, 70));
        Mesh b = boxMesh({0, 0, 0}, {1, 1, 1});
        paintAll(b, red);
        doc.mesh() = b;
        place(doc.mesh(), b, Mat4::translation({4, 2, 0}));
        look(iso);
        for (int i = 0; i <= 20; ++i) {
            doc.mesh() = b;
            place(doc.mesh(), b, Mat4::translation(Vec3(4, 2, 0) * (i / 20.0)));
            seq(QStringLiteral("move"), i);
        }
        doc.mesh() = b;
        look(iso);
        for (int i = 0; i <= 24; ++i) {
            doc.mesh() = Mesh();
            place(doc.mesh(), b, Mat4::translation({0.5, 0.5, 0}) * Mat4::rotation({0, 0, 1}, kPi / 2 * i / 24.0) * Mat4::translation({-0.5, -0.5, 0}));
            seq(QStringLiteral("rotate"), i);
        }
        doc.mesh() = b;
        place(doc.mesh(), b, Mat4::scale({2, 1.5, 2}));
        look(iso);
        for (int i = 0; i <= 20; ++i) {
            const double t = 1 + i / 20.0;
            doc.mesh() = Mesh();
            place(doc.mesh(), b, Mat4::scale({t, 1 + (t - 1) * 0.5, t}));
            seq(QStringLiteral("scale"), i);
        }
    }
    // Offset: an inset outline, pushed in.
    {
        fresh();
        const Id wood = addColor(doc, "Wood", Color::rgb8(170, 120, 70));
        Mesh slab = boxMesh({0, 0, 0}, {3, 2, 0.3});
        paintAll(slab, wood);
        doc.mesh() = slab;
        look(iso);
        for (int i = 0; i <= 20; ++i) {
            doc.mesh() = slab;
            Mesh& m = doc.mesh();
            const double d = 0.4 * std::min(1.0, i / 12.0);
            if (d > 0.01) m.drawPolyline({{d, d, 0.3}, {3 - d, d, 0.3}, {3 - d, 2 - d, 0.3}, {d, 2 - d, 0.3}}, true);
            if (i > 12) {
                for (Id f = 0; f < (Id)m.faces.size(); ++f)
                    if (m.faces[f].alive && m.faces[f].normal.z > 0.99 && m.pointInFace(f, {1.5, 1, 0.3}, false)) {
                        m.pushPull(f, -0.2 * (i - 12) / 8.0);
                        break;
                    }
            }
            seq(QStringLiteral("offset"), i);
        }
    }
    // Bend: straight stairs curving round.
    {
        fresh();
        Document tmp;
        QString err;
        loadNative(tmp, QStringLiteral(FORMA_SOURCE_DIR "/samples/stairs.forma"), nullptr, &err);
        const Mesh straight = flattenModel(tmp.state);
        Vec3 mn, mx;
        bool any;
        straight.bounds(mn, mx, any);
        const bool alongX = mx.x - mn.x >= mx.y - mn.y;
        const Vec3 a(mn.x, mn.y, mn.z), bEnd = alongX ? Vec3(mx.x, mn.y, mn.z) : Vec3(mn.x, mx.y, mn.z);
        const Id stone = addColor(doc, "Stone", Color::rgb8(190, 185, 175));
        doc.mesh() = straight;
        paintAll(doc.mesh(), stone);
        look(iso);
        for (int i = 0; i <= 24; ++i) {
            Mesh m = straight;
            BendParams bp;
            if (i > 0 && makeBend(a, bEnd, Vec3(0, 0, 1), kPi / 2 * i / 24.0, 24, bp)) effectBend(m, allFaces(m), nullptr, bp);
            paintAll(m, stone);
            doc.mesh() = m;
            seq(QStringLiteral("bend"), i);
        }
    }
    // Terraform: a mountain rising under the brush.
    {
        fresh();
        const Id grass = addColor(doc, "Grass", Color::rgb8(105, 150, 75));
        Mesh& m = doc.mesh();
        m.drawPolyline({{0, 0, 0}, {10, 0, 0}, {10, 10, 0}, {0, 10, 0}}, true);
        paintAll(m, grass);
        look(Vec3(-0.5, 1, -0.55));
        TerrainBrush brush;
        brush.radius = 3;
        brush.force = 1.2;
        brush.hardness = 0.3;
        TerrainStroke stroke(TerrainMode::Raise, brush);
        stroke.begin(m, {5, 5, 0}, *allFaces(m).begin(), {0, 0, 1});
        for (int i = 0; i <= 24; ++i) {
            if (i > 0) stroke.apply(m, {5 + std::sin(i * 0.4), 5, 0}, 0.08);
            paintAll(m, grass);
            m.touch();
            seq(QStringLiteral("terraform"), i);
        }
    }
    // Still pictures: Follow Me, Round Corners, primitives, solid tools, effects.
    auto still = [&](const QString& name, const std::function<void(Mesh&)>& build, Vec3 view = Vec3(-0.55, 1, -0.6)) {
        fresh();
        build(doc.mesh());
        doc.mesh().touch();
        ++doc.materialsRevision;
        look(view);
        frame(name);
    };
    const Id cMetal = kNone;
    (void)cMetal;
    // Follow Me: an H beam swept along a rising curve.
    {
        fresh();
        const Id steel = libMaterial(doc, "Brushed Steel");
        doc.mesh() = hBeam(1.0);
        paintAll(doc.mesh(), steel);
        ++doc.materialsRevision;
        look(Vec3(-0.6, 1, -0.55), 0.8);
        for (int i = 1; i <= 24; ++i) {
            doc.mesh() = hBeam(i / 24.0);
            paintAll(doc.mesh(), steel);
            seq(QStringLiteral("followme"), i);
        }
    }
    still(QStringLiteral("roundcorners"), [&](Mesh& m) {
        const Id white = addColor(doc, "White", Color::rgb8(235, 235, 230));
        Mesh sharp = boxMesh({0, 0, 0}, {1.6, 1.6, 1.2}), round = roundedBox();
        paintAll(sharp, white);
        paintAll(round, white);
        m = sharp;
        place(m, round, Mat4::translation({2.5, 0, 0}));
    });
    still(QStringLiteral("primitives"), [&](Mesh& m) {
        const PrimitiveKind kinds[] = {PrimitiveKind::Box, PrimitiveKind::Sphere, PrimitiveKind::GeoSphere, PrimitiveKind::Cylinder, PrimitiveKind::Cone,
                                       PrimitiveKind::Torus, PrimitiveKind::Tetrahedron, PrimitiveKind::Octahedron, PrimitiveKind::Dodecahedron,
                                       PrimitiveKind::Icosahedron};
        const Color cols[] = {Color::rgb8(200, 80, 70), Color::rgb8(70, 120, 200), Color::rgb8(230, 180, 60), Color::rgb8(105, 150, 75),
                              Color::rgb8(196, 120, 70), Color::rgb8(160, 90, 190), Color::rgb8(200, 80, 70), Color::rgb8(70, 120, 200),
                              Color::rgb8(230, 180, 60), Color::rgb8(105, 150, 75)};
        for (int i = 0; i < 10; ++i) {
            Mesh p = primitive(kinds[i], 0.6, 0.2);
            paintAll(p, addColor(doc, primitiveName(kinds[i]), cols[i]));
            place(m, p, Mat4::translation({(i % 5) * 1.8, (i / 5) * 1.8, 0}));
        }
    }, Vec3(-0.3, 1, -0.75));
    still(QStringLiteral("solidtools"), [&](Mesh& m) {
        const Id a = addColor(doc, "A", Color::rgb8(200, 80, 70)), b = addColor(doc, "B", Color::rgb8(70, 120, 200));
        Mesh box = boxMesh({0, 0, 0}, {1.2, 1.2, 1.2}), ball = primitive(PrimitiveKind::Sphere, 0.75);
        paintAll(box, a);
        paintAll(ball, b);
        Mesh ballAt;
        place(ballAt, ball, Mat4::translation({1.1, 1.1, 0.45}));
        const BoolOp ops[] = {BoolOp::Union, BoolOp::Difference, BoolOp::Intersect};
        for (int i = 0; i < 3; ++i) {
            Mesh r;
            if (booleanMeshes(box, ballAt, ops[i], r)) place(m, r, Mat4::translation({i * 3.0, 0, 0}));
        }
    });
    auto effectStill = [&](const QString& name, const std::function<void(Mesh&)>& fx) {
        still(name, [&](Mesh& m) {
            const Id c1 = addColor(doc, "Before", Color::rgb8(190, 190, 185)), c2 = addColor(doc, "After", Color::rgb8(90, 140, 210));
            Mesh before = primitive(PrimitiveKind::Sphere, 1.0), after = before;
            fx(after);
            paintAll(before, c1);
            paintAll(after, c2);
            m = before;
            place(m, after, Mat4::translation({2.8, 0, 0}));
        });
    };
    effectStill(QStringLiteral("fx_noise"), [](Mesh& m) {
        NoiseParams p;
        p.amount = 0.15;
        p.scale = 0.5;
        p.detail = 0.08;
        effectNoise(m, allFaces(m), p);
    });
    effectStill(QStringLiteral("fx_voxelate"), [](Mesh& m) {
        VoxelateParams p;
        p.size = 0.2;
        effectVoxelate(m, allFaces(m), p);
    });
    effectStill(QStringLiteral("fx_remesh"), [](Mesh& m) {
        RemeshParams p;
        p.shape = RemeshParams::Hexagons;
        p.cellsPerMeter = 4;
        effectRemesh(m, allFaces(m), p);
    });
    effectStill(QStringLiteral("fx_detriangulate"), [](Mesh& m) {
        effectTriangulate(m, allFaces(m));
        DetriangulateParams p;
        p.quads = true;
        effectDetriangulate(m, allFaces(m), p);
    });

    // Gear Notches: a gear, a notched plate and a rack, each a flat shape
    // given teeth and pulled up.
    still(QStringLiteral("fx_gear"), [&](Mesh& m) {
        const Id metal = addColor(doc, "Steel", Color::rgb8(90, 140, 210)), brass = addColor(doc, "Brass", Color::rgb8(214, 170, 70)),
                 red = addColor(doc, "Red", Color::rgb8(200, 80, 70));
        auto flat = [](const std::vector<Vec3>& pts) {
            Mesh f;
            f.groundFacesDown = false;
            f.viewHint = Vec3(0, 0, 10);
            f.drawPolyline(pts, true, f.newCurveId());
            return f;
        };
        auto pull = [](Mesh& f, double h) {
            for (Id g = 0; g < (Id)f.faces.size(); ++g)
                if (f.faces[g].alive && std::fabs(f.faces[g].normal.z) > 0.99) {
                    f.pushPull(g, h * f.faces[g].normal.z);
                    return;
                }
        };
        auto faces = [](const Mesh& f) {
            std::set<Id> s;
            for (Id g = 0; g < (Id)f.faces.size(); ++g)
                if (f.faces[g].alive) s.insert(g);
            return s;
        };
        std::vector<Vec3> ring;
        for (int i = 0; i < 64; ++i) ring.push_back(Vec3(std::cos(2 * kPi * i / 64), std::sin(2 * kPi * i / 64), 0));
        GearNotchParams gp;
        gp.profile = GearNotchParams::Gear;
        gp.count = 20;
        gp.depth = 0.16;
        gp.toothWidth = 0.55;
        gp.tipWidth = 0.45;
        Mesh gearM = flat(ring);
        gearNotch(gearM, faces(gearM), {}, gp);
        pull(gearM, 0.35);
        paintAll(gearM, metal);
        place(m, gearM, Mat4::translation({0, 0, 0}));

        Mesh plate = flat({{0, 0, 0}, {1.8, 0, 0}, {1.8, 1.8, 0}, {0, 1.8, 0}});
        GearNotchParams np;
        np.profile = GearNotchParams::Square;
        np.inward = true;
        np.count = 12;
        np.depth = 0.12;
        gearNotch(plate, faces(plate), {}, np);
        pull(plate, 0.2);
        paintAll(plate, brass);
        place(m, plate, Mat4::translation({1.7, -0.9, 0}));

        Mesh rack = flat({{0, 0, 0}, {3.2, 0, 0}, {3.2, 0.45, 0}, {0, 0.45, 0}});
        GearNotchParams rp;
        rp.profile = GearNotchParams::Trapezoid;
        rp.count = 14;
        rp.depth = 0.16;
        rp.tipWidth = 0.4;
        const Id top = rack.findEdge(rack.findVertex({0, 0.45, 0}), rack.findVertex({3.2, 0.45, 0}));
        gearNotch(rack, {}, {top}, rp);
        pull(rack, 0.25);
        paintAll(rack, red);
        place(m, rack, Mat4::translation({-1.2, -2.6, 0}));
    }, Vec3(-0.35, 0.8, -0.7));

    // Screw Thread: a bolt (carved in), a nut (carved into its hole) and a
    // rod with a raised square thread.
    still(QStringLiteral("fx_screw"), [&](Mesh& m) {
        const Id metal = addColor(doc, "Steel", Color::rgb8(90, 140, 210)), brass = addColor(doc, "Brass", Color::rgb8(214, 170, 70)),
                 red = addColor(doc, "Red", Color::rgb8(200, 80, 70));
        auto loop = [](int n, double r, double a0 = 0) {
            std::vector<Vec3> pts;
            for (int i = 0; i < n; ++i) pts.push_back(Vec3(r * std::cos(a0 + 2 * kPi * i / n), r * std::sin(a0 + 2 * kPi * i / n), 0));
            return pts;
        };
        auto pullUp = [](Mesh& f, double h) {
            for (Id g = 0; g < (Id)f.faces.size(); ++g)
                if (f.faces[g].alive && std::fabs(f.faces[g].normal.z) > 0.99) {
                    f.pushPull(g, h * f.faces[g].normal.z);
                    return;
                }
        };
        auto round = [](const Mesh& f, double rMax) {
            std::set<Id> s;
            for (Id g = 0; g < (Id)f.faces.size(); ++g)
                if (f.faces[g].alive && std::fabs(f.faces[g].normal.z) < 0.5) {
                    const Vec3 c = f.faceInteriorPoint(g);
                    if (std::hypot(c.x, c.y) < rMax) s.insert(g);
                }
            return s;
        };
        auto flat = [] {
            Mesh f;
            f.groundFacesDown = false;
            f.viewHint = Vec3(0, 0, 10);
            return f;
        };
        Mesh bolt = flat();
        bolt.drawPolyline(loop(48, 0.3), true, bolt.newCurveId());
        pullUp(bolt, 2.2);
        ScrewThreadParams bp;
        bp.pitch = 0.16;
        bp.depth = 0.1;
        screwThread(bolt, round(bolt, 1), bp);
        paintAll(bolt, metal);
        place(m, bolt, Mat4::translation({0, 0, 0}));

        Mesh nut = flat();
        nut.drawPolyline(loop(6, 0.75, kPi / 6), true);
        nut.drawPolyline(loop(48, 0.4), true, nut.newCurveId());
        for (Id g = 0; g < (Id)nut.faces.size(); ++g)
            if (nut.faces[g].alive && nut.faces[g].holes.empty()) nut.eraseFace(g);
        nut.removeOrphanVertices();
        pullUp(nut, 0.6);
        ScrewThreadParams np;
        np.pitch = 0.16;
        np.depth = 0.1;
        screwThread(nut, round(nut, 0.6), np);
        paintAll(nut, brass);
        place(m, nut, Mat4::translation({1.9, 0.2, 0}));

        Mesh beam = flat();
        beam.drawPolyline(loop(64, 0.35), true, beam.newCurveId());
        pullUp(beam, 1.6);
        ScrewThreadParams rp;
        rp.profile = ScrewThreadParams::Square;
        rp.inward = false;
        rp.pitch = 0.25;
        rp.depth = 0.1;
        rp.starts = 2;
        rp.segments = 64;
        screwThread(beam, round(beam, 1), rp);
        paintAll(beam, red);
        place(m, beam, Mat4::translation({0.6, -2.0, 0}));
    }, Vec3(-0.35, 0.8, -0.5));

    // Slicer: a ball cut to fit a small print bed, with pegs, pulled apart.
    {
        fresh();
        const Id c = addColor(doc, "Print", Color::rgb8(90, 140, 210));
        Mesh ball = primitive(PrimitiveKind::Sphere, 0.6);
        paintAll(ball, c);
        doc.mesh() = ball;
        Selection sel;
        for (Id f = 0; f < (Id)doc.mesh().faces.size(); ++f)
            if (doc.mesh().faces[f].alive) sel.faces.insert(f);
        SlicerParams p;
        p.size = Vec3(0.62, 0.62, 0.62);
        p.connector = SlicerParams::RoundPegs;
        p.connectorSize = 0.07;
        p.connectorLength = 0.06;
        p.margin = 0.03;
        p.clearance = 0.004;
        p.perCut = 3;
        p.spread = 0.35;
        sliceSelection(doc.state, sel, p);
        doc.selection.clear();
        doc.notifySelection();
        ++doc.materialsRevision;
        look(iso, 0.8);
        frame(QStringLiteral("fx_slicer"));
    }

    // Lights at night: coloured lamps over shapes and a terrain.
    {
        fresh();
        doc.style.sunAltitude = -20;
        doc.style.cinematic = true;
        doc.style.lightRays = 0.7;
        doc.style.showObjects = false;
        const Id white = addColor(doc, "White", Color::rgb8(235, 235, 230));
        Mesh& m = doc.mesh();
        Mesh g = noisyGround(12);
        paintAll(g, white);
        place(m, g, Mat4::translation({-6, -6, 0}));
        const PrimitiveKind kinds[] = {PrimitiveKind::Sphere, PrimitiveKind::Torus, PrimitiveKind::GeoSphere, PrimitiveKind::Dodecahedron};
        const Vec3 spots[] = {{-2, -1.5, 0.6}, {1.5, -2, 0.6}, {-1.5, 2, 0.6}, {2, 1.5, 0.6}};
        for (int i = 0; i < 4; ++i) {
            Mesh p = primitive(kinds[i], 0.9, 0.3);
            paintAll(p, white);
            place(m, p, Mat4::translation(spots[i]));
        }
        m.touch();
        ++doc.materialsRevision;
        const struct { Vec3 pos; Color c; } lamps[] = {
            {{-3, 0, 2.2}, Color(1.0f, 0.25f, 0.2f)}, {{3, -1, 2.2}, Color(0.2f, 0.45f, 1.0f)}, {{0, 3, 2.2}, Color(0.3f, 1.0f, 0.4f)}};
        for (const auto& l : lamps) {
            SceneObject o;
            o.pos = l.pos;
            o.color = l.c;
            o.intensity = 9;
            o.range = 9;
            doc.addObject(o);
        }
        SceneObject spot;
        spot.kind = SceneObject::SpotLight;
        spot.pos = Vec3(0, -3, 5);
        spot.target = Vec3(0, 0, 0);
        spot.color = Color(1.0f, 0.85f, 0.55f);
        spot.intensity = 18;
        spot.range = 14;
        spot.coneAngle = 40;
        doc.addObject(spot);
        look(Vec3(-0.3, 1, -0.6), 0.7);
        frame(QStringLiteral("lights"));
        doc.style.cinematic = false;
    }

    // PBR materials in a low sun: depth from the normal and height maps.
    {
        fresh();
        doc.style.sunAltitude = 18;
        doc.style.sunAzimuth = 250;
        doc.style.ambientOcclusion = true;
        Mesh& m = doc.mesh();
        auto box = [&](Vec3 lo, Vec3 hi, Id mat) {
            Mesh b = boxMesh(lo, hi);
            paintAll(b, mat);
            place(m, b, Mat4());
        };
        const Id floorMat = libMaterial(doc, "Oak Floor");
        Mesh floor;
        floor.groundFacesDown = false;
        floor.drawPolyline({{-1, -1, 0}, {9, -1, 0}, {9, 4, 0}, {-1, 4, 0}}, true);
        paintAll(floor, floorMat);
        place(m, floor, Mat4());
        box({0, 2.5, 0}, {4, 3, 2.6}, libMaterial(doc, "Red Brick"));
        box({4.2, 2.5, 0}, {8, 3, 2.6}, libMaterial(doc, "Stone Wall"));
        Mesh col = primitive(PrimitiveKind::Cylinder, 0.35);
        {
            PrimitiveParams cp;
            cp.kind = PrimitiveKind::Cylinder;
            cp.radius = 0.35;
            cp.height = 2.4;
            cp.segments = 32;
            col = Mesh();
            buildPrimitive(cp, col);
        }
        paintAll(col, libMaterial(doc, "White Marble"));
        place(m, col, Mat4::translation({1, 1, 0}));
        Mesh ball = primitive(PrimitiveKind::Sphere, 0.6);
        paintAll(ball, libMaterial(doc, "Brushed Steel"));
        place(m, ball, Mat4::translation({3, 0.8, 0}));
        box({4.6, 0.2, 0}, {6.2, 1.6, 0.9}, libMaterial(doc, "Concrete"));
        box({6.6, 0.4, 0}, {8.2, 1.8, 1.4}, libMaterial(doc, "Corrugated Metal"));
        m.touch();
        ++doc.materialsRevision;
        look(Vec3(-0.25, 1, -0.45), 0.7);
        frame(QStringLiteral("pbr"));
    }

    // Material Brush with PBR materials on a terrain.
    {
        fresh();
        doc.style.sunAltitude = 30;
        Mesh& m = doc.mesh();
        const Id ground = libMaterial(doc, "Asphalt");
        const Id stone = libMaterial(doc, "Stone Wall");
        const Id brick = libMaterial(doc, "Red Brick");
        m.drawPolyline({{0, 0, 0}, {10, 0, 0}, {10, 10, 0}, {0, 10, 0}}, true);
        paintAll(m, ground);
        TerrainBrush hill;
        hill.radius = 3.5;
        hill.force = 1.5;
        hill.hardness = 0.2;
        {
            TerrainStroke raise(TerrainMode::Raise, hill);
            raise.begin(m, {5, 5, 0}, *allFaces(m).begin(), {0, 0, 1});
            for (int i = 0; i < 12; ++i) raise.apply(m, {5, 5, 0}, 0.08);
            raise.finish(m, {5, 5, 0});
        }
        paintAll(m, ground);
        ++doc.materialsRevision;
        look(Vec3(-0.45, 1, -0.6), 0.75);
        TerrainBrush paint;
        paint.radius = 1.1;
        paint.force = 1;
        paint.hardness = 0.5;
        auto surfacePoint = [&](double x, double y) {
            Ray r{Vec3(x, y, 50), Vec3(0, 0, -1)};
            for (Id f = 0; f < (Id)m.faces.size(); ++f) {
                double t;
                if (m.faces[f].alive && m.rayFace(f, r, t)) return std::make_pair(r.at(t), f);
            }
            return std::make_pair(Vec3(x, y, 0), kNone);
        };
        int frameNo = 0;
        auto strokeAlong = [&](Id mat, const std::function<Vec2(double)>& path, int steps) {
            TerrainStroke st(TerrainMode::Paint, paint);
            st.setPaintMaterial(mat);
            const Vec2 p0 = path(0);
            auto [hit, face] = surfacePoint(p0.x, p0.y);
            if (face == kNone || !st.begin(m, hit, face, {0, 0, 1})) return;
            for (int i = 0; i <= steps; ++i) {
                const Vec2 q = path(i / double(steps));
                auto [c, f2] = surfacePoint(q.x, q.y);
                st.apply(m, c, 0.12);
                m.touch();
                if (i % 2 == 0) seq(QStringLiteral("texturebrush"), ++frameNo);
            }
            st.finish(m, path(1).x > -1 ? surfacePoint(path(1).x, path(1).y).first : hit);
        };
        seq(QStringLiteral("texturebrush"), ++frameNo);
        strokeAlong(stone, [](double t) { return Vec2(1.5 + 7 * t, 2 + 6 * t * t); }, 24);
        strokeAlong(brick, [](double t) { return Vec2(5 + 2.2 * std::cos(t * 5), 5 + 2.2 * std::sin(t * 5)); }, 24);
        frame(QStringLiteral("texturebrush"));
    }


    // ---- Animator tutorial (ANIMATION.md) -------------------------------------
    {
        fresh();
        buildHouse(doc);
        // The door as a component of its own, standing in the doorway.
        Mesh door = boxMesh({2.6, -0.12, 0.01}, {3.6, -0.08, 2.1});
        paintAll(door, addColor(doc, "Door Wood", Color::rgb8(120, 80, 50)));
        Selection sel;
        appendMesh(doc.mesh(), door, Mat4(), nullptr, nullptr, false, &sel);
        const Id doorInst = makeComponent(doc.state, sel, "Door");
        SceneObject lamp;
        lamp.name = "Porch Lamp";
        lamp.pos = Vec3(3.1, -0.8, 2.6);
        lamp.intensity = 0;
        lamp.range = 8;
        lamp.color = Color(1.0f, 0.75f, 0.45f);
        const Id lampId = doc.addObject(lamp);
        doc.style.sunAltitude = 12;
        doc.style.showObjects = true;
        doc.clearHistory();
        for (const char* n : {"Hierarchy", "PropertiesPanel", "AnimatorPanel"})
            if (auto* dk = w.findChild<QDockWidget*>(QString::fromLatin1(n))) dk->show();
        w.resize(1500, 920);
        auto* anim = w.findChild<AnimatorPanel*>();
        look(Vec3(-0.35, 1, -0.45), 0.8);
        pump(300);
        if (anim) {
            anim->modelReplaced();
            // 1. Select the door, New Layer.
            doc.selection.clear();
            doc.selection.instances.insert(doorInst);
            doc.notifySelection();
            anim->addLayersFromSelection();
            pump(200);
            save(w.grab().toImage(), dir.filePath(QStringLiteral("anim_1_layer.png")));
            // 2. Frame 30, turn the door on its hinge: Auto Key adds a keyframe.
            anim->setFrame(30);
            const Vec3 hinge(2.6, -0.1, 0);
            doc.beginOp("Rotate");
            doc.state.instances[doorInst].xf = Mat4::translation(hinge) * Mat4::rotation({0, 0, 1}, -1.75) * Mat4::translation(-hinge) *
                                               doc.state.instances[doorInst].xf;
            doc.commitOp();
            anim->setFrame(18);
            pump(200);
            save(w.grab().toImage(), dir.filePath(QStringLiteral("anim_2_tween.png")));
            // 3. The lamp: a second layer, off until frame 30, then bright by 45.
            anim->setFrame(1);
            doc.selection.clear();
            doc.selection.objects.insert(lampId);
            doc.notifySelection();
            anim->addLayersFromSelection();
            anim->setFrame(30);
            doc.beginOp("Light");
            doc.state.objects[lampId].intensity = 0.01;
            doc.commitOp();
            anim->setCurrentLayer(1);
            anim->setFrame(1);
            anim->toggleTween(); // hold: off from 1 to 30
            anim->setFrame(45);
            doc.beginOp("Light");
            doc.state.objects[lampId].intensity = 9;
            doc.commitOp();
            anim->setFrame(38);
            pump(200);
            save(w.grab().toImage(), dir.filePath(QStringLiteral("anim_3_layers.png")));
            // 4. Played: the viewport frame by frame.
            doc.selection.clear();
            doc.notifySelection();
            doc.style.showObjects = false;
            doc.style.cinematic = true;
            doc.style.lightRays = 0.5;
            for (int f = 1; f <= 50; ++f) {
                anim->setFrame(f);
                seq(QStringLiteral("anim_door"), f);
            }
            doc.style.cinematic = false;
            anim->modelReplaced();
        }
        for (QDockWidget* dk : w.findChildren<QDockWidget*>()) dk->hide();
    }

    // Game Mode: first person.
    {
        fresh();
        buildHouse(doc);
        Mesh p = pipe();
        place(doc.mesh(), p, Mat4::translation({-4, -3, 0}));
        QTemporaryDir tmp;
        const QString path = QDir(tmp.path()).filePath(QStringLiteral("walk.forma"));
        if (saveNative(doc, path, {})) {
            GameWindow game;
            QString err;
            if (game.load(path, Vec3(1.5, -7, 0.01), 0, &err)) {
                double best = -2, bestYaw = 0;
                for (int i = 0; i < 360; ++i) {
                    game.walker().setYaw(i * kPi / 180);
                    const double dd = game.walker().lookDirection().dot((Vec3(3, 2, 1.5) - game.walker().eye()).normalized());
                    if (dd > best) best = dd, bestYaw = i * kPi / 180;
                }
                game.walker().setYaw(bestYaw);
                game.resize(960, 600);
                game.show();
                pump(400);
                save(game.grabFramebuffer(), dir.filePath(QStringLiteral("gamemode.png")));
                game.hide();
            }
        }
    }

    gearShots(vp, doc, dir);
    gearUpShots(w, vp, doc, dir);
    gearRoleShots(w, vp, doc, dir);
    doc.reset();
    doc.modified = false;
    return 0;
}

} // namespace forma
