// SPDX-License-Identifier: AGPL-3.0-or-later
// Headless tests for file formats (needs QtGui for image codecs only).
#include "core/BodyFile.h"
#include "core/Components.h"
#include "core/Document.h"
#include "io/ArchMaterials.h"
#include "core/Bake.h"
#include <set>
#include "io/AssetLibrary.h"
#include "io/EntityScript.h"
#include "core/Animation.h"
#include "io/GltfExport.h"
#include "io/ImageUtil.h"
#include "io/NativeFormat.h"
#include "io/ObjIO.h"
#include "io/StlExport.h"
#include "io/PrintExport.h"
#include "io/PrintImport.h"
#include "core/Solids.h"

#include <QCoreApplication>
#include <cstring>
#include <map>
#include <QDir>
#include <QElapsedTimer>
#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <cmath>
#include <memory>
#include <cstdio>

using namespace forma;

static int g_failed = 0, g_passed = 0;
#define CHECK(cond)                                                                    \
    do {                                                                               \
        if (cond) ++g_passed;                                                          \
        else { ++g_failed; std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)

static bool near(double a, double b, double tol = 1e-6) { return std::fabs(a - b) < tol; }

static void makeModel(Document& d) {
    Mesh& m = d.mesh();
    m.drawPolyline({{0, 0, 0}, {2, 0, 0}, {2, 1, 0}, {0, 1, 0}}, true);
    m.drawPolyline({{0.5, 0.25, 0}, {1.5, 0.25, 0}, {1.5, 0.75, 0}, {0.5, 0.75, 0}}, true);
    QImage img(8, 4, QImage::Format_RGB32);
    img.fill(Qt::red);
    Material mat;
    mat.name = "Red Brick";
    mat.texture = textureFromImage(img);
    Id mid = d.addMaterial(mat);
    for (Id f = 0; f < (Id)m.faces.size(); ++f)
        if (m.faces[f].alive) {
            m.faces[f].front.material = mid;
            m.faces[f].back.tex = fitTextureToFace(m, f, false);
        }
    m.drawLine({3, 0, 0}, {3, 0, 1}); // loose edge
}

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    QTemporaryDir dir;

    {
        // A .scena saved without a picture gets one added (opened in Forma): the rest of the file as it was, read the
        // same, the picture where the system's previews read it; added once.
        Document d;
        d.mesh().drawPolyline({{0, 0, 0}, {2, 0, 0}, {2, 1, 0}, {0, 1, 0}}, true);
        Material red;
        red.name = "Red";
        d.addMaterial(red);
        const QByteArray before = modelToScena(d.state, QJsonObject{{"note", "kept"}}, false);
        const QString path = dir.filePath("nothumb.scena");
        {
            QFile f(path);
            CHECK(f.open(QIODevice::WriteOnly) && f.write(before) == before.size());
        }
        CHECK(fileThumbnailState(path) == 0);
        QImage pic(8, 8, QImage::Format_RGB32);
        pic.fill(Qt::red);
        QByteArray png;
        {
            QBuffer b(&png);
            b.open(QIODevice::WriteOnly);
            pic.save(&b, "PNG");
        }
        CHECK(addThumbnailToFile(path, png));
        CHECK(fileThumbnailState(path) == 1);
        QFile f(path);
        CHECK(f.open(QIODevice::ReadOnly));
        const QByteArray after = f.readAll();
        f.close();
        const qsizetype cd = before.lastIndexOf(QByteArrayLiteral("PK\x01\x02"), before.size() - 22);
        CHECK(cd > 0 && after.startsWith(before.left(before.indexOf(QByteArrayLiteral("PK\x01\x02")))));   // (its entries untouched)
        QByteArray kept;
        CHECK(embeddedThumbnail(after, kept) && kept == png);
        ModelState st;
        QJsonObject view;
        CHECK(modelFromBytes(after, st, &view) && st.materials.size() == d.state.materials.size() && view["note"].toString() == "kept");
        CHECK(st.mesh.aliveFaceCount() == 1);
        CHECK(addThumbnailToFile(path, png));   // (one already: nothing written)
        QFile g(path);
        CHECK(g.open(QIODevice::ReadOnly) && g.readAll() == after);
        CHECK(fileThumbnailState(dir.filePath("none.scena")) == -1);
    }

    {
        // Material Brush paint (masks): a face's tiles, materials and frame survive saving, in a package and in plain
        // JSON (as Collaborate sends it), in loose geometry and in a component; and the model's density.
        Document d;
        d.mesh().drawPolyline({{0, 0, 0}, {3, 0, 0}, {3, 2, 0}, {0, 2, 0}}, true);
        d.state.maskDensity = 96;
        Material red;
        red.name = "Red";
        d.addMaterial(red);
        auto paint = [&](Mesh& m, const Vec3& at) {
            Id f = kNone;
            for (Id i = 0; i < (Id)m.faces.size(); ++i)
                if (m.faces[i].alive) f = i;
            MaskBrush b;
            b.center = at, b.radius = 0.3, b.amount = 0.8, b.material = 0;
            MaskOwned owned;
            Vec3 mn(1e300, 1e300, 1e300), mx = -mn;
            CHECK(paintFaceMask(m, f, b, 96, owned, mn, mx));
            b.kind = MaskBrush::Colour, b.center = at + Vec3(0.2, 0, 0), b.color[1] = 0.5f;
            CHECK(paintFaceMask(m, f, b, 96, owned, mn, mx));
            return f;
        };
        const Id f = paint(d.mesh(), Vec3(1, 1, 0));
        ComponentDef def;
        def.name = "Sign";
        def.mesh.drawPolyline({{0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1}}, true);
        const Id g = paint(def.mesh, Vec3(0.5, 0, 0.5));
        d.state.defs.push_back(def);
        Instance in;
        in.def = 0;
        d.state.instances.push_back(in);
        auto same = [](const std::shared_ptr<const FaceMask>& a, const std::shared_ptr<const FaceMask>& b) {
            if (!a || !b || a->tiles.size() != b->tiles.size() || a->mats != b->mats || !a->origin.nearlyEquals(b->origin, 1e-9) ||
                !a->u.nearlyEquals(b->u, 1e-9) || !a->v.nearlyEquals(b->v, 1e-9))
                return false;
            for (const auto& [k, t] : a->tiles) {
                auto it = b->tiles.find(k);
                if (it == b->tiles.end() || it->second->color != t->color) return false;
                for (size_t i = 0; i < kMaskTexels; ++i)
                    for (int s = 0; s < kMaskSlots; ++s)
                        if (it->second->cover(i, s) != t->cover(i, s)) return false;
            }
            return true;
        };
        const QString p = dir.filePath("masks.scena");
        CHECK(saveNative(d, p, {}));
        Document e;
        CHECK(loadNative(e, p, nullptr));
        CHECK(e.state.maskDensity == 96);
        Id ef = kNone, eg = kNone;
        for (Id i = 0; i < (Id)e.mesh().faces.size(); ++i) if (e.mesh().faces[i].mask) ef = i;
        CHECK(ef != kNone && same(d.mesh().faces[f].mask, e.mesh().faces[ef].mask));
        CHECK(e.state.defs.size() == 1);
        for (Id i = 0; e.state.defs.size() == 1 && i < (Id)e.state.defs[0].mesh.faces.size(); ++i) if (e.state.defs[0].mesh.faces[i].mask) eg = i;
        CHECK(eg != kNone && same(d.state.defs[0].mesh.faces[g].mask, e.state.defs[0].mesh.faces[eg].mask));
        // the package put back together as one JSON
        QFile file(p);
        CHECK(file.open(QIODevice::ReadOnly));
        QByteArray json;
        CHECK(scenaToJson(file.readAll(), json));
        ModelState st;
        CHECK(modelFromJson(json, st));
        Id jf = kNone;
        for (Id i = 0; i < (Id)st.mesh.faces.size(); ++i) if (st.mesh.faces[i].mask) jf = i;
        CHECK(jf != kNone && same(d.mesh().faces[f].mask, st.mesh.faces[jf].mask));

        // a big face painted all over (more tiles than one picture holds): its pictures, each in Spatia's 4096 limit
        d.mesh().drawPolyline({{0, 0, 3}, {30, 0, 3}, {30, 20, 3}, {0, 20, 3}}, true);
        Id bigFace = kNone;
        for (Id i = 0; i < (Id)d.mesh().faces.size(); ++i)
            if (d.mesh().faces[i].alive && !d.mesh().faces[i].mask) bigFace = i;
        CHECK(bigFace != kNone);
        {
            MaskBrush b;
            b.center = Vec3(15, 10, 3), b.radius = 0.3, b.amount = 0.8, b.material = 0;
            MaskOwned owned;
            Vec3 mn(1e300, 1e300, 1e300), mx = -mn;
            CHECK(paintFaceMask(d.mesh(), bigFace, b, 96, owned, mn, mx));
        }
        auto big = std::make_shared<FaceMask>(*d.mesh().faces[bigFace].mask);
        big->tiles.clear();
        for (int i = 0; i < 1100; ++i) {   // (all of them on the face: 30 x 20 m at 96 a metre is 45 x 30 tiles)
            auto t = std::make_shared<MaskTile>();
            t->slotWritable(0)[0] = uint8_t(i % 251 + 1), t->colorWritable()[size_t(kMaskTile) * kMaskTile * 4 - 1] = uint8_t(i % 7 + 1);
            t->summarize();
            big->tiles[{i % 40, i / 40}] = t;
        }
        d.mesh().faces[bigFace].mask = big;
        const QString pb = dir.filePath("bigmask.scena");
        CHECK(saveNative(d, pb, {}));
        Document back;
        CHECK(loadNative(back, pb, nullptr));
        Id gf = kNone;
        for (Id i = 0; i < (Id)back.mesh().faces.size(); ++i)
            if (back.mesh().faces[i].mask && back.mesh().faces[i].mask->tiles.size() == 1100) gf = i;
        CHECK(gf != kNone && same(std::shared_ptr<const FaceMask>(big), back.mesh().faces[gf].mask));
        std::map<QString, QByteArray> files;
        QFile bf(pb);
        CHECK(bf.open(QIODevice::ReadOnly) && readZip(bf.readAll(), files));
        int pictures = 0;
        bool small = true;
        for (const auto& [n, b] : files)
            if (n.startsWith("masks/")) {
                QImage im;
                im.loadFromData(b, "PNG");
                small = small && im.width() <= 4096 && im.height() <= 4096;
                pictures += 1;
            }
        CHECK(pictures == 4 && small);   // (1100 tiles in two, the small face's in one, the sign's in one)
    }

    {
        // A surface (the Surface Painter's): its props, and the size painted with it, survive saving; so does water.
        Document d;
        d.mesh().drawPolyline({{0, 0, 0}, {2, 0, 0}, {2, 1, 0}, {0, 1, 0}}, true);
        Material grass;
        grass.name = "Tall Grass";
        grass.surfaceOnly = true;
        SurfaceScatter blades;
        blades.shape = SurfaceScatter::Grass;
        grass.surface.scatter.push_back(blades);
        SurfaceProp tree;
        tree.generator = "Tree Generator", tree.kind = "Conifer", tree.density = 2.5, tree.sizeMin = 0.7, tree.sizeMax = 1.4, tree.variants = 5, tree.seed = 42;
        grass.surface.props.push_back(tree);
        SurfaceProp mine;   // a component of the model, laid flat (X exactly 90), random about Z, square to the slope
        mine.generator.clear(), mine.component = "c0ffee", mine.random[0] = false, mine.angle[0] = 90, mine.angle[2] = 45;
        mine.followGround = true, mine.collides = true;
        grass.surface.props.push_back(mine);
        d.addMaterial(grass);
        for (Vertex& v : d.mesh().vertices)
            if (v.alive) v.paint.push_back({0, 0.5f, 1.75f});
        ComponentDef water;
        water.name = "Water";
        water.mesh.drawPolyline({{0, 0, 0}, {1, 0, 0}, {1, 1, 0}}, true);
        d.state.defs.push_back(water);
        Instance in;
        in.def = 0;
        in.collides = false;
        in.entity.classname = "func_water";
        in.entity.setText("shader", "void main() { frag = vec4(0.0, 0.2, 0.1, 1.0); }");
        in.entity.setFlag("waterTinted", true);
        in.entity.setColour("waterColor", Color(0.1f, 0.3f, 0.2f));
        in.entity.setNumber("visibility", 7.5);
        d.state.instances.push_back(in);
        QString p = dir.filePath("surface.scena");
        CHECK(saveNative(d, p, {}));
        Document e;
        CHECK(loadNative(e, p, nullptr));
        CHECK(e.state.materials.size() == 1 && e.state.materials[0].surfaceOnly && e.state.materials[0].surface.props.size() == 2);
        CHECK(e.state.materials[0].surface.props[0] == tree);
        CHECK(e.state.materials[0].surface.props.size() == 2 && e.state.materials[0].surface.props[1] == mine);
        int scaled = 0;
        for (const Vertex& v : e.mesh().vertices)
            for (const PaintWeight& w : v.paint) scaled += w.material == 0 && std::fabs(w.scale - 1.75f) < 1e-4f && std::fabs(w.weight - 0.5f) < 1e-4f;
        CHECK(scaled == 4);
        CHECK(e.state.instances.size() == 1 && e.state.instances[0].entity.classname == "func_water" && !e.state.instances[0].collides);
        CHECK(e.state.instances.size() == 1 && e.state.instances[0].entity.text("shader") == d.state.instances[0].entity.text("shader"));
        CHECK(e.state.instances[0].entity.flag("waterTinted") && std::fabs(e.state.instances[0].entity.number("visibility") - 7.5) < 1e-6);
        CHECK(std::fabs(e.state.instances[0].entity.colour("waterColor").g - 0.3f) < 0.01f);
        CHECK(e.state.instances.size() == 1 && e.state.instances[0].entity == d.state.instances[0].entity);
    }

    {
        // A UV map's corners (Map Texture over curves) and its kind survive saving.
        Document d;
        Mesh& m = d.mesh();
        const Id a = m.addVertex({0, 0, 0}), b = m.addVertex({1, 0, 0}), c = m.addVertex({1, 1, 0}), e = m.addVertex({0, 1, 0});
        const Id f = m.addFaceRaw({a, b, c, e}, {}, Vec3(0, 0, 1));
        TexMap& t = m.faces[f].front.tex;
        t.valid = t.shared = true;
        t.u = Vec3(1, 0, 0), t.v = Vec3(0, 1, 0);
        t.cornerPos = {m.pos(a), m.pos(b), m.pos(c), m.pos(e)};
        t.cornerFix = {Vec2(0, 0), Vec2(0.1, 0), Vec2(0, 0.2), Vec2(-0.05, 0)};
        t.cornerLoops = {4};
        m.faces[f].back.tex.valid = m.faces[f].back.tex.projected = true;
        m.touch();
        const QString p = dir.filePath("corners.scena");
        CHECK(saveNative(d, p, {}));
        Document e2;
        CHECK(loadNative(e2, p, nullptr));
        const Face* g = nullptr;
        for (const Face& F : e2.mesh().faces)
            if (F.alive) g = &F;
        CHECK(g && g->front.tex.hasCorners() && g->front.tex.cornerLoops == std::vector<int>{4} && g->front.tex.shared);
        CHECK(g && g->back.tex.projected && !g->back.tex.hasCorners());
        CHECK(g && (faceTexCoord(*g, true, Vec3(1, 1, 0), nullptr) - Vec2(1, 1.2)).length() < 1e-9);
        // (between corners: blended)
        const Vec2 mid = g ? faceTexCoord(*g, true, Vec3(0.5, 0.5, 0), nullptr) : Vec2();
        CHECK(mid.x > 0.5 && mid.x < 0.55 && mid.y > 0.5 && mid.y < 0.56);
    }

    {
        // Texture projection axes (sculpted terrain) survive saving.
        Document d;
        d.mesh().drawPolyline({{0, 0, 0}, {2, 0, 0}, {2, 1, 0}, {0, 1, 0}}, true);
        for (Face& f : d.mesh().faces)
            if (f.alive) { f.front.axis = Vec3(0, 0, 1); f.back.axis = Vec3(0, 0, -1); }
        QString p = dir.filePath("axis.forma");
        CHECK(saveNative(d, p, {}));
        Document e;
        CHECK(loadNative(e, p, nullptr));
        int axes = 0;
        for (const Face& f : e.mesh().faces)
            axes += f.alive && f.front.axis.nearlyEquals(Vec3(0, 0, 1)) && f.back.axis.nearlyEquals(Vec3(0, 0, -1));
        CHECK(axes == 1);
    }

    {
        // Models saved by GNUSketch (the name before Forma) still open.
        Document d;
        d.mesh().drawPolyline({{0, 0, 0}, {2, 0, 0}, {2, 1, 0}, {0, 1, 0}}, true);
        QString p = dir.filePath("old.gsketch");
        QFile f(p);   // (a GNUSketch file is the plain JSON, format 1)
        QByteArray json = modelToJson(d.state);
        CHECK(json.contains("\"format\":\"Forma\""));
        json.replace("\"format\":\"Forma\"", "\"format\":\"GNUSketch\"");
        CHECK(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(json);
        f.close();
        Document e;
        CHECK(loadNative(e, p, nullptr));
        CHECK(e.mesh().aliveFaceCount() == 1);
    }

    {
        // Material Brush paint weights survive saving.
        Document d;
        d.mesh().drawPolyline({{0, 0, 0}, {2, 0, 0}, {2, 1, 0}, {0, 1, 0}}, true);
        d.mesh().vertices[0].paint = {{0, 0.75f}, {1, 0.125f}};
        Vec3 p0 = d.mesh().vertices[0].p;
        QString p = dir.filePath("paint.forma");
        CHECK(saveNative(d, p, {}));
        Document e;
        CHECK(loadNative(e, p, nullptr));
        int found = 0;
        for (const Vertex& v : e.mesh().vertices)
            if (v.alive && v.p.nearlyEquals(p0) && v.paint.size() == 2 && v.paint[0].material == 0 &&
                std::fabs(v.paint[0].weight - 0.75f) < 1e-6 && v.paint[1].material == 1)
                ++found;
            else if (v.alive && !v.paint.empty())
                found = -100;
        CHECK(found == 1);
    }

    {
        Document d;
        makeModel(d);
        QString p = dir.filePath("a.forma");
        QJsonObject view;
        view["test"] = 42;
        CHECK(saveNative(d, p, view));
        Document e;
        QJsonObject v2;
        QString err;
        CHECK(loadNative(e, p, &v2, &err));
        CHECK(v2["test"].toInt() == 42);
        CHECK(e.mesh().aliveFaceCount() == 2);
        CHECK(e.mesh().aliveEdgeCount() == 9);
        CHECK(e.state.materials.size() == 1);
        CHECK(e.state.materials[0].hasTexture());
        CHECK(e.state.materials[0].texture.pixelWidth == 8);
        int holes = 0, texd = 0;
        for (const Face& f : e.mesh().faces) {
            holes += (int)f.holes.size();
            texd += f.back.tex.valid;
        }
        CHECK(holes == 1);
        CHECK(texd == 2);
        // Editing after load still works (lookup tables rebuilt).
        e.mesh().drawLine({1, 0, 0}, {1, 0.25, 0});
        e.mesh().drawLine({1, 0.75, 0}, {1, 1, 0});
        CHECK(e.mesh().aliveFaceCount() == 3);
        std::printf("[ ok ] native roundtrip\n");
    }
    {
        Document d;
        makeModel(d);
        QString p = dir.filePath("b.obj");
        CHECK(exportObj(d, p));
        CHECK(QFile::exists(dir.filePath("b.mtl")));
        CHECK(QFile::exists(dir.filePath("b_Red_Brick.png")));
        Document e;
        int n = importObj(e, p);
        CHECK(n >= 2);
        CHECK(e.state.materials.size() == 2); // forma_default + Red_Brick
        bool tex = false;
        for (const auto& m : e.state.materials) tex |= m.hasTexture();
        CHECK(tex);
        Vec3 mn, mx;
        bool any;
        e.mesh().bounds(mn, mx, any);
        CHECK(any && std::fabs(mx.x - 3) < 1e-6 && std::fabs(mx.y - 1) < 1e-6 && std::fabs(mx.z - 1) < 1e-6);
        std::printf("[ ok ] obj roundtrip\n");
    }
    {
        Document d;
        makeModel(d);
        QString p = dir.filePath("c.gltf");
        CHECK(exportGltf(d, p));
        QFile f(p);
        CHECK(f.open(QIODevice::ReadOnly));
        QJsonDocument jd = QJsonDocument::fromJson(f.readAll());
        CHECK(jd.isObject());
        CHECK(jd.object()["asset"].toObject()["version"].toString() == "2.0");
        CHECK(exportStl(d, dir.filePath("d.stl")));
        CHECK(QFile(dir.filePath("d.stl")).size() == 84 + 50 * (2 + 8));
        std::printf("[ ok ] gltf/stl export\n");
    }
    {
        // Components survive save/load (also when saved while one is open) and
        // are exported as real geometry.
        Document d;
        d.mesh().drawPolyline({{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}}, true);
        Selection s;
        for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
            if (d.mesh().faces[f].alive) s.faces.insert(f);
        Id a = makeComponent(d.state, s, "Tile");
        Id b = cloneInstance(d.state, a);
        d.state.instances[b].xf = Mat4::translation(Vec3(3, 0, 0)) * d.state.instances[b].xf;
        Id dead = cloneInstance(d.state, a);
        d.state.instances[dead].alive = false;
        d.openComponent(b);
        QString p = dir.filePath("comp.forma");
        CHECK(saveNative(d, p, {}));
        CHECK(d.editingComponent()); // saving does not close the open component
        Document e;
        CHECK(loadNative(e, p, nullptr));
        CHECK(e.state.defs.size() == 1 && e.state.instances.size() == 2 && e.state.editing == kNone);
        CHECK(e.state.defs[0].name == "Tile" && e.state.defs[0].uid == d.state.defs[0].uid);
        Vec3 mn, mx;
        CHECK(instanceBounds(e.state, 1, mn, mx));
        CHECK(mn.nearlyEquals(Vec3(3, 0, 0), 1e-9) && mx.nearlyEquals(Vec3(4, 1, 0), 1e-9));
        Mesh flat = flattenModel(e.state);
        CHECK(flat.aliveFaceCount() == 2);
        CHECK(exportStl(e, dir.filePath("comp.stl")));
        CHECK(QFile(dir.filePath("comp.stl")).size() == 84 + 50 * 4);
        std::printf("[ ok ] components save/load/export\n");
    }
    {
        // PBR materials, custom shaders, lights and cameras survive saving.
        QImage img(4, 4, QImage::Format_RGB32);
        img.fill(Qt::blue);
        Document d;
        Material m;
        m.name = "Fancy";
        m.pbr = true;
        m.baseStrength = 0.75f;
        m.texture = textureFromImage(img);
        m.emission = Color(0.5f, 0.25f, 0);
        m.flipNormalY = true;
        m.blend = true;
        for (int i = 0; i < MapSlotCount; ++i) {
            m.maps[i].tex = textureFromImage(img);
            m.maps[i].strength = 0.1f * (i + 1);
        }
        m.setTileSize(2, 3);
        m.shaderOn = true;
        m.shader = "void surface(inout Surface s) { s.albedo = vec3(1.0); }\n// äö\n";
        m.shaderProps["_Tint"] = {0.1f, 0.2f, 0.3f, 1};
        d.addMaterial(m);
        SceneObject spot;
        spot.kind = SceneObject::SpotLight;
        spot.name = "Key";
        spot.pos = Vec3(1, 2, 3);
        spot.target = Vec3(0, 0, 0);
        spot.color = Color(1, 0.5f, 0.25f);
        spot.intensity = 7;
        spot.range = 9;
        spot.coneAngle = 33;
        spot.softness = 0.5;
        spot.enabled = false;
        d.addObject(spot);
        SceneObject cam;
        cam.kind = SceneObject::ViewCamera;
        cam.name = "Shot";
        cam.pos = Vec3(5, 5, 5);
        cam.target = Vec3(1, 1, 1);
        cam.fov = 60;
        cam.perspective = false;
        d.addObject(cam);
        SceneObject spawn;
        spawn.kind = SceneObject::SpawnPoint;
        spawn.name = "Start";
        spawn.pos = Vec3(2, 3, 0.2);
        spawn.target = Vec3(2, 9, 0.2);
        d.addObject(spawn);
        SceneObject gone = cam;
        gone.alive = false;
        d.state.objects.push_back(gone);

        QString p = dir.filePath("pbr.forma");
        CHECK(saveNative(d, p, {}));
        Document e;
        CHECK(loadNative(e, p, nullptr));
        CHECK(e.state.materials.size() == 1);
        CHECK(sameMaterial(e.state.materials[0], d.state.materials[0]));
        CHECK(e.state.objects.size() == 3); // deleted objects are not saved
        const SceneObject& s0 = e.state.objects[0];
        CHECK(s0.kind == SceneObject::SpotLight && s0.name == "Key" && s0.pos.nearlyEquals(Vec3(1, 2, 3), 1e-9) && !s0.enabled);
        CHECK(s0.intensity == 7 && s0.range == 9 && s0.coneAngle == 33 && s0.softness == 0.5);
        const SceneObject& s1 = e.state.objects[1];
        CHECK(s1.kind == SceneObject::ViewCamera && s1.fov == 60 && !s1.perspective && s1.target.nearlyEquals(Vec3(1, 1, 1), 1e-9));
        const SceneObject& s2 = e.state.objects[2];
        CHECK(s2.kind == SceneObject::SpawnPoint && s2.name == "Start" && !s2.isLight() && !s2.isCamera());
        CHECK(s2.pos.nearlyEquals(Vec3(2, 3, 0.2), 1e-9) && s2.target.nearlyEquals(Vec3(2, 9, 0.2), 1e-9));

        // A plain material stays small in the file.
        Material plain;
        plain.name = "Plain";
        const QJsonObject pj = materialToJson(plain);
        CHECK(!pj.contains("maps") && !pj.contains("pbr") && !pj.contains("shader"));
        {   // format 2: a zip, the model and its pictures (each once) beside it; the plain JSON still opens
            QFile zf(p);
            CHECK(zf.open(QIODevice::ReadOnly));
            const QByteArray zbytes = zf.readAll();
            CHECK(isPackage(zbytes));
            std::map<QString, QByteArray> files;
            CHECK(readZip(zbytes, files));
            // a .scena (FORMATS.md): scene.json, its body, each material a .materia (its pictures inside it)
            CHECK(isScena(zbytes) && files.count(QStringLiteral("scene.json")) == 1 && files.count(QStringLiteral("body.forma")) == 1);
            const QJsonObject sj = QJsonDocument::fromJson(files[QStringLiteral("scene.json")]).object();
            CHECK(sj["format"].toString() == "Scena" && sj["materials"].toArray().size() == 1 && sj.contains("objects") && !sj.contains("vertices"));
            // (the body: its JSON, and its meshes binary beside it)
            const std::string bodyF = files[QStringLiteral("body.forma")].toStdString();
            BodyFile bodyB;
            CHECK(readBodyFile(bodyF, bodyB));
            const QJsonObject bodyJ = QJsonDocument::fromJson(QByteArray(bodyB.json.data(), qsizetype(bodyB.json.size()))).object();
            CHECK(bodyJ["format"].toString() == "Forma" && bodyJ["version"].toInt() == 4 && bodyJ["mesh"].toInt(-1) == 0 && !bodyJ.contains("faces") &&
                  bodyB.meshes.size() == 1 + size_t(bodyJ["components"].toArray().size()) && !bodyJ.contains("materials") &&
                  !bodyJ.contains("objects"));
            const QByteArray mat0 = files[sj["materials"].toArray()[0].toString()];
            std::map<QString, QByteArray> mfiles;
            CHECK(isPackage(mat0) && readZip(mat0, mfiles) && mfiles.count(QStringLiteral("material.json")) == 1);
            int pictures = 0;
            for (const auto& [n, b] : mfiles) pictures += n.startsWith(QStringLiteral("textures/"));
            CHECK(pictures >= 1 && !mfiles[QStringLiteral("material.json")].contains("\"data\""));   // (no picture inside the JSON)
            {   // a .scena from before version 4 (its body plain JSON) still opens; the next save makes it binary
                QJsonObject oldBody = QJsonDocument::fromJson(modelToJson(d.state)).object(), oldScene = sj;
                for (const char* k : {"materials", "objects", "view", "guides"}) oldBody.remove(QLatin1String(k));
                oldBody["version"] = 3;
                oldScene.remove("binaryBody"), oldScene["body"] = "body.forma", oldScene["version"] = 1;
                std::vector<std::pair<QString, QByteArray>> oldFiles;
                for (const auto& [n, b] : files)
                    oldFiles.push_back({n, n == "body.forma" ? QJsonDocument(oldBody).toJson() : n == "scene.json" ? QJsonDocument(oldScene).toJson() : b});
                const QString op = dir.filePath("old.scena");
                QFile of(op);
                CHECK(of.open(QIODevice::WriteOnly) && of.write(makeZip(oldFiles)) > 0);
                of.close();
                Document od, nd;
                CHECK(loadNative(od, op, nullptr) && od.mesh().faces.size() == d.mesh().faces.size() && od.state.materials.size() == 1);
                CHECK(saveNative(od, op, {}) && loadNative(nd, op, nullptr) && nd.mesh().faces.size() == d.mesh().faces.size());
                std::map<QString, QByteArray> now;
                QFile rf(op);
                CHECK(rf.open(QIODevice::ReadOnly) && readZip(rf.readAll(), now) && isBodyFile(now[QStringLiteral("body.forma")].toStdString()));
                // a damaged mesh: said, never opened without it
                QByteArray cut = files[QStringLiteral("body.forma")];
                cut.chop(24);
                for (auto& [n, b] : oldFiles)
                    if (n == "body.forma") b = cut;
                ModelState bad;
                QString why;
                CHECK(!modelFromBytes(makeZip(oldFiles), bad, nullptr, &why) && !why.isEmpty());
            }
            // a .materia alone, as the library keeps one
            Material mback;
            CHECK(materialFromMateria(materialToMateria(d.state.materials[0]), mback) && sameMaterial(mback, d.state.materials[0]));
            // a .forma body alone opens (its faces white: no materials)
            const QString bodyPath = dir.filePath("body.forma");
            QFile bfo(bodyPath);
            CHECK(bfo.open(QIODevice::WriteOnly) && bfo.write(modelToBody(d.state)) > 0);
            bfo.close();
            Document eb;
            CHECK(loadNative(eb, bodyPath, nullptr) && eb.state.materials.empty() && eb.mesh().faces.size() == d.mesh().faces.size());
            // the zip of format 2 (model.json and its files) still opens
            {
                const QString v2p = dir.filePath("v2.forma");
                QFile v2f(v2p);
                CHECK(v2f.open(QIODevice::WriteOnly) && v2f.write(modelToPackage(d.state)) > 0);
                v2f.close();
                Document e3;
                CHECK(loadNative(e3, v2p, nullptr) && e3.state.materials.size() == 1 && sameMaterial(e3.state.materials[0], d.state.materials[0]));
            }
            const QString old = dir.filePath("old.forma");
            QFile of(old);
            CHECK(of.open(QIODevice::WriteOnly) && of.write(modelToJson(d.state)) > 0);
            of.close();
            Document e2;
            CHECK(loadNative(e2, old, nullptr) && e2.state.materials.size() == 1 && sameMaterial(e2.state.materials[0], d.state.materials[0]));
        }
        {   // baked shadows: saved as pictures beside the model (lightmaps/), read back the same; once the geometry
            // changes, no longer saved
            Document bd;
            bd.mesh().drawPolyline({{-3, -3, 0}, {3, -3, 0}, {3, 3, 0}, {-3, 3, 0}}, true);
            bd.mesh().drawPolyline({{-1, -1, 2}, {1, -1, 2}, {1, 1, 2}, {-1, 1, 2}}, true);   // (a roof over its middle)
            BakeSettings bs;
            bs.sun = Vec3(0, 0, 1), bs.texelsPerMeter = 4, bs.sunRays = 2, bs.skyRays = 4, bs.pageSize = 256;
            auto bk = std::make_shared<BakeData>();
            CHECK(bakeShadows(bd.state, bs, *bk));
            bd.state.bake = bk;
            const QString bp = dir.filePath("baked.scena");
            CHECK(saveNative(bd, bp, {}));
            QFile bf(bp);
            CHECK(bf.open(QIODevice::ReadOnly));
            std::map<QString, QByteArray> bfiles;
            CHECK(readZip(bf.readAll(), bfiles));
            bf.close();   // (Windows won't replace a file that is still open)
            int maps = 0;
            for (const auto& [n, b] : bfiles) maps += n.startsWith(QStringLiteral("lightmaps/"));
            CHECK(maps == (int)bk->pages.size());
            Document back2;
            CHECK(loadNative(back2, bp, nullptr) && back2.state.bake && back2.state.bake->charts.size() == bk->charts.size());
            CHECK(back2.state.bake && back2.state.bake->pages[0] == bk->pages[0] && back2.state.bake->signature == bakeSignature(back2.state));
            bd.mesh().drawPolyline({{5, 5, 0}, {6, 5, 0}, {6, 6, 0}}, true);   // (changed: the bake no longer fits)
            CHECK(saveNative(bd, bp, {}));
            Document back3;
            CHECK(loadNative(back3, bp, nullptr) && !back3.state.bake);
        }
        std::printf("[ ok ] PBR materials, lights and cameras save/load\n");

        // glTF: the maps, lights and cameras come along.
        Document g;
        g.mesh().drawPolyline({{0, 0, 0}, {2, 0, 0}, {2, 1, 0}, {0, 1, 0}}, true);
        Material gm;
        gm.name = "G";
        gm.maps[MapMetallic].tex = textureFromImage(img);
        gm.maps[MapRoughness].tex = textureFromImage(img);
        gm.maps[MapRoughness].strength = 0.5f;
        gm.maps[MapNormal].tex = textureFromImage(img);
        gm.maps[MapOcclusion].tex = textureFromImage(img);
        gm.emission = Color(1, 1, 0);
        const Id gid = g.addMaterial(gm);
        for (Face& f : g.mesh().faces)
            if (f.alive) f.front.material = gid;
        spot.enabled = true;
        g.addObject(spot);
        g.addObject(cam);
        const QString gp = dir.filePath("pbr.gltf");
        CHECK(exportGltf(g, gp));
        QFile gf(gp);
        CHECK(gf.open(QIODevice::ReadOnly));
        const QJsonObject root = QJsonDocument::fromJson(gf.readAll()).object();
        const QJsonObject mat = root["materials"].toArray()[0].toObject();
        const QJsonObject pbr = mat["pbrMetallicRoughness"].toObject();
        CHECK(pbr.contains("metallicRoughnessTexture") && pbr["roughnessFactor"].toDouble() == 0.5);
        CHECK(mat.contains("normalTexture") && mat.contains("occlusionTexture"));
        CHECK(mat["emissiveFactor"].toArray().size() == 3);
        CHECK(root["images"].toArray().size() == 3);
        CHECK(root["extensionsUsed"].toArray().contains(QStringLiteral("KHR_lights_punctual")));
        const QJsonArray lights = root["extensions"].toObject()["KHR_lights_punctual"].toObject()["lights"].toArray();
        CHECK(lights.size() == 1 && lights[0].toObject()["type"].toString() == "spot");
        CHECK(root["cameras"].toArray().size() == 1 && root["cameras"].toArray()[0].toObject()["type"].toString() == "orthographic");
        CHECK(root["nodes"].toArray().size() == 3 && root["scenes"].toArray()[0].toObject()["nodes"].toArray().size() == 3);
        // The spot aims from (1,2,3) to the origin; its node's -Z must point that way (Y-up axes).
        const QJsonObject lightNode = root["nodes"].toArray()[1].toObject();
        const QJsonArray q = lightNode["rotation"].toArray();
        CHECK(q.size() == 4);
        {
            const double x = q[0].toDouble(), y = q[1].toDouble(), z = q[2].toDouble(), w = q[3].toDouble();
            CHECK(std::fabs(x * x + y * y + z * z + w * w - 1) < 1e-9);
            const Vec3 aim(-2 * (x * z + w * y), -2 * (y * z - w * x), -(1 - 2 * (x * x + y * y)));
            CHECK(aim.nearlyEquals(Vec3(-1, -3, 2).normalized(), 1e-9));
        }
        std::printf("[ ok ] glTF PBR, lights and cameras\n");
    }

    {
        // The standard place: <XDG data home>/Forma/prefabs on Linux, the
        // system's data folder (%LOCALAPPDATA%) elsewhere.
        {
#ifdef Q_OS_LINUX
            QTemporaryDir xdg;
            const QByteArray old = qgetenv("XDG_DATA_HOME");
            qputenv("XDG_DATA_HOME", xdg.path().toUtf8());
            CHECK(assetDir("prefabs") == QDir(xdg.path()).filePath("Forma/prefabs"));
            CHECK(QFileInfo(assetDir("prefabs")).isDir());
            qputenv("XDG_DATA_HOME", old);
#else
            const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
            CHECK(assetDir("prefabs") == QDir(base).filePath("Forma/prefabs"));
            CHECK(QFileInfo(assetDir("prefabs")).isDir());
#endif
        }
        // Prefabs live in the data directory, as ordinary model files.
        QTemporaryDir data;
        qputenv("FORMA_DATA_DIR", data.path().toUtf8());
        CHECK(prefabFiles().isEmpty());
        CHECK(assetDir("prefabs").startsWith(data.path()));
        Document d;
        d.mesh().drawPolyline({{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}}, true);
        Material mat;
        mat.name = "Oak";
        mat.pbr = true;
        const Id mid = d.addMaterial(mat);
        Selection sel;
        for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
            if (d.mesh().faces[f].alive) {
                d.mesh().faces[f].front.material = mid;
                sel.faces.insert(f);
            }
        const Id inst = makeComponent(d.state, sel, "Table");
        const Id def = d.state.instances[inst].def;
        QImage thumb(8, 8, QImage::Format_RGB32);
        thumb.fill(Qt::green);
        QString err;
        const QString p1 = savePrefab(d.state, def, "Table", thumb, &err);
        CHECK(!p1.isEmpty() && p1.endsWith("/prefabs/Table.scena"));
        // Never overwrites; odd names stay inside the folder.
        const QString p2 = savePrefab(d.state, def, "Table", thumb);
        CHECK(p2.endsWith("/Table 2.scena") && QFile::exists(p1));
        const QString p3 = savePrefab(d.state, def, "../../evil/na:me", {});
        CHECK(QFileInfo(p3).absolutePath() == QFileInfo(p1).absolutePath());
        CHECK(prefabFiles().size() == 3);
        ModelState st;
        QString name;
        QImage back;
        CHECK(loadPrefab(p1, st, &name, &back, &err));
        CHECK(name == "Table" && back.width() == 8 && back.pixel(0, 0) == thumb.pixel(0, 0));
        CHECK(st.defs.size() == 1 && st.instances.size() == 1 && st.materials.size() == 1);
        CHECK(st.defs[0].uid == d.state.defs[def].uid);
        // It is a normal model that can be opened.
        Document opened;
        CHECK(loadNative(opened, p1, nullptr));
        CHECK(opened.state.instances.size() == 1);
        // Any other model dropped into the folder works too.
        Document loose;
        loose.mesh().drawPolyline({{5, 5, 1}, {6, 5, 1}, {6, 6, 1}, {5, 6, 1}}, true);
        const QString p4 = QDir(assetDir("prefabs")).filePath("Handmade.forma");
        CHECK(saveNative(loose, p4, {}));
        ModelState hand, hand2;
        CHECK(loadPrefab(p4, hand, &name));
        CHECK(loadPrefab(p4, hand2));
        CHECK(name == "Handmade" && hand.defs.size() == 1 && hand.defs[0].uid == hand2.defs[0].uid);
        Vec3 mn, mx;
        bool any = false;
        hand.defs[0].mesh.bounds(mn, mx, any);
        CHECK(any && mn.nearlyEquals(Vec3(0, 0, 0), 1e-9) && mx.nearlyEquals(Vec3(1, 1, 0), 1e-9));
        // Nothing to place.
        Document empty;
        const QString p5 = QDir(assetDir("prefabs")).filePath("Empty.forma");
        CHECK(saveNative(empty, p5, {}));
        CHECK(!loadPrefab(p5, hand, nullptr, nullptr, &err) && err.contains("no geometry"));
        CHECK(!loadPrefab(dir.filePath("missing.forma"), hand));
        // Any model as a prefab (mass import): loose geometry and components flattened into one, at the origin.
        {
            Document two;
            two.mesh().drawPolyline({{2, 3, 4}, {3, 3, 4}, {3, 4, 4}, {2, 4, 4}}, true);
            Selection all;
            for (Id f = 0; f < (Id)two.mesh().faces.size(); ++f)
                if (two.mesh().faces[f].alive) all.faces.insert(f);
            makeComponent(two.state, all, "Part");
            two.mesh().drawPolyline({{7, 3, 4}, {8, 3, 4}, {8, 4, 4}, {7, 4, 4}}, true);
            ModelState st2 = two.state;
            CHECK(modelAsPrefab(st2, "/somewhere/Crate.stl", &err));
            CHECK(st2.defs.size() == 1 && st2.instances.size() == 1 && st2.instances[0].def == 0 && st2.defs[0].name == "Crate");
            CHECK(st2.defs[0].uid == "file:Crate.stl" && st2.mesh.aliveFaceCount() == 0);
            st2.defs[0].mesh.bounds(mn, mx, any);
            CHECK(any && mn.nearlyEquals(Vec3(0, 0, 0), 1e-9) && mx.nearlyEquals(Vec3(6, 1, 0), 1e-9));
            // Already one: kept as it is.
            ModelState st3 = st2;
            CHECK(modelAsPrefab(st3, "/elsewhere/Other.obj") && st3.defs[0].name == "Crate");
            ModelState none;
            CHECK(!modelAsPrefab(none, "/x/Nothing.obj", &err) && err.contains("no geometry"));
        }
        std::printf("[ ok ] prefab files\n");

        // Material library.
        Material lib;
        lib.name = "Gold/Leaf";
        lib.pbr = true;
        lib.maps[MapMetallic].strength = 1;
        const QString mp = saveLibraryMaterial(lib);
        CHECK(!mp.isEmpty() && libraryMaterialFiles().contains(mp));
        Material lb;
        CHECK(loadLibraryMaterial(mp, lb) && sameMaterial(lb, lib));
        CHECK(!loadLibraryMaterial(p1, lb)); // a model is not a material
        CHECK(!builtinPbrMaterials().empty());

        // A material from a set of image files.
        QImage red(4, 2, QImage::Format_RGB32);
        red.fill(Qt::red);
        QStringList files;
        for (const char* n : {"oak_albedo.png", "oak_Normal.png", "oak_Roughness.png", "oak_Metallic_2k.png"}) {
            files << dir.filePath(n);
            CHECK(red.save(files.back()));
        }
        Material fromFiles;
        CHECK(materialFromImages(files, fromFiles, &err));
        CHECK(fromFiles.name == "oak" && fromFiles.pbr && fromFiles.hasTexture());
        CHECK(fromFiles.hasMap(MapNormal) && fromFiles.hasMap(MapRoughness) && fromFiles.hasMap(MapMetallic) && !fromFiles.hasMap(MapHeight));
        CHECK(fromFiles.maps[MapMetallic].strength == 1 && fromFiles.maps[MapRoughness].strength == 1);
        Material none;
        CHECK(!materialFromImages({dir.filePath("nope.png")}, none, &err));
        // Image files of the textures folder are found.
        CHECK(red.save(QDir(assetDir("textures")).filePath("wall.png")));
        CHECK(textureFiles({}).size() == 1);
        CHECK(textureFiles({dir.path()}).contains(files[0]));
        qunsetenv("FORMA_DATA_DIR");
        std::printf("[ ok ] material library\n");
    }
    {
        // The architectural materials: real maps, sizes in meters, tiling edges match.
        CHECK(architecturalMaterialCount() >= 12);
        for (int i = 0; i < architecturalMaterialCount(); ++i) {
            const Material& m = architecturalMaterial(i);
            CHECK(m.name == architecturalMaterialName(i) && m.pbr && m.hasTexture());
            CHECK(m.hasMap(MapNormal) && m.hasMap(MapRoughness));
            double w, h;
            m.tileSize(w, h);
            CHECK(w >= 0.5 && w <= 3 && h >= 0.5 && h <= 3);
            CHECK(&architecturalMaterial(i) == &m);
            const QImage base = decodeTexture(m.texture);
            CHECK(!base.isNull() && base.width() == 512);
            const QImage nrm = decodeTexture(m.maps[MapNormal].tex);
            CHECK(qBlue(nrm.pixel(100, 100)) > 128); // points out of the surface
            CHECK(m.texture.data->size() < 400 * 1024); // keeps saved models small
        }
        Document d;
        for (int i = 0; i < architecturalMaterialCount(); ++i) d.addMaterial(architecturalMaterial(i));
        ModelState back;
        CHECK(modelFromJson(modelToJson(d.state), back) && back.materials.size() == d.state.materials.size());
        CHECK(sameMaterial(back.materials[0], d.state.materials[0]));
        std::printf("[ ok ] architectural materials\n");
    }
    {
        // Nature's: the same, each its own
        CHECK(natureMaterialCount() >= 12);
        std::set<std::string> names;
        for (int i = 0; i < natureMaterialCount(); ++i) {
            const Material& m = natureMaterial(i);
            names.insert(m.name);
            CHECK(m.name == natureMaterialName(i) && m.pbr && m.hasTexture() && m.hasMap(MapNormal) && m.hasMap(MapRoughness));
            const QImage base = decodeTexture(m.texture);
            CHECK(!base.isNull() && base.width() == 512);
            CHECK(m.texture.data->size() < 400 * 1024);
        }
        CHECK(names.size() == size_t(natureMaterialCount()) && names.count("Grass") && names.count("Tree Bark") && names.count("Water"));
        for (int i = 0; i < natureMaterialCount(); ++i)
            for (int k = 0; k < architecturalMaterialCount(); ++k) CHECK(natureMaterialName(i) != architecturalMaterialName(k));
        std::printf("[ ok ] nature materials\n");
    }
    {
        // A component that doesn't collide stays so (and one that does says nothing of it)
        ModelState st;
        ComponentDef def;
        def.name = "Bush";
        def.uid = "bushuid";
        st.defs.push_back(def);
        Instance a, b;
        a.def = b.def = 0;
        a.collides = false, b.doubleSided = true;
        st.instances = {a, b};
        const QByteArray bytes = modelToJson(st);
        const QJsonObject j = QJsonDocument::fromJson(bytes).object();
        CHECK(j["instances"].toArray()[0].toObject()["collision"] == QJsonValue(false) && !j["instances"].toArray()[1].toObject().contains("collision"));
        CHECK(j["instances"].toArray()[1].toObject()["doubleSided"] == QJsonValue(true) && !j["instances"].toArray()[0].toObject().contains("doubleSided"));
        ModelState back;
        CHECK(modelFromJson(bytes, back) && back.instances.size() == 2 && !back.instances[0].collides && back.instances[1].collides);
        CHECK(!back.instances[0].doubleSided && back.instances[1].doubleSided);
        std::printf("[ ok ] collision saved\n");
    }
    {
        // A door panel and a button, the way the Properties window sets them up.
        auto makeThing = [](ModelState& st, const Vec3& at, const Vec3& size, const Vec3& moved, const char* cls, const std::string& name,
                            const std::string& target, const QString& script = {}) {
            ComponentDef def;
            def.name = cls;
            def.uid = name + "uid";
            def.mesh.drawPolyline({{0, 0, 0}, {size.x, 0, 0}, {size.x, 0, size.z}, {0, 0, size.z}}, true);
            AnimState a, b;
            a.name = "A";
            b.name = "B";
            for (Id v = 0; v < (Id)def.mesh.vertices.size(); ++v) {
                a.verts.push_back(v);
                a.pos.push_back(def.mesh.vertices[v].p);
                b.verts.push_back(v);
                b.pos.push_back(def.mesh.vertices[v].p + moved);
            }
            def.states = {a, b};
            st.defs.push_back(def);
            Instance in;
            in.def = (Id)st.defs.size() - 1;
            in.xf = Mat4::translation(at);
            in.entity.classname = cls;
            in.entity.targetname = name;
            if (!target.empty()) in.entity.targets.push_back({target, 0});
            in.entity.script = script.toStdString();
            st.instances.push_back(in);
            return (int)st.instances.size() - 1;
        };
        auto heightOf = [](const ModelState& st, const AnimEntity& e) { return st.instances[e.parts[0].instance].xf.at(2, 3); };

        // Saved and loaded, with a mesh that gets renumbered on the way.
        {
            Document d;
            Mesh& m = d.mesh();
            (void)m;
            makeThing(d.state, Vec3(1, 2, 3), Vec3(1, 0, 2), Vec3(0, 0, 2), "func_door", "gate", "next", QStringLiteral("// mine\n"));
            ComponentDef& def = d.state.defs[0];
            // A dead vertex at the start: the file holds the mesh compacted.
            def.mesh.vertices.insert(def.mesh.vertices.begin(), def.mesh.vertices[0]);
            def.mesh.vertices[0].alive = false;
            for (Edge& e : def.mesh.edges) { ++e.v[0]; ++e.v[1]; }
            for (Face& f : def.mesh.faces) for (Id& v : f.outer) ++v;
            for (AnimState& s : def.states) for (Id& v : s.verts) ++v;
            def.mesh.touch();
            d.state.instances[0].entity.startState = "B";
            ModelState back;
            CHECK(modelFromJson(modelToJson(d.state), back));
            CHECK(back.defs.size() == 1 && back.defs[0].states.size() == 2 && back.defs[0].states[1].name == "B");
            const AnimState& s = back.defs[0].states[1];
            CHECK(s.verts.size() == 4);
            bool match = true;
            for (size_t k = 0; k < s.verts.size(); ++k) match = match && s.pos[k].nearlyEquals(back.defs[0].mesh.pos(s.verts[k]) + Vec3(0, 0, 2), 1e-9);
            CHECK(match);
            const EntityProps& e = back.instances[0].entity;
            CHECK(e.classname == "func_door" && e.targetname == "gate" && e.targets.size() == 1 && e.targets[0].name == "next" && e.startState == "B" && e.script == "// mine\n");
            // And in a prefab.
            QTemporaryDir data;
            qputenv("FORMA_DATA_DIR", data.path().toUtf8());
            const QString path = savePrefab(back, 0, "Gate", {}, nullptr, e);
            ModelState pre;
            CHECK(loadPrefab(path, pre) && pre.defs[0].states.size() == 2 && pre.instances[0].entity == e);
            qunsetenv("FORMA_DATA_DIR");
            std::printf("[ ok ] states and entities save/load\n");
        }

        // A linked door opens by its button only; an unlinked one by touch and use.
        ModelState st;
        makeThing(st, Vec3(0, 0, 0), Vec3(1, 0, 2), Vec3(0, 0, 2), "func_door", "gate", "");
        makeThing(st, Vec3(3, 0, 0), Vec3(0.2, 0, 0.2), Vec3(0, 0.05, 0), "func_button", "btn", "gate");
        makeThing(st, Vec3(6, 0, 0), Vec3(1, 0, 2), Vec3(0, 0, 2), "func_door", "free", "");
        EntityWorld world(st);
        CHECK(world.count() == 3);
        CollisionWorld col;
        col.buildFromModel(st);
        world.start(col);
        CHECK(world.errors().isEmpty());
        if (!world.errors().isEmpty()) std::printf("%s\n", qPrintable(world.errors().join('\n')));
        CHECK(world.linked(0) && !world.linked(1) && !world.linked(2));
        CHECK(!world.usable(0) && world.usable(1) && world.usable(2));
        CHECK(col.bodyCount() == 3);
        auto run = [&](double seconds) {
            for (double t = 0; t < seconds; t += 0.02) world.update(0.02);
        };
        world.use(0);
        world.setTouching(0, true);
        run(0.5);
        CHECK(near(heightOf(st, world.entity(0)), 0)); // not by touch, not by use
        world.setTouching(0, false);
        world.use(1); // the button
        run(0.05);
        CHECK(near(heightOf(st, world.entity(0)), 0)); // the button first goes in
        run(0.5);
        const double midway = heightOf(st, world.entity(0));
        CHECK(midway > 0.05 && midway < 1.95);
        run(0.8);
        CHECK(near(heightOf(st, world.entity(0)), 2)); // open, 1 s after the button's press
        {
            // The collision body went along.
            Vec3 mn, mx;
            col.bodyBounds(world.entity(0).parts[0].body, mn, mx);
            CHECK(near(mn.z, 2, 1e-9));
        }
        run(4.0);
        CHECK(near(heightOf(st, world.entity(0)), 0)); // and closed itself
        world.setTouching(2, true);
        run(1.2);
        CHECK(near(heightOf(st, world.entity(2)), 2)); // the free door by touch
        world.setTouching(2, false);
        run(4.5);
        CHECK(near(heightOf(st, world.entity(2)), 0));
        world.use(2);
        run(1.2);
        CHECK(near(heightOf(st, world.entity(2)), 2)); // and by use
        std::printf("[ ok ] a door follows its button, as in Hammer\n");

        // The whole API, used by a script.
        {
            ModelState s2;
            makeThing(s2, Vec3(), Vec3(1, 0, 1), Vec3(0, 0, 1), "func_actor", "a", "b", QStringLiteral(R"JS(
var hits = 0, ticks = 0;
on("start", function () {
    if (self.name !== "a" || self.classname !== "func_actor" || self.target !== "b") throw new Error("bad fields");
    if (self.states.join() !== "A,B" || self.state !== "A" || self.moving) throw new Error("bad state");
    self.play(["B", "A"], { duration: 0.5, easing: "linear", loop: true });
});
on("tick", function (dt) { ticks += dt; });
every(0.25, function () { hits++; });
var once = after(0.1, function () { throw new Error("cancelled timers do not run"); });
cancel(once);
after(1.7, function () {
    if (hits < 5) throw new Error("every ran " + hits);
    if (Math.abs(ticks - game.time) > 0.05) throw new Error("ticks " + ticks);
    self.stop();
    self.fire(42);
});
)JS"));
            makeThing(s2, Vec3(5, 0, 0), Vec3(1, 0, 1), Vec3(0, 0, 3), "func_actor", "b", "", QStringLiteral(R"JS(
on("trigger", function (arg) {
    if (arg !== 42) throw new Error("bad arg");
    if (find("a").length !== 1 || find("a")[0].name !== "a" || find("none").length) throw new Error("bad find");
    self.set("B");
});
)JS"));
            EntityWorld w2(s2);
            CollisionWorld c2;
            c2.buildFromModel(s2);
            w2.start(c2);
            for (int i = 0; i < 40; ++i) w2.update(0.02); // 0.8 s: on the way back
            const double h = heightOf(s2, w2.entity(0));
            CHECK(near(h, 0.4, 0.05)); // up in 0.5 s, then 0.3 s of the way down
            for (int i = 0; i < 60; ++i) w2.update(0.02);
            CHECK(near(heightOf(s2, w2.entity(1)), 3)); // fired, set
            const double stopped = heightOf(s2, w2.entity(0));
            for (int i = 0; i < 10; ++i) w2.update(0.02);
            CHECK(near(heightOf(s2, w2.entity(0)), stopped)); // stop() holds still
            CHECK(w2.errors().isEmpty());
            if (!w2.errors().isEmpty()) std::printf("%s\n", qPrintable(w2.errors().join('\n')));
            std::printf("[ ok ] the script API\n");
        }

        // Broken scripts report, and do not take the world down.
        {
            ModelState s3;
            makeThing(s3, Vec3(), Vec3(1, 0, 1), Vec3(0, 0, 1), "func_actor", "syntax", "", QStringLiteral("var a = ;\n"));
            makeThing(s3, Vec3(), Vec3(1, 0, 1), Vec3(0, 0, 1), "func_actor", "unknown", "", QStringLiteral("on(\"start\", function () { self.tween(\"NOPE\", 1); });"));
            makeThing(s3, Vec3(), Vec3(1, 0, 1), Vec3(0, 0, 1), "func_actor", "fine", "", QStringLiteral("on(\"start\", function () { self.tween(\"B\", 0.1); });"));
            makeThing(s3, Vec3(), Vec3(1, 0, 1), Vec3(0, 0, 1), "func_actor", "stuck", "", QStringLiteral("on(\"use\", function () { while (true) {} });"));
            EntityWorld w3(s3);
            CollisionWorld c3;
            c3.buildFromModel(s3);
            w3.start(c3);
            for (int i = 0; i < 20; ++i) w3.update(0.02);
            CHECK(w3.errors().size() == 2);
            CHECK(w3.errors().join(' ').contains("syntax") && w3.errors().join(' ').contains("NOPE"));
            CHECK(near(heightOf(s3, w3.entity(2)), 1)); // the good one still runs
            QElapsedTimer timer;
            timer.start();
            w3.use(3); // an endless loop: interrupted, not a frozen game
            CHECK(timer.elapsed() < 5000);
            for (int i = 0; i < 5; ++i) w3.update(0.02);
            std::printf("[ ok ] broken scripts\n");
        }
        // Every preset parses and the check reports lines.
        CHECK(!scriptPresets().empty());
        for (const ScriptPreset& p : scriptPresets()) {
            QString err;
            CHECK(checkEntityScript(p.code, &err));
            if (!err.isEmpty()) std::printf("%s: %s\n", qPrintable(p.name), qPrintable(err));
        }
        for (const char* cls : {"func_door", "func_button", "func_actor"}) CHECK(!defaultScript(cls).isEmpty());
        QString err;
        CHECK(!checkEntityScript(QStringLiteral("var ok = 1;\nvar = 2;\n"), &err));
        CHECK(err.startsWith(QStringLiteral("Line 2")));
        // No way out of the sandbox.
        {
            ModelState s4;
            makeThing(s4, Vec3(), Vec3(1, 0, 1), Vec3(0, 0, 1), "func_actor", "x", "", QStringLiteral(
                "if (typeof Qt !== 'undefined' || typeof require !== 'undefined' || typeof process !== 'undefined' || typeof XMLHttpRequest !== 'undefined') throw new Error('leak');"));
            EntityWorld w4(s4);
            CollisionWorld c4;
            c4.buildFromModel(s4);
            w4.start(c4);
            CHECK(w4.errors().isEmpty());
        }
        // User presets.
        QTemporaryDir data;
        qputenv("FORMA_DATA_DIR", data.path().toUtf8());
        const size_t n0 = scriptPresets().size();
        CHECK(!saveScriptPreset("My/Door", "func_door", "// hi\n").isEmpty());
        const auto presets = scriptPresets();
        CHECK(presets.size() == n0 + 1 && presets.back().name == "My_Door" && presets.back().classname == "func_door" && !presets.back().builtIn);
        qunsetenv("FORMA_DATA_DIR");
        std::printf("[ ok ] presets\n");
    }
    {
        // The whole door: a frame prefab with a scripted door inside, which has a handle.
        auto plate = [](ModelState& st, const char* name, const Vec3& o, const Vec3& size) {
            ComponentDef d;
            d.name = name;
            d.uid = std::string("uid-") + name;
            d.mesh.drawPolyline({o, o + Vec3(size.x, 0, 0), o + Vec3(size.x, 0, size.z), o + Vec3(0, 0, size.z)}, true);
            st.defs.push_back(d);
            return (Id)st.defs.size() - 1;
        };
        Document d;
        ModelState& st = d.state;
        const Id frame = plate(st, "Frame", Vec3(-1, 0, 0), Vec3(0.5, 0, 2));
        const Id doorDef = plate(st, "Door", Vec3(0, 0, 0), Vec3(1, 0, 2));
        const Id handleDef = plate(st, "Handle", Vec3(0.8, 0, 1), Vec3(0.1, 0, 0.1));
        Instance root;
        root.def = frame;
        root.xf = Mat4::translation(Vec3(4, 0, 0));
        st.instances.push_back(root);
        Instance door;
        door.def = doorDef;
        door.parent = frame;
        door.entity.classname = "func_door";
        door.entity.targetname = "door";
        st.instances.push_back(door);
        Instance handle;
        handle.def = handleDef;
        handle.parent = doorDef;
        st.instances.push_back(handle);
        AnimState closed, open;
        closed.name = "CLOSED";
        open.name = "OPEN";
        for (Id v = 0; v < (Id)st.defs[doorDef].mesh.vertices.size(); ++v) {
            closed.verts.push_back(v);
            closed.pos.push_back(st.defs[doorDef].mesh.vertices[v].p);
            open.verts.push_back(v);
            open.pos.push_back(st.defs[doorDef].mesh.vertices[v].p + Vec3(0, 0, 2));
        }
        closed.children.emplace_back(2, Mat4());
        open.children.emplace_back(2, Mat4::translation(Vec3(0, 0, 2)));
        st.defs[doorDef].states = {closed, open};

        QTemporaryDir data;
        qputenv("FORMA_DATA_DIR", data.path().toUtf8());
        const QString path = savePrefab(st, frame, "Whole Door", {});
        ModelState pre;
        QString err, name;
        CHECK(loadPrefab(path, pre, &name, nullptr, &err));
        CHECK(name == "Whole Door" && pre.defs.size() == 3 && pre.instances.size() == 3);
        CHECK(pre.instances[0].parent == kNone && pre.instances[0].def == 0);
        CHECK(pre.defs[1].states.size() == 2 && pre.defs[1].states[1].children.size() == 1);
        const Id handleInPrefab = pre.defs[1].states[1].children[0].first;
        CHECK(handleInPrefab >= 0 && pre.instances[handleInPrefab].parent == 1);
        CHECK(pre.instances[1].entity.classname == "func_door" || pre.instances[2].entity.classname == "func_door");
        qunsetenv("FORMA_DATA_DIR");

        // Placed in a new model next to a button that sets off two things, the second later.
        Document w;
        const Id placedDef = importDefinition(w, pre, 0);
        Instance placed;
        placed.def = placedDef;
        placed.xf = Mat4::translation(Vec3(10, 0, 0));
        w.state.instances.push_back(placed);
        const Id btnDef = plate(w.state, "Button", Vec3(0, 0, 1), Vec3(0.2, 0, 0.2));
        AnimState up, down;
        up.name = "UP";
        down.name = "DOWN";
        for (Id v = 0; v < (Id)w.state.defs[btnDef].mesh.vertices.size(); ++v) {
            up.verts.push_back(v);
            up.pos.push_back(w.state.defs[btnDef].mesh.vertices[v].p);
            down.verts.push_back(v);
            down.pos.push_back(w.state.defs[btnDef].mesh.vertices[v].p + Vec3(0, 0.05, 0));
        }
        w.state.defs[btnDef].states = {up, down};
        Instance btn;
        btn.def = btnDef;
        btn.entity.classname = "func_button";
        btn.entity.targets = {{"door", 0}, {"lamp", 1.5}};
        w.state.instances.push_back(btn);
        const Id lampDef = plate(w.state, "Lamp", Vec3(0, 0, 0), Vec3(1, 0, 1));
        w.state.defs[lampDef].states = {up, down};
        for (AnimState& as : w.state.defs[lampDef].states) {
            as.verts = {0, 1, 2, 3};
            as.pos.resize(4);
            for (int k = 0; k < 4; ++k) as.pos[k] = w.state.defs[lampDef].mesh.vertices[k].p + (as.name == "DOWN" ? Vec3(0, 0, 5) : Vec3());
        }
        Instance lamp;
        lamp.def = lampDef;
        lamp.xf = Mat4::translation(Vec3(20, 0, 0));
        lamp.entity.classname = "func_actor";
        lamp.entity.targetname = "lamp";
        lamp.entity.script = "on(\"trigger\", function () { self.set(\"DOWN\"); });";
        w.state.instances.push_back(lamp);
        // Saved and loaded, as Game Mode does.
        ModelState game;
        CHECK(modelFromJson(modelToJson(w.state), game));
        EntityWorld world(game);
        CHECK(world.count() == 3);
        int doorE = -1, btnE = -1, lampE = -1;
        for (int i = 0; i < world.count(); ++i) {
            const std::string& c = world.entity(i).props.classname;
            (c == "func_door" ? doorE : c == "func_button" ? btnE : lampE) = i;
        }
        CollisionWorld col;
        col.buildFromModel(game);
        world.start(col);
        CHECK(world.errors().isEmpty());
        if (!world.errors().isEmpty()) std::printf("%s\n", qPrintable(world.errors().join('\n')));
        CHECK(world.linked(doorE) && world.linked(lampE) && !world.usable(doorE) && world.usable(btnE));
        // The frame stays static; the door is at the placed spot.
        auto z0 = [&](int e, int part) { return game.instances[world.entity(e).parts[part].instance].xf.at(2, 3); };
        CHECK(world.entity(doorE).parts.size() == 2);
        CHECK(near(game.instances[world.entity(doorE).parts[0].instance].xf.at(0, 3), 10));
        auto run = [&](double s) { for (double t = 0; t < s; t += 0.02) world.update(0.02); };
        world.use(doorE);
        run(0.3);
        CHECK(near(z0(doorE, 0), 0)); // linked: the button only
        world.use(btnE);
        run(1.3); // pressed at 0.12, the door is up 1 s later
        CHECK(near(z0(doorE, 0), 2));
        CHECK(near(z0(doorE, 1), 2)); // and the handle in it
        CHECK(near(z0(lampE, 0), 0)); // the lamp waits for its delay
        run(0.5);
        CHECK(near(game.defs.empty() ? 0 : game.instances[world.entity(lampE).parts[0].instance].xf.transformPoint(Vec3()).z, 5)); // 1.5 s after the press
        // self.targets is there for scripts, and the first still reads as .target.
        {
            ModelState s2;
            const Id dd = plate(s2, "A", Vec3(), Vec3(1, 0, 1));
            Instance a;
            a.def = dd;
            a.entity.classname = "func_actor";
            a.entity.targets = {{"x", 0.25}, {"y", 0}};
            a.entity.script = "if (self.target !== 'x' || self.targets.length !== 2 || self.targets[0].delay !== 0.25) throw new Error('bad targets');";
            s2.instances.push_back(a);
            EntityWorld w2(s2);
            CollisionWorld c2;
            c2.buildFromModel(s2);
            w2.start(c2);
            CHECK(w2.errors().isEmpty());
        }
        std::printf("[ ok ] a whole door prefab, a button with delayed targets\n");

        // One definition both on its own and inside another survives saving.
        {
            ModelState shared;
            const Id inner = plate(shared, "Inner", Vec3(), Vec3(1, 0, 1));
            const Id outer = plate(shared, "Outer", Vec3(0, 3, 0), Vec3(1, 0, 1));
            Instance alone;
            alone.def = inner;
            shared.instances.push_back(alone);
            Instance holder;
            holder.def = outer;
            shared.instances.push_back(holder);
            Instance nestedOne;
            nestedOne.def = inner;
            nestedOne.parent = outer;
            shared.instances.push_back(nestedOne);
            ModelState back;
            CHECK(modelFromJson(modelToJson(shared), back));
            CHECK(back.defs.size() == 2 && back.instances.size() == 3);
            CHECK(flattenModel(back).aliveFaceCount() == 3);
        }
        // Files written before there were several targets still load.
        {
            ModelState old;
            const Id dd = plate(old, "A", Vec3(), Vec3(1, 0, 1));
            Instance a;
            a.def = dd;
            a.entity.classname = "func_button";
            old.instances.push_back(a);
            QJsonObject root = QJsonDocument::fromJson(modelToJson(old)).object();
            QJsonArray insts = root["instances"].toArray();
            QJsonObject inst = insts[0].toObject(), ent = inst["entity"].toObject();
            ent["target"] = "door9";
            inst["entity"] = ent;
            insts[0] = inst;
            root["instances"] = insts;
            ModelState back;
            CHECK(modelFromJson(QJsonDocument(root).toJson(), back));
            CHECK(back.instances[0].entity.targets.size() == 1 && back.instances[0].entity.targets[0].name == "door9");
            // A file cannot make a component contain itself.
            inst["parent"] = 0;
            insts[0] = inst;
            root["instances"] = insts;
            ModelState evil;
            CHECK(modelFromJson(QJsonDocument(root).toJson(), evil));
            CHECK(evil.instances.empty());
        }
    }
    {
        // One group with a button and a door, placed twice: each button its own door.
        ModelState st;
        auto plate = [&](ModelState& m, const char* name, const Vec3& o) {
            ComponentDef d;
            d.name = name;
            d.mesh.drawPolyline({o, o + Vec3(1, 0, 0), o + Vec3(1, 0, 1), o + Vec3(0, 0, 1)}, true);
            AnimState a, b;
            a.name = "A";
            b.name = "B";
            for (Id v = 0; v < (Id)d.mesh.vertices.size(); ++v) {
                a.verts.push_back(v);
                a.pos.push_back(d.mesh.vertices[v].p);
                b.verts.push_back(v);
                b.pos.push_back(d.mesh.vertices[v].p + Vec3(0, 0, 3));
            }
            d.states = {a, b};
            m.defs.push_back(d);
            return (Id)m.defs.size() - 1;
        };
        ComponentDef groupDef;
        groupDef.name = "Room";
        st.defs.push_back(groupDef);
        const Id doorDef = plate(st, "Door", Vec3()), buttonDef = plate(st, "Button", Vec3(2, 0, 0));
        Instance door;
        door.def = doorDef;
        door.parent = 0;
        door.entity.classname = "func_door";
        door.entity.targetname = "door";
        st.instances.push_back(door);
        Instance button;
        button.def = buttonDef;
        button.parent = 0;
        button.entity.classname = "func_button";
        button.entity.targetname = "button";
        button.entity.targets = {{"door", 0}};
        st.instances.push_back(button);
        Instance roomA, roomB;
        roomA.def = roomB.def = 0;
        roomA.entity.targetname = "front";
        roomB.entity.targetname = "back";
        roomB.xf = Mat4::translation(Vec3(0, 20, 0));
        st.instances.push_back(roomA);
        st.instances.push_back(roomB);
        // And one outside, reaching into a named group.
        const Id m = plate(st, "Master", Vec3(50, 0, 0));
        Instance master;
        master.def = m;
        master.entity.classname = "func_button";
        master.entity.targets = {{"back/door", 0}};
        st.instances.push_back(master);
        ModelState game;
        CHECK(modelFromJson(modelToJson(st), game));
        EntityWorld world(game);
        CollisionWorld col;
        col.buildFromModel(game);
        world.start(col);
        CHECK(world.count() == 5);
        CHECK(world.errors().isEmpty());
        std::vector<int> doors, buttons;
        int masterE = -1;
        for (int i = 0; i < world.count(); ++i) {
            const AnimEntity& e = world.entity(i);
            if (e.props.classname == "func_door") doors.push_back(i);
            else if (e.props.targetname == "button") buttons.push_back(i);
            else masterE = i;
        }
        CHECK(doors.size() == 2 && buttons.size() == 2 && masterE >= 0);
        auto y = [&](int e) { return game.instances[world.entity(e).parts[0].instance].xf.at(1, 3); };
        auto z = [&](int e) { return game.instances[world.entity(e).parts[0].instance].xf.transformPoint(Vec3()).z; };
        const int front = y(doors[0]) < 10 ? doors[0] : doors[1], back = front == doors[0] ? doors[1] : doors[0];
        const int frontBtn = y(buttons[0]) < 10 ? buttons[0] : buttons[1];
        auto run = [&](double s) { for (double t = 0; t < s; t += 0.02) world.update(0.02); };
        world.use(frontBtn);
        run(1.3);
        CHECK(z(front) > 2.9);
        CHECK(z(back) < 0.1); // the other room's door did not move
        run(5);
        CHECK(z(front) < 0.1);
        world.use(masterE);
        run(1.3);
        CHECK(z(back) > 2.9);
        CHECK(z(front) < 0.1);
        std::printf("[ ok ] names are namespaced by their group\n");
    }
    {
        // Physics through the whole path: saved, loaded, falling in the game world.
        ModelState st;
        ComponentDef crate;
        crate.name = "Crate";
        const Vec3 o(0, 0, 5);
        crate.mesh.drawPolyline({o, o + Vec3(1, 0, 0), o + Vec3(1, 1, 0), o + Vec3(0, 1, 0)}, true);
        for (Face& f : crate.mesh.faces)
            if (f.alive && f.normal.z < 0) crate.mesh.reverseFace((Id)(&f - crate.mesh.faces.data()));
        crate.mesh.touch();
        st.defs.push_back(crate);
        Instance in;
        in.def = 0;
        in.entity.physics = true;
        in.entity.mass = 42;
        in.entity.friction = 0.3;
        in.entity.bounce = 0.2;
        st.instances.push_back(in);
        Instance still;
        still.def = 0;
        still.xf = Mat4::translation(Vec3(5, 0, 0));
        st.instances.push_back(still);
        ModelState game;
        CHECK(modelFromJson(modelToJson(st), game));
        CHECK(game.instances[0].entity.physics && game.instances[0].entity.mass == 42 && game.instances[0].entity.friction == 0.3);
        EntityWorld world(game);
        CollisionWorld col;
        col.buildFromModel(game);
        world.start(col);
        CHECK(world.count() == 1 && world.isPhysical(0) && !world.usable(0));
        CHECK(world.physics().count() == 1 && world.physics().mass(0) == 42);
        CHECK(col.triangles().size() == 2); // only the other one stays static
        for (int i = 0; i < 180; ++i) world.update(1.0 / 60);
        Vec3 mn, mx;
        col.bodyBounds(world.entity(0).parts[0].body, mn, mx);
        CHECK(near(mn.z, 0, 0.1)); // fell to the ground
        CHECK(world.errors().isEmpty());
        std::printf("[ ok ] physics in the game world\n");
    }
    std::printf("\n%d passed, %d failed\n", g_passed, g_failed);

    {
        // 3D printing exports keep the model's unit.
        Document d;
        d.mesh().drawPolyline({{0, 0, 0}, {0.02, 0, 0}, {0.02, 0.01, 0}, {0, 0.01, 0}}, true); // 20 x 10 mm
        Id f = kNone;
        for (Id g = 0; g < (Id)d.mesh().faces.size(); ++g)
            if (d.mesh().faces[g].alive) f = g;
        d.mesh().pushPull(f, d.mesh().faces[f].normal.z < 0 ? -0.005 : 0.005); // 5 mm tall
        Material red;
        red.name = "Red & Hot";
        red.color = Color(1, 0, 0);
        d.materials().push_back(red);
        for (Face& F : d.mesh().faces) F.front.material = 0;
        const PrintMesh pm = buildPrintMesh(d, LengthUnit::Millimeters);
        CHECK(pm.verts.size() == 8 && pm.tris.size() == 12); // welded: a closed solid
        // Each edge is used by exactly two triangles, in opposite directions.
        std::map<std::pair<int, int>, int> uses;
        for (const auto& t : pm.tris)
            for (int k = 0; k < 3; ++k) uses[{t[k], t[(k + 1) % 3]}]++;
        bool manifold = true;
        for (const auto& [e, n] : uses) manifold = manifold && n == 1 && uses.count({e.second, e.first}) == 1;
        CHECK(manifold);
        double maxX = 0;
        for (const Vec3& v : pm.verts) maxX = std::max(maxX, v.x);
        CHECK(std::fabs(maxX - 20) < 1e-6);

        CHECK(exportPrint(d, dir.filePath("p.3mf"), PrintFormat::ThreeMF, LengthUnit::Millimeters));
        QFile z(dir.filePath("p.3mf"));
        CHECK(z.open(QIODevice::ReadOnly));
        const QByteArray zip = z.readAll();
        CHECK(zip.startsWith("PK\x03\x04"));
        CHECK(zip.contains("3D/3dmodel.model") && zip.contains("[Content_Types].xml") && zip.contains("_rels/.rels"));
        // An uncompressed copy says what the model says.
        CHECK(exportPrint(d, dir.filePath("p.amf"), PrintFormat::Amf, LengthUnit::Inches));
        QFile a(dir.filePath("p.amf"));
        CHECK(a.open(QIODevice::ReadOnly));
        const QByteArray amf = a.readAll();
        CHECK(amf.contains("unit=\"inch\"") && amf.contains("Red &amp; Hot"));
        CHECK(amf.contains("<x>0.787401575</x>")); // 20 mm in inches
        CHECK(exportPrint(d, dir.filePath("cm.amf"), PrintFormat::Amf, LengthUnit::Centimeters));
        QFile acm(dir.filePath("cm.amf"));
        CHECK(acm.open(QIODevice::ReadOnly) && acm.readAll().contains("unit=\"millimeter\"")); // AMF has no cm

        CHECK(exportPrint(d, dir.filePath("p.stl"), PrintFormat::StlBinary, LengthUnit::Centimeters));
        QFile st(dir.filePath("p.stl"));
        CHECK(st.open(QIODevice::ReadOnly));
        const QByteArray stl = st.readAll();
        CHECK(stl.size() == 84 + 50 * 12);
        CHECK(stl.left(80).contains("units=cm"));
        float far = 0;
        for (int i = 0; i < 12; ++i)
            for (int k = 0; k < 3; ++k) {
                float x;
                std::memcpy(&x, stl.constData() + 84 + i * 50 + 12 + k * 12, 4);
                far = std::max(far, x);
            }
        CHECK(std::fabs(far - 2.0f) < 1e-5); // 20 mm = 2 cm
        CHECK(exportPrint(d, dir.filePath("a.stl"), PrintFormat::StlAscii, LengthUnit::Millimeters));
        CHECK(exportPrint(d, dir.filePath("p.ply"), PrintFormat::Ply, LengthUnit::Millimeters));
        CHECK(exportPrint(d, dir.filePath("p.off"), PrintFormat::Off, LengthUnit::Millimeters));
        QFile off(dir.filePath("p.off"));
        CHECK(off.open(QIODevice::ReadOnly) && off.readAll().contains("\n8 12 0\n"));
        Document empty;
        QString err;
        CHECK(!exportPrint(empty, dir.filePath("e.3mf"), PrintFormat::ThreeMF, LengthUnit::Millimeters, &err) && !err.isEmpty());
        std::printf("[ ok ] 3D printing exports keep units\n");
    }

    {
        // 3D printing imports: what was exported comes back the same size.
        Document d;
        d.mesh().drawPolyline({{0, 0, 0}, {0.02, 0, 0}, {0.02, 0.01, 0}, {0, 0.01, 0}}, true);
        Id f = kNone;
        for (Id g = 0; g < (Id)d.mesh().faces.size(); ++g)
            if (d.mesh().faces[g].alive) f = g;
        d.mesh().pushPull(f, d.mesh().faces[f].normal.z < 0 ? -0.005 : 0.005);
        Material red;
        red.name = "Red";
        red.color = Color(1, 0, 0);
        d.materials().push_back(red);
        for (Face& F : d.mesh().faces) F.front.material = 0;
        struct Case { PrintFormat fmt; LengthUnit unit; const char* file; bool colours; };
        const Case cases[] = {{PrintFormat::ThreeMF, LengthUnit::Inches, "r.3mf", true}, {PrintFormat::Amf, LengthUnit::Millimeters, "r.amf", true},
                              {PrintFormat::StlBinary, LengthUnit::Centimeters, "r.stl", false}, {PrintFormat::StlAscii, LengthUnit::Millimeters, "ra.stl", false},
                              {PrintFormat::Ply, LengthUnit::Millimeters, "r.ply", true}, {PrintFormat::Off, LengthUnit::Meters, "r.off", false}};
        bool allOk = true;
        for (const Case& c : cases) {
            const QString path = dir.filePath(QString::fromLatin1(c.file));
            CHECK(exportPrint(d, path, c.fmt, c.unit));
            double unit = 0;
            CHECK(printFileUnit(path, unit)); // they all say their unit (ours carry it)
            PrintModel pm;
            QString err;
            const bool read = readPrintFile(path, 1.0, pm, &err);
            if (!read) std::printf("  %s: %s\n", c.file, qPrintable(err));
            CHECK(read && pm.tris.size() == 12);
            Vec3 mn(1e9, 1e9, 1e9), mx(-1e9, -1e9, -1e9);
            for (const Vec3& v : pm.verts)
                for (int k = 0; k < 3; ++k) mn[k] = std::min(mn[k], v[k]), mx[k] = std::max(mx[k], v[k]);
            const bool sized = std::fabs(mx.x - mn.x - 0.02) < 1e-6 && std::fabs(mx.y - mn.y - 0.01) < 1e-6 && std::fabs(mx.z - mn.z - 0.005) < 1e-6;
            if (!sized) std::printf("  %s: size %g x %g x %g\n", c.file, mx.x - mn.x, mx.y - mn.y, mx.z - mn.z);
            CHECK(sized);
            if (c.colours) CHECK(pm.colors.size() == 1 && std::fabs(pm.colors[0].r - 1) < 1e-3 && pm.colors[0].g < 1e-3);
            Document e;
            e.beginOp("Import");
            const Id inst = importPrintModel(e, pm, "Box");
            e.commitOp();
            CHECK(inst != kNone);
            if (inst == kNone) { allOk = false; continue; }
            const Mesh& m = e.state.defs[e.state.instances[inst].def].mesh;
            // Welded and joined again: a box of six faces, closed.
            if (m.aliveFaceCount() != 6) std::printf("  %s: %d faces\n", c.file, m.aliveFaceCount());
            CHECK(m.aliveFaceCount() == 6);
            CHECK(solidVolume(m) > 0 && std::fabs(solidVolume(m) - 0.02 * 0.01 * 0.005) < 1e-12);
            if (c.colours) CHECK(e.state.materials.size() == 1 && m.faces[0].front.material == 0);
            allOk = allOk && m.aliveFaceCount() == 6;
        }
        // Triangles without a width, as cutting solids leaves them: the corner on the long side stays, and the solid closed.
        {
            PrintModel pm;
            pm.verts = {{0, 0, 0}, {0.02, 0, 0}, {0.003, 0.02, 0}, {0.004, 0.006, 0.02}, {0.007, 0, 0}};
            pm.tris = {{0, 2, 4}, {4, 2, 1}, {0, 4, 1}, {0, 1, 3}, {1, 2, 3}, {0, 3, 2}};
            Document e;
            e.beginOp("Import");
            const Id inst = importPrintModel(e, pm, "Needle");
            e.commitOp();
            CHECK(inst != kNone);
            std::string why;
            const bool solid = inst != kNone && isSolid(e.state.defs[e.state.instances[inst].def].mesh, &why);
            if (!solid) std::printf("  needle: %s\n", why.c_str());
            CHECK(solid);
        }
        // A file without a unit is read in the unit given.
        {
            QFile off(dir.filePath("plain.off"));
            CHECK(off.open(QIODevice::WriteOnly));
            off.write("OFF 4 2 0\n0 0 0\n10 0 0\n10 10 0\n0 10 0\n4 0 1 2 3\n3 0 2 1\n");
            off.close();
            double u;
            CHECK(!printFileUnit(dir.filePath("plain.off"), u));
            PrintModel pm;
            CHECK(readPrintFile(dir.filePath("plain.off"), 0.0254, pm) && pm.tris.size() == 3);
            double maxX = 0;
            for (const Vec3& v : pm.verts) maxX = std::max(maxX, v.x);
            CHECK(std::fabs(maxX - 0.254) < 1e-9);
        }
        // A 3MF as other programs write it: an object made of components with
        // transforms, a colour group, centimeters.
        {
            const QByteArray model =
                "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                "<model unit=\"centimeter\" xmlns=\"http://schemas.microsoft.com/3dmanufacturing/core/2015/02\" "
                "xmlns:m=\"http://schemas.microsoft.com/3dmanufacturing/material/2015/02\"><resources>"
                "<m:colorgroup id=\"5\"><m:color color=\"#00FF00\"/><m:color color=\"#0000FFFF\"/></m:colorgroup>"
                "<object id=\"1\" type=\"model\" pid=\"5\" pindex=\"1\"><mesh><vertices>"
                "<vertex x=\"0\" y=\"0\" z=\"0\"/><vertex x=\"1\" y=\"0\" z=\"0\"/><vertex x=\"0\" y=\"1\" z=\"0\"/><vertex x=\"0\" y=\"0\" z=\"1\"/>"
                "</vertices><triangles><triangle v1=\"0\" v2=\"2\" v3=\"1\" pid=\"5\" p1=\"0\"/><triangle v1=\"0\" v2=\"1\" v3=\"3\"/>"
                "<triangle v1=\"0\" v2=\"3\" v3=\"2\"/><triangle v1=\"1\" v2=\"2\" v3=\"3\"/></triangles></mesh></object>"
                "<object id=\"2\" type=\"model\"><components><component objectid=\"1\"/>"
                "<component objectid=\"1\" transform=\"1 0 0 0 1 0 0 0 1 5 0 0\"/></components></object>"
                "</resources><build><item objectid=\"2\" transform=\"1 0 0 0 1 0 0 0 1 0 0 2\"/></build></model>";
            const QByteArray zip = makeZip({{QStringLiteral("3D/3dmodel.model"), model}});
            QFile z(dir.filePath("other.3mf"));
            CHECK(z.open(QIODevice::WriteOnly));
            z.write(zip);
            z.close();
            PrintModel pm;
            QString err;
            CHECK(readPrintFile(dir.filePath("other.3mf"), 1.0, pm, &err));
            CHECK(pm.tris.size() == 8 && pm.verts.size() == 8);
            double maxX = 0, minZ = 1e9;
            for (const Vec3& v : pm.verts) maxX = std::max(maxX, v.x), minZ = std::min(minZ, v.z);
            CHECK(std::fabs(maxX - 0.06) < 1e-9 && std::fabs(minZ - 0.02) < 1e-9); // 6 cm along, lifted 2 cm
            CHECK(pm.colors.size() == 2); // the one green triangle and the blue default
        }
        std::printf("%s 3D printing imports read back what was exported\n", allOk ? "[ ok ]" : "[FAIL]");
    }

    {
        // Bones: saved and read back (names, parents, bindings to parts, weights); posing turns what is bound.
        bool allOk = true;
        auto check = [&](bool c, const char* what) {
            if (!c) allOk = false, std::printf("  FAIL bones: %s\n", what);
            CHECK(c);
        };
        ModelState st;
        st.mesh.addVertexRaw(Vec3(0, 0, 0));      // a dead vertex first: the file numbers the living
        st.mesh.vertices[0].alive = false;
        const Id va = st.mesh.addVertexRaw(Vec3(0, 0, 1));
        const Id vb = st.mesh.addVertexRaw(Vec3(1, 0, 1));
        const Id vc = st.mesh.addVertexRaw(Vec3(0, 1, 1));
        st.mesh.addFaceRaw({va, vb, vc}, {});
        ComponentDef hand;
        hand.name = "hand.R";
        hand.mesh.addFaceRaw({hand.mesh.addVertexRaw(Vec3(0, 0, 0)), hand.mesh.addVertexRaw(Vec3(0.1, 0, 0)),
                              hand.mesh.addVertexRaw(Vec3(0, 0.1, 0))}, {});
        st.defs.push_back(hand);
        Instance in;
        in.def = 0;
        in.xf = Mat4::translation(Vec3(0.3, 0, 1.2));
        st.instances.push_back(in);
        Bone root;
        root.name = "chest";
        root.head = Vec3(0, 0, 1.0);
        root.tail = Vec3(0, 0, 1.4);
        const Id chest = st.skeleton.add(root);
        Bone h;
        h.name = "hand.R";
        h.parent = chest;
        h.head = Vec3(0.3, 0, 1.2);
        h.tail = Vec3(0.3, 0.1, 1.2);
        h.roll = 0.25;
        h.physics = true, h.stiffness = 0.6, h.gravity = -0.2;
        const Id hb = st.skeleton.add(h);
        check(st.skeleton.add(h) != hb && st.skeleton.find("hand.R.2") != kNone, "a second bone of the same name renamed");
        st.skeleton.remove(st.skeleton.find("hand.R.2"));
        st.skeleton.bind(0, hb);
        st.skeleton.setWeight(vb, chest, 0.5f);
        st.skeleton.setWeight(vb, hb, 0.5f);
        ModelState back;
        check(modelFromJson(modelToJson(st), back), "reads back");
        {   // a component's own rig: saved with it, its weights by its vertices, its parts' bindings by the file's numbers
            ModelState rig;
            ComponentDef cd;
            cd.name = "Rigged";
            cd.mesh.drawLine(Vec3(0, 0, 0), Vec3(0, 0, 1));
            Bone rb;
            rb.name = "spine", rb.head = Vec3(0, 0, 0), rb.tail = Vec3(0, 0, 1);
            const Id sb = cd.skeleton.add(rb);
            cd.skeleton.setWeight(cd.mesh.findVertex(Vec3(0, 0, 1)), sb, 1);
            rig.defs.push_back(cd);
            ComponentDef part;
            part.name = "Hat";
            part.mesh.drawLine(Vec3(0, 0, 0), Vec3(0, 0.1, 0));
            rig.defs.push_back(part);
            Instance body, hat;
            body.def = 0;
            hat.def = 1, hat.parent = 0;
            rig.instances.push_back(body);
            rig.instances.push_back(hat);
            rig.defs[0].skeleton.bind(1, sb);
            ModelState rb2;
            check(modelFromJson(modelToJson(rig), rb2), "a rigged component reads back");
            const Skeleton& cs = rb2.defs.empty() ? Skeleton() : rb2.defs[0].skeleton;
            check(rb2.skeleton.empty() && cs.bones.size() == 1 && cs.find("spine") == 0, "its bones are its own, not the model's");
            const VertexWeights* cw = rb2.defs.empty() ? nullptr : cs.weightsOf(rb2.defs[0].mesh.findVertex(Vec3(0, 0, 1)));
            check(cw && cw->weight[0] == 1.0f, "its weights by its own vertices");
            check(cs.bindings.size() == 1 && rb2.instances[cs.bindings[0].instance].def == 1, "the part inside it bound to its bone");
        }
        const Skeleton& sk = back.skeleton;
        check(sk.bones.size() == 2 && sk.find("chest") == 0 && sk.find("hand.R") == 1, "the living bones, in order");
        check(sk.bones.size() == 2 && sk.bones[1].parent == 0 && std::fabs(sk.bones[1].roll - 0.25) < 1e-9, "parent and roll");
        check(sk.boneOf(0) == 1, "the part bound to its bone");
        check(sk.bones.size() == 2 && sk.bones[1].physics && std::fabs(sk.bones[1].stiffness - 0.6) < 1e-9 &&
                  std::fabs(sk.bones[1].gravity + 0.2) < 1e-9 && !sk.bones[0].physics,
              "how a bone swings");
        const VertexWeights* w = sk.weightsOf(1); // (vb is the file's second vertex: the dead one is left out)
        check(w && std::fabs(w->weight[0] - 0.5f) < 1e-6 && std::fabs(w->weight[1] - 0.5f) < 1e-6, "weights, still halves");
        // posing: the hand bone turned a quarter about its own X moves its tail but not its head
        std::vector<BonePose> pose(2);
        pose[1].axis = Vec3(1, 0, 0);
        pose[1].angle = M_PI / 2;
        const std::vector<Mat4> m = sk.posed(pose);
        check(m[0].transformPoint(Vec3(0.5, 0.5, 0.5)).nearlyEquals(Vec3(0.5, 0.5, 0.5), 1e-9), "a bone left at rest moves nothing");
        check(m[1].transformPoint(sk.bones[1].head).nearlyEquals(sk.bones[1].head, 1e-9), "a bone turns about its head");
        check(!m[1].transformPoint(sk.bones[1].tail).nearlyEquals(sk.bones[1].tail, 1e-3), "and its tail goes round");
        // the parent turned: the child follows
        std::vector<BonePose> pose2(2);
        pose2[0].axis = Vec3(0, 1, 0); // (the bone's own Y: along it, here the model's Z)
        pose2[0].angle = M_PI;
        const std::vector<Mat4> m2 = sk.posed(pose2);
        check(m2[1].transformPoint(sk.bones[1].head).nearlyEquals(Vec3(-0.3, 0, 1.2), 1e-9), "a child follows its parent's turn");
        // Spatia's default avatar (samples/avatar_default.forma, written by Spatia): its head and hands on their bones
        QFile f(QStringLiteral(FORMA_SOURCE_DIR "/samples/avatar_default.forma"));
        ModelState av;
        check(f.open(QIODevice::ReadOnly) && modelFromJson(f.readAll(), av), "Spatia's default avatar opens");
        check(av.skeleton.find(humanoid::kHead) != kNone && av.skeleton.find(humanoid::kHandL) != kNone &&
                  av.skeleton.find(humanoid::kHandR) != kNone && av.skeleton.bindings.size() == 3,
              "its head and hands bound to their bones");
        std::printf("%s bones\n", allOk ? "[ ok ]" : "[FAIL]");
    }

    {   // a material made in Materia: its graph goes through a .materia and through a .scena
        Material m;
        m.name = "Graph";
        m.graph = graphTemplate("Bricks");
        std::string glsl;
        compileGraph(m.graph, glsl);
        m.shader = glsl, m.shaderOn = true;
        Material back;
        CHECK(materialFromMateria(materialToMateria(m), back));
        CHECK(back.graph == m.graph && back.shader == m.shader && sameMaterial(back, m));
        {   // its picture (the system's previews) kept in the zip as it is: read without unpacking, the rest packed
            const QByteArray pic(5000, 'p');
            setThumbnailMakers([&](const ModelState&) { return pic; }, [&](const Material&) { return pic; });
            for (const QByteArray& zip : {materialToMateria(m), modelToScena(ModelState(), {}, true)}) {
                QByteArray kept;
                CHECK(embeddedThumbnail(zip, kept) && kept == pic);
                const qsizetype at = zip.indexOf("thumbnail.png");   // (its local header's name: the first)
                CHECK(at >= 30 && zip.mid(at - 30, 4) == QByteArray("PK\x03\x04", 4) && zip[at - 30 + 8] == 0 && zip[at - 30 + 9] == 0);
                CHECK(zip.indexOf(pic) > at);
            }
            setThumbnailMakers({}, {});
        }
        const QJsonObject j = graphToJson(m.graph);
        QJsonObject broken = j;
        QJsonArray links = broken["links"].toArray();
        links.append(QJsonArray{999, 0, 1, 0});   // (names no node: dropped)
        broken["links"] = links;
        CHECK(graphFromJson(broken) == m.graph);
        Document d;
        d.addMaterial(m);
        ModelState st;
        CHECK(modelFromBytes(modelToScena(d.state), st) && st.materials.size() == 1 && st.materials[0].graph == m.graph);
        std::printf("[ ok ] material graph in .materia and .scena\n");
    }

    {
        // examples/: every model opens; the animations move as their READMEs say; the scripted entities do what
        // their scripts say; every script compiles; the Spatia packages name files that are there.
        const QString ex = QStringLiteral(FORMA_SOURCE_DIR "/examples");
        auto open = [&](const char* rel, Document& d) {
            const bool ok = loadNative(d, ex + "/" + rel, nullptr);
            if (!ok) std::printf("  (cannot open examples/%s)\n", rel);
            return ok;
        };
        auto layerXf = [](ModelState& st, int layer, double frame) {
            applyTimeline(st, frame);
            return st.instances[st.timeline.layers[size_t(layer)].target].xf;
        };
        auto heading = [](const Mat4& m) { return std::atan2(m.at(1, 0), m.at(0, 0)) * 180 / kPi; };
        {
            Document d;
            CHECK(open("animation/turntable.scena", d) && d.state.timeline.layers.size() == 2);
            if (d.state.timeline.layers.size() == 2) {
                CHECK(near(heading(layerXf(d.state, 0, 25)), 180, 1e-6) || near(heading(layerXf(d.state, 0, 25)), -180, 1e-6));
                CHECK(near(heading(layerXf(d.state, 0, 13)), 90, 1e-6));       // two whole turns, at the same speed
                CHECK(near(heading(layerXf(d.state, 0, 61)), 90, 1e-6)); // 450 degrees: once round and a quarter
            }
        }
        {
            Document d;
            CHECK(open("animation/door-swing.scena", d) && d.state.timeline.layers.size() == 2);
            if (d.state.timeline.layers.size() == 2) {
                // The hinge stays put all the way; open at 25, held, shut at 73.
                for (double f = 1; f <= 73; f += 3)
                    CHECK(layerXf(d.state, 0, f).transformPoint(Vec3(-0.5, 0, 0)).nearlyEquals(Vec3(-0.5, 0, 0.02), 1e-9));
                CHECK(near(heading(layerXf(d.state, 0, 25)), -110, 1e-6) && near(heading(layerXf(d.state, 0, 40)), -110, 1e-6));
                CHECK(near(heading(layerXf(d.state, 0, 73)), 0, 1e-6));
                applyTimeline(d.state, 10);
                const SceneObject& lamp = d.state.objects[d.state.timeline.layers[1].target];
                CHECK(near(lamp.intensity, 0));
                applyTimeline(d.state, 37);
                CHECK(near(lamp.intensity, 4));
            }
        }
        {
            Document d;
            CHECK(open("animation/precise-vs-smooth.scena", d) && d.state.timeline.layers.size() == 2);
            if (d.state.timeline.layers.size() == 2) {
                CHECK(near(heading(layerXf(d.state, 0, 25)), 135, 1e-6)); // precise: the way it was turned
                CHECK(near(heading(layerXf(d.state, 1, 25)), -45, 1e-6)); // smooth: the short way
            }
        }
        {
            Document d;
            CHECK(open("animation/easing.scena", d) && d.state.timeline.layers.size() == 4);
            if (d.state.timeline.layers.size() == 4) {
                const double lin = layerXf(d.state, 0, 19).at(0, 3), in = layerXf(d.state, 1, 19).at(0, 3), out = layerXf(d.state, 2, 19).at(0, 3),
                             both = layerXf(d.state, 3, 19).at(0, 3);
                CHECK(near(lin, 0, 1e-9) && in < -1 && out > 1 && near(both, 0, 1e-9));
            }
        }
        // The scripted ones, run.
        auto entityNamed = [](EntityWorld& w, const char* name) {
            for (int i = 0; i < w.count(); ++i)
                if (w.entity(i).props.targetname == name) return i;
            return -1;
        };
        struct Run {
            Document d;
            std::unique_ptr<EntityWorld> world;
            CollisionWorld col;
            bool start(const QString& path) {
                if (!loadNative(d, path, nullptr)) return false;
                world = std::make_unique<EntityWorld>(d.state);
                col.buildFromModel(d.state);
                world->start(col);
                if (!world->errors().isEmpty()) std::printf("%s\n", qPrintable(world->errors().join('\n')));
                return world->errors().isEmpty();
            }
            void run(double seconds) {
                for (double t = 0; t < seconds; t += 0.02) world->update(0.02);
            }
            const Mat4& xf(int e) { return d.state.instances[world->entity(e).parts[0].instance].xf; }
        };
        {
            Run r;
            CHECK(r.start(ex + "/scripting/door-and-button.scena"));
            const int door = entityNamed(*r.world, "door"), button = entityNamed(*r.world, "button");
            CHECK(door >= 0 && button >= 0 && r.world->linked(door) && r.world->usable(button));
            if (door >= 0 && button >= 0) {
                r.world->use(button);
                r.run(1.6);
                CHECK(near(heading(r.xf(door)), 100, 1e-6)); // open
                r.run(4.5);
                CHECK(near(heading(r.xf(door)), 0, 1e-6)); // and shut by itself
            }
        }
        {
            Run r;
            CHECK(r.start(ex + "/scripting/lift.scena"));
            const int lift = entityNamed(*r.world, "lift"), high = entityNamed(*r.world, "call_high");
            CHECK(lift >= 0 && high >= 0);
            if (lift >= 0 && high >= 0) {
                const double z0 = r.xf(lift).at(2, 3);
                r.world->use(high);
                r.run(4);
                CHECK(near(r.xf(lift).at(2, 3) - z0, 3, 1e-6)); // called up
                r.run(10);
                CHECK(near(r.xf(lift).at(2, 3) - z0, 0, 1e-6)); // and back down by itself
            }
        }
        {
            Run r;
            CHECK(r.start(ex + "/scripting/combination-lock.scena"));
            const int gate = entityNamed(*r.world, "gate");
            const int red = entityNamed(*r.world, "red"), green = entityNamed(*r.world, "green"), blue = entityNamed(*r.world, "blue");
            CHECK(gate >= 0 && red >= 0 && green >= 0 && blue >= 0);
            if (gate >= 0 && red >= 0 && green >= 0 && blue >= 0) {
                const double z0 = r.xf(gate).at(2, 3);
                for (int b : {red, green, blue}) r.world->use(b), r.run(0.7);
                r.run(2.5);
                CHECK(near(r.xf(gate).at(2, 3), z0, 1e-9)); // the wrong code
                for (int b : {blue, red, green}) r.world->use(b), r.run(0.7);
                r.run(2.5);
                CHECK(near(r.xf(gate).at(2, 3) - z0, -2.85, 1e-6)); // the right one
            }
        }
        {
            Run r;
            CHECK(r.start(ex + "/scripting/windmill.scena"));
            const int mill = entityNamed(*r.world, "windmill");
            CHECK(mill >= 0);
            if (mill >= 0) {
                // A quarter turn about the hub (along Y) each 1.2 s: half way through the second, 135 degrees.
                r.run(1.2 * 1.5);
                const Mat4& m = r.xf(mill);
                const double about = std::atan2(m.at(0, 2), m.at(0, 0)) * 180 / kPi;
                CHECK(std::fabs(std::fabs(about) - 135) < 3);
            }
        }
        {
            Run r;
            CHECK(r.start(ex + "/spatia/world/level.scena"));
            CHECK(r.world->count() == 7); // door, button, secret, lift, two call buttons, windmill
        }
        {
            Run r;
            CHECK(r.start(ex + "/spatia/prop/musicbox.scena"));
            const int lid = entityNamed(*r.world, "lid"), button = entityNamed(*r.world, "button");
            if (lid >= 0 && button >= 0) {
                r.world->use(button);
                r.run(1.5);
                const Mat4& m = r.xf(lid);
                CHECK(near(std::atan2(m.at(2, 1), m.at(1, 1)) * 180 / kPi, 105, 1e-6)); // open on its hinge
            } else {
                CHECK(false);
            }
        }
        // Every script compiles; the packages' manifests parse and name files that are there.
        for (const QString& dir : {QStringLiteral("/scripting/scripts"), QStringLiteral("/spatia/world/scripts"), QStringLiteral("/spatia/avatar"),
                                   QStringLiteral("/spatia/prop")})
            for (const QFileInfo& f : QDir(ex + dir).entryInfoList({QStringLiteral("*.js")}, QDir::Files)) {
                QFile file(f.filePath());
                QString err;
                const bool ok = file.open(QIODevice::ReadOnly) && checkEntityScript(QString::fromUtf8(file.readAll()), &err);
                if (!ok) std::printf("  (%s: %s)\n", qPrintable(f.fileName()), qPrintable(err));
                CHECK(ok);
            }
        for (const char* manifest : {"spatia/world/world.json", "spatia/avatar/avatar.json", "spatia/prop/prop.json"}) {
            QFile f(ex + "/" + manifest);
            QJsonParseError pe;
            const QJsonObject o = f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll(), &pe).object() : QJsonObject();
            CHECK(!o.isEmpty());
            const QString base = QFileInfo(f.fileName()).path() + "/";
            const QString model = o.contains("level") ? o["level"].toString() : o["model"].toString();
            CHECK(!model.isEmpty() && QFileInfo::exists(base + model));
            for (const auto& sv : o["scripts"].toArray()) CHECK(QFileInfo::exists(base + sv.toString()));
        }
        std::printf("[ ok ] the examples open, play and run their scripts\n");
    }

    {   // protected scenes (io/SceneCrypt.h)
        Document d;
        makeModel(d);
        d.state.materials[0].name = "Unmistakable";
        QString err;
        const QString path = dir.filePath("secret.scena");
        d.seal = makeSceneKey(QString::fromUtf8("correct horse \u00e9"), &err);
        CHECK(d.seal && saveNative(d, path, {}, &err));
        QFile f(path);
        CHECK(f.open(QIODevice::ReadOnly));
        const QByteArray bytes = f.readAll();
        f.close();
        CHECK(isSealedScene(bytes) && isSealedFile(path) && !isPackage(bytes) && fileThumbnailState(path) == -1);
        CHECK(!bytes.contains("Unmistakable") && !bytes.contains("scene.json"));
        Document r;
        CHECK(!loadNative(r, path, nullptr, &err) && r.state.mesh.faces.empty());       // no password
        SceneAccess wrong;
        wrong.password = "correct horse e";
        CHECK(!loadNative(r, path, nullptr, &err, &wrong) && wrong.needsPassword && !wrong.key);
        SceneAccess right;
        right.password = QString::fromUtf8("correct horse e\u0301");                     // (the same letter, spelt in two)
        CHECK(loadNative(r, path, nullptr, &err, &right) && r.seal && r.state.materials.size() == 1 && r.state.materials[0].name == "Unmistakable");
        CHECK(saveNative(r, path, {}, &err));                                           // saved again: still protected, another nonce
        CHECK(f.open(QIODevice::ReadOnly));
        const QByteArray again = f.readAll();
        f.close();
        CHECK(isSealedScene(again) && again.mid(20, 16) == bytes.mid(20, 16) && again.mid(36, 12) != bytes.mid(36, 12));
        SceneAccess a;
        QByteArray plain;
        for (qsizetype at : {qsizetype(21), qsizetype(40), qsizetype(60), bytes.size() - 1}) {   // a changed byte anywhere
            QByteArray bad = bytes;
            bad[at] = char(bad[at] ^ 1);
            a.password = right.password;
            CHECK(!openSealedScene(bad, a, plain, &err) && plain.isEmpty() && !a.key);
        }
        a.password = right.password;
        CHECK(!openSealedScene(bytes.left(50), a, plain, &err) && !openSealedScene(bytes.chopped(3), a, plain, &err));
        QByteArray greedy = bytes;
        greedy[13] = 40;                                                                // (2^40 blocks of memory: refused)
        CHECK(!openSealedScene(greedy, a, plain, &err) && !a.needsPassword);
        r.seal.reset();
        CHECK(saveNative(r, path, {}, &err) && !isSealedFile(path) && loadNative(d, path, nullptr, &err) && !d.seal);
        std::printf("[ ok ] scenes protected by a password\n");
    }

    {
        // What a script can do besides posing: make a sound, turn a hinge, notice what comes into a trigger,
        // and remember something. Nothing here needs a window.
        auto box = [](ModelState& st, const Vec3& at, const Vec3& size, const char* cls, const std::string& name,
                      const std::string& target, const QString& script) {
            ComponentDef def;
            def.name = cls;
            def.uid = name + "uid";
            // a closed box: one solid, so it is one part with a volume to be inside
            const Vec3& z = size;
            def.mesh.drawPolyline({{0, 0, 0}, {z.x, 0, 0}, {z.x, z.y, 0}, {0, z.y, 0}}, true);
            def.mesh.drawPolyline({{0, 0, z.z}, {z.x, 0, z.z}, {z.x, z.y, z.z}, {0, z.y, z.z}}, true);
            def.mesh.drawPolyline({{0, 0, 0}, {z.x, 0, 0}, {z.x, 0, z.z}, {0, 0, z.z}}, true);
            def.mesh.drawPolyline({{0, z.y, 0}, {z.x, z.y, 0}, {z.x, z.y, z.z}, {0, z.y, z.z}}, true);
            def.mesh.drawPolyline({{0, 0, 0}, {0, z.y, 0}, {0, z.y, z.z}, {0, 0, z.z}}, true);
            def.mesh.drawPolyline({{z.x, 0, 0}, {z.x, z.y, 0}, {z.x, z.y, z.z}, {z.x, 0, z.z}}, true);
            st.defs.push_back(def);
            Instance in;
            in.def = (Id)st.defs.size() - 1;
            in.xf = Mat4::translation(at);
            in.entity.classname = cls;
            in.entity.targetname = name;
            if (!target.empty()) in.entity.targets.push_back({target, 0});
            in.entity.script = script.toStdString();
            st.instances.push_back(in);
            return (int)st.instances.size() - 1;
        };

        ModelState st;
        // A trigger around the origin that fires the hinge next to it.
        const int trig = box(st, Vec3(-1, -1, 0), Vec3(2, 2, 2), "func_trigger", "gate/sensor", "arm",
                             QStringLiteral("on(\"enter\", function () { self.save(\"seen\", (self.load(\"seen\") || 0) + 1); self.fire(); });\n"
                                            "on(\"leave\", function () { self.sound(\"chime\", { gain: 0.5 }); });\n"));
        st.instances[trig].entity.setFlag("enabled", true);
        // A hinge that turns a quarter when triggered, and says so.
        const int arm = box(st, Vec3(5, 0, 0), Vec3(1, 1, 1), "func_hinge", "arm", "",
                            QStringLiteral("var turns = 0, ends = 0;\n"
                                           "on(\"trigger\", function () { self.setAngle(self.angle + 30); });\n"
                                           "on(\"turn\", function () { turns = turns + 1; self.save(\"turns\", turns); });\n"
                                           "on(\"endstop\", function () { ends = ends + 1; self.save(\"ends\", ends); });\n"
                                           "on(\"far\", function () { self.setAngle(1000); });\n"));
        st.instances[arm].entity.setText("axis", "z");
        st.instances[arm].entity.setNumber("min", 0);
        st.instances[arm].entity.setNumber("max", 90);
        st.instances[arm].entity.setText("driven", "script");
        // A sound source that starts itself, placed as a point entity: no geometry at all.
        Instance speaker;
        speaker.def = kNone;
        speaker.xf = Mat4::translation(Vec3(0, 0, 4));
        speaker.entity.classname = "func_audio";
        speaker.entity.targetname = "tannoy";
        speaker.entity.setText("sound", "hum");
        speaker.entity.setFlag("autoplay", true);
        speaker.entity.setFlag("loop", true);
        speaker.entity.setNumber("gain", 0.4);
        st.instances.push_back(speaker);

        EntityWorld world(st);
        CHECK(world.count() == 3);     // the trigger, the hinge and the point entity all became entities
        CollisionWorld col;
        col.buildFromModel(st);
        world.start(col);
        CHECK(world.errors().isEmpty());
        if (!world.errors().isEmpty()) std::printf("%s\n", qPrintable(world.errors().join('\n')));
        auto find = [&](const char* name) {
            for (int i = 0; i < world.count(); ++i)
                if (world.entity(i).props.targetname == name) return i;
            return -1;
        };
        const int t = find("gate/sensor"), h = find("arm"), a = find("tannoy");
        CHECK(t >= 0 && h >= 0 && a >= 0);

        // The sound source started itself, where it stands, looping and at its own gain.
        std::vector<SoundRequest> heard = world.takeSounds();
        CHECK(heard.size() == 1 && heard[0].name == "hum" && heard[0].loop && heard[0].entity == a);
        CHECK(std::fabs(heard[0].gain - 0.4) < 1e-9 && std::fabs(heard[0].pos.z - 4) < 1e-9 && heard[0].handle != 0);
        CHECK(world.takeSounds().empty());   // taken once

        // A trigger is not in the collision world: only the hinge's box is.
        // A trigger is in no collision world at all; the hinge's geometry is.
        CHECK(!world.entity(t).parts.empty() && !world.entity(h).parts.empty() && world.entity(a).parts.empty());
        for (const AnimPart& p : world.entity(t).parts) CHECK(p.body < 0);
        for (const AnimPart& p : world.entity(h).parts) CHECK(p.body >= 0);
        CHECK(world.contains(t, Vec3(0, 0, 1)) && !world.contains(t, Vec3(4, 0, 1)));

        // Walking in fires the hinge; walking out makes a sound; going in again counts again.
        world.setInside(t, true);
        world.update(0.02);
        CHECK(std::fabs(world.hingeAngle(h) - 30) < 1e-9);
        world.setInside(t, true);                       // still inside: nothing new
        CHECK(std::fabs(world.hingeAngle(h) - 30) < 1e-9);
        world.setInside(t, false);
        heard = world.takeSounds();
        CHECK(heard.size() == 1 && heard[0].name == "chime" && !heard[0].loop && std::fabs(heard[0].gain - 0.5) < 1e-9);
        world.setInside(t, true);
        CHECK(std::fabs(world.hingeAngle(h) - 60) < 1e-9);

        // Its travel is kept: it stops at 90 and says it ran into the end.
        world.entity(h);
        CHECK(std::fabs(world.setHingeAngle(h, 400) - 90) < 1e-9);
        CHECK(std::fabs(world.hingeAngle(h) - 90) < 1e-9);
        CHECK(std::fabs(world.setHingeAngle(h, -50) - 0) < 1e-9);

        // What each script remembered.
        CHECK(world.recall(t, "seen") == "2");
        CHECK(std::atoi(world.recall(h, "turns").c_str()) >= 3 && std::atoi(world.recall(h, "ends").c_str()) >= 1);
        CHECK(world.recall(h, "nothing").empty());

        // A setting read and changed while it runs.
        CHECK(world.setting(a, "sound") == "hum");
        world.setSetting(a, "sound", "alarm");
        CHECK(world.setting(a, "sound") == "alarm");

        // A disabled trigger says nothing at all.
        ModelState off;
        const int quiet = box(off, Vec3(-1, -1, 0), Vec3(2, 2, 2), "func_trigger", "quiet", "",
                              QStringLiteral("on(\"enter\", function () { self.sound(\"never\", {}); });\n"));
        off.instances[quiet].entity.setFlag("enabled", false);
        EntityWorld w2(off);
        CollisionWorld c2;
        c2.buildFromModel(off);
        w2.start(c2);
        w2.setInside(0, true);
        CHECK(w2.takeSounds().empty());
        std::printf("[ ok ] scripts: sounds, hinges, triggers and a store of their own\n");
    }

    {
        // A point entity has no component at all: it survives saving by its class and its place.
        QTemporaryDir data;
        Document d;
        d.beginOp("make");
        ComponentDef floor;
        floor.name = "Floor";
        floor.mesh.drawPolyline({{0, 0, 0}, {4, 0, 0}, {4, 4, 0}, {0, 4, 0}}, true);
        d.state.defs.push_back(floor);
        Instance geom;
        geom.def = 0;
        d.state.instances.push_back(geom);
        Instance speaker;
        speaker.def = kNone;
        speaker.xf = Mat4::translation(Vec3(1.5, 2.5, 1.25));
        speaker.entity.classname = "func_audio";
        speaker.entity.targetname = "tannoy";
        speaker.entity.setText("sound", "alarm");
        speaker.entity.setNumber("range", 35);
        speaker.entity.setFlag("loop", true);
        d.state.instances.push_back(speaker);
        Instance here;
        here.def = kNone;
        here.xf = Mat4::translation(Vec3(3, 1, 0));
        here.entity.classname = "func_origin";
        here.entity.targetname = "bench";
        d.state.instances.push_back(here);
        d.commitOp();

        const QString path = QDir(data.path()).filePath(QStringLiteral("points.scena"));
        QString err;
        CHECK(saveNative(d, path, {}, &err));
        Document e;
        CHECK(loadNative(e, path, nullptr, &err));
        CHECK(e.state.instances.size() == 3);
        int points = 0, geometry = 0;
        for (const Instance& in : e.state.instances) {
            if (in.def == kNone) ++points;
            else ++geometry;
        }
        CHECK(points == 2 && geometry == 1);
        auto named = [&](const char* name) -> const Instance* {
            for (const Instance& in : e.state.instances)
                if (in.entity.targetname == name) return &in;
            return nullptr;
        };
        const Instance* sp = named("tannoy");
        CHECK(sp && sp->def == kNone && sp->entity.classname == "func_audio" && sp->entity.pointEntity());
        CHECK(sp && sp->entity.text("sound") == "alarm" && std::fabs(sp->entity.number("range") - 35) < 1e-9 && sp->entity.flag("loop"));
        CHECK(sp && std::fabs(sp->xf.transformPoint(Vec3()).z - 1.25) < 1e-9);
        const Instance* og = named("bench");
        CHECK(og && og->def == kNone && og->entity.classname == "func_origin");
        // It becomes an entity in a world being played, with no parts to move.
        ModelState play = e.state;
        const std::vector<AnimEntity> ents = prepareEntities(play);
        int withoutParts = 0;
        for (const AnimEntity& a : ents) withoutParts += a.parts.empty();
        CHECK(ents.size() == 2 && withoutParts == 2);
        std::printf("[ ok ] point entities save, load and become entities\n");
    }

    return g_failed ? 1 : 0;
}
