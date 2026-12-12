// SPDX-License-Identifier: AGPL-3.0-or-later
// make-examples: writes the models of examples/ with Forma's own kernel and file writer, so they are exactly what
// Forma saves. The scripts are read from their .js files in examples/ (one copy of each); the models carry them.
//
//   forma-make-examples <the examples folder>        (built with Forma: build/forma-make-examples examples)
//
// animation/    turntable, door-swing, precise-vs-smooth, easing        (the Animator's timeline)
// scripting/    door-and-button, lift, combination-lock, windmill       (entities and their JavaScript)
// spatia/       world/level.scena, prop/musicbox.scena                  (a Spatia world and prop)
#include "core/Components.h"
#include "core/Document.h"
#include "core/Primitives.h"
#include "core/Timeline.h"
#include "io/NativeFormat.h"

#include <QFile>
#include <QJsonObject>

#include <cstdio>
#include <string>
#include <vector>

using namespace forma;

namespace {

std::string g_dir; // the examples folder
bool g_failed = false;

std::string script(const std::string& name) {
    QFile f(QString::fromStdString(g_dir + "/scripting/scripts/" + name));
    if (!f.open(QIODevice::ReadOnly)) {
        std::fprintf(stderr, "make-examples: no %s\n", qPrintable(f.fileName()));
        g_failed = true;
        return {};
    }
    return f.readAll().toStdString();
}

Mesh primitive(PrimitiveKind kind, double w, double d, double h, Id material, double radius = 0.5, int segments = 24) {
    PrimitiveParams p;
    p.kind = kind;
    p.width = w, p.depth = d, p.height = h, p.radius = radius, p.segments = segments;
    Mesh m;
    buildPrimitive(p, m);
    for (Face& f : m.faces) f.front.material = material;
    return m;
}
Mesh box(double w, double d, double h, Id material) { return primitive(PrimitiveKind::Box, w, d, h, material); }
Mesh cylinder(double radius, double h, Id material, int segments = 32) {
    return primitive(PrimitiveKind::Cylinder, 0, 0, h, material, radius, segments);
}
// Several pieces in one mesh, each moved.
Mesh join(std::vector<std::pair<Mesh, Mat4>> parts) {
    Mesh out;
    for (auto& [m, xf] : parts) appendMesh(out, m, xf);
    return out;
}

struct Model {
    Document doc;
    ModelState& st = doc.state;
    Id material(const char* name, int r, int g, int b) {
        Material m;
        m.name = name;
        m.color = Color::rgb8(r, g, b);
        st.materials.push_back(m);
        return Id(st.materials.size()) - 1;
    }
    // A component placed by xf. With states (each: the definition's vertices moved by a transform) and a class,
    // it is an entity.
    Id place(const std::string& name, Mesh mesh, const Mat4& xf, const char* cls = nullptr, const std::string& targetname = {},
             std::vector<std::pair<std::string, Mat4>> states = {}, const std::string& code = {}, std::vector<std::string> targets = {}) {
        ComponentDef def;
        def.name = name;
        def.uid = "example-" + name + "-" + std::to_string(st.defs.size());
        def.mesh = std::move(mesh);
        for (const auto& [sn, moved] : states) {
            AnimState s;
            s.name = sn;
            for (Id v = 0; v < Id(def.mesh.vertices.size()); ++v)
                if (def.mesh.vertices[v].alive) s.verts.push_back(v), s.pos.push_back(moved.transformPoint(def.mesh.vertices[v].p));
            def.states.push_back(s);
        }
        st.defs.push_back(std::move(def));
        Instance in;
        in.def = Id(st.defs.size()) - 1;
        in.xf = xf;
        if (cls) {
            in.entity.classname = cls;
            in.entity.targetname = targetname.empty() ? name : targetname;
            in.entity.script = code;
            for (const std::string& t : targets) in.entity.targets.push_back({t, 0});
        }
        st.instances.push_back(in);
        return Id(st.instances.size()) - 1;
    }
    Id at(const std::string& name, Mesh mesh, const Vec3& p) { return place(name, std::move(mesh), Mat4::translation(p)); }
    Id light(SceneObject::Kind kind, const char* name, const Vec3& pos, const Vec3& target, double intensity, double range = 15) {
        SceneObject o;
        o.kind = kind;
        o.name = name;
        o.pos = pos;
        o.target = target;
        o.intensity = intensity;
        o.range = range;
        return doc.addObject(o);
    }
    void ground(double size, Id material) {
        at("ground", box(size, size, 0.1, material), Vec3(0, 0, -0.1)); // (lit by the environment's sun)
    }
    void spawn(const Vec3& pos, const Vec3& facing) {
        SceneObject o;
        o.kind = SceneObject::SpawnPoint;
        o.name = "start";
        o.pos = pos;
        o.target = facing;
        doc.addObject(o);
    }
    // The Animator.
    int layer(TimelineLayer::Kind kind, Id target, const char* name, Color color) {
        TimelineLayer l;
        l.kind = kind;
        l.target = target;
        l.name = name;
        l.color = color;
        st.timeline.layers.push_back(l);
        return int(st.timeline.layers.size()) - 1;
    }
    // Keys the layer's thing as it is now (with the turns made since); how the tween from it goes.
    void key(int layer, int frame, TimelineKey::Transition how = TimelineKey::Precise, TimelineKey::Easing ease = TimelineKey::Linear,
             bool tween = true) {
        TimelineLayer& l = st.timeline.layers[size_t(layer)];
        const int k = recordKey(st, l, frame);
        l.keys[size_t(k)].transition = how, l.keys[size_t(k)].easing = ease, l.keys[size_t(k)].tween = tween;
        st.timeline.length = std::max(st.timeline.length, frame);
    }
    // Turns an instance by hand, as the Rotate tool does: the turn is kept for the next keyframe.
    void turn(Id inst, const Vec3& axis, const Vec3& pivot, double degrees) {
        HandTurn h;
        h.axis = axis.normalized(), h.pivot = pivot, h.angle = degrees * kPi / 180;
        st.instances[size_t(inst)].xf = turnMatrix(h) * st.instances[size_t(inst)].xf;
        addTurn(st.instances[size_t(inst)].turns, h);
    }
    void save(const std::string& path) {
        for (Instance& i : st.instances) i.turns.clear(); // (all keyed)
        QString err;
        if (!saveNative(doc, QString::fromStdString(g_dir + "/" + path), QJsonObject(), &err)) {
            std::fprintf(stderr, "make-examples: %s: %s\n", path.c_str(), qPrintable(err));
            g_failed = true;
            return;
        }
        std::printf("wrote %s\n", path.c_str());
    }
};

Mat4 turnAbout(const Vec3& axis, const Vec3& pivot, double degrees) {
    HandTurn h;
    h.axis = axis.normalized(), h.pivot = pivot, h.angle = degrees * kPi / 180;
    return turnMatrix(h);
}

const Color kBlue(0.3f, 0.6f, 1.0f), kOrange(1.0f, 0.6f, 0.2f), kGreen(0.4f, 0.8f, 0.4f), kPink(0.9f, 0.4f, 0.7f);

// --- animation/ ---------------------------------------------------------------------------------------------------

void turntable() {
    Model m;
    m.ground(8, m.material("Floor", 140, 146, 150));
    const Id metal = m.material("Base", 70, 74, 80), felt = m.material("Platter", 40, 120, 70), red = m.material("Marker", 220, 50, 40);
    m.at("base", cylinder(0.9, 0.3, metal), Vec3());
    // The platter and a marker on its rim, one component: its origin at the platter's middle.
    const Id platter = m.at("platter", join({{cylinder(0.8, 0.06, felt), Mat4()}, {box(0.25, 0.08, 0.06, red), Mat4::translation(Vec3(0.6, 0, 0.06))}}),
                            Vec3(0, 0, 0.3));
    const Id cam = m.light(SceneObject::ViewCamera, "Dolly", Vec3(4.5, -4.5, 3), Vec3(0, 0, 0.3), 0);
    m.st.timeline.fps = 24;
    const int lp = m.layer(TimelineLayer::Instance, platter, "Platter: two whole turns", kBlue);
    m.key(lp, 1);
    m.turn(platter, Vec3(0, 0, 1), Vec3(0, 0, 0), 720); // the same pose at both ends: only the kept turns move it
    m.key(lp, 97);
    const int lc = m.layer(TimelineLayer::Object, cam, "Camera: moves in", kOrange);
    m.key(lc, 1, TimelineKey::Precise, TimelineKey::EaseInOut);
    m.st.objects[size_t(cam)].pos = Vec3(2.2, -2.2, 1.6);
    m.key(lc, 97);
    m.st.timeline.length = 97;
    m.save("animation/turntable.scena");
}

void doorSwing() {
    Model m;
    m.ground(10, m.material("Floor", 140, 146, 150));
    const Id wall = m.material("Wall", 225, 214, 190), wood = m.material("Door", 150, 96, 52);
    m.at("post_left", box(0.15, 0.15, 2.3, wall), Vec3(-0.575, 0, 0));
    m.at("post_right", box(0.15, 0.15, 2.3, wall), Vec3(0.575, 0, 0));
    m.at("lintel", box(1.3, 0.15, 0.15, wall), Vec3(0, 0, 2.15));
    // The door's origin is in its middle; its hinge is its left edge (x = -0.5).
    const Id door = m.at("door", box(1.0, 0.05, 2.1, wood), Vec3(0, 0, 0.02));
    const Id lamp = m.light(SceneObject::PointLight, "Porch lamp", Vec3(0, -0.6, 2.5), Vec3(0, -0.6, 0), 0, 8);
    m.st.timeline.fps = 24;
    const Vec3 hinge(-0.5, 0, 0);
    const int ld = m.layer(TimelineLayer::Instance, door, "Door", kBlue);
    m.key(ld, 1, TimelineKey::Precise, TimelineKey::EaseOut); // swings open, slowing down
    m.turn(door, Vec3(0, 0, 1), hinge, -110);
    m.key(ld, 25, TimelineKey::Precise, TimelineKey::Linear, false); // stays open
    m.key(ld, 49, TimelineKey::Precise, TimelineKey::EaseInOut);       // then closes
    m.turn(door, Vec3(0, 0, 1), hinge, 110);
    m.key(ld, 73);
    const int ll = m.layer(TimelineLayer::Object, lamp, "Porch lamp", kOrange);
    m.key(ll, 1, TimelineKey::Precise, TimelineKey::Linear, false); // off till the door is open
    m.key(ll, 25, TimelineKey::Precise, TimelineKey::EaseIn);
    m.st.objects[size_t(lamp)].intensity = 4;
    m.key(ll, 37, TimelineKey::Precise, TimelineKey::Linear, false);
    m.key(ll, 61, TimelineKey::Precise, TimelineKey::EaseOut);
    m.st.objects[size_t(lamp)].intensity = 0;
    m.key(ll, 73);
    m.save("animation/door-swing.scena");
}

void preciseVsSmooth() {
    Model m;
    m.ground(12, m.material("Floor", 140, 146, 150));
    const Id post = m.material("Post", 90, 94, 100), precise = m.material("Precise", 40, 170, 150), smooth = m.material("Smooth", 70, 120, 220);
    m.st.timeline.fps = 24;
    // Two cranes: a post and an arm (its origin in the arm's middle, 1.2 m out from the post). Both arms turn
    // 270 degrees about their posts between frames 1 and 49.
    const struct {
        const char* name;
        double x;
        Id material;
        TimelineKey::Transition how;
        Color color;
    } cranes[] = {{"Precise arm: 270 degrees about the post", -2.5, precise, TimelineKey::Precise, kGreen},
                  {"Smooth arm: the short way (90 back), its middle on a straight line", 2.5, smooth, TimelineKey::Smooth, kBlue}};
    for (const auto& c : cranes) {
        m.at(std::string("post_") + (c.how == TimelineKey::Precise ? "precise" : "smooth"), cylinder(0.12, 1.6, post), Vec3(c.x, 0, 0));
        const Id arm = m.at(c.how == TimelineKey::Precise ? "arm_precise" : "arm_smooth", box(2.4, 0.15, 0.15, c.material), Vec3(c.x + 1.2, 0, 1.6));
        const int l = m.layer(TimelineLayer::Instance, arm, c.name, c.color);
        m.key(l, 1, c.how);
        m.turn(arm, Vec3(0, 0, 1), Vec3(c.x, 0, 0), 270);
        m.key(l, 49, c.how);
    }
    m.save("animation/precise-vs-smooth.scena");
}

void easing() {
    Model m;
    m.ground(12, m.material("Floor", 140, 146, 150));
    m.st.timeline.fps = 24;
    const struct {
        const char* name;
        TimelineKey::Easing ease;
        int r, g, b;
        Color color;
    } rows[] = {{"Linear", TimelineKey::Linear, 200, 200, 200, Color(0.7f, 0.7f, 0.7f)},
                {"Ease In", TimelineKey::EaseIn, 230, 120, 60, kOrange},
                {"Ease Out", TimelineKey::EaseOut, 60, 160, 230, kBlue},
                {"Ease In and Out", TimelineKey::EaseInOut, 80, 190, 110, kGreen}};
    double y = -2.25;
    for (const auto& r : rows) {
        const Id block = m.at(r.name, box(0.5, 0.5, 0.5, m.material(r.name, r.r, r.g, r.b)), Vec3(-3, y, 0));
        const int l = m.layer(TimelineLayer::Instance, block, r.name, r.color);
        m.key(l, 1, TimelineKey::Precise, r.ease);
        m.st.instances[size_t(block)].xf = Mat4::translation(Vec3(3, y, 0));
        m.key(l, 37, TimelineKey::Precise, r.ease, false);
        m.key(l, 49, TimelineKey::Precise, r.ease); // and back
        m.st.instances[size_t(block)].xf = Mat4::translation(Vec3(-3, y, 0));
        m.key(l, 85);
        y += 1.5;
    }
    m.save("animation/easing.scena");
}

// --- scripting/ and spatia/ -----------------------------------------------------------------------------------------

// A doorway in a wall along X at y, its door (func_door "door", turning 100 degrees on its left edge) and its
// button (func_button "button", targeting the door) on the wall beside it.
void doorWithButton(Model& m, double y, Id wall, Id wood, Id red) {
    m.at("wall_left", box(3, 0.2, 2.6, wall), Vec3(-2.1, y, 0));
    m.at("wall_right", box(3, 0.2, 2.6, wall), Vec3(2.1, y, 0));
    m.at("wall_top", box(1.2, 0.2, 0.4, wall), Vec3(0, y, 2.2));
    const Vec3 hinge(-0.55, 0, 0);
    m.place("door", box(1.1, 0.06, 2.15, wood), Mat4::translation(Vec3(0, y, 0.02)), "func_door", "door",
            {{"closed", Mat4()}, {"open", turnAbout(Vec3(0, 0, 1), hinge, 100)}}, script("door-auto-close.js"));
    m.place("button", box(0.16, 0.06, 0.16, red), Mat4::translation(Vec3(-1.0, y - 0.13, 1.1)), "func_button", "button",
            {{"out", Mat4()}, {"in", Mat4::translation(Vec3(0, 0.04, 0))}}, script("press-button.js"), {"door"});
}

// A lift at (x, y) between the ground and a platform 3 m up, with a call button on each floor.
void liftWithCalls(Model& m, double x, double y, Id stone, Id blue, Id red) {
    m.at("platform", box(4, 4, 3, stone), Vec3(x + 3.2, y, 0));
    m.place("lift", box(1.8, 1.8, 0.2, blue), Mat4::translation(Vec3(x, y, 0)), "func_actor", "lift",
            {{"low", Mat4()}, {"high", Mat4::translation(Vec3(0, 0, 3))}}, script("lift.js"));
    const std::vector<std::pair<std::string, Mat4>> push = {{"out", Mat4()}, {"in", Mat4::translation(Vec3(0, 0.03, 0))}};
    m.at("call_low_post", box(0.15, 0.15, 1.0, stone), Vec3(x - 0.5, y - 1.3, 0));
    m.place("call_low", box(0.14, 0.05, 0.14, red), Mat4::translation(Vec3(x - 0.5, y - 1.4, 0.95)), "func_button", "call_low", push,
            script("press-button.js"), {"lift"});
    m.at("call_high_post", box(0.15, 0.15, 1.0, stone), Vec3(x + 1.7, y - 1.3, 3));
    m.place("call_high", box(0.14, 0.05, 0.14, red), Mat4::translation(Vec3(x + 1.7, y - 1.4, 3.95)), "func_button", "call_high", push,
            script("press-button.js"), {"lift"});
}

// A windmill: a tower, and its sails (func_actor "windmill") with four states a quarter turn apart about the
// hub's axis (along Y).
void windmill(Model& m, const Vec3& at, Id stone, Id sail) {
    m.place("tower", primitive(PrimitiveKind::Cone, 0, 0, 5, stone, 1.0, 24), Mat4::translation(at));
    const Vec3 hub(0, 0, 0);
    Mesh sails = join({{cylinder(0.25, 0.3, sail, 16), Mat4::rotation(Vec3(1, 0, 0), -kPi / 2) * Mat4::translation(Vec3(0, 0, -0.15))},
                       {box(0.5, 0.05, 2.2, sail), Mat4::translation(Vec3(0, 0, 0.25))},
                       {box(0.5, 0.05, 2.2, sail), Mat4::rotation(Vec3(0, 1, 0), kPi / 2) * Mat4::translation(Vec3(0, 0, 0.25))},
                       {box(0.5, 0.05, 2.2, sail), Mat4::rotation(Vec3(0, 1, 0), kPi) * Mat4::translation(Vec3(0, 0, 0.25))},
                       {box(0.5, 0.05, 2.2, sail), Mat4::rotation(Vec3(0, 1, 0), -kPi / 2) * Mat4::translation(Vec3(0, 0, 0.25))}});
    std::vector<std::pair<std::string, Mat4>> quarters;
    for (int q = 0; q < 4; ++q) quarters.push_back({std::to_string(q * 90), turnAbout(Vec3(0, 1, 0), hub, q * 90)});
    m.place("windmill", std::move(sails), Mat4::translation(at + Vec3(0, -1.0, 4.4)), "func_actor", "windmill", quarters, script("windmill.js"));
}

void doorAndButton() {
    Model m;
    m.ground(14, m.material("Floor", 140, 146, 150));
    doorWithButton(m, 0, m.material("Wall", 225, 214, 190), m.material("Door", 150, 96, 52), m.material("Button", 220, 40, 40));
    m.spawn(Vec3(0, -4, 0), Vec3(0, 0, 0));
    m.save("scripting/door-and-button.scena");
}

void lift() {
    Model m;
    m.ground(14, m.material("Floor", 140, 146, 150));
    liftWithCalls(m, 0, 0, m.material("Stone", 170, 166, 158), m.material("Lift", 60, 130, 220), m.material("Button", 220, 40, 40));
    m.spawn(Vec3(0, -4, 0), Vec3(0, 0, 0));
    m.save("scripting/lift.scena");
}

void combinationLock() {
    Model m;
    m.ground(14, m.material("Floor", 140, 146, 150));
    const Id wall = m.material("Wall", 200, 196, 188), iron = m.material("Gate", 60, 64, 70);
    m.at("wall_left", box(3, 0.3, 3, wall), Vec3(-2.25, 0, 0));
    m.at("wall_right", box(3, 0.3, 3, wall), Vec3(2.25, 0, 0));
    // The gate slides down into the ground.
    m.place("gate", box(1.5, 0.12, 2.9, iron), Mat4::translation(Vec3(0, 0, 0)), "func_door", "gate",
            {{"closed", Mat4()}, {"open", Mat4::translation(Vec3(0, 0, -2.85))}}, script("combination-gate.js"));
    const struct {
        const char* name;
        int r, g, b;
        double x;
    } buttons[] = {{"red", 220, 40, 40, -1.6}, {"green", 40, 180, 70, -1.3}, {"blue", 50, 90, 230, -1.0}};
    for (const auto& b : buttons)
        m.place(b.name, box(0.18, 0.06, 0.18, m.material(b.name, b.r, b.g, b.b)), Mat4::translation(Vec3(b.x, -0.18, 1.2)), "func_button", b.name,
                {{"out", Mat4()}, {"in", Mat4::translation(Vec3(0, 0.04, 0))}}, script("press-button.js"), {"gate"});
    m.spawn(Vec3(-1, -4, 0), Vec3(-1, 0, 0));
    m.save("scripting/combination-lock.scena");
}

void windmillScene() {
    Model m;
    m.ground(14, m.material("Grass", 96, 150, 70));
    windmill(m, Vec3(0, 0, 0), m.material("Stone", 190, 180, 160), m.material("Sail", 235, 230, 215));
    m.spawn(Vec3(0, -8, 0), Vec3(0, 0, 3));
    m.save("scripting/windmill.scena");
}

void spatiaWorld() {
    Model m;
    m.ground(40, m.material("Grass", 96, 150, 70));
    const Id wall = m.material("Wall", 225, 214, 190), wood = m.material("Door", 150, 96, 52), red = m.material("Button", 220, 40, 40),
             stone = m.material("Stone", 170, 166, 158), blue = m.material("Lift", 60, 130, 220), sail = m.material("Sail", 235, 230, 215);
    doorWithButton(m, 0, wall, wood, red);
    // Behind the door: a yard with the lift and a wall that sinks once the door has been opened three times.
    m.at("yard_left", box(0.2, 8, 2.6, wall), Vec3(-3.5, 4, 0));
    m.at("yard_right", box(0.2, 8, 2.6, wall), Vec3(3.5, 4, 0));
    m.place("secret", box(7, 0.2, 2.6, wall), Mat4::translation(Vec3(0, 8, 0)), "func_door", "secret",
            {{"up", Mat4()}, {"down", Mat4::translation(Vec3(0, 0, -2.55))}}, script("secret-wall.js"));
    liftWithCalls(m, -1.0, 4.5, stone, blue, red);
    windmill(m, Vec3(8, 14, 0), stone, sail);
    m.light(SceneObject::PointLight, "lamp", Vec3(0, -1, 2.6), Vec3(0, -1, 0), 3, 8);
    m.spawn(Vec3(0, -6, 0), Vec3(0, 0, 0));
    m.save("spatia/world/level.scena");
}

void musicBox() {
    Model m;
    const Id body = m.material("Box", 120, 70, 40), lid = m.material("Lid", 150, 90, 50), knob = m.material("Button", 220, 40, 40),
             inside = m.material("Velvet", 140, 30, 50);
    m.at("box", box(0.3, 0.2, 0.12, body), Vec3());
    m.at("velvet", box(0.27, 0.17, 0.005, inside), Vec3(0, 0, 0.12));
    // The lid turns about its back edge (along X, at y = +0.1).
    m.place("lid", box(0.3, 0.2, 0.025, lid), Mat4::translation(Vec3(0, 0, 0.12)), "func_door", "lid",
            {{"closed", Mat4()}, {"open", turnAbout(Vec3(1, 0, 0), Vec3(0, 0.1, 0), 105)}}, script("lid-toggle.js"));
    m.place("button", box(0.04, 0.02, 0.04, knob), Mat4::translation(Vec3(0.1, -0.11, 0.05)), "func_button", "button",
            {{"out", Mat4()}, {"in", Mat4::translation(Vec3(0, 0.012, 0))}}, script("press-button.js"), {"lid"});
    m.save("spatia/prop/musicbox.scena");
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) return std::fprintf(stderr, "forma-make-examples <the examples folder>\n"), 2;
    g_dir = argv[1];
    turntable();
    doorSwing();
    preciseVsSmooth();
    easing();
    doorAndButton();
    lift();
    combinationLock();
    windmillScene();
    spatiaWorld();
    musicBox();
    return g_failed ? 1 : 0;
}
