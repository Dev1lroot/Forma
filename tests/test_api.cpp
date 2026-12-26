// SPDX-License-Identifier: AGPL-3.0-or-later
// Headless tests for the command API (io/Api.h) and sessions (io/Session.h): the local socket, and a host and an
// editor talking over the loopback network in one process.
#include "io/Api.h"
#include "io/Session.h"
#include "core/Components.h"
#include "core/Solids.h"

#include <QFileInfo>
#include <QFile>
#include <QRegularExpression>
#include <cmath>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>

#include <cstdio>
#include <functional>

using namespace forma;

static int g_failed = 0, g_passed = 0;
#define CHECK(cond)                                                                    \
    do {                                                                               \
        if (cond) ++g_passed;                                                          \
        else { ++g_failed; std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)

static bool waitFor(const std::function<bool()>& cond, int ms = 5000) {
    QElapsedTimer t;
    t.start();
    while (!cond()) {
        if (t.elapsed() > ms) return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(2);
    }
    return true;
}

static QJsonValue call(Api& api, const char* method, const QJsonObject& p = {}, QString* err = nullptr) {
    QString e;
    QJsonValue r = api.call(method, p, &e);
    if (err) *err = e;
    else if (!e.isEmpty()) std::printf("  (%s: %s)\n", method, qPrintable(e));
    return r;
}

static QJsonArray pt(double x, double y, double z) { return {x, y, z}; }
static QJsonObject square(double s = 1) {
    return {{"points", QJsonArray{pt(0, 0, 0), pt(s, 0, 0), pt(s, s, 0), pt(0, s, 0)}}};
}

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    QTemporaryDir dir;

    {   // checkpoints: on disk beside the model, back to one as an undo step
        Document d;
        d.author = "Tester";
        Api api(d);
        QString err;
        call(api, "checkpoint.save", {{"name", "none"}}, &err);
        CHECK(err.contains("save the model first"));
        call(api, "primitive.add", {{"kind", "box"}, {"component", "A"}});
        const QString file = dir.filePath("Head v1.2.scena");
        call(api, "doc.save", {{"path", file}});
        const QJsonObject c1 = call(api, "checkpoint.save", {{"name", "one box"}}).toObject();
        CHECK(c1["number"].toInt() == 1 && QFileInfo::exists(c1["path"].toString()));
        CHECK(c1["path"].toString().contains("Head v1.2.checkpoints"));
        call(api, "primitive.add", {{"kind", "box"}, {"component", "B"}, {"translate", pt(3, 0, 0)}});
        call(api, "checkpoint.save");
        call(api, "instance.erase", {{"id", 0}});
        const QJsonArray l = call(api, "checkpoint.list").toArray();
        CHECK(l.size() == 2 && l[0].toObject()["name"].toString() == "one box" && l[0].toObject()["author"].toString() == "Tester");
        CHECK(l[1].toObject()["name"].toString() == "Checkpoint 2");
        const size_t steps = d.undoStackSize();
        CHECK(call(api, "checkpoint.restore", {{"number", 2}}).toBool());
        CHECK(call(api, "instance.list").toArray().size() == 2);
        CHECK(d.undoStackSize() == steps + 1);
        CHECK(d.undoName() == "Back to checkpoint: Checkpoint 2");
        CHECK(call(api, "checkpoint.restore", {{"number", 1}}).toBool());
        CHECK(call(api, "instance.list").toArray().size() == 1);
        CHECK(QString::fromStdString(d.filePath) == file);   // (still the model's own file)
        call(api, "history.undo");
        call(api, "history.undo");
        CHECK(call(api, "instance.list").toArray().size() == 1 && call(api, "instance.list").toArray()[0].toObject()["name"].toString() == "B");
        call(api, "checkpoint.restore", {{"number", 9}}, &err);
        CHECK(err.contains("no such checkpoint"));
        {
            Api::RemoteScope far(api);
            call(api, "checkpoint.save", {}, &err);
            CHECK(!err.isEmpty());
        }
        // a new window on the same file finds them, also when the index is gone
        Document e;
        Api other(e);
        call(other, "doc.open", {{"path", file}});
        CHECK(call(other, "checkpoint.list").toArray().size() == 2);
        CHECK(QFile::remove(QFileInfo(c1["path"].toString()).absolutePath() + "/index.json"));
        CHECK(call(other, "checkpoint.list").toArray()[0].toObject()["name"].toString() == "Checkpoint 1");
        CHECK(call(other, "checkpoint.restore", {{"number", 1}}).toBool());
        // a protected model's want its password
        call(api, "doc.protect", {{"password", "secret"}});
        const int n = call(api, "checkpoint.save", {{"name", "sealed"}}).toObject()["number"].toInt();
        CHECK(n == 3);
        call(api, "checkpoint.restore", {{"number", n}}, &err);
        CHECK(!err.isEmpty());
        CHECK(call(api, "checkpoint.restore", {{"number", n}, {"password", "secret"}}).toBool());
    }
    {   // measuring
        Document d;
        Api api(d);
        auto box = [&](const char* name, double s, QJsonArray at, QJsonObject more = {}) {
            QJsonObject p{{"kind", "box"}, {"component", name}, {"width", s}, {"depth", s}, {"height", s}, {"translate", at}};
            for (auto it = more.begin(); it != more.end(); ++it) p[it.key()] = it.value();
            return call(api, "primitive.add", p).toInt();
        };
        const int a = box("A", 1, pt(0, 0, 0)), b = box("B", 1, pt(1.25, 0, 0)), c = box("C", 1, pt(0.5, 0.5, 0.5)), in = box("In", 0.2, pt(0, 0, 0.3));
        QJsonObject r = call(api, "measure.clearance", {{"first", a}, {"second", b}}).toObject();
        CHECK(std::fabs(r["distance"].toDouble() - 0.25) < 1e-9 && !r["firstInside"].toBool() && !r["secondInside"].toBool());
        CHECK(call(api, "measure.clearance", {{"first", a}, {"second", c}}).toObject()["distance"].toDouble() == 0);
        r = call(api, "measure.clearance", {{"first", a}, {"second", in}}).toObject();
        CHECK(std::fabs(r["distance"].toDouble() - 0.3) < 1e-9 && r["secondInside"].toBool() && !r["firstInside"].toBool());
        // two edges crossing over each other: nearest between their middles, not at any corner
        const int e1 = box("E1", 1, pt(10, 0, 0), {{"rotate", QJsonObject{{"axis", pt(1, 0, 0)}, {"angle", 45}}}});
        const QJsonArray bb = call(api, "instance.list").toArray().last().toObject()["bounds"].toArray();
        CHECK(e1 >= 0 && std::fabs(bb[1].toArray()[2].toDouble() - bb[0].toArray()[2].toDouble() - std::sqrt(2.0)) < 1e-9);
        r = call(api, "measure.thickness", {{"id", a}, {"below", 0.5}}).toObject();
        CHECK(std::fabs(r["min"].toDouble() - 1) < 1e-9 && std::fabs(r["median"].toDouble() - 1) < 1e-9 && r["share"].toDouble() == 0);
        r = call(api, "measure.thickness", {{"id", in}, {"below", 0.5}}).toObject();
        CHECK(std::fabs(r["min"].toDouble() - 0.2) < 1e-9 && std::fabs(r["share"].toDouble() - 1) < 1e-9 && r["places"].toArray().size() == 12);
        const QJsonArray cut = call(api, "measure.section", {{"ids", QJsonArray{a}}, {"origin", pt(0, 0, 0.4)}, {"normal", pt(0, 0, 1)}}).toArray();
        double len = 0;
        for (const QJsonValue& s : cut[0].toObject()["segments"].toArray()) {
            const QJsonArray p = s.toArray()[0].toArray(), q = s.toArray()[1].toArray();
            CHECK(std::fabs(p[2].toDouble() - 0.4) < 1e-9);
            len += std::hypot(p[0].toDouble() - q[0].toDouble(), p[1].toDouble() - q[1].toDouble());
        }
        CHECK(std::fabs(len - 4) < 1e-9);
        QString err;
        call(api, "measure.clearance", {{"first", 99}, {"second", a}}, &err);
        CHECK(err.contains("no such instance"));
    }
    {   // geometry, history, grouping
        Document d;
        Api api(d);
        int edits = 0;
        api.onEdited = [&](const QString&) { ++edits; };
        const QJsonObject r = call(api, "mesh.polygon", square()).toObject();
        CHECK(r["faces"].toArray().size() == 1);
        const int f = r["faces"].toArray()[0].toInt();
        call(api, "mesh.pushPull", {{"face", f}, {"distance", 0.5}});
        CHECK(d.mesh().aliveFaceCount() == 6);
        CHECK(call(api, "doc.info").toObject()["faces"].toInt() == 6);
        CHECK(edits == 2);
        CHECK(d.undoName() == "API: mesh.pushPull");
        CHECK(call(api, "history.undo").toBool());
        CHECK(d.mesh().aliveFaceCount() == 1);
        CHECK(call(api, "history.redo").toBool());
        CHECK(d.mesh().aliveFaceCount() == 6);

        // one step for many calls
        const size_t steps = d.undoStackSize();
        call(api, "op.begin", {{"name", "Two boxes"}});
        call(api, "primitive.add", {{"kind", "box"}, {"component", "A"}, {"translate", pt(3, 0, 0)}});
        call(api, "primitive.add", {{"kind", "box"}, {"component", "B"}, {"translate", pt(5, 0, 0)}});
        call(api, "op.commit");
        CHECK(d.undoStackSize() == steps + 1);
        CHECK(d.undoName() == "Two boxes");
        const QJsonArray insts = call(api, "instance.list").toArray();
        CHECK(insts.size() == 2);
        CHECK(insts[0].toObject()["name"].toString() == "A");
        const QJsonArray b = insts[1].toObject()["bounds"].toArray();
        CHECK(std::fabs(b[0].toArray()[0].toDouble() - 4.5) < 1e-9);   // a 1 m box centred on x = 5

        // a failed call changes nothing and leaves no step
        QString err;
        const size_t before = d.undoStackSize();
        call(api, "mesh.pushPull", {{"face", 9999}, {"distance", 1}}, &err);
        CHECK(!err.isEmpty());
        CHECK(d.undoStackSize() == before);
        call(api, "no.such", {}, &err);
        CHECK(err.contains("unknown method"));

        // the history, with who made each step
        d.author = "Me";
        call(api, "mesh.line", {{"a", pt(20, 0, 0)}, {"b", pt(21, 0, 0)}});
        const QJsonObject hl = call(api, "history.list").toObject();
        const QJsonArray hs = hl["steps"].toArray();
        CHECK(hl["index"].toInt() == hs.size());
        CHECK(hs.last().toObject()["author"].toString() == "Me" && hs.last().toObject()["name"].toString() == "API: mesh.line");
        CHECK(call(api, "history.jump", {{"index", 1}}).toBool());
        CHECK(d.historyIndex() == 1 && d.mesh().aliveFaceCount() == 1 && d.history().size() == (size_t)hs.size());
        CHECK(call(api, "history.jump", {{"index", hs.size()}}).toBool());
        CHECK(d.historyIndex() == (size_t)hs.size());
        call(api, "history.jump", {{"index", 999}}, &err);
        CHECK(!err.isEmpty());

        // gears from touching round parts: a 40 mm disc and a 20 mm rod beside it, as a script would make them
        {
            const int disc = call(api, "primitive.add", {{"kind", "cylinder"}, {"radius", 0.02}, {"height", 0.005}, {"segments", 48},
                                                        {"component", "Disc"}, {"translate", pt(0, 10, 0)}}).toInt();
            const int rod = call(api, "primitive.add", {{"kind", "cylinder"}, {"radius", 0.01}, {"height", 0.05}, {"segments", 32},
                                                       {"component", "Rod"}, {"translate", pt(0.0302, 10, -0.02)}}).toInt();
            const QJsonObject plan = call(api, "gear.plan", {{"instances", QJsonArray{disc, rod}}}).toObject();
            CHECK(plan["module"].toDouble() > 0);
            CHECK(!plan["fitting"].toArray().isEmpty() || !plan["possible"].toArray().isEmpty());
            const size_t steps0 = d.undoStackSize();
            const QJsonObject made = call(api, "gear.fromParts", {{"instances", QJsonArray{disc, rod}}, {"module", 0.001}}).toObject();
            CHECK(d.undoStackSize() == steps0 + 1);
            const QJsonArray parts = made["parts"].toArray();
            CHECK(parts.size() == 2 && parts[0].toObject()["teeth"].toInt() == 40 && parts[1].toObject()["teeth"].toInt() == 20);
            CHECK(std::fabs(parts[1].toObject()["speed"].toDouble() + 2) < 1e-9);   // twice as fast, the other way
            // (0.2 mm too far: it moved in)
            CHECK(std::fabs(QJsonArray(parts[1].toObject()["moved"].toArray())[0].toDouble() + 0.0002) < 1e-9);
            CHECK(parts[1].toObject()["teethAlong"].toArray().size() == 1);      // the rod: teeth only by the disc
            const Id rodDef = d.state.instances[rod].def;
            CHECK(QString::fromStdString(d.state.defs[rodDef].extra).contains("formaGear"));
            // not round: said so, nothing done
            QString gerr;
            const size_t steps1 = d.undoStackSize();
            call(api, "gear.fromParts", {{"instances", QJsonArray{0, 1}}}, &gerr);
            CHECK(gerr.contains("not a plain cylinder") && d.undoStackSize() == steps1);
        }

        // stairs: from scratch by a standard, and in the place of a wedge
        {
            CHECK(call(api, "stairs.standards").toArray().size() >= 10);
            const QJsonObject made = call(api, "stairs.add", {{"kind", "half"}, {"standard", "din-home"}, {"rise", 2.75}, {"build", "stringers"},
                                                              {"rail", "balusters"}, {"name", "Up"}, {"translate", pt(0, 30, 0)}}).toObject();
            const Id up = made["instance"].toInt(-1);
            CHECK(up >= 0 && d.state.defs[d.state.instances[up].def].name == "Up" && isSolid(d.state.defs[d.state.instances[up].def].mesh));
            CHECK(made["issues"].toArray().isEmpty() && std::fabs(made["riser"].toDouble() * made["risers"].toInt() - 2.75) < 1e-9);
            QString serr;
            const size_t steps0 = d.undoStackSize();
            call(api, "stairs.add", {{"kind", "escalator"}}, &serr);
            CHECK(serr.contains("spiral") && d.undoStackSize() == steps0);
            serr.clear();
            call(api, "stairs.add", {{"standard", "none"}}, &serr);
            CHECK(!serr.isEmpty());
            // a loose wedge, by its sloping face alone: all of it goes, one step
            const QJsonArray fs = call(api, "mesh.add", {{"vertices", QJsonArray{pt(0, 40, 0), pt(1, 40, 0), pt(1, 43, 0), pt(0, 43, 0), pt(0, 43, 1.7), pt(1, 43, 1.7)}},
                                                         {"faces", QJsonArray{QJsonArray{0, 3, 2, 1}, QJsonArray{0, 1, 5, 4}, QJsonArray{2, 3, 4, 5}, QJsonArray{0, 4, 3}, QJsonArray{1, 2, 5}}}}).toArray();
            CHECK(fs.size() == 5);
            const int faces0 = d.mesh().aliveFaceCount();
            const size_t steps1 = d.undoStackSize();
            const QJsonObject on = call(api, "stairs.fromRamp", {{"faces", QJsonArray{fs[1]}}, {"risers", 10}}).toObject();
            CHECK(d.undoStackSize() == steps1 + 1 && d.mesh().aliveFaceCount() == faces0 - 5);
            CHECK(on["risers"].toInt() == 10 && on["treads"].toInt() == 10 && std::fabs(on["going"].toDouble() - 0.3) < 1e-9);
            const Id inst = on["instance"].toInt(-1);
            Vec3 a, b;
            CHECK(inst >= 0 && instanceBounds(d.state, inst, a, b) && a.nearlyEquals(Vec3(0, 40, 0), 1e-6) && b.nearlyEquals(Vec3(1, 43, 1.7), 1e-6));
            // no slope there: said so, nothing done
            serr.clear();
            call(api, "stairs.fromRamp", {{"instances", QJsonArray{0}}}, &serr);
            CHECK(!serr.isEmpty() && d.undoStackSize() == steps1 + 1);
        }

        // GEARS.md's script, as it is there
        {
            const QJsonObject r = call(api, "script.eval", {{"code", QString::fromUtf8(R"js(
// A 25 mm disc and two 7 mm rods beside it, standing up (axes along Z), sides touching
const cog = forma.primitive.add({kind: "cylinder", radius: 0.0125, height: 0.005, segments: 48, component: "Cog",
                                 translate: [0, 0.2, 0]});
const rodL = forma.primitive.add({kind: "cylinder", radius: 0.0035, height: 0.052, component: "Rod",
                                  translate: [-0.016, 0.2, -0.0235]});
const rodR = forma.primitive.add({kind: "cylinder", radius: 0.0035, height: 0.052, component: "Rod",
                                  translate: [0.016, 0.2, -0.0235]});
const parts = [cog, rodL, rodR];
const plan = forma.gear.plan({instances: parts});
log("tooth sizes that fit as placed:", plan.fitting);
const made = forma.gear.fromParts({instances: parts, module: 0.0005});
for (const p of made.parts) log(p.name, p.teeth, "teeth, speed", p.speed);
)js")}}).toObject();
            const QString out = r["log"].toVariant().toStringList().join('\n') + r["log"].toString();
            std::printf("  gears script: %s\n", qPrintable(QString(QJsonDocument(r).toJson(QJsonDocument::Compact)).left(400)));
            CHECK(out.contains("[0.0005,0.0008,0.001]") && out.contains("Cog 50 teeth") && out.contains("14 teeth, speed -3.57"));
        }

        // GEARS.md's roles script: a worm across a wheel, and a rod beside a gear made a lead screw
        {
            const QJsonObject r = call(api, "script.eval", {{"code", QString::fromUtf8(R"js(
// A 30 mm wheel standing up (axis Z) and a 10 mm rod lying across its rim (axis X, 20 mm from the wheel's centre)
const wheel = forma.primitive.add({kind: "cylinder", radius: 0.015, height: 0.006, segments: 48, component: "Wheel",
                                   translate: [0, 0.4, -0.003]});
const worm = forma.primitive.add({kind: "cylinder", radius: 0.005, height: 0.04, segments: 32, component: "Worm",
                                  rotate: {axis: [0, 1, 0], angle: 90}, translate: [-0.02, 0.42, 0]});
// A 24 mm gear and an 8 mm rod beside it, standing up: the rod is to drive a nut along it
const gear = forma.primitive.add({kind: "cylinder", radius: 0.012, height: 0.008, segments: 48, component: "Gear",
                                  translate: [0.1, 0.4, 0]});
const rod = forma.primitive.add({kind: "cylinder", radius: 0.004, height: 0.06, segments: 32, component: "Lead",
                                 translate: [0.084, 0.4, -0.02]});
const made = forma.gear.fromParts({instances: [wheel, worm, gear, rod], module: 0.001, helix: 20,
                                   roles: {[rod]: "leadscrew"}});
for (const p of made.parts) log(p.name, p.role, p.teeth, "teeth, speed", p.speed.toFixed(4));
for (const n of made.notes) log(n);
)js")}}).toObject();
            const QString out = r["log"].toVariant().toStringList().join('\n') + r["log"].toString();
            std::printf("  roles script: %s\n", qPrintable(QString(out).left(3000)));
            CHECK(out.contains("Wheel wheel 30 teeth") && out.contains("Worm worm 0 teeth") && out.contains("Gear gear 24 teeth") &&
                  out.contains("Lead leadscrew 8 teeth, speed -3.0000"));
            CHECK(out.contains("once every 30 turns") && out.contains("travels 1.5 mm per turn"));
        }

        // materials
        const int m = call(api, "material.add", {{"name", "Red"}, {"color", "#ff0000"}}).toInt();
        CHECK(call(api, "material.paint", {{"faces", QJsonArray{f}}, {"material", "Red"}}).toInt() == 1);
        CHECK(d.mesh().faces[f].front.material == m);

        // transforms
        const int before2 = d.mesh().aliveVertexCount();
        Vec3 mn0, mx0, mn, mx;
        bool any = false;
        d.mesh().bounds(mn0, mx0, any);
        call(api, "mesh.transform", {{"all", true}, {"translate", pt(0, 0, 1)}});
        d.mesh().bounds(mn, mx, any);
        CHECK(any && std::fabs(mn.z - mn0.z - 1) < 1e-9);
        CHECK(d.mesh().aliveVertexCount() == before2);

        // raw meshes
        const QJsonArray tri = call(api, "mesh.add", {{"vertices", QJsonArray{pt(10, 0, 0), pt(11, 0, 0), pt(10, 1, 0), pt(11, 1, 0)}},
                                                      {"faces", QJsonArray{QJsonArray{0, 1, 3, 2}}}})
                                   .toArray();
        CHECK(tri.size() == 1 && tri[0].toInt() >= 0);
    }

    {   // scripts: one step, exceptions undo, files refused to remote callers
        Document d;
        Api api(d);
        const QJsonObject r = call(api, "script.eval", {{"code", R"(
            var f = forma.mesh.polygon({points: [[0,0,0],[1,0,0],[1,1,0],[0,1,0]]}).faces[0];
            forma.mesh.pushPull({face: f, distance: 2});
            log("faces", forma.doc.info().faces);
            forma.doc.info().faces * 10;
        )"}}).toObject();
        CHECK(r["value"].toInt() == 60);
        CHECK(r["log"].toArray().size() == 1 && r["log"].toArray()[0].toString() == "faces 6");
        CHECK(d.undoStackSize() == 1);
        QString err;
        call(api, "script.eval", {{"code", "forma.primitive.add({kind:'sphere'}); throw new Error('stop');"}}, &err);
        CHECK(err.contains("stop"));
        CHECK(d.mesh().aliveFaceCount() == 6);   // (the sphere went with the exception)
        CHECK(d.undoStackSize() == 1);
        {
            Api::RemoteScope remote(api);
            call(api, "doc.save", {{"path", dir.filePath("x.forma")}}, &err);
            CHECK(err.contains("remote"));
            call(api, "script.eval", {{"code", QStringLiteral("forma.doc.save({path: '%1'})").arg(dir.filePath("y.forma"))}}, &err);
            CHECK(err.contains("remote"));
        }
        CHECK(!QFile::exists(dir.filePath("x.forma")) && !QFile::exists(dir.filePath("y.forma")));
        call(api, "doc.save", {{"path", dir.filePath("z.forma")}}, &err);
        CHECK(err.isEmpty() && QFile::exists(dir.filePath("z.forma")));
    }

    {   // the local socket
        Document d;
        Api api(d);
        Session s(d, api);
        QString err;
        CHECK(s.startLocalApi(&err, dir.filePath("api.sock")));
        QLocalSocket c;
        c.connectToServer(s.localApiPath());
        CHECK(c.waitForConnected(2000));
        c.write("{\"name\":\"Claude\"}\n{\"id\":1,\"subscribe\":true}\n{\"id\":7,\"method\":\"mesh.polygon\",\"params\":{\"points\":[[0,0,0],[1,0,0],[1,1,0]]}}\n");
        QByteArray got;
        const bool three = waitFor([&] { got += c.readAll(); return got.count('\n') >= 3; });   // subscribe ack, answer, event
        if (!three) std::printf("  got: %s\n", got.constData());
        CHECK(three);
        const QList<QByteArray> lines = got.trimmed().split('\n');
        bool answered = false, evented = false;
        for (const QByteArray& l : lines) {
            const QJsonObject o = QJsonDocument::fromJson(l).object();
            if (o["id"].toInt() == 7) answered = o["result"].toObject()["faces"].toArray().size() == 1;
            if (o["event"].toString() == "changed") evented = true;
        }
        CHECK(answered);
        CHECK(evented);
        CHECK(d.mesh().aliveFaceCount() == 1);
        CHECK(d.undoAuthor() == "Claude");   // (a local client says who it is)
        {   // one that goes away in the middle of a step: the step is undone, and Undo works again
            QLocalSocket gone;
            gone.connectToServer(s.localApiPath());
            CHECK(gone.waitForConnected(2000));
            gone.write("{\"method\":\"op.begin\",\"params\":{\"name\":\"Half\"}}\n{\"method\":\"mesh.polygon\",\"params\":{\"points\":[[5,0,0],[6,0,0],[6,1,0]]}}\n");
            CHECK(waitFor([&] { return d.mesh().aliveFaceCount() == 2; }));
            CHECK(d.inOp());
            gone.disconnectFromServer();
            CHECK(waitFor([&] { return !d.inOp(); }));
            CHECK(d.mesh().aliveFaceCount() == 1);
            CHECK(d.undo() && d.mesh().aliveFaceCount() == 0);
        }
    }

    {   // a LAN session: host and editor, both ways; a wrong password
        Document hd, gd;
        Api ha(hd), ga(gd);
        Session host(hd, ha), guest(gd, ga);
        // (what each side says, in the output when a check fails)
        QObject::connect(&host, &Session::message, [](const QString& m) { std::fprintf(stderr, "    host: %s\n", qPrintable(m)); });
        QObject::connect(&guest, &Session::message, [](const QString& m) { std::fprintf(stderr, "    guest: %s\n", qPrintable(m)); });
        QString err;
        CHECK(host.host(0, "secret", "Host", &err));
        const quint16 port = host.port();
        CHECK(port != 0);
        call(ha, "mesh.polygon", square());   // (there before the guest)

        guest.join("127.0.0.1", port, "secret", "Ann");
        CHECK(waitFor([&] { return guest.mode() == Session::Joined && gd.mesh().aliveFaceCount() == 1; }));
        CHECK(host.peers().size() == 1 && host.peers()[0].name == "Ann");

        // host -> guest
        call(ha, "primitive.add", {{"kind", "box"}, {"component", "Crate"}, {"translate", pt(3, 0, 0)}});
        CHECK(waitFor([&] { return gd.state.instances.size() == 1; }));
        // guest -> host (an edit on the guest's own model, as its tools make)
        gd.beginOp("Line");
        gd.mesh().drawLine({0, 3, 0}, {2, 3, 0});
        gd.commitOp();
        CHECK(waitFor([&] { return hd.mesh().aliveEdgeCount() == 5; }));
        CHECK(hd.undoName() == "Line" && hd.undoAuthor() == "Ann");
        // the guest sees the host's history, each step with who made it
        CHECK(waitFor([&] { return !guest.history().empty() && guest.history().back().author == "Ann"; }));
        CHECK(guest.history().size() == hd.history().size() && guest.historyIndex() == (int)hd.historyIndex());
        CHECK(guest.history()[0].author == "Host" && guest.history()[0].name == "API: mesh.polygon");
        // ... and the guest's own change does not come back over it
        CHECK(waitFor([&] { return guest.revision() == host.revision(); }));
        CHECK(gd.mesh().aliveEdgeCount() == 5);
        // the guest's Undo is done by the host
        guest.requestHistory(false);
        CHECK(waitFor([&] { return hd.mesh().aliveEdgeCount() == 4 && gd.mesh().aliveEdgeCount() == 4; }));

        // the guest jumps the shared history (the History panel), and back
        const int all = (int)hd.history().size();
        guest.requestHistoryJump(0);
        CHECK(waitFor([&] { return hd.historyIndex() == 0 && gd.mesh().aliveFaceCount() == 0 && guest.historyIndex() == 0; }));
        CHECK(guest.history().size() == (size_t)all);   // (undone steps stay listed)
        guest.requestHistoryJump(all - 1);
        CHECK(waitFor([&] { return (int)hd.historyIndex() == all - 1 && gd.mesh().aliveFaceCount() == 1 && guest.historyIndex() == all - 1; }));

        // a guest's change made on a stale model is turned down, and it gets the shared one
        int rejected = 0;
        QObject::connect(&guest, &Session::message, [&](const QString& m) { rejected += m.contains("not taken"); });
        gd.beginOp("Stale");
        gd.mesh().drawLine({0, 5, 0}, {1, 5, 0});
        call(ha, "mesh.line", {{"a", pt(0, 7, 0)}, {"b", pt(1, 7, 0)}});   // the host moves first
        gd.commitOp();
        CHECK(waitFor([&] { return rejected == 1; }));
        CHECK(waitFor([&] { return gd.mesh().aliveEdgeCount() == hd.mesh().aliveEdgeCount(); }));
        CHECK(hd.mesh().findEdge(hd.mesh().findVertex({0, 5, 0}), hd.mesh().findVertex({1, 5, 0})) == kNone);

        // presence and chat
        QString heard;
        QObject::connect(&host, &Session::chat, [&](const QString& from, const QString& text) { heard = from + ": " + text; });
        guest.sendChat("hi");
        CHECK(waitFor([&] { return heard == "Ann: hi"; }));
        guest.sendPresence({{"eye", pt(1, 2, 3)}});
        CHECK(waitFor([&] { return !host.peers().empty() && host.peers()[0].presence.contains("eye"); }));

        // wrong password
        Document xd;
        Api xa(xd);
        Session intruder(xd, xa);
        QObject::connect(&intruder, &Session::message, [](const QString& m) { std::fprintf(stderr, "    intruder: %s\n", qPrintable(m)); });
        QString said;
        QObject::connect(&intruder, &Session::message, [&](const QString& m) { said += m; });
        intruder.join("127.0.0.1", port, "guess", "Mallory");
        CHECK(waitFor([&] { return said.contains("wrong password"); }));
        CHECK(intruder.mode() != Session::Joined);
        CHECK(xd.mesh().aliveFaceCount() == 0);
        CHECK(host.peers().size() == 1);

        // an API client over the network: methods yes, the host's files no
        QTcpSocket api;
        api.connectToHost("127.0.0.1", port);
        CHECK(api.waitForConnected(2000));
        QByteArray buf;
        CHECK(waitFor([&] { buf += api.readAll(); return buf.contains('\n'); }));
        const QJsonObject hello = QJsonDocument::fromJson(buf.left(buf.indexOf('\n'))).object();
        buf.clear();
        const QByteArray code = Session::authCode("secret", QByteArray::fromBase64(hello["nonce"].toString().toLatin1()));
        api.write(QJsonDocument(QJsonObject{{"auth", QString::fromLatin1(code)}, {"name", "bot"}, {"role", "api"}}).toJson(QJsonDocument::Compact) + "\n");
        api.write(QStringLiteral("{\"id\":1,\"method\":\"doc.info\"}\n{\"id\":2,\"method\":\"doc.save\",\"params\":{\"path\":\"%1\"}}\n")
                      .arg(dir.filePath("stolen.forma")).toUtf8());
        CHECK(waitFor([&] { buf += api.readAll(); return buf.count('\n') >= 3; }));
        bool info = false, refused = false;
        for (const QByteArray& l : buf.trimmed().split('\n')) {
            const QJsonObject o = QJsonDocument::fromJson(l).object();
            if (o["id"].toInt() == 1) info = o["result"].toObject().contains("faces");
            if (o["id"].toInt() == 2) refused = o["error"].toString().contains("remote");
        }
        CHECK(info);
        CHECK(refused);
        CHECK(!QFile::exists(dir.filePath("stolen.forma")));

        host.leave();
        CHECK(waitFor([&] { return guest.mode() == Session::Off; }));
    }

    {   // render.vector and render.blueprint: pictures and drawings with no window
        Document d;
        Api api(d);
        const int f = call(api, "mesh.polygon", square(2)).toObject()["faces"].toArray()[0].toInt();
        call(api, "mesh.pushPull", {{"face", f}, {"distance", 1}});
        QJsonObject r = call(api, "render.vector", {{"view", "front"}}).toObject();
        CHECK(r["visible"].toInt() == 4 && r["hidden"].toInt() == 0);
        CHECK(r["svg"].toString().startsWith("<?xml") && r["svg"].toString().contains("class=\"VISIBLE\""));
        CHECK(r["segments"].toArray().size() == 4);
        r = call(api, "render.vector", {{"dir", pt(1, 1, -1)}, {"format", "dxf"}}).toObject();
        CHECK(r["visible"].toInt() == 9 && r["hidden"].toInt() == 3);
        const QString dxf = r["dxf"].toString();
        CHECK(dxf.contains("AC1009") && dxf.contains("\nHIDDEN\n") && dxf.contains("\nDASHED\n") && dxf.trimmed().endsWith("EOF"));
        r = call(api, "render.vector", {{"view", "iso"}, {"hidden", false}, {"segmentsOnly", true}}).toObject();
        CHECK(r["hidden"].toInt() == 0 && !r.contains("svg"));
        // Written by extension.
        for (const char* ext : {"svg", "dxf", "pdf", "png"}) {
            const QString path = dir.filePath(QStringLiteral("view.%1").arg(QLatin1String(ext)));
            call(api, "render.vector", {{"view", "top"}, {"faces", true}, {"path", path}});
            CHECK(QFileInfo(path).size() > 200);
        }
        QString err;
        CHECK(call(api, "render.vector", {{"view", "sideways"}}, &err).isNull() && !err.isEmpty());
        CHECK(call(api, "render.vector", {{"path", dir.filePath("view.doc")}}, &err).isNull() && err.contains(".svg"));
        // The blueprint: a sheet, a scale, the sizes; chosen sheet and scale kept.
        r = call(api, "render.blueprint", {{"title", "Block"}}).toObject();
        // (2 m: on A4 at 1:50 it reads too small, at 1:20 the plan meets the title block: A3 at 1:20)
        CHECK(r["fits"].toBool() && r["sheet"].toString() == "A3" && r["scale"].toString() == "1:20");
        CHECK(std::fabs(r["size"].toArray()[0].toDouble() - 2) < 1e-9 && std::fabs(r["size"].toArray()[2].toDouble() - 1) < 1e-9);
        CHECK(r["svg"].toString().contains(">Block<") && r["svg"].toString().contains(">2000<"));
        r = call(api, "render.blueprint", {{"sheet", "a3"}, {"scale", "1:20"}, {"format", "dxf"}}).toObject();
        CHECK(r["sheet"].toString() == "A3" && r["scale"].toString() == "1:20" && r["fits"].toBool());
        CHECK(r["dxf"].toString().contains("SOLID")); // the arrowheads
        const QString pdf = dir.filePath("block.pdf");
        call(api, "render.blueprint", {{"path", pdf}});
        QFile pf(pdf);
        CHECK(pf.open(QIODevice::ReadOnly) && pf.read(5) == "%PDF-");
        CHECK(r["sheets"].toInt() == 1);
        // Bigger than one sheet holds: a page per view in the PDF, a file per sheet in SVG, side by side in DXF.
        const QString big = dir.filePath("big.pdf");
        r = call(api, "render.blueprint", {{"sheet", "A3"}, {"scale", "1:10"}, {"path", big}}).toObject();
        CHECK(r["fits"].toBool() && r["perView"].toBool() && r["sheets"].toInt() == 4 && r["paths"].toArray().size() == 1);
        CHECK(r["names"].toArray().size() == 4 && r["names"].toArray()[0].toString() == "Front view");
        QFile bf(big);
        CHECK(bf.open(QIODevice::ReadOnly));
        const QByteArray pdfBytes = bf.readAll();
        CHECK(pdfBytes.count("/Type /Page\n") + pdfBytes.count("/Type /Page>") + pdfBytes.count("/Type /Page ") >= 4 ||
              QRegularExpression("/Count 4\\b").match(QString::fromLatin1(pdfBytes)).hasMatch());
        r = call(api, "render.blueprint", {{"sheet", "A3"}, {"scale", "1:10"}, {"path", dir.filePath("big.svg")}}).toObject();
        CHECK(r["paths"].toArray().size() == 4 && QFile::exists(dir.filePath("big-4.svg")) && !QFile::exists(dir.filePath("big.svg")));
        r = call(api, "render.blueprint", {{"sheet", "A3"}, {"scale", "1:10"}}).toObject();
        CHECK(r["svgSheets"].toArray().size() == 4 && r["svg"].toString() == r["svgSheets"].toArray()[0].toString());
        r = call(api, "render.blueprint", {{"layout", "perView"}}).toObject();
        CHECK(r["perView"].toBool() && r["sheets"].toInt() == 4);
        CHECK(call(api, "render.blueprint", {{"sheet", "A3"}, {"scale", "1:10"}, {"layout", "single"}}).toObject()["fits"].toBool() == false);
        CHECK(call(api, "render.blueprint", {{"layout", "many"}}, &err).isNull() && err.contains("perView"));
        CHECK(call(api, "render.blueprint", {{"sheet", "B5"}}, &err).isNull() && err.contains("A4"));
        CHECK(call(api, "render.blueprint", {{"scale", "fifty"}}, &err).isNull() && err.contains("scale"));
        // Only the selection: one face of the box seen from above.
        for (Id fi = 0; fi < (Id)d.mesh().faces.size(); ++fi)
            if (d.mesh().faces[fi].alive && d.mesh().faces[fi].normal.x > 0.99) d.selection.faces.insert(fi);
        r = call(api, "render.vector", {{"view", "right"}, {"selection", true}, {"segmentsOnly", true}}).toObject();
        CHECK(r["visible"].toInt() == 4);
        CHECK(std::fabs(r["bounds"].toArray()[2].toDouble() - r["bounds"].toArray()[0].toDouble() - 2) < 1e-9);
    }

    {   // the Animator's timeline: a turn by the API replayed exactly (270 degrees, about its own point)
        Document d;
        Api api(d);
        const int f = call(api, "mesh.polygon", square()).toObject()["faces"].toArray()[0].toInt();
        const int inst = call(api, "component.make", {{"faces", QJsonArray{f}}, {"name", "Door"}}).toInt(-1);
        CHECK(inst >= 0);
        call(api, "timeline.set", {{"fps", 30}, {"length", 60}});
        const int layer = call(api, "timeline.layer", {{"instance", inst}, {"name", "Door"}}).toInt(-1);
        CHECK(layer == 0);
        call(api, "instance.transform", {{"id", inst}, {"rotate", QJsonObject{{"axis", pt(0, 0, 1)}, {"angle", 270}, {"origin", pt(0, 1, 0)}}}});
        const QJsonObject k = call(api, "timeline.key", {{"layer", layer}, {"frame", 31}, {"easing", "linear"}}).toObject();
        CHECK(k["transition"].toString() == "precise" && k["turns"].toArray().size() == 1);
        CHECK(std::fabs(k["turns"].toArray()[0].toObject()["angle"].toDouble() - 270) < 1e-9);
        // Half way: 135 degrees round (the instance's origin, 1 m from the hinge, at -90 degrees at the start).
        const QJsonArray m = call(api, "timeline.pose", {{"frame", 16}}).toArray()[0].toObject()["transform"].toArray();
        CHECK(m.size() == 16);
        const double ox = m.size() == 16 ? m[12].toDouble() : 0, oy = m.size() == 16 ? m[13].toDouble() - 1 : 0;
        CHECK(std::fabs(std::atan2(oy, ox) * 180 / kPi - 45) < 1e-6 && std::fabs(std::hypot(ox, oy) - 1) < 1e-9);
        // smooth: the other way round (45 degrees back).
        call(api, "timeline.span", {{"layer", layer}, {"frame", 1}, {"transition", "smooth"}});
        const QJsonArray s2 = call(api, "timeline.pose", {{"frame", 16}}).toArray()[0].toObject()["transform"].toArray();
        CHECK(s2.size() == 16 && std::fabs(std::atan2(s2[1].toDouble(), s2[0].toDouble()) * 180 / kPi + 45) < 1e-6);
        QString err;
        call(api, "timeline.span", {{"layer", layer}, {"frame", 1}, {"easing", "sideways"}}, &err);
        CHECK(!err.isEmpty());
        const QJsonObject tl = call(api, "timeline.get").toObject();
        CHECK(tl["layers"].toArray().size() == 1 && tl["layers"].toArray()[0].toObject()["keys"].toArray().size() == 2);
        // Saved and opened again: the turn, the transition and the easing stay.
        call(api, "timeline.span", {{"layer", layer}, {"frame", 1}, {"transition", "precise"}, {"easing", "inOut"}});
        const QString path = dir.filePath("anim.scena");
        call(api, "doc.save", {{"path", path}});
        Document e;
        Api api2(e);
        call(api2, "doc.open", {{"path", path}});
        const QJsonArray keys = call(api2, "timeline.get").toObject()["layers"].toArray()[0].toObject()["keys"].toArray();
        CHECK(keys.size() == 2 && keys[0].toObject()["easing"].toString() == "inOut" && keys[0].toObject()["transition"].toString() == "precise");
        CHECK(keys.size() == 2 && std::fabs(keys[1].toObject()["turns"].toArray()[0].toObject()["angle"].toDouble() - 270) < 1e-9);
        // The snippet in examples/animation/README.md, as it is written there.
        Document g;
        Api api3(g);
        call(api3, "mesh.polygon", square());
        const QString code = QStringLiteral(
            "var i = forma.component.make({faces: forma.mesh.get({}).faces.map(function (f) { return f.id; }), name: \"Door\"});\n"
            "var layer = forma.timeline.layer({instance: i, name: \"Door\"});\n"
            "forma.instance.transform({id: i, rotate: {axis: [0, 0, 1], angle: 270, origin: [0, 0, 0]}});\n"
            "forma.timeline.key({layer: layer, frame: 49, easing: \"inOut\"});\n"
            "forma.timeline.pose({frame: 25});\n");
        QString jsErr;
        const QJsonValue posed = call(api3, "script.eval", {{"code", code}}, &jsErr);
        if (!jsErr.isEmpty()) std::printf("  (script.eval: %s)\n", qPrintable(jsErr));
        CHECK(jsErr.isEmpty() && g.state.timeline.layers.size() == 1 && g.state.timeline.layers[0].keys.size() == 2);
        if (g.state.timeline.layers.size() == 1) {
            const Mat4& x = g.state.instances[g.state.timeline.layers[0].target].xf;
            CHECK(std::fabs(std::atan2(x.at(1, 0), x.at(0, 0)) * 180 / kPi - 135) < 1e-6);
        }
        (void)posed;
    }

    {   // machines made of the model's parts
        Document g;
        Api m(g);
        const QString code = QStringLiteral(
            "const cog = forma.primitive.add({kind: 'cylinder', radius: 0.0125, height: 0.005, segments: 48, component: 'Cog', translate: [0, 0.2, 0]});\n"
            "const rod = forma.primitive.add({kind: 'cylinder', radius: 0.0035, height: 0.052, component: 'Rod', translate: [0.016, 0.2, -0.0235]});\n"
            "forma.gear.fromParts({instances: [cog, rod], module: 0.0005, backlash: 0.00005});\n"
            "const wheel = forma.primitive.add({kind: 'cylinder', radius: 0.015, height: 0.006, segments: 48, component: 'Wheel', translate: [0, 0.4, -0.003]});\n"
            "const worm = forma.primitive.add({kind: 'cylinder', radius: 0.005, height: 0.04, segments: 32, component: 'Worm',\n"
            "    rotate: {axis: [0, 1, 0], angle: 90}, translate: [-0.02, 0.42, 0]});\n"
            "forma.gear.fromParts({instances: [wheel, worm], module: 0.001});\n"
            "forma.mechanism.set({axes: [{instance: cog}, {instance: rod}, {instance: wheel, axis: [0, 0, 1]}, {instance: worm, axis: [1, 0, 0]}, {name: 'nut', slides: true, mass: 0.05, axis: [1, 0, 0]}],\n"
            "    screws: [{screw: 3, nut: 'nut', lead: 0.002, radius: 0.004}],\n"
            "    drives: [{axis: 0, rpm: 60, ramp: 0.05}, {axis: 3, rpm: 600, ramp: 0.05}], duration: 0.5});\n");
        QString e;
        call(m, "script.eval", {{"code", code}}, &e);
        if (!e.isEmpty()) std::printf("  (%s)\n", qPrintable(e));
        CHECK(e.isEmpty());
        const QJsonObject r = call(m, "mechanism.simulate").toObject();
        const QJsonArray axes = r["axes"].toArray(), meshes = r["meshes"].toArray();
        CHECK(r["complete"].toBool() && axes.size() == 5 && meshes.size() == 3);   // (gears, worm, screw: nothing else meshes)
        if (axes.size() == 5 && meshes.size() == 3) {
            // a mean over the last half: the teeth make it ripple
            auto mean = [&](int i) {
                const QJsonArray v = axes[i].toObject()["v"].toArray();
                double s = 0;
                for (int k = v.size() / 2; k < v.size(); ++k) s += v[k].toDouble();
                return s / (v.size() - v.size() / 2);
            };
            CHECK(std::fabs(mean(1) / mean(0) + 50.0 / 14) < 0.02);
            // the right-hand worm along +X, turning forwards, draws the wheel's rim at +Y back to -X: the wheel turns forwards about Z
            CHECK(std::fabs(mean(2) / mean(3) - 1.0 / 30) < 1e-3);
            CHECK(std::fabs(mean(4) / mean(3) + 0.002 / (2 * kPi)) < 1e-5);   // and a nut on it back too
            // a 25 mm steel disc, 5 mm thick: about m r^2 / 2
            const double I = 7850 * kPi * std::pow(0.0125, 4) / 2 * 0.005;
            CHECK(std::fabs(axes[0].toObject()["inertia"].toDouble() / I - 1) < 0.05);
        }
        const QJsonValue moved = call(m, "mechanism.animate", {{"slow", 4}}, &e);
        CHECK(e.isEmpty() && moved.toArray().size() == 4 && g.state.timeline.layers.size() == 4);
        if (g.state.timeline.layers.size() == 4) CHECK(g.state.timeline.layers[0].keys.size() == 49);   // (2 s at 24 frames)
        call(m, "mechanism.simulate", {{"axes", QJsonArray{QJsonObject{{"slides", true}}}}, {"screws", QJsonArray()}, {"drives", QJsonArray()}}, &e);
        CHECK(e.contains("mass"));
        const QJsonObject f = call(m, "ballistics.flight", {{"speed", 50}, {"elevation", 45}, {"drag", "constant"}, {"cd", 0}}).toObject();
        CHECK(std::fabs(f["range"].toDouble() - 2500 / 9.80665) < 1e-3);
        CHECK(call(m, "joint.bolted", {{"size", "M6"}, {"grip", 0.02}, {"torque", 10}}).toObject()["preload"].toDouble() > 7000);
        CHECK(call(m, "spring.coil", {{"wire", 0.001}, {"diameter", 0.008}, {"coils", 8}, {"free", 0.03}}).toObject()["rate"].toDouble() > 2000);
    }

    {   // solid.*
        Document sd;
        Api s(sd);
        QString e;
        const int a = call(s, "primitive.add", {{"kind", "box"}, {"component", "A"}}).toInt(-1);
        const int b = call(s, "primitive.add", {{"kind", "box"}, {"component", "B"}, {"translate", pt(0.25, 0.25, 0.25)}}).toInt(-1);
        const QJsonObject whole = call(s, "solid.check", {{"id", a}}).toObject();
        const double v = whole["volume"].toDouble();
        CHECK(whole["solid"].toBool() && whole["closed"].toBool() && v > 0);
        const QJsonArray left = call(s, "solid.trim", {{"first", a}, {"second", b}}, &e).toArray();
        CHECK(e.isEmpty() && left.size() == 1 && call(s, "instance.list").toArray().size() == 2);
        const double cut = call(s, "solid.check", {{"id", b}}).toObject()["volume"].toDouble();
        CHECK(cut > 0 && cut < v);
        CHECK(call(s, "history.undo").toBool() && std::fabs(call(s, "solid.check", {{"id", b}}).toObject()["volume"].toDouble() - v) < 1e-9);
        call(s, "solid.union", {{"first", a}, {"second", b}}, &e);
        CHECK(e.isEmpty() && call(s, "instance.list").toArray().size() == 1);
        call(s, "solid.union", {{"first", a}, {"second", b}}, &e);
        CHECK(!e.isEmpty());
    }

    std::printf("%d passed, %d failed\n", g_passed, g_failed);
    return g_failed ? 1 : 0;
}
