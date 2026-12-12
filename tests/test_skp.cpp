// SPDX-License-Identifier: AGPL-3.0-or-later
// SketchUp plugin (plugins/skp, through the third-party OpenSKP library): a model made here is written as a
// .skp and read back: its components, their nested and turned placements, faces with holes, materials with
// their colours and opacity, hidden faces and placements come back where they were.
//
//   forma_skp_tests              the model made here
//   forma_skp_tests <file.skp>...   and these files are read (counts printed; a file that fails is a failure)
#include "SkpFormat.h"
#include "core/Components.h"

#include <QGuiApplication>
#include <QTemporaryDir>

#include <cmath>
#include <cstdio>
#include <string>

using namespace forma;

static int failures = 0, passed = 0;
#define CHECK(c, msg)                                                                     \
    do {                                                                                  \
        if (c) ++passed;                                                                  \
        else {                                                                            \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, std::string(msg).c_str()); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)

// A box w x d x h from the origin, its top in `top`.
static void box(Mesh& m, double w, double d, double h, Id top = kNone) {
    m.drawPolyline({{0, 0, 0}, {w, 0, 0}, {w, d, 0}, {0, d, 0}}, true);
    for (Id f = 0; f < (Id)m.faces.size(); ++f)
        if (m.faces[f].alive) {
            m.pushPull(f, -h);
            break;
        }
    for (Id f = 0; f < (Id)m.faces.size(); ++f)
        if (m.faces[f].alive && m.faces[f].normal.z > 0.99) m.faces[f].front.material = top;
}

static int faceCount(const Document& d) {
    int n = d.state.mesh.aliveFaceCount();
    for (const auto& c : d.state.defs) n += c.mesh.aliveFaceCount();
    return n;
}

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");   // (no display needed)
    QGuiApplication app(argc, argv);
    QTemporaryDir dir;

    Document a;
    Material red;
    red.name = "Brick";
    red.color = Color::rgb8(180, 60, 40);
    const Id brick = a.addMaterial(red);
    Material glass;
    glass.name = "Glass";
    glass.color = Color::rgb8(120, 170, 220);
    glass.opacity = 0.4f;
    const Id glassId = a.addMaterial(glass);
    // A component (a 2 x 1 x 1 box), a plate with a square hole in it, and the box placed inside a group too.
    ModelState& st = a.state;
    ComponentDef boxDef;
    boxDef.name = "Block";
    box(boxDef.mesh, 2, 1, 1, brick);
    st.defs.push_back(std::move(boxDef));
    ComponentDef groupDef;
    groupDef.name = "Pair";
    st.defs.push_back(std::move(groupDef));
    Mesh& loose = st.mesh;
    const Id o0 = loose.addVertex({5, 0, 0}), o1 = loose.addVertex({9, 0, 0}), o2 = loose.addVertex({9, 4, 0}), o3 = loose.addVertex({5, 4, 0});
    const Id h0 = loose.addVertex({6, 1, 0}), h1 = loose.addVertex({8, 1, 0}), h2 = loose.addVertex({8, 3, 0}), h3 = loose.addVertex({6, 3, 0});
    const Id plate = loose.addFaceRaw({o0, o1, o2, o3}, {{h0, h1, h2, h3}}, Vec3(0, 0, 1));
    loose.faces[plate].front.material = glassId;
    loose.touch();
    auto place = [&](Id def, const Mat4& xf, Id parent, bool hidden = false) {
        Instance i;
        i.def = def;
        i.xf = xf;
        i.parent = parent;
        i.hidden = hidden;
        st.instances.push_back(i);
    };
    Mat4 turned = Mat4::rotation(Vec3(0, 0, 1), kPi / 2);
    turned.at(0, 3) = 3, turned.at(1, 3) = -1, turned.at(2, 3) = 0.5;
    place(0, Mat4(), kNone);
    place(0, turned, kNone);
    Mat4 up;
    up.at(2, 3) = 2;
    place(0, up, 1);     // a block inside the pair
    place(1, Mat4(), kNone);
    Mat4 far;
    far.at(0, 3) = 20;
    place(0, far, kNone, true); // hidden

    const QString path = dir.filePath("model.skp");
    QStringList msg;
    CHECK(skp::exportSkp(a, path, &msg), "export: " + msg.join(" | ").toStdString());
    Document b;
    msg.clear();
    CHECK(skp::importSkp(b, path, &msg), "import: " + msg.join(" | ").toStdString());
    std::printf("%s\n", qPrintable(msg.join("\n")));

    CHECK(faceCount(b) == faceCount(a), "the same number of faces (" + std::to_string(faceCount(b)) + " vs " + std::to_string(faceCount(a)) + ")");
    CHECK(b.state.instances.size() == a.state.instances.size(), "the same placements");
    // The plate keeps its hole.
    bool hole = false;
    for (const Face& f : b.state.mesh.faces) hole |= f.alive && f.holes.size() == 1;
    CHECK(hole, "the plate with its hole");
    // Every placement where it was (compared by where each lands in the world).
    auto world = [](const Document& d) {
        std::vector<std::pair<std::string, Vec3>> w;
        for (const PlacedInstance& p : placedInstances(d.state)) {
            Vec3 mn, mx;
            bool any = false;
            d.state.defs[p.def].mesh.bounds(mn, mx, any);
            if (any) w.push_back({d.state.defs[p.def].name, p.xf.transformPoint((mn + mx) * 0.5)});
        }
        std::sort(w.begin(), w.end(), [](const auto& x, const auto& y) {
            return std::make_tuple(x.first, x.second.x, x.second.y, x.second.z) < std::make_tuple(y.first, y.second.x, y.second.y, y.second.z);
        });
        return w;
    };
    const auto wa = world(a), wb = world(b);
    bool same = wa.size() == wb.size();
    for (size_t i = 0; same && i < wa.size(); ++i) same = wa[i].first == wb[i].first && (wa[i].second - wb[i].second).length() < 1e-6;
    CHECK(same, "every shown placement lands where it was (nested and turned ones too)");
    int hidden = 0;
    for (const Instance& i : b.state.instances) hidden += i.hidden;
    CHECK(hidden == 1, "the hidden placement stays hidden");
    // Materials: colours and the glass's opacity; the boxes' tops painted.
    const Material* gb = nullptr;
    const Material* bb = nullptr;
    for (const Material& m : b.state.materials) {
        if (m.name == "Glass") gb = &m;
        if (m.name == "Brick") bb = &m;
    }
    CHECK(gb && std::fabs(gb->opacity - 0.4f) < 0.01f, "glass keeps its opacity");
    CHECK(bb && std::lround(bb->color.r * 255) == 180 && std::lround(bb->color.g * 255) == 60, "brick keeps its colour");
    int paintedTops = 0;
    for (const auto& d : b.state.defs)
        for (const Face& f : d.mesh.faces)
            if (f.alive && f.normal.z > 0.99 && f.front.material != kNone && b.material(f.front.material)->name == "Brick") ++paintedTops;
    CHECK(paintedTops == 1, "the block's top keeps its paint (one definition)");

    // Files given on the command line: read.
    for (int i = 1; i < argc; ++i) {
        Document d;
        QStringList m;
        const bool ok = skp::importSkp(d, QString::fromLocal8Bit(argv[i]), &m);
        std::printf("%s: %s\n", argv[i], qPrintable(m.join("; ")));
        CHECK(ok, std::string("reads ") + argv[i]);
    }
    std::printf("%d passed, %d failed\n", passed, failures);
    return failures ? 1 : 0;
}
