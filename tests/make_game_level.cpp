// SPDX-License-Identifier: AGPL-3.0-or-later
// The levels player/tests/play.sh plays:  forma_game_level FOLDER  ->  first.scena, second.scena
// first: a red button straight ahead of the start, a point entity behind; its script talks to the HUD, keeps a count,
// makes a sound, and when the HUD says so opens the second level: a blue wall.
#include "core/Document.h"
#include "core/Primitives.h"
#include "io/NativeFormat.h"

#include <QString>

#include <cstdio>

using namespace forma;

static Id material(Document& d, const char* name, int r, int g, int b) {
    Material m;
    m.name = name;
    m.color = Color::rgb8(r, g, b);
    d.state.materials.push_back(m);
    return Id(d.state.materials.size()) - 1;
}

static Instance& box(Document& d, const char* name, double w, double dp, double h, Id mat, const Vec3& at) {
    PrimitiveParams p;
    p.kind = PrimitiveKind::Box;
    p.width = w, p.depth = dp, p.height = h;
    ComponentDef def;
    def.name = name;
    def.uid = std::string("game-") + name;
    buildPrimitive(p, def.mesh);
    for (Face& f : def.mesh.faces) f.front.material = mat;
    d.state.defs.push_back(std::move(def));
    Instance in;
    in.def = Id(d.state.defs.size()) - 1;
    in.xf = Mat4::translation(at);
    d.state.instances.push_back(in);
    return d.state.instances.back();
}

static bool level(const QString& file, bool first) {
    Document d;
    const Id grey = material(d, "floor", 120, 120, 120), red = material(d, "red", 220, 30, 30), blue = material(d, "blue", 30, 60, 230);
    box(d, "ground", 30, 30, 0.1, grey, Vec3(0, 0, -0.1));
    if (first) {
        Instance& b = box(d, "button", 0.2, 1.2, 1.2, red, Vec3(1.5, 0, 1.1));
        b.entity.classname = "func_button";
        b.entity.targetname = "red";
        b.entity.script = R"(on("start", () => {});
on("use", () => {
    const n = (game.get("pressed") || 0) + 1;
    game.set("pressed", n);
    self.sound("beep", { spatial: false, loop: true });
    game.send("pressed", { n: n, by: self.name });
});
game.on("next", data => { game.set("said", data.word); game.level("second"); });
)";
        Instance point;   // a point entity: no geometry of its own
        point.def = kNone;
        point.xf = Mat4::translation(Vec3(-3, 0, 1));
        point.entity.classname = "func_audio";
        point.entity.targetname = "hum";
        d.state.instances.push_back(point);
    } else {
        box(d, "wall", 0.2, 12, 6, blue, Vec3(3, 0, 0));
    }
    SceneObject o;
    o.kind = SceneObject::SpawnPoint;
    o.name = "start";
    o.pos = Vec3(0, 0, 0);
    o.target = Vec3(1, 0, 0);
    d.addObject(o);
    QString error;
    const bool ok = saveNative(d, file, {}, &error);
    if (!ok) std::fprintf(stderr, "%s\n", qPrintable(error));
    return ok;
}

int main(int argc, char** argv) {
    if (argc != 2) return std::fprintf(stderr, "forma_game_level FOLDER\n"), 2;
    const QString dir = QString::fromLocal8Bit(argv[1]);
    return level(dir + "/first.scena", true) && level(dir + "/second.scena", false) ? 0 : 1;
}
