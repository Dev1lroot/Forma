// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - the command API (see Api.h and API.md).
#include "Api.h"

#include "core/Blueprint.h"
#include "core/TextureMapping.h"
#include "core/Components.h"
#include "core/GearAdapt.h"
#include "io/GearTag.h"
#include "core/Primitives.h"
#include "core/RobustSolids.h"
#include "core/Solids.h"
#include "core/Stairs.h"
#include "io/Checkpoints.h"
#include "io/DrawingExport.h"
#include "io/GltfExport.h"
#include "io/ImageUtil.h"
#include "io/Measure.h"
#include "io/MechanismIo.h"
#include "io/NativeFormat.h"
#include "io/ObjIO.h"
#include "io/StlExport.h"

#include <QBuffer>
#include <QDate>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJSEngine>
#include <QJsonArray>
#include <QJsonDocument>

#include <algorithm>
#include <cmath>
#include <memory>

namespace forma {

namespace {

// ---- JSON <-> model values ------------------------------------------------------------------------------------

bool toVec(const QJsonValue& v, Vec3& out) {
    const QJsonArray a = v.toArray();
    if (a.size() != 3) return false;
    for (const auto& x : a)
        if (!x.isDouble()) return false;
    out = Vec3(a[0].toDouble(), a[1].toDouble(), a[2].toDouble());
    return std::isfinite(out.x) && std::isfinite(out.y) && std::isfinite(out.z);
}

QJsonArray fromVec(const Vec3& v) { return {v.x, v.y, v.z}; }

QJsonArray fromMat(const Mat4& m) {
    QJsonArray a;
    for (double x : m.m) a.append(x);
    return a;
}

bool toIds(const QJsonValue& v, std::set<Id>& out) {
    if (v.isUndefined() || v.isNull()) return true;
    if (!v.isArray()) return false;
    for (const auto& x : v.toArray()) {
        if (!x.isDouble()) return false;
        out.insert((Id)x.toInt());
    }
    return true;
}

// Make Gears from Selected (core/GearAdapt.h): options and the plan, as JSON.
// Stairs' parameters by name; the lengths in meters, the angles in degrees.
constexpr const char* kStairParams =
    "kind?: straight|quarter|half|open|spiral|helical, standard?: (stairs.standards), rise?, width?, risers?, going?, run?, topTread?, turn?: "
    "landing|winders, right?, flights?, firstFlight?, landing?, well?, winders?, innerRadius?, sweep?, segments?, build?: "
    "solid|slab|stringers|floating, slab?, tread?, nosing?, closedRisers?, stringer?, rail?: none|handrail|balusters|panel, railLeft?, "
    "railRight?, railHeight?, roundRail?, post?, baluster?, balusterGap?, name?, material?";
bool stairOptions(const QJsonObject& p, StairParams& s, QString* err) {
    auto choice = [&](const char* key, std::initializer_list<const char*> names, auto& out) {
        if (!p.contains(QLatin1String(key))) return true;
        int i = 0;
        for (const char* n : names) {
            if (p[QLatin1String(key)].toString() == QLatin1String(n)) return out = std::remove_reference_t<decltype(out)>(i), true;
            ++i;
        }
        QStringList all;
        for (const char* n : names) all << QString::fromLatin1(n);
        *err = QStringLiteral("%1: one of %2").arg(QString::fromLatin1(key), all.join(QStringLiteral(", ")));
        return false;
    };
    if (!choice("kind", {"straight", "quarter", "half", "open", "spiral", "helical"}, s.kind) || !choice("turn", {"landing", "winders"}, s.turn) ||
        !choice("build", {"solid", "slab", "stringers", "floating"}, s.build) || !choice("rail", {"none", "handrail", "balusters", "panel"}, s.rail))
        return false;
    if (s.kind == StairKind::Spiral) s.innerRadius = 0.06;
    if (p.contains("standard") && (s.standard = stairStandardIndex(p["standard"].toString().toStdString())) < 0)
        return *err = "standard: an id of stairs.standards", false;
    for (const auto& [key, v] : std::initializer_list<std::pair<const char*, double*>>{
             {"rise", &s.rise}, {"width", &s.width}, {"going", &s.going}, {"run", &s.run}, {"landing", &s.landing}, {"well", &s.well},
             {"innerRadius", &s.innerRadius}, {"sweep", &s.sweep}, {"slab", &s.slab}, {"tread", &s.tread}, {"nosing", &s.nosing},
             {"stringer", &s.stringer}, {"railHeight", &s.railHeight}, {"post", &s.post}, {"baluster", &s.baluster}, {"balusterGap", &s.balusterGap}})
        *v = p[QLatin1String(key)].toDouble(*v);
    for (const auto& [key, v] : std::initializer_list<std::pair<const char*, int*>>{
             {"risers", &s.risers}, {"flights", &s.flights}, {"firstFlight", &s.firstFlight}, {"winders", &s.winders}, {"segments", &s.segments}})
        *v = p[QLatin1String(key)].toInt(*v);
    for (const auto& [key, v] : std::initializer_list<std::pair<const char*, bool*>>{
             {"topTread", &s.topTread}, {"right", &s.right}, {"closedRisers", &s.closedRisers}, {"railLeft", &s.railLeft}, {"railRight", &s.railRight}, {"roundRail", &s.roundRail}})
        *v = p[QLatin1String(key)].toBool(*v);
    return true;
}
QJsonObject stairJson(const StairInfo& i) {
    QJsonArray issues, flights;
    for (const std::string& s : i.issues) issues.append(QString::fromStdString(s));
    for (int n : i.flights) flights.append(n);
    return {{"risers", i.risers}, {"treads", i.treads}, {"riser", i.riser}, {"going", i.going}, {"pitch", i.pitch}, {"sweep", i.sweep}, {"headroom", i.headroom},
            {"flights", flights}, {"size", QJsonArray{i.size.x, i.size.y, i.size.z}}, {"issues", issues}};
}

bool gearOptions(const QJsonObject& p, const Document& d, std::set<Id>& insts, GearUpOptions& o, QString* err) {
    if (!toIds(p["instances"], insts)) return *err = "instances: an array of ids", false;
    if (insts.empty()) insts = d.selection.instances;
    o.module = p["module"].toDouble(0);
    o.depth = p["depth"].toDouble(1);
    o.wholeLength = p["wholeLength"].toBool(false);
    o.pressureAngle = p["pressureAngle"].toDouble(20);
    o.backlash = p["backlash"].toDouble(0);
    o.flankSteps = p["flankSteps"].toInt(6);
    o.reach = p["reach"].toDouble(0.3);
    o.helixAngle = p["helix"].toDouble(0);
    o.wormStarts = p["wormStarts"].toInt(1);
    o.leftHand = p["leftHand"].toBool(false);
    o.leadPitch = p["leadPitch"].toDouble(0);
    o.leadStarts = p["leadStarts"].toInt(1);
    // roles: {"<instance id>": "worm" | "wheel" | "leadscrew" | "gear" | "leave" | "auto"}
    const QJsonObject roles = p["roles"].toObject();
    for (auto it = roles.begin(); it != roles.end(); ++it) {
        bool ok = false;
        const Id i = it.key().toInt(&ok);
        GearRole r;
        if (!ok || !gearRoleFromName(it.value().toString().toStdString(), r))
            return *err = "roles: {\"<instance id>\": \"auto\"|\"gear\"|\"worm\"|\"wheel\"|\"leadscrew\"|\"leave\"}", false;
        o.roles[i] = r;
    }
    return true;
}

QJsonObject gearPlanJson(const GearUpPlan& plan) {
    QJsonArray parts, notes, fitting, possible;
    for (const GearUpPart& P : plan.parts) {
        QJsonObject o{{"instance", P.instance}, {"name", QString::fromStdString(P.name)}};
        if (!P.round) o["skipped"] = QString::fromStdString(P.why);
        else if (P.role == GearRole::Leave && P.group < 0)
            o["skipped"] = P.asked == GearRole::Leave ? QStringLiteral("left as asked") : QStringLiteral("touches none of the others");
        else {
            QJsonArray bands;
            for (const GearUpBand& b : P.bands) {
                QJsonObject j{{"from", b.z0}, {"to", b.z1}, {"kind", b.worm ? "worm" : "teeth"}};
                if (!b.worm) j["helix"] = b.helix;
                bands.append(j);
            }
            o["role"] = gearRoleName(P.role);
            o["teeth"] = P.teeth;
            if (P.starts) {
                o["starts"] = P.starts;
                o["pitch"] = P.pitch;
                o["lead"] = P.lead;
            }
            if (P.role == GearRole::Worm) o["leadAngle"] = P.leadAngle;
            o["pitchDiameter"] = 2 * P.pitchRadius;
            o["group"] = P.group;
            o["staysPut"] = P.anchor;
            o["speed"] = P.speed;
            o["moved"] = fromVec(P.move);
            o["turned"] = P.turn;
            o["teethAlong"] = bands; // in its component's length; teeth and worm threads (a lead screw: thread elsewhere)
        }
        parts.append(o);
    }
    for (const std::string& n : plan.notes) notes.append(QString::fromStdString(n));
    for (double m : plan.fitting) fitting.append(m);
    for (double m : plan.possible) possible.append(m);
    return {{"module", plan.module}, {"parts", parts}, {"notes", notes}, {"fitting", fitting}, {"possible", possible}};
}

QJsonArray fromIds(const std::set<Id>& s) {
    QJsonArray a;
    for (Id i : s) a.append(i);
    return a;
}

bool toColor(const QJsonValue& v, Color& out) {
    if (v.isString()) {
        QString s = v.toString().trimmed();
        if (s.startsWith('#')) s.remove(0, 1);
        if (s.size() != 6 && s.size() != 8) return false;
        bool ok = true;
        const uint x = s.toUInt(&ok, 16);
        if (!ok) return false;
        if (s.size() == 6) out = Color::rgb8((x >> 16) & 255, (x >> 8) & 255, x & 255);
        else out = Color::rgb8((x >> 24) & 255, (x >> 16) & 255, (x >> 8) & 255, x & 255);
        return true;
    }
    const QJsonArray a = v.toArray();
    if (a.size() < 3 || a.size() > 4) return false;
    out = Color((float)a[0].toDouble(), (float)a[1].toDouble(), (float)a[2].toDouble(), a.size() == 4 ? (float)a[3].toDouble() : 1.f);
    return true;
}

// A transform from {matrix:[16]} or any of {translate:[x,y,z], rotate:{axis, angle (degrees), origin}, scale: s | [sx,sy,sz]
// (about "origin", default 0)}, applied scale, then rotate, then translate.
bool toTransform(const QJsonObject& p, Mat4& out, QString* err) {
    if (p.contains("matrix")) {
        const QJsonArray a = p["matrix"].toArray();
        if (a.size() != 16) return *err = "matrix: 16 numbers, column-major", false;
        for (int i = 0; i < 16; ++i) out.m[i] = a[i].toDouble();
        return true;
    }
    Mat4 m;   // identity
    Vec3 origin;
    if (p.contains("origin") && !toVec(p["origin"], origin)) return *err = "origin: [x,y,z]", false;
    if (p.contains("scale")) {
        Vec3 s;
        if (p["scale"].isDouble()) s = Vec3(1, 1, 1) * p["scale"].toDouble();
        else if (!toVec(p["scale"], s)) return *err = "scale: a number or [sx,sy,sz]", false;
        m = Mat4::translation(origin) * Mat4::scale(s) * Mat4::translation(-origin) * m;
    }
    if (p.contains("rotate")) {
        const QJsonObject r = p["rotate"].toObject();
        Vec3 axis(0, 0, 1), o = origin;
        if (r.contains("axis") && !toVec(r["axis"], axis)) return *err = "rotate.axis: [x,y,z]", false;
        if (r.contains("origin") && !toVec(r["origin"], o)) return *err = "rotate.origin: [x,y,z]", false;
        if (axis.length() < 1e-12) return *err = "rotate.axis: not zero", false;
        const double deg = r["angle"].toDouble();
        m = Mat4::translation(o) * Mat4::rotation(axis.normalized(), deg * kPi / 180) * Mat4::translation(-o) * m;
    }
    if (p.contains("translate")) {
        Vec3 t;
        if (!toVec(p["translate"], t)) return *err = "translate: [x,y,z]", false;
        m = Mat4::translation(t) * m;
    }
    out = m;
    return true;
}

QJsonObject faceJson(const Mesh& m, Id f) {
    const Face& F = m.faces[f];
    QJsonObject o;
    o["id"] = f;
    QJsonArray outer;
    for (Id v : F.outer) outer.append(v);
    o["outer"] = outer;
    if (!F.holes.empty()) {
        QJsonArray holes;
        for (const auto& h : F.holes) {
            QJsonArray a;
            for (Id v : h) a.append(v);
            holes.append(a);
        }
        o["holes"] = holes;
    }
    o["normal"] = fromVec(F.normal);
    o["material"] = F.front.material;
    if (F.back.material != kNone) o["backMaterial"] = F.back.material;
    if (F.hidden) o["hidden"] = true;
    return o;
}

std::set<Id> aliveFaces(const Mesh& m) {
    std::set<Id> s;
    for (Id f = 0; f < (Id)m.faces.size(); ++f)
        if (m.faces[f].alive) s.insert(f);
    return s;
}
template <class T>
std::set<Id> newIds(const std::set<Id>& before, const std::set<Id>& after) {
    std::set<Id> s;
    for (Id i : after)
        if (!before.count(i)) s.insert(i);
    return s;
}

bool validFace(const Mesh& m, Id f) { return f >= 0 && f < (Id)m.faces.size() && m.faces[f].alive; }
bool validEdge(const Mesh& m, Id e) { return e >= 0 && e < (Id)m.edges.size() && m.edges[e].alive; }
bool validVert(const Mesh& m, Id v) { return v >= 0 && v < (Id)m.vertices.size() && m.vertices[v].alive; }
bool validInstance(const ModelState& st, Id i) { return i >= 0 && i < (Id)st.instances.size() && st.instances[i].alive; }

// The vertices a {verts, faces, edges, all} parameter set means.
bool vertsOf(const Mesh& m, const QJsonObject& p, std::set<Id>& out, QString* err) {
    std::set<Id> vs, fs, es;
    if (!toIds(p["verts"], vs) || !toIds(p["faces"], fs) || !toIds(p["edges"], es)) return *err = "verts/faces/edges: arrays of ids", false;
    if (p["all"].toBool()) {
        for (Id v = 0; v < (Id)m.vertices.size(); ++v)
            if (m.vertices[v].alive) out.insert(v);
        return true;
    }
    for (Id v : vs) {
        if (!validVert(m, v)) return *err = QString("no vertex %1").arg(v), false;
        out.insert(v);
    }
    for (Id f : fs) {
        if (!validFace(m, f)) return *err = QString("no face %1").arg(f), false;
        for (Id v : m.faceVertices(f)) out.insert(v);
    }
    for (Id e : es) {
        if (!validEdge(m, e)) return *err = QString("no edge %1").arg(e), false;
        out.insert(m.edges[e].v[0]);
        out.insert(m.edges[e].v[1]);
    }
    return true;
}

Id materialRef(const Document& d, const QJsonValue& v) {
    if (v.isNull() || v.isUndefined()) return kNone;
    if (v.isDouble()) {
        const Id i = v.toInt();
        return d.material(i) ? i : -2;
    }
    const std::string name = v.toString().toStdString();
    for (Id i = 0; i < (Id)d.state.materials.size(); ++i)
        if (d.state.materials[i].name == name) return i;
    return -2;
}

bool primitiveKind(const QString& name, PrimitiveKind& out) {
    for (int k = 0; k < kPrimitiveKindCount; ++k) {
        QString n = QString::fromLatin1(primitiveName((PrimitiveKind)k)).toLower().remove(' ');
        if (n == name.toLower().remove(' ').remove('_').remove('-')) return out = (PrimitiveKind)k, true;
    }
    return false;
}

QJsonObject instanceJson(const ModelState& st, Id i) {
    const Instance& I = st.instances[i];
    QJsonObject o;
    o["id"] = i;
    o["component"] = I.def;
    o["name"] = QString::fromStdString(hasDefinition(st, i) ? st.defs[I.def].name : instanceName(st, i));
    if (I.entity.isEntity()) o["class"] = QString::fromStdString(I.entity.classname);
    if (isPointInstance(st, i)) o["point"] = true;   // (no component: "component" is -1)
    o["transform"] = fromMat(I.xf);
    o["parent"] = I.parent;
    if (I.hidden) o["hidden"] = true;
    if (I.locked) o["locked"] = true;
    Vec3 mn, mx;
    if (instanceBounds(st, i, mn, mx)) o["bounds"] = QJsonArray{fromVec(mn), fromVec(mx)};
    return o;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------

Api::Api(Document& doc) : doc_(doc) { addBuiltins(); }
Api::~Api() = default;

void Api::add(const QString& name, Method m) { methods_[name] = std::move(m); }

QStringList Api::names() const {
    QStringList out;
    for (const auto& [n, m] : methods_) out << n;
    return out;
}

QJsonValue Api::call(const QString& method, const QJsonObject& params, QString* error) {
    QString dummy;
    if (!error) error = &dummy;
    error->clear();
    auto it = methods_.find(method);
    if (it == methods_.end()) {
        *error = QStringLiteral("unknown method \"%1\" (api.help lists them)").arg(method);
        return {};
    }
    const Method& m = it->second;
    if (remote_ && m.files) {
        *error = QStringLiteral("%1 works with files on the host: not for remote callers").arg(method);
        return {};
    }
    if (!m.edits) return m.fn(params, error);
    if (doc_.posing()) doc_.exitPose();
    doc_.beginOp(("API: " + method).toStdString());
    QJsonValue r;
    try {
        r = m.fn(params, error);
    } catch (const std::exception& e) {
        *error = QStringLiteral("%1 failed: %2").arg(method, QString::fromUtf8(e.what()));
    }
    if (!error->isEmpty()) {
        doc_.cancelOp();
        return {};
    }
    doc_.commitOp();
    if (onEdited) onEdited(method);
    return r;
}

void Api::cancelOps(int n) {
    if (n <= 0 || explicitOps_ <= 0) return;
    for (; n > 0 && explicitOps_ > 0; --n) {
        --explicitOps_;
        doc_.cancelOp();
    }
    if (onEdited) onEdited("op.cancel");
}

QJsonObject Api::handle(const QJsonObject& req) {
    QJsonObject out;
    if (req.contains("id")) out["id"] = req["id"];
    QString err;
    const QJsonValue r = call(req["method"].toString(), req["params"].toObject(), &err);
    if (!err.isEmpty()) out["error"] = err;
    else out["result"] = r.isUndefined() ? QJsonValue(QJsonValue::Null) : r;
    return out;
}

// ---- script.eval -----------------------------------------------------------------------------------------------

namespace {
// What scripts see as `forma`: forma.call(method, params) and, per namespace, forma.mesh.polygon(params) ...
class ScriptBridge : public QObject {
    Q_OBJECT
public:
    ScriptBridge(Api& api, QJSEngine& js) : api_(api), js_(js) {}
    Q_INVOKABLE QJSValue call(const QString& method, const QJSValue& params) {
        const QJsonObject p = QJsonObject::fromVariantMap(params.toVariant().toMap());
        QString err;
        if (method.startsWith("script.")) err = "scripts cannot run scripts";
        const QJsonValue r = err.isEmpty() ? api_.call(method, p, &err) : QJsonValue();
        if (!err.isEmpty()) {
            js_.throwError(method + ": " + err);
            return {};
        }
        return js_.toScriptValue(r.toVariant());
    }
    Q_INVOKABLE void log(const QString& s) { out << s; }
    QStringList out;

private:
    Api& api_;
    QJSEngine& js_;
};
} // namespace

QJsonValue Api::evalScript(const QString& code, QString* error) {
    QJSEngine js;
    js.installExtensions(QJSEngine::ConsoleExtension);
    ScriptBridge bridge(*this, js);
    QJSValue forma = js.newQObject(&bridge);
    js.globalObject().setProperty("__forma", forma);
    // forma.<ns>.<fn>(params) proxies for every method; log(...) collects output for the answer.
    QStringList ns;
    QString setup = "var forma = { call: function (m, p) { return __forma.call(m, p || {}); } };\n"
                    "function log() { __forma.log(Array.prototype.map.call(arguments, function (a) {"
                    " return typeof a === 'string' ? a : JSON.stringify(a); }).join(' ')); }\n";
    for (const auto& [name, m] : methods_) {
        const int dot = name.indexOf('.');
        if (dot < 0 || name.startsWith("script.")) continue;
        const QString n = name.left(dot), f = name.mid(dot + 1);
        if (!ns.contains(n)) {
            ns << n;
            setup += QStringLiteral("forma[\"%1\"] = {};\n").arg(n);
        }
        setup += QStringLiteral("forma[\"%1\"][\"%2\"] = function (p) { return forma.call(\"%3\", p); };\n").arg(n, f, name);
    }
    js.evaluate(setup);
    const QJSValue r = js.evaluate(code, QStringLiteral("script"));
    if (r.isError()) {
        *error = QStringLiteral("%1 (line %2)").arg(r.toString()).arg(r.property("lineNumber").toInt());
        return {};
    }
    QJsonObject out;
    const QVariant v = r.toVariant();
    out["value"] = r.isUndefined() ? QJsonValue(QJsonValue::Null) : QJsonValue::fromVariant(v);
    out["log"] = QJsonArray::fromStringList(bridge.out);
    return out;
}

// ---- the methods -----------------------------------------------------------------------------------------------

void Api::addBuiltins() {
    Document& d = doc_;
    auto ro = [this](const QString& n, const QString& params, const QString& doc, Fn fn) { add(n, {params, doc, false, std::move(fn)}); };
    auto files = [this](const QString& n) { methods_[n].files = true; };
    auto ed = [this](const QString& n, const QString& params, const QString& doc, Fn fn) { add(n, {params, doc, true, std::move(fn)}); };

    // -- api
    ro("api.help", "{}", "Every method: its parameters and what it does.", [this](const QJsonObject&, QString*) {
        QJsonArray a;
        for (const auto& [n, m] : methods_)
            a.append(QJsonObject{{"method", n}, {"params", m.params}, {"doc", m.doc}, {"edits", m.edits}});
        return QJsonValue(a);
    });
    ro("api.version", "{}", "Protocol version and the application's version.", [](const QJsonObject&, QString*) {
        return QJsonValue(QJsonObject{{"protocol", 1}, {"app", "Forma"}});
    });

    // -- doc
    ro("doc.info", "{}", "Counts, file, units, the component open for editing and the undo history.", [&d](const QJsonObject&, QString*) {
        const Mesh& m = d.mesh();
        int defs = 0, insts = 0;
        for (const auto& I : d.state.instances) insts += I.alive;
        defs = (int)d.state.defs.size();
        QJsonObject o{{"file", QString::fromStdString(d.filePath)},
                      {"modified", d.modified},
                      {"vertices", m.aliveVertexCount()},
                      {"edges", m.aliveEdgeCount()},
                      {"faces", m.aliveFaceCount()},
                      {"components", defs},
                      {"instances", insts},
                      {"materials", (int)d.state.materials.size()},
                      {"editing", d.state.editing},
                      {"undo", QString::fromStdString(d.undoName())},
                      {"redo", QString::fromStdString(d.redoName())},
                      {"posing", d.posing()}};
        Vec3 mn, mx;
        bool any = false;
        modelBounds(d.state, mn, mx, any);
        if (any) o["bounds"] = QJsonArray{fromVec(mn), fromVec(mx)};
        return QJsonValue(o);
    });
    ed("doc.new", "{}", "Empties the model (one undo step: undo brings it back).", [&d](const QJsonObject&, QString*) {
        d.state = ModelState();
        d.selection.clear();
        ++d.materialsRevision;
        return QJsonValue(true);
    });
    ed("doc.open", "{path, password?}", "Replaces the model by a .forma/.scena file (undoable); password: a protected scene's.", [&d](const QJsonObject& p, QString* err) {
        Document tmp;
        QString e;
        const QString path = p["path"].toString();
        SceneAccess access;
        access.password = p["password"].toString();
        if (!loadNative(tmp, path, nullptr, &e, &access)) return *err = e.isEmpty() ? "cannot open " + path : e, QJsonValue();
        d.state = std::move(tmp.state);
        d.selection.clear();
        d.filePath = path.toStdString();
        d.seal = tmp.seal;
        ++d.materialsRevision;
        return QJsonValue(true);
    });
    ro("doc.save", "{path?}", "Saves as .scena (to its own file when no path is given), protected if the model is (doc.protect).", [&d](const QJsonObject& p, QString* err) {
        QString path = p["path"].toString();
        if (path.isEmpty()) path = QString::fromStdString(d.filePath);
        if (path.isEmpty()) return *err = "no path, and the model has no file yet", QJsonValue();
        QString e;
        if (!saveNative(d, path, {}, &e)) return *err = e.isEmpty() ? "cannot save " + path : e, QJsonValue();
        d.filePath = path.toStdString();
        d.modified = false;
        return QJsonValue(path);
    });
    ro("doc.protect", "{password: text|null}", "The model's file is encrypted with this password when saved from now on (null: no more). "
       "It cannot be opened without it: a forgotten password is the end of the file.", [&d](const QJsonObject& p, QString* err) {
        if (p["password"].isNull()) {
            d.seal.reset();
        } else {
            const SceneKeyPtr key = makeSceneKey(p["password"].toString(), err);
            if (!key) return QJsonValue();
            d.seal = key;
        }
        d.modified = true;
        return QJsonValue(d.seal != nullptr);
    });
    ro("doc.export", "{path, scale?}", "Exports by extension: .obj .gltf .glb .stl (STL scale: units a meter, default 1000).",
       [&d](const QJsonObject& p, QString* err) {
           const QString path = p["path"].toString(), ext = QFileInfo(path).suffix().toLower();
           QString e;
           bool ok = false;
           if (ext == "obj") ok = exportObj(d, path, {}, &e);
           else if (ext == "gltf" || ext == "glb") ok = exportGltf(d, path, &e);
           else if (ext == "stl") ok = exportStl(d, path, p["scale"].toDouble(1000), &e);
           else return *err = "export: .obj, .gltf, .glb or .stl", QJsonValue();
           if (!ok) return *err = e.isEmpty() ? "cannot write " + path : e, QJsonValue();
           return QJsonValue(path);
       });
    ed("doc.import", "{path, yUp?=true, scale?=1}", "Imports an .obj into the model being edited; answers the face count.",
       [&d](const QJsonObject& p, QString* err) {
           QString e;
           const int n = importObj(d, p["path"].toString(), p["yUp"].toBool(true), p["scale"].toDouble(1.0), &e);
           if (n < 0 || !e.isEmpty()) return *err = e.isEmpty() ? "cannot import" : e, QJsonValue();
           return QJsonValue(n);
       });
    for (const char* n : {"doc.open", "doc.save", "doc.protect", "doc.export", "doc.import"}) files(n);
    // -- render: vector pictures and blueprints (no window needed)
    // The parts to draw: {selection: true} the selection (all when nothing is selected), else the whole model.
    // A drawing's sheets: saved by the path's extension (PDF a page each, DXF side by side, SVG and PNG a file
    // each), else answered: the first sheet in "svg" / "dxf" / "png", all of them in "svgSheets" / "pngSheets".
    auto drawingOut = [this](const std::vector<Drawing>& sheets, const QJsonObject& p, QJsonObject out, QString* err) -> QJsonValue {
        out["sheets"] = (int)sheets.size();
        const QString path = p["path"].toString();
        if (!path.isEmpty()) {
            if (remote()) return *err = "path: not for remote callers (leave it out to get the drawing back)", QJsonValue();
            QString e;
            QStringList written;
            if (!saveDrawings(sheets, path, &e, &written)) return *err = e, QJsonValue();
            out["path"] = written.value(0);
            out["paths"] = QJsonArray::fromStringList(written);
            return out;
        }
        const QString fmt = p["format"].toString("svg").toLower();
        if (fmt == "svg") {
            QJsonArray all;
            for (const Drawing& d : sheets) all.append(QString::fromUtf8(drawingToSvg(d)));
            out["svg"] = all.first();
            if (all.size() > 1) out["svgSheets"] = all;
        } else if (fmt == "dxf") out["dxf"] = QString::fromLatin1(drawingToDxf(sideBySide(sheets)));
        else if (fmt == "png") {
            QJsonArray all;
            for (const Drawing& d : sheets) {
                QByteArray png;
                QBuffer buf(&png);
                buf.open(QIODevice::WriteOnly);
                drawingToImage(d, p["dpi"].toDouble(150) / 25.4).save(&buf, "PNG");
                all.append(QString::fromLatin1(png.toBase64()));
            }
            out["png"] = all.first();
            if (all.size() > 1) out["pngSheets"] = all;
        } else return *err = "format: svg, dxf or png (pdf: give a path)", QJsonValue();
        return out;
    };
    auto ratioOf = [](const QJsonValue& v, double& r) {
        if (v.isUndefined() || v.isNull()) return r = 0, true;
        if (v.isDouble()) return r = v.toDouble(), r > 0;
        const QStringList ab = v.toString().split(':');
        if (ab.size() != 2) return false;
        const double a = ab[0].trimmed().toDouble(), b = ab[1].trimmed().toDouble();
        if (a <= 0 || b <= 0) return false;
        return r = a / b, true;
    };
    ro("render.vector",
       "{view?: front|back|left|right|top|bottom|iso, dir?, up?, hidden?=true, faces?=false, selection?=false, scale?: \"1:50\", "
       "path?, format?: svg|dxf|png, dpi?, segmentsOnly?}",
       "The model's edges in parallel projection, looking along dir (or a named view): visible and hidden (dashed) pieces, "
       "faces filled if asked. Saved by the path's extension (.svg .dxf .pdf .png), else answered as SVG text (or DXF, or base64 PNG; segmentsOnly: neither). "
       "Also answers the segments in metres on the picture (x right, y up).",
       [&d, drawingOut, ratioOf](const QJsonObject& p, QString* err) -> QJsonValue {
           ProjectionOptions po;
           if (p.contains("view")) {
               if (!namedView(p["view"].toString().toStdString(), po.dir, po.up))
                   return *err = "view: front, back, left, right, top, bottom or iso", QJsonValue();
           }
           if (p.contains("dir") && !toVec(p["dir"], po.dir)) return *err = "dir: [x,y,z]", QJsonValue();
           if (p.contains("up") && !toVec(p["up"], po.up)) return *err = "up: [x,y,z]", QJsonValue();
           if (po.dir.length() < 1e-9) return *err = "dir: not zero", QJsonValue();
           po.hidden = p["hidden"].toBool(true);
           po.faces = p["faces"].toBool(false);
           double ratio = 0;
           if (!ratioOf(p["scale"], ratio)) return *err = "scale: \"1:50\" or a number (drawing / real)", QJsonValue();
           const Projection pr = projectHiddenLines(d, projectionParts(d, !p["selection"].toBool(false)), po);
           const Drawing dr = projectionDrawing(pr, ratio * 1000, p["margin"].toDouble(5), 200);
           int vis = 0, hid = 0;
           QJsonArray segs;
           for (const auto& s : pr.segments) {
               (s.hidden ? hid : vis)++;
               if (pr.segments.size() <= 20000) segs.append(QJsonArray{s.a.x, s.a.y, s.b.x, s.b.y, s.hidden});
           }
           QJsonObject out{{"visible", vis}, {"hidden", hid}, {"width", dr.width}, {"height", dr.height},
                           {"bounds", QJsonArray{pr.mn.x, pr.mn.y, pr.mx.x, pr.mx.y}}, {"segments", segs}};
           if (!p["segmentsOnly"].toBool(false) || p.contains("path")) return drawingOut({dr}, p, out, err);
           return out;
       });
    ro("render.blueprint",
       "{selection?=true, title?, number?, owner?, author?, approver?, date?, revision?, sheet?: A4|A3|A2|A1|A0, scale?: \"1:50\", "
       "layout?: auto|single|perView, hidden?=true, iso?=true, dimensions?=true, path?, format?: svg|dxf|png, dpi?}",
       "A technical drawing of the selection (or the whole model): first angle projection (front, top below, left on the right, "
       "isometric), hidden edges dashed, dimensions in mm, ISO 5457 sheet and frame, ISO 7200 title block. "
       "layout: all views on one sheet when they fit (auto), else one sheet per view; single or perView force it. "
       "Saved by the path's extension (.pdf a page per sheet, .dxf the sheets side by side, .svg .png a file per sheet), "
       "else answered as SVG (or DXF, or base64 PNG).",
       [&d, drawingOut, ratioOf](const QJsonObject& p, QString* err) -> QJsonValue {
           BlueprintOptions o;
           o.title = p["title"].toString().toStdString();
           if (o.title.empty() && !d.filePath.empty()) o.title = QFileInfo(QString::fromStdString(d.filePath)).completeBaseName().toStdString();
           o.number = p["number"].toString().toStdString();
           o.owner = p["owner"].toString().toStdString();
           o.author = p["author"].toString().toStdString();
           o.approver = p["approver"].toString().toStdString();
           o.date = p["date"].toString(QDate::currentDate().toString(Qt::ISODate)).toStdString();
           o.revision = p["revision"].toString("A").toStdString();
           o.hidden = p["hidden"].toBool(true);
           o.iso = p["iso"].toBool(true);
           o.dimensions = p["dimensions"].toBool(true);
           if (p.contains("sheet")) {
               o.sheet = -2;
               for (int i = 0; i < 5; ++i)
                   if (p["sheet"].toString().compare(QString::fromLatin1(sheetName(i)), Qt::CaseInsensitive) == 0) o.sheet = i;
               if (o.sheet == -2) return *err = "sheet: A4, A3, A2, A1 or A0", QJsonValue();
           }
           if (!ratioOf(p["scale"], o.ratio)) return *err = "scale: \"1:50\" or a number (drawing / real)", QJsonValue();
           const QString layout = p["layout"].toString("auto");
           if (layout == "auto") o.layout = BlueprintOptions::Automatic;
           else if (layout == "single") o.layout = BlueprintOptions::Single;
           else if (layout == "perView") o.layout = BlueprintOptions::PerView;
           else return *err = "layout: auto, single or perView", QJsonValue();
           const Blueprint bp = makeBlueprint(d, projectionParts(d, !p["selection"].toBool(true)), o);
           QJsonObject out{{"sheet", sheetName(bp.sheet)},
                           {"scale", QString::fromStdString(scaleText(bp.ratio))},
                           {"fits", bp.fits},
                           {"size", fromVec(bp.size)},
                           {"perView", bp.perView},
                           {"names", QJsonArray::fromStringList([&] {
                                QStringList l;
                                for (const std::string& n : bp.names) l << QString::fromStdString(n);
                                return l;
                            }())}};
           return drawingOut(bp.sheets, p, out, err);
       });

    ro("doc.json", "{}", "The whole model as .forma JSON (version 1, textures inline).", [&d](const QJsonObject&, QString*) {
        return QJsonValue(QString::fromUtf8(modelToJson(d.state)));
    });
    ed("doc.setJson", "{json}", "Replaces the whole model by .forma JSON text (undoable).", [&d](const QJsonObject& p, QString* err) {
        ModelState st;
        QString e;
        if (!modelFromJson(p["json"].toString().toUtf8(), st, nullptr, &e)) return *err = e.isEmpty() ? "bad model JSON" : e, QJsonValue();
        d.state = std::move(st);
        d.selection.clear();
        ++d.materialsRevision;
        return QJsonValue(true);
    });

    // -- history
    ro("history.undo", "{}", "Undoes the last step.", [&d](const QJsonObject&, QString* err) {
        if (d.inOp()) return *err = "an op is open (op.commit or op.cancel first)", QJsonValue();
        return QJsonValue(d.undo());
    });
    ro("history.redo", "{}", "Redoes the last undone step.", [&d](const QJsonObject&, QString* err) {
        if (d.inOp()) return *err = "an op is open (op.commit or op.cancel first)", QJsonValue();
        return QJsonValue(d.redo());
    });
    ro("history.state", "{}", "What undo and redo would do.", [&d](const QJsonObject&, QString*) {
        return QJsonValue(QJsonObject{{"undo", QString::fromStdString(d.undoName())},
                                      {"redo", QString::fromStdString(d.redoName())},
                                      {"author", QString::fromStdString(d.undoAuthor())},
                                      {"steps", (int)d.undoStackSize()}});
    });
    ro("history.list", "{}",
       "The whole history, oldest first: {steps: [{name, author}], index} (index: how many are done; the rest are undone).",
       [&d](const QJsonObject&, QString*) {
           QJsonArray steps;
           for (const auto& h : d.history())
               steps.append(QJsonObject{{"name", QString::fromStdString(h.name)}, {"author", QString::fromStdString(h.author)}});
           return QJsonValue(QJsonObject{{"steps", steps}, {"index", (int)d.historyIndex()}});
       });
    ro("history.jump", "{index}", "Undoes or redoes until index steps are done (0: the start).", [&d](const QJsonObject& p, QString* err) {
        if (d.inOp()) return *err = "an op is open (op.commit or op.cancel first)", QJsonValue();
        const int i = p["index"].toInt(-1);
        if (i < 0 || i > (int)d.history().size()) return *err = "index: 0 to the number of steps", QJsonValue();
        return QJsonValue(d.jumpTo((size_t)i));
    });
    ro("op.begin", "{name}", "Starts one undo step that the calls until op.commit share.", [this, &d](const QJsonObject& p, QString*) {
        d.beginOp(p["name"].toString("API").toStdString());
        ++explicitOps_;
        return QJsonValue(true);
    });
    ro("op.commit", "{}", "Ends the step op.begin started.", [this, &d](const QJsonObject&, QString* err) {
        if (explicitOps_ <= 0) return *err = "no op.begin", QJsonValue();
        --explicitOps_;
        d.commitOp();
        if (onEdited) onEdited("op.commit");
        return QJsonValue(true);
    });
    ro("op.cancel", "{}", "Throws away everything since op.begin.", [this, &d](const QJsonObject&, QString* err) {
        if (explicitOps_ <= 0) return *err = "no op.begin", QJsonValue();
        --explicitOps_;
        d.cancelOp();
        return QJsonValue(true);
    });

    // -- checkpoints: kept on disk beside the model's file
    auto checkpointJson = [](const Checkpoint& c) {
        return QJsonObject{{"number", c.number}, {"name", c.name}, {"author", c.author}, {"time", c.time.toString(Qt::ISODate)}, {"path", c.path}};
    };
    ro("checkpoint.save", "{name?}", "Keeps the model as it is now, on disk beside its file (<name>.checkpoints/): it stays when Forma is closed.",
       [&d, checkpointJson](const QJsonObject& p, QString* err) {
           Checkpoint c;
           QString e;
           if (!saveCheckpoint(d, p["name"].toString(), QString::fromStdString(d.author), &c, &e)) return *err = e, QJsonValue();
           return QJsonValue(checkpointJson(c));
       });
    ro("checkpoint.list", "{}", "The checkpoints, oldest first: {number, name, author, time, path}.", [&d, checkpointJson](const QJsonObject&, QString*) {
        QJsonArray a;
        for (const Checkpoint& c : checkpoints(QString::fromStdString(d.filePath))) a.append(checkpointJson(c));
        return QJsonValue(a);
    });
    ro("checkpoint.restore", "{number, password?}", "Puts the model back as it was at a checkpoint: one undo step (Undo takes it back). password: a protected model's.",
       [this, &d](const QJsonObject& p, QString* err) {
           QString e;
           if (!restoreCheckpoint(d, p["number"].toInt(-1), &e, p["password"].toString())) return *err = e, QJsonValue();
           if (onEdited) onEdited("checkpoint.restore");
           return QJsonValue(true);
       });
    for (const char* n : {"checkpoint.save", "checkpoint.list", "checkpoint.restore"}) files(n);

    // -- measuring solids
    auto treeOf = [&d](const QJsonValue& v, QString* err) -> std::unique_ptr<TriangleTree> {
        const Id i = v.toInt(-1);
        if (!validInstance(d.state, i)) return *err = "no such instance", nullptr;
        if (!hasDefinition(d.state, i)) return *err = "the instance is a point entity: it has no geometry", nullptr;
        auto t = std::make_unique<TriangleTree>(d.state.defs[d.state.instances[i].def].mesh, instanceWorldXf(d.state, i));
        if (t->empty()) return *err = "the instance has no faces of its own", nullptr;
        return t;
    };
    ro("measure.clearance", "{first, second}",
       "The least distance between two instances' surfaces (meters; 0: they cross or touch), where on each, and whether one is inside the other.",
       [treeOf](const QJsonObject& p, QString* err) {
           const auto a = treeOf(p["first"], err);
           if (!a) return QJsonValue();
           const auto b = treeOf(p["second"], err);
           if (!b) return QJsonValue();
           const TriangleTree::Gap g = a->gapTo(*b);
           const bool apart = g.distance > 0;
           return QJsonValue(QJsonObject{{"distance", g.distance}, {"at", QJsonArray{fromVec(g.a), fromVec(g.b)}},
                                         {"firstInside", apart && b->inside(g.a)}, {"secondInside", apart && a->inside(g.b)}});
       });
    ro("measure.thickness", "{id, below?}",
       "A solid's walls, measured straight in from the middle of each triangle (meters): the least, the one 1% and 5% of the surface is thinner than, "
       "the median; with below, the share of the surface thinner than that and up to 50 places there, thinnest first.",
       [treeOf](const QJsonObject& p, QString* err) {
           const auto t = treeOf(p["id"], err);
           if (!t) return QJsonValue();
           auto w = t->walls();
           if (w.empty()) return *err = "not a closed solid: no wall has another side", QJsonValue();
           std::sort(w.begin(), w.end(), [](const auto& a, const auto& b) { return a.thickness < b.thickness; });
           double all = 0;
           for (const auto& x : w) all += x.area;
           auto at = [&](double share) {
               double sum = 0;
               for (const auto& x : w)
                   if ((sum += x.area) >= share * all) return x.thickness;
               return w.back().thickness;
           };
           QJsonObject o{{"min", w.front().thickness}, {"p1", at(0.01)}, {"p5", at(0.05)}, {"median", at(0.5)}};
           if (p.contains("below")) {
               const double lim = p["below"].toDouble();
               double thin = 0;
               QJsonArray places;
               for (const auto& x : w) {
                   if (x.thickness >= lim) break;
                   thin += x.area;
                   if (places.size() < 50) places.append(QJsonObject{{"at", fromVec(x.at)}, {"thickness", x.thickness}});
               }
               o["share"] = all > 0 ? thin / all : 0.0;
               o["places"] = places;
           }
           return QJsonValue(o);
       });
    ro("measure.section", "{ids: [instance], origin, normal}", "What a plane cuts out of instances: for each, its outline there as loose segments [[x,y,z],[x,y,z]].",
       [treeOf](const QJsonObject& p, QString* err) {
           Vec3 o, n;
           if (!toVec(p["origin"], o) || !toVec(p["normal"], n) || n.length() < 1e-12) return *err = "origin and normal: [x,y,z]", QJsonValue();
           QJsonArray out;
           for (const QJsonValue& id : p["ids"].toArray()) {
               const auto t = treeOf(id, err);
               if (!t) return QJsonValue();
               QJsonArray segs;
               for (const auto& s : t->section(o, n)) segs.append(QJsonArray{fromVec(s[0]), fromVec(s[1])});
               out.append(QJsonObject{{"id", id.toInt()}, {"segments", segs}});
           }
           return QJsonValue(out);
       });

    // -- mesh (the geometry being edited: the model's, or the component open)
    ro("mesh.get", "{faces?:true, edges?:false}", "Vertices (null where deleted), faces {id, outer, holes, normal, material}, edges.",
       [&d](const QJsonObject& p, QString*) {
           const Mesh& m = d.mesh();
           QJsonArray vs;
           for (const Vertex& v : m.vertices) vs.append(v.alive ? QJsonValue(fromVec(v.p)) : QJsonValue());
           QJsonObject o{{"vertices", vs}};
           if (p["faces"].toBool(true)) {
               QJsonArray fs;
               for (Id f = 0; f < (Id)m.faces.size(); ++f)
                   if (m.faces[f].alive) fs.append(faceJson(m, f));
               o["faces"] = fs;
           }
           if (p["edges"].toBool(false)) {
               QJsonArray es;
               for (Id e = 0; e < (Id)m.edges.size(); ++e)
                   if (m.edges[e].alive) {
                       const Edge& E = m.edges[e];
                       QJsonObject eo{{"id", e}, {"v", QJsonArray{E.v[0], E.v[1]}}};
                       if (E.soft) eo["soft"] = true;
                       if (E.smooth) eo["smooth"] = true;
                       es.append(eo);
                   }
               o["edges"] = es;
           }
           return QJsonValue(o);
       });
    ed("mesh.line", "{a:[x,y,z], b:[x,y,z]}", "Draws a line (splits and closes faces like the Line tool); answers new edges and faces.",
       [&d](const QJsonObject& p, QString* err) {
           Vec3 a, b;
           if (!toVec(p["a"], a) || !toVec(p["b"], b)) return *err = "a, b: [x,y,z]", QJsonValue();
           Mesh& m = d.mesh();
           const auto f0 = aliveFaces(m);
           const auto es = m.drawLine(a, b);
           std::set<Id> e(es.begin(), es.end());
           return QJsonValue(QJsonObject{{"edges", fromIds(e)}, {"faces", fromIds(newIds<Id>(f0, aliveFaces(m)))}});
       });
    ed("mesh.polygon", "{points:[[x,y,z],...], closed?=true}", "Draws a polyline; a closed planar one makes a face. Answers new edges and faces.",
       [&d](const QJsonObject& p, QString* err) {
           std::vector<Vec3> pts;
           for (const auto& v : p["points"].toArray()) {
               Vec3 x;
               if (!toVec(v, x)) return *err = "points: [[x,y,z], ...]", QJsonValue();
               pts.push_back(x);
           }
           if (pts.size() < 2) return *err = "points: at least 2", QJsonValue();
           Mesh& m = d.mesh();
           const auto f0 = aliveFaces(m);
           const auto es = m.drawPolyline(pts, p["closed"].toBool(true));
           std::set<Id> e(es.begin(), es.end());
           return QJsonValue(QJsonObject{{"edges", fromIds(e)}, {"faces", fromIds(newIds<Id>(f0, aliveFaces(m)))}});
       });
    ed("mesh.add", "{vertices:[[x,y,z],...], faces:[[i,j,k,...],...], material?, smooth?:false}",
       "Adds a polygon mesh as it is (no splitting: fast, for generated geometry). Answers the new face ids.",
       [&d](const QJsonObject& p, QString* err) {
           Mesh& m = d.mesh();
           const Id mat = materialRef(d, p["material"]);
           if (mat == -2) return *err = "no such material", QJsonValue();
           std::vector<Id> vid;
           for (const auto& v : p["vertices"].toArray()) {
               Vec3 x;
               if (!toVec(v, x)) return *err = "vertices: [[x,y,z], ...]", QJsonValue();
               vid.push_back(m.addVertex(x));
           }
           QJsonArray out;
           for (const auto& f : p["faces"].toArray()) {
               std::vector<Id> loop;
               for (const auto& i : f.toArray()) {
                   const int k = i.toInt(-1);
                   if (k < 0 || k >= (int)vid.size()) return *err = QString("faces: index %1 out of range").arg(k), QJsonValue();
                   if (loop.empty() || loop.back() != vid[k]) loop.push_back(vid[k]);
               }
               while (loop.size() > 1 && loop.front() == loop.back()) loop.pop_back();
               if (loop.size() < 3) { out.append(kNone); continue; }
               const Id fid = m.addFaceRaw(loop, {});
               if (fid != kNone) {
                   m.faces[fid].front.material = m.faces[fid].back.material = mat;
                   if (p["smooth"].toBool())
                       for (Id e : m.faceEdges(fid)) m.edges[e].soft = m.edges[e].smooth = true;
               }
               out.append(fid);
           }
           if (p["smooth"].toBool())   // (outline edges, those with one face, stay hard)
               for (Id e = 0; e < (Id)m.edges.size(); ++e)
                   if (m.edges[e].alive && m.edgeFaces(e).size() < 2) m.edges[e].soft = m.edges[e].smooth = false;
           m.touch();
           return QJsonValue(out);
       });
    ed("mesh.pushPull", "{face, distance}", "Push/Pull a face along its normal (meters; negative pushes in). Answers the moved face.",
       [&d](const QJsonObject& p, QString* err) {
           Mesh& m = d.mesh();
           const Id f = p["face"].toInt(-1);
           if (!validFace(m, f)) return *err = "no such face", QJsonValue();
           return QJsonValue(m.pushPull(f, p["distance"].toDouble(), p["keepOriginal"].toBool()));
       });
    ed("mesh.transform", "{verts?|faces?|edges?|all?, matrix? | translate?, rotate?:{axis,angle,origin}, scale?, origin?}",
       "Moves, turns or scales vertices (faces and edges bring theirs).", [&d](const QJsonObject& p, QString* err) {
           Mesh& m = d.mesh();
           std::set<Id> vs;
           Mat4 xf;
           if (!vertsOf(m, p, vs, err) || !toTransform(p, xf, err)) return QJsonValue();
           if (vs.empty()) return *err = "nothing to transform (verts, faces, edges or all)", QJsonValue();
           m.transformVertices(vs, xf, p["weld"].toBool(true));
           return QJsonValue((int)vs.size());
       });
    ed("mesh.setVertices", "{ids:[...], positions:[[x,y,z],...]}", "Puts vertices exactly where given (no welding).",
       [&d](const QJsonObject& p, QString* err) {
           Mesh& m = d.mesh();
           const QJsonArray ids = p["ids"].toArray(), pos = p["positions"].toArray();
           if (ids.size() != pos.size()) return *err = "ids and positions: the same length", QJsonValue();
           for (int i = 0; i < ids.size(); ++i) {
               const Id v = ids[i].toInt(-1);
               Vec3 x;
               if (!validVert(m, v)) return *err = QString("no vertex %1").arg(v), QJsonValue();
               if (!toVec(pos[i], x)) return *err = "positions: [[x,y,z], ...]", QJsonValue();
               m.vertices[v].p = x;
           }
           for (Id f = 0; f < (Id)m.faces.size(); ++f)
               if (m.faces[f].alive) m.recomputeNormal(f);
           m.markGeometryMoved();
           return QJsonValue(ids.size());
       });
    ed("mesh.erase", "{faces?, edges?}", "Deletes faces (keeping their edges) and edges (with the faces on them).",
       [&d](const QJsonObject& p, QString* err) {
           Mesh& m = d.mesh();
           std::set<Id> fs, es;
           if (!toIds(p["faces"], fs) || !toIds(p["edges"], es)) return *err = "faces, edges: arrays of ids", QJsonValue();
           for (Id f : fs)
               if (validFace(m, f)) m.eraseFace(f);
           for (Id e : es)
               if (validEdge(m, e)) m.eraseEdge(e);
           m.removeOrphanVertices();
           d.selection.clear();
           return QJsonValue(true);
       });
    ed("mesh.reverse", "{faces}", "Flips faces (front <-> back).", [&d](const QJsonObject& p, QString* err) {
        Mesh& m = d.mesh();
        std::set<Id> fs;
        if (!toIds(p["faces"], fs)) return *err = "faces: array of ids", QJsonValue();
        for (Id f : fs)
            if (validFace(m, f)) m.reverseFace(f);
        return QJsonValue((int)fs.size());
    });
    ed("mesh.soften", "{edges, soft?=true, smooth?=true}", "Softens/smooths edges (curved surfaces).", [&d](const QJsonObject& p, QString* err) {
        Mesh& m = d.mesh();
        std::set<Id> es;
        if (!toIds(p["edges"], es)) return *err = "edges: array of ids", QJsonValue();
        for (Id e : es)
            if (validEdge(m, e)) m.edges[e].soft = p["soft"].toBool(true), m.edges[e].smooth = p["smooth"].toBool(true);
        m.touch();
        return QJsonValue((int)es.size());
    });

    // -- primitives
    ro("primitive.kinds", "{}", "The primitive kinds and the parameters each uses.", [](const QJsonObject&, QString*) {
        QJsonArray a;
        for (int k = 0; k < kPrimitiveKindCount; ++k) {
            const PrimitiveFields f = primitiveFields((PrimitiveKind)k);
            QJsonArray ps;
            if (f.radius) ps.append("radius");
            if (primitiveEdgePerRadius(PrimitiveParams{(PrimitiveKind)k}) > 0) ps.append("edge");
            if (f.radius2) ps.append("radius2");
            if (f.width) ps.append("width");
            if (f.depth) ps.append("depth");
            if (f.height) ps.append("height");
            if (f.segments) ps.append("segments");
            if (f.rings) ps.append("rings");
            if (f.frequency) ps.append("frequency");
            if (f.smooth) ps.append("smooth");
            a.append(QJsonObject{{"kind", QString::fromLatin1(primitiveName((PrimitiveKind)k))}, {"params", ps}});
        }
        return QJsonValue(a);
    });
    ed("primitive.add", "{kind, radius? | edge?, radius2?, width?, depth?, height?, segments?, rings?, frequency?, smooth?, "
                        "component?:name, material?, + a transform (translate/rotate/scale/matrix)}",
       "Adds a primitive standing on z=0 at the origin, then transformed. edge, instead of radius, sizes a Platonic solid "
       "by its edge length, a cylinder or cone by its base polygon's edge. With component: as an instance (answers its id); "
       "else into the geometry being edited (answers the new faces).",
       [&d](const QJsonObject& p, QString* err) {
           PrimitiveParams pp;
           if (!primitiveKind(p["kind"].toString(), pp.kind)) return *err = "kind: one of primitive.kinds", QJsonValue();
           pp.radius = p["radius"].toDouble(pp.radius);
           pp.radius2 = p["radius2"].toDouble(pp.radius2);
           pp.width = p["width"].toDouble(pp.width);
           pp.depth = p["depth"].toDouble(pp.depth);
           pp.height = p["height"].toDouble(pp.height);
           pp.segments = p["segments"].toInt(pp.segments);
           pp.rings = p["rings"].toInt(pp.rings);
           pp.frequency = p["frequency"].toInt(pp.frequency);
           pp.smooth = p["smooth"].toBool(pp.smooth);
           if (p.contains("edge")) {
               if (!(primitiveEdgePerRadius(pp) > 0)) return *err = "edge: only for the Platonic solids, cylinder and cone", QJsonValue();
               pp.radius = primitiveRadiusForEdge(pp, p["edge"].toDouble());
           }
           Mesh prim;
           std::string e;
           if (!buildPrimitive(pp, prim, &e)) return *err = QString::fromStdString(e), QJsonValue();
           const Id mat = materialRef(d, p["material"]);
           if (mat == -2) return *err = "no such material", QJsonValue();
           if (mat != kNone)
               for (Face& f : prim.faces) f.front.material = f.back.material = mat;
           Mat4 xf;
           if (!toTransform(p, xf, err)) return QJsonValue();
           if (p.contains("component")) {
               ComponentDef def;
               def.name = uniqueComponentName(d.state, p["component"].toString("Component").toStdString());
               def.uid = newComponentUid();
               def.mesh = std::move(prim);
               d.state.defs.push_back(std::move(def));
               Instance inst;
               inst.def = (Id)d.state.defs.size() - 1;
               inst.xf = xf;
               inst.parent = d.state.activeDef();
               d.state.instances.push_back(inst);
               return QJsonValue((Id)d.state.instances.size() - 1);
           }
           Selection created;
           appendMesh(d.mesh(), prim, xf, nullptr, nullptr, false, &created);
           return QJsonValue(fromIds(created.faces));
       });

    // -- components and instances
    ro("component.list", "{}", "Component definitions: {id, name, faces, instances}.", [&d](const QJsonObject&, QString*) {
        QJsonArray a;
        for (Id i = 0; i < (Id)d.state.defs.size(); ++i)
            a.append(QJsonObject{{"id", i},
                                 {"name", QString::fromStdString(d.state.defs[i].name)},
                                 {"faces", d.state.defs[i].mesh.aliveFaceCount()},
                                 {"instances", instanceCount(d.state, i)}});
        return QJsonValue(a);
    });
    ro("instance.list", "{}", "Component instances: {id, component, name, transform, parent, bounds}.", [&d](const QJsonObject&, QString*) {
        QJsonArray a;
        for (Id i = 0; i < (Id)d.state.instances.size(); ++i)
            if (d.state.instances[i].alive) a.append(instanceJson(d.state, i));
        return QJsonValue(a);
    });
    ro("gear.plan", "{instances?, roles?, module?, depth?=1, helix?=0, wholeLength?=false, wormStarts?=1, leadPitch?, leadStarts?=1, leftHand?=false, pressureAngle?=20, backlash?=0, reach?=0.3}",
       "What gear.fromParts would do, changing nothing: the tooth size it picks (meters), the sizes that fit with nothing "
       "moved (fitting) or at all (possible), each part's role, teeth, speed (turns per turn of the part that stays put, "
       "about its own axis) and move, and notes in plain words.",
       [&d](const QJsonObject& p, QString* err) {
           std::set<Id> insts;
           GearUpOptions o;
           if (!gearOptions(p, d, insts, o, err)) return QJsonValue();
           GearUpPlan plan;
           std::string e;
           if (!planGears(d.state, insts, o, plan, &e)) return *err = QString::fromStdString(e), QJsonValue();
           return QJsonValue(gearPlanJson(plan));
       });
    ed("gear.fromParts", "{instances?, roles?, module?, depth?=1, helix?=0, wholeLength?=false, wormStarts?=1, leadPitch?, leadStarts?=1, leftHand?=false, pressureAngle?=20, backlash?=0, flankSteps?=6, reach?=0.3}",
       "Make Gears from Selected: the round parts (instances, else the selected ones) that touch become gears that mesh, "
       "teeth only where they meet unless wholeLength. A rod at right angles to a disc's rim becomes a worm and the disc "
       "its wheel. roles: {id: auto|gear|worm|wheel|leadscrew|leave}; a lead screw gets a trapezoidal thread (ISO 2904 "
       "pitch for its diameter, or leadPitch) except where gears meet it. helix: slanted teeth, degrees. module 0 or "
       "absent: the best tooth size; depth: share of the standard tooth. Answers what gear.plan does.",
       [&d](const QJsonObject& p, QString* err) {
           std::set<Id> insts;
           GearUpOptions o;
           if (!gearOptions(p, d, insts, o, err)) return QJsonValue();
           GearUpPlan plan;
           std::string e;
           if (!planGears(d.state, insts, o, plan, &e) || !applyGears(d.state, plan, &e)) return *err = QString::fromStdString(e), QJsonValue();
           tagGears(d.state, plan, o);
           return QJsonValue(gearPlanJson(plan));
       });
    // -- stairs
    auto addStairs = [&d](Mesh mesh, const std::string& name, const QJsonObject& p, const Mat4& xf, const StairInfo& info, QString* err) {
        const Id mat = materialRef(d, p["material"]);
        if (mat == -2) return *err = "no such material", QJsonValue();
        if (mat != kNone)
            for (Face& f : mesh.faces) f.front.material = f.back.material = mat;
        ComponentDef def;
        def.name = uniqueComponentName(d.state, p["name"].toString(QString::fromStdString(name)).toStdString());
        def.uid = newComponentUid();
        def.mesh = std::move(mesh);
        d.state.defs.push_back(std::move(def));
        Instance inst;
        inst.def = (Id)d.state.defs.size() - 1;
        inst.xf = xf;
        inst.parent = d.state.activeDef();
        d.state.instances.push_back(inst);
        QJsonObject o = stairJson(info);
        o["instance"] = (Id)d.state.instances.size() - 1;
        return QJsonValue(o);
    };
    ro("stairs.standards", "{}", "The building standards stairs can be worked out by: what each asks (meters, degrees; 0: nothing).", [](const QJsonObject&, QString*) {
        QJsonArray a;
        for (const StairStandard& s : stairStandards())
            a.append(QJsonObject{{"id", s.id}, {"name", QString::fromUtf8(s.name)}, {"riserMin", s.riserMin}, {"riserMax", s.riserMax}, {"goingMin", s.goingMin},
                                 {"goingMax", s.goingMax}, {"stepMin", s.stepMin}, {"stepMax", s.stepMax}, {"widthMin", s.widthMin}, {"risersMax", s.risersMax},
                                 {"railMin", s.railMin}, {"railMax", s.railMax}, {"headroom", s.headroom}});
        return QJsonValue(a);
    });
    ed("stairs.add", QStringLiteral("{") + QLatin1String(kStairParams) + QStringLiteral(", + a transform (translate/rotate/scale/matrix)}"),
       "Adds stairs as a component: they start at the origin and go up along +Y, their left edge on X = 0. Risers and going are worked out by "
       "the standard where not given. Answers the instance, what they became, and in issues what the standard does not allow.",
       [addStairs](const QJsonObject& p, QString* err) {
           StairParams s;
           Mat4 xf;
           if (!stairOptions(p, s, err) || !toTransform(p, xf, err)) return QJsonValue();
           Mesh m;
           std::string name, e;
           StairInfo info;
           if (!buildStairs(s, m, &name, &info, &e)) return *err = QString::fromStdString(e), QJsonValue();
           return addStairs(std::move(m), name, p, xf, info, err);
       });
    ed("stairs.fromRamp", QStringLiteral("{instances?, faces?, keep?=false, ") + QLatin1String(kStairParams) + QStringLiteral("}"),
       "Stairs in the place of a ramp: a component or faces (else what is selected): a wedge, a sloping slab or face, slopes with landings, a curved "
       "ramp, or an upright triangle (width: from the parameters). Rise, length, width and turn are the ramp's; solid or slab as it is, unless build "
       "says. keep: the ramp stays. Answers what stairs.add does.",
       [&d, addStairs](const QJsonObject& p, QString* err) {
           Selection sel;
           if (!toIds(p["instances"], sel.instances) || !toIds(p["faces"], sel.faces)) return *err = "instances, faces: arrays of ids", QJsonValue();
           for (Id i : sel.instances)
               if (!validInstance(d.state, i)) return *err = "no such instance", QJsonValue();
           if (sel.empty()) sel.instances = d.selection.instances, sel.faces = d.selection.faces;
           sel = wholeRamp(d.state, sel);
           RampShape ramp;
           std::string e, name;
           if (!findRamps(d.state, sel, ramp, &e)) return *err = QString::fromStdString(e), QJsonValue();
           StairParams s;
           s.topTread = true;
           s.build = ramp.solid ? StairBuild::Solid : StairBuild::Slab;
           if (ramp.thickness > 0) s.slab = ramp.thickness;
           if (!stairOptions(p, s, err)) return QJsonValue();
           Mesh m;
           StairInfo info;
           if (!buildRampStairs(ramp, s, m, &name, &info, &e)) return *err = QString::fromStdString(e), QJsonValue();
           if (!p["keep"].toBool()) {
               removeRamp(d.state, sel);
               d.selection.clear();
           }
           return addStairs(std::move(m), name, p, Mat4(), info, err);
       });
    ed("component.make", "{faces?, edges?, instances?, name?}", "Makes a component of geometry (faces bring their edges); answers the instance.",
       [&d](const QJsonObject& p, QString* err) {
           Selection s;
           if (!toIds(p["faces"], s.faces) || !toIds(p["edges"], s.edges) || !toIds(p["instances"], s.instances))
               return *err = "faces, edges, instances: arrays of ids", QJsonValue();
           const Id i = makeComponent(d.state, s, p["name"].toString().toStdString());
           if (i == kNone) return *err = "nothing to make a component of", QJsonValue();
           d.selection.clear();
           return QJsonValue(i);
       });
    ed("instance.transform", "{id, matrix? | translate?, rotate?, scale?, origin?, absolute?:false}",
       "Moves an instance: the transform is applied after its own (absolute: replaces it).", [&d](const QJsonObject& p, QString* err) {
           const Id i = p["id"].toInt(-1);
           if (!validInstance(d.state, i)) return *err = "no such instance", QJsonValue();
           Mat4 xf;
           if (!toTransform(p, xf, err)) return QJsonValue();
           Instance& I = d.state.instances[i];
           const Mat4 was = I.xf;
           I.xf = p["absolute"].toBool() ? xf : xf * I.xf;
           // Remembered for the Animator's next keyframe: a rotate's whole angle about its own point.
           HandTurn turn;
           if (!p["absolute"].toBool() && !p.contains("matrix") && p.contains("rotate") && !p.contains("scale")) {
               const QJsonObject r = p["rotate"].toObject();
               Vec3 axis(0, 0, 1), o;
               toVec(p["origin"], o);
               toVec(r["axis"], axis);
               toVec(r["origin"], o);
               turn.axis = axis.normalized(), turn.pivot = o, turn.angle = r["angle"].toDouble() * kPi / 180;
               addTurn(I.turns, turn);
           } else if (turnOf(I.xf * was.inverted(), turn)) {
               addTurn(I.turns, turn);
           }
           return QJsonValue(fromMat(I.xf));
       });
    // --- The Animator's timeline -----------------------------------------------------------------------------
    auto keyJson = [](const TimelineLayer& l, const TimelineKey& k) {
        QJsonObject o{{"frame", k.frame}, {"tween", k.tween}, {"transition", transitionName(k.transition)}, {"easing", easingName(k.easing)}};
        if (l.kind == TimelineLayer::Instance) {
            o["transform"] = fromMat(k.xf);
            QJsonArray turns;
            for (const HandTurn& h : k.turns)
                turns.append(QJsonObject{{"axis", QJsonArray{h.axis.x, h.axis.y, h.axis.z}},
                                         {"origin", QJsonArray{h.pivot.x, h.pivot.y, h.pivot.z}},
                                         {"angle", h.angle * 180 / kPi}});
            o["turns"] = turns;
        } else {
            o["pos"] = QJsonArray{k.pos.x, k.pos.y, k.pos.z};
            o["target"] = QJsonArray{k.target.x, k.target.y, k.target.z};
            o["intensity"] = k.intensity;
        }
        return o;
    };
    // The span settings given (transition, easing, tween) onto keyframe k.
    auto spanSettings = [](const QJsonObject& p, TimelineKey& k, QString* err) {
        if (p.contains("transition") && !transitionFromName(p["transition"].toString().toStdString(), k.transition))
            return *err = "transition: precise or smooth", false;
        if (p.contains("easing") && !easingFromName(p["easing"].toString().toStdString(), k.easing))
            return *err = "easing: linear, in, out or inOut", false;
        if (p.contains("tween")) k.tween = p["tween"].toBool(true);
        return true;
    };
    auto layerOf = [&d](const QJsonObject& p, QString* err) -> TimelineLayer* {
        const int i = p["layer"].toInt(-1);
        if (i < 0 || i >= (int)d.state.timeline.layers.size()) return *err = "no such layer", nullptr;
        return &d.state.timeline.layers[i];
    };
    ro("timeline.get", "{}", "The Animator's timeline: {fps, length, layers: [{name, kind, target, locked, keys: [{frame, tween, "
       "transition, easing, transform | pos, target, intensity, turns: [{axis, origin, angle}]}]}]}.", [&d, keyJson](const QJsonObject&, QString*) {
        QJsonArray layers;
        for (const TimelineLayer& l : d.state.timeline.layers) {
            QJsonArray keys;
            for (const TimelineKey& k : l.keys) keys.append(keyJson(l, k));
            layers.append(QJsonObject{{"name", QString::fromStdString(l.name)},
                                      {"kind", l.kind == TimelineLayer::Instance ? "instance" : "object"},
                                      {"target", l.target}, {"locked", l.locked}, {"keys", keys}});
        }
        return QJsonValue(QJsonObject{{"fps", d.state.timeline.fps}, {"length", d.state.timeline.length}, {"layers", layers}});
    });
    ed("timeline.set", "{fps?, length?}", "Frame rate and length (in frames) of the timeline.", [&d](const QJsonObject& p, QString* err) {
        Timeline& tl = d.state.timeline;
        if (p.contains("fps")) {
            const double f = p["fps"].toDouble();
            if (!(f >= 1 && f <= 240)) return *err = "fps: 1 .. 240", QJsonValue();
            tl.fps = f;
        }
        if (p.contains("length")) tl.length = std::clamp(p["length"].toInt(tl.length), 1, 100000);
        return QJsonValue(QJsonObject{{"fps", tl.fps}, {"length", tl.length}});
    });
    ed("timeline.layer", "{instance? | object?, name?, frame?=1}",
       "A layer for a component placement or a light / camera, with a first keyframe holding where it is now. Answers its index.",
       [&d](const QJsonObject& p, QString* err) {
           TimelineLayer l;
           if (p.contains("instance")) {
               l.kind = TimelineLayer::Instance, l.target = p["instance"].toInt(-1);
               if (!validInstance(d.state, l.target)) return *err = "no such instance", QJsonValue();
           } else {
               l.kind = TimelineLayer::Object, l.target = p["object"].toInt(-1);
               if (!layerTargetAlive(d.state, l)) return *err = "give instance or object", QJsonValue();
           }
           for (const TimelineLayer& o : d.state.timeline.layers)
               if (o.kind == l.kind && o.target == l.target) return *err = "it has a layer already", QJsonValue();
           l.name = p["name"].toString(QStringLiteral("Layer %1").arg(d.state.timeline.layers.size() + 1)).toStdString();
           if (l.kind == TimelineLayer::Instance) d.state.instances[l.target].turns.clear();
           setKey(l, captureKey(d.state, l, std::max(1, p["frame"].toInt(1))));
           d.state.timeline.layers.push_back(std::move(l));
           return QJsonValue((int)d.state.timeline.layers.size() - 1);
       });
    ed("timeline.key", "{layer, frame, transition?, easing?, tween?}",
       "Keys the layer's thing at the frame as it is now (Insert Keyframe), with the turns made since (instance.transform's "
       "rotate: replayed exactly by a precise transition, a whole turn or more too). transition, easing and tween are of the "
       "span from this keyframe on. Answers the keyframe.", [&d, layerOf, spanSettings, keyJson](const QJsonObject& p, QString* err) {
           TimelineLayer* l = layerOf(p, err);
           if (!l) return QJsonValue();
           if (!layerTargetAlive(d.state, *l)) return *err = "the layer's thing is gone", QJsonValue();
           const int frame = p["frame"].toInt(0);
           if (frame < 1) return *err = "frame: 1 or more", QJsonValue();
           TimelineKey probe;
           if (!spanSettings(p, probe, err)) return QJsonValue();
           const int k = recordKey(d.state, *l, frame);
           spanSettings(p, l->keys[k], err);
           d.state.timeline.length = std::max(d.state.timeline.length, frame);
           return QJsonValue(keyJson(*l, l->keys[k]));
       });
    ed("timeline.span", "{layer, frame, transition?, easing?, tween?}",
       "How the tween from the keyframe at or before the frame goes: transition precise | smooth, easing linear | in | out | "
       "inOut, tween false to hold.", [layerOf, spanSettings, keyJson](const QJsonObject& p, QString* err) {
           TimelineLayer* l = layerOf(p, err);
           if (!l) return QJsonValue();
           const int k = l->keyBefore(p["frame"].toInt(1));
           if (k < 0) return *err = "no keyframe at or before that frame", QJsonValue();
           if (!spanSettings(p, l->keys[k], err)) return QJsonValue();
           return QJsonValue(keyJson(*l, l->keys[k]));
       });
    ed("timeline.unkey", "{layer, frame}", "Clears the keyframe at the frame.", [layerOf](const QJsonObject& p, QString* err) {
        TimelineLayer* l = layerOf(p, err);
        if (!l) return QJsonValue();
        const int k = l->keyAt(p["frame"].toInt(0));
        if (k < 0) return *err = "no keyframe at that frame", QJsonValue();
        l->keys.erase(l->keys.begin() + k);
        return QJsonValue(true);
    });
    ed("timeline.pose", "{frame}", "Puts everything animated where it is at the (fractional) frame. Answers the placements of the "
       "instance layers: [{layer, transform}].", [&d](const QJsonObject& p, QString* err) {
        if (d.state.editing != kNone) return *err = "close the open component first", QJsonValue();
        applyTimeline(d.state, p["frame"].toDouble(1));
        QJsonArray out;
        for (int i = 0; i < (int)d.state.timeline.layers.size(); ++i) {
            const TimelineLayer& l = d.state.timeline.layers[i];
            if (l.kind == TimelineLayer::Instance && layerTargetAlive(d.state, l))
                out.append(QJsonObject{{"layer", i}, {"transform", fromMat(d.state.instances[l.target].xf)}});
        }
        return QJsonValue(out);
    });
    // --- Machines and flights (MechanismIo.h) --------------------------------------------------------------------
    // the model's own machine, with what the call gives instead
    auto machine = [&d](const QJsonObject& p, MechanismSetup& s, QString* err) {
        QJsonObject j = modelMechanism(d.state);
        for (auto it = p.begin(); it != p.end(); ++it) j[it.key()] = it.value();
        return mechanismFromJson(d.state, j, s, err);
    };
    auto runMachine = [](MechanismSetup& s, MechResult& r, QString* err) {
        auto clock = std::make_shared<QElapsedTimer>();
        clock->start();
        s.o.progress = [clock](double) { return clock->elapsed() < 20000; };   // (nobody waits for ever)
        std::string why;
        if (simulateMechanism(s.m, s.o, r, &why)) return true;
        *err = QString::fromStdString(why);
        return false;
    };
    ro("mechanism.get", "{}", "The machine kept with the model (mechanism.set).", [&d](const QJsonObject&, QString*) { return QJsonValue(modelMechanism(d.state)); });
    ed("mechanism.set", "{axes, springs?, cams?, bolts?, screws?, drives?, ...}", "Keeps a machine with the model (an empty one: none). See API.md, Machines.",
       [&d](const QJsonObject& p, QString* err) {
           MechanismSetup s;
           if (!p.isEmpty() && !mechanismFromJson(d.state, p, s, err)) return QJsonValue();
           setModelMechanism(d.state, p);
           return QJsonValue(true);
       });
    ro("mechanism.simulate", "{duration?, sample?, axes?, springs?, cams?, bolts?, screws?, drives?, ...}",
       "Runs the model's machine (what is given here takes the place of what is kept): gears of the model mesh by themselves. "
       "Answers movements, forces and stresses over time. See API.md, Machines.", [machine, runMachine](const QJsonObject& p, QString* err) {
           MechanismSetup s;
           MechResult r;
           if (!machine(p, s, err) || !runMachine(s, r, err)) return QJsonValue();
           return QJsonValue(mechanismResult(s, r));
       });
    ed("mechanism.animate", "{slow?=1, duration?, ...}", "Runs it and puts the movement on the timeline, `slow` times slower. Answers the layers' instances.",
       [&d, machine, runMachine](const QJsonObject& p, QString* err) {
           const double slow = p["slow"].toDouble(1);
           if (!(slow > 0) || slow > 1e6) return *err = "slow: more than 0", QJsonValue();
           MechanismSetup s;
           MechResult r;
           if (!machine(p, s, err)) return QJsonValue();
           s.o.sample = timelineSample(d.state, slow);
           if (s.o.duration / s.o.sample > 5000) return *err = "more than 5000 frames: a shorter time, or less slow motion", QJsonValue();
           if (!runMachine(s, r, err) || !mechanismToTimeline(d.state, s, r, slow, err)) return QJsonValue();
           QJsonArray a;
           for (const auto& P : s.parts)
               if (P.instance != kNone) a.append(P.instance);
           return QJsonValue(a);
       });
    ro("spring.coil", "{wire, diameter, coils, free, length?, youngs?, poisson?}", "A coil spring from its wire: rate, solid length, force and shear stress, first vibration.",
       [](const QJsonObject& p, QString* err) {
           QJsonObject r;
           return coilSpringFromJson(p, r, err) ? QJsonValue(r) : QJsonValue();
       });
    ro("joint.bolted", "{size | diameter, pitch, grip, torque, class?=8.8, frictionThread?=0.12, frictionHead?=0.12}",
       "A screwed joint: preload from the torque, stiffnesses, the pull at which it opens, the share of yield.", [](const QJsonObject& p, QString* err) {
           QJsonObject r;
           return boltedJointFromJson(p, r, err) ? QJsonValue(r) : QJsonValue();
       });
    ro("ballistics.flight", "{speed, elevation? | reach?: {range, height}, mass, diameter, drag?: G1|G7|constant|table, bc?, cd?, table?, height?, air?, wind?, latitude?, azimuth?, every?, maxRange?}",
       "The path of a body launched through the air (external ballistics). See API.md, Machines.", [](const QJsonObject& p, QString* err) {
           QJsonObject r;
           return flightFromJson(p, r, err) ? QJsonValue(r) : QJsonValue();
       });
    ed("instance.clone", "{id}", "Another instance of the same component, in the same place.", [&d](const QJsonObject& p, QString* err) {
        const Id i = p["id"].toInt(-1);
        if (!validInstance(d.state, i)) return *err = "no such instance", QJsonValue();
        return QJsonValue(cloneInstance(d.state, i));
    });
    ed("instance.erase", "{id}", "Deletes an instance.", [&d](const QJsonObject& p, QString* err) {
        const Id i = p["id"].toInt(-1);
        if (!validInstance(d.state, i)) return *err = "no such instance", QJsonValue();
        if (d.state.editing == i) return *err = "the instance is open for editing", QJsonValue();
        d.state.instances[i].alive = false;
        d.selection.clear();
        return QJsonValue(true);
    });
    ed("instance.set", "{id, hidden?, locked?, name?}", "Hides/locks an instance; name renames its component (a point entity: what targets call it).", [&d](const QJsonObject& p, QString* err) {
        const Id i = p["id"].toInt(-1);
        if (!validInstance(d.state, i)) return *err = "no such instance", QJsonValue();
        Instance& I = d.state.instances[i];
        if (p.contains("hidden")) I.hidden = p["hidden"].toBool();
        if (p.contains("locked")) I.locked = p["locked"].toBool();
        if (p.contains("name")) (hasDefinition(d.state, i) ? d.state.defs[I.def].name : I.entity.targetname) = p["name"].toString().toStdString();
        return QJsonValue(instanceJson(d.state, i));
    });
    // -- solids
    ro("solid.check", "{id}", "Whether an instance's component is a closed solid: {solid, closed, why, volume}. closed: the solid.* tools can cut it, "
       "though its surface may touch itself. volume in cubic meters, at the component's own size.",
       [&d](const QJsonObject& p, QString* err) {
           const Id i = p["id"].toInt(-1);
           if (!validInstance(d.state, i)) return *err = "no such instance", QJsonValue();
           if (!hasDefinition(d.state, i)) return *err = "the instance is a point entity: it has no geometry", QJsonValue();
           const Mesh& m = d.state.defs[d.state.instances[i].def].mesh;
           std::string why;
           const bool solid = isSolid(m, &why);
           return QJsonValue(QJsonObject{{"solid", solid}, {"closed", solid || isClosedSurface(m)}, {"why", QString::fromStdString(why)},
                                         {"volume", solid ? solidVolume(m) : 0.0}});
       });
    struct SolidCall {
        const char *name, *doc;
        SolidOp op;
    };
    for (const SolidCall& c : {SolidCall{"solid.union", "Joins two solids into one, left in `second`.", SolidOp::Union},
                               SolidCall{"solid.intersect", "Leaves what two solids share, in `second`.", SolidOp::Intersect},
                               SolidCall{"solid.subtract", "Cuts `first` out of `second`; `first` is deleted.", SolidOp::Subtract},
                               SolidCall{"solid.trim", "Cuts `first` out of `second`; `first` is kept.", SolidOp::Trim},
                               SolidCall{"solid.split", "Splits two solids where they overlap: `first` alone, what they share (a new instance), `second` alone.", SolidOp::Split}})
        ed(c.name, "{first, second}", QString::fromUtf8(c.doc) + " Instances of closed components; answers the instances left.",
           [&d, op = c.op](const QJsonObject& p, QString* err) {
               const Id a = p["first"].toInt(-1), b = p["second"].toInt(-1);
               if (!validInstance(d.state, a) || !validInstance(d.state, b)) return *err = "no such instance", QJsonValue();
               Selection out;
               std::string e;
               if (!solidOperation(d.state, op, a, b, &out, &e)) return *err = QString::fromStdString(e), QJsonValue();
               QJsonArray left;
               for (Id i : out.instances) left.append(instanceJson(d.state, i));
               return QJsonValue(left);
           });
    ro("component.open", "{instance}", "Opens an instance for editing: mesh.* then work on its geometry (in world coordinates).",
       [&d](const QJsonObject& p, QString* err) {
           const Id i = p["instance"].toInt(-1);
           if (!validInstance(d.state, i)) return *err = "no such instance", QJsonValue();
           d.openComponent(i);
           d.notifyChanged();
           return QJsonValue(true);
       });
    ro("component.close", "{}", "Back to the level outside the component being edited.", [&d](const QJsonObject&, QString*) {
        d.closeComponent();
        d.notifyChanged();
        return QJsonValue(d.state.editing);
    });

    // -- materials
    ro("material.list", "{}", "Materials: {id, name, color, opacity, texture}.", [&d](const QJsonObject&, QString*) {
        QJsonArray a;
        for (Id i = 0; i < (Id)d.state.materials.size(); ++i) {
            const Material& m = d.state.materials[i];
            a.append(QJsonObject{{"id", i},
                                 {"name", QString::fromStdString(m.name)},
                                 {"color", QJsonArray{m.color.r, m.color.g, m.color.b, m.color.a}},
                                 {"opacity", m.opacity},
                                 {"texture", m.hasTexture()}});
        }
        return QJsonValue(a);
    });
    ed("material.add", "{name, color?:[r,g,b,a]|\"#rrggbb\", opacity?, texture?:path}", "Adds a material; answers its id.",
       [this, &d](const QJsonObject& p, QString* err) {
           Material m;
           m.name = d.uniqueMaterialName(p["name"].toString("Material").toStdString());
           if (p.contains("color") && !toColor(p["color"], m.color)) return *err = "color: [r,g,b(,a)] 0..1 or \"#rrggbb\"", QJsonValue();
           m.opacity = (float)p["opacity"].toDouble(1.0);
           if (p.contains("texture")) {
               if (remote()) return *err = "texture: a file on the host, not for remote callers", QJsonValue();
               QString e;
               if (!loadTextureFile(p["texture"].toString(), m.texture, &e)) return *err = e.isEmpty() ? "cannot read the texture" : e, QJsonValue();
           }
           return QJsonValue(d.addMaterial(m));
       });
    ed("material.paint", "{faces, material: id|name|null, side?:\"front\"|\"back\"|\"both\"}", "Paints faces (null: the default material).",
       [&d](const QJsonObject& p, QString* err) {
           Mesh& m = d.mesh();
           std::set<Id> fs;
           if (!toIds(p["faces"], fs)) return *err = "faces: array of ids", QJsonValue();
           const Id mat = materialRef(d, p["material"]);
           if (mat == -2) return *err = "no such material", QJsonValue();
           const QString side = p["side"].toString("front");
           for (Id f : fs) {
               if (!validFace(m, f)) return *err = QString("no face %1").arg(f), QJsonValue();
               if (side != "back") m.faces[f].front.material = mat;
               if (side != "front") m.faces[f].back.material = mat;
           }
           m.touch();
           return QJsonValue((int)fs.size());
       });

    ed("texture.share", "{faces?}", "Shared UV map: the faces (else the selected ones) show the texture as one surface, unfolded "
       "across their edges; closed around (a hole, a ring), in whole tiles. Answers {faces, surfaces, tilesAround, tilesAround2}.",
       [&d](const QJsonObject& p, QString* err) {
           std::set<Id> fs = d.selection.faces;
           if (p.contains("faces") && !toIds(p["faces"], fs)) return *err = "faces: array of ids", QJsonValue();
           for (Id f : fs)
               if (!validFace(d.mesh(), f)) return *err = QString("no face %1").arg(f), QJsonValue();
           if (fs.empty()) return *err = "no faces (give faces, or select some)", QJsonValue();
           const SharedUvResult r = shareTextureMap(d.mesh(), fs, d.materials());
           return QJsonValue(QJsonObject{{"faces", r.faces}, {"surfaces", r.surfaces}, {"tilesAround", r.tilesAround}, {"tilesAround2", r.tilesAround2}});
       });
    ed("texture.map", "{faces?, mode?: surface|planar|box, rotation?:[x,y,z] degrees, scale?=1}",
       "Lays the texture over the faces (else the selected ones), as Texture > Map Texture: one surface over curves (joined over "
       "every edge, stretched a little where it does not unfold flat), or projected straight through or box-wise; the texture's "
       "frame turned in 3D. Answers {faces, surfaces, tilesAround, gap, stretch}.",
       [&d](const QJsonObject& p, QString* err) {
           std::set<Id> fs = d.selection.faces;
           if (p.contains("faces") && !toIds(p["faces"], fs)) return *err = "faces: array of ids", QJsonValue();
           for (Id f : fs)
               if (!validFace(d.mesh(), f)) return *err = QString("no face %1").arg(f), QJsonValue();
           if (fs.empty()) return *err = "no faces (give faces, or select some)", QJsonValue();
           TextureProjection o;
           const QString mode = p["mode"].toString("surface");
           if (mode == "surface") o.mode = TextureProjection::Surface;
           else if (mode == "planar") o.mode = TextureProjection::Planar;
           else if (mode == "box") o.mode = TextureProjection::Box;
           else return *err = "mode: surface, planar or box", QJsonValue();
           const QJsonArray r = p["rotation"].toArray();
           if (p.contains("rotation") && r.size() != 3) return *err = "rotation: [x, y, z] in degrees", QJsonValue();
           if (r.size() == 3) o.rotationDegrees = Vec3(r[0].toDouble(), r[1].toDouble(), r[2].toDouble());
           o.scale = p["scale"].toDouble(1);
           if (o.scale <= 0) return *err = "scale: more than 0", QJsonValue();
           const SharedUvResult res = mapTexture(d.mesh(), fs, d.materials(), o);
           double stretch = 1;
           const double gap = textureSeamGap(d.mesh(), fs, d.materials(), &stretch);
           return QJsonValue(QJsonObject{{"faces", res.faces}, {"surfaces", res.surfaces}, {"tilesAround", res.tilesAround}, {"gap", gap}, {"stretch", stretch}});
       });
    ro("texture.uv", "{face, point:[x,y,z], side?:\"front\"|\"back\"}", "Texture coordinates (in tiles) of a point on a face side.",
       [&d](const QJsonObject& p, QString* err) {
           const Id f = p["face"].toInt(-1);
           if (!validFace(d.mesh(), f)) return *err = "no such face", QJsonValue();
           const QJsonArray a = p["point"].toArray();
           if (a.size() != 3) return *err = "point: [x, y, z]", QJsonValue();
           const bool front = p["side"].toString("front") != "back";
           const Face& F = d.mesh().faces[f];
           const Id mi = front ? F.front.material : F.back.material;
           const Material* m = mi >= 0 && mi < (Id)d.materials().size() ? &d.materials()[mi] : nullptr;
           const Vec2 uv = faceTexCoord(F, front, Vec3(a[0].toDouble(), a[1].toDouble(), a[2].toDouble()), m);
           return QJsonValue(QJsonArray{uv.x, uv.y});
       });

    // -- selection
    ro("selection.get", "{}", "What is selected: {faces, edges, instances, verts, objects, bones}.", [&d](const QJsonObject&, QString*) {
        const Selection& s = d.selection;
        return QJsonValue(QJsonObject{{"faces", fromIds(s.faces)}, {"edges", fromIds(s.edges)}, {"instances", fromIds(s.instances)},
                                      {"verts", fromIds(s.verts)}, {"objects", fromIds(s.objects)}, {"bones", fromIds(s.bones)}});
    });
    ro("selection.set", "{faces?, edges?, instances?, verts?}", "Selects these (and nothing else).", [&d](const QJsonObject& p, QString* err) {
        Selection s;
        if (!toIds(p["faces"], s.faces) || !toIds(p["edges"], s.edges) || !toIds(p["instances"], s.instances) || !toIds(p["verts"], s.verts))
            return *err = "faces, edges, instances, verts: arrays of ids", QJsonValue();
        d.selection = s;
        d.validateSelection();
        d.notifySelection();
        return QJsonValue((int)d.selection.count());
    });

    // -- scripts
    add("script.eval", {"{code}",
                        "Runs JavaScript with forma.call(method, params) and forma.<ns>.<fn>(params); log(...) is answered. "
                        "Everything it changes is one undo step; an exception undoes it.",
                        true, [this](const QJsonObject& p, QString* err) { return evalScript(p["code"].toString(), err); }});
}

} // namespace forma

#include "Api.moc"
