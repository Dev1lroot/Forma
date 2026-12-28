// SPDX-License-Identifier: AGPL-3.0-or-later
#include "NativeFormat.h"

#include "core/BodyFile.h"
#include "core/Parallel.h"

#include <cstring>
#include "PrintExport.h"
#include "PrintImport.h"
#include <QBuffer>
#include <QCryptographicHash>
#include <QImage>

#include "ImageUtil.h"
#include "core/Bake.h"
#include "core/Components.h"
#include "core/EntityClass.h"

#include <QFile>
#include <QJsonArray>
#include <QSet>
#include <QJsonDocument>
#include <QSaveFile>
#include <QtEndian>

#include <zlib.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <thread>
#include <map>
#include <set>

namespace forma {

namespace {

// ---- an entity's class settings (core/EntityClass.h) ----
//
// They sit among the entity's own keys rather than in a bag of their own, so that a reader which only wants one of
// them (Spatia reads a func_water's "shader") finds it where it always was. Each is written as the kind its class
// says it is: a number as a number, a flag as a boolean, the rest as text. A class this build does not know has its
// settings written back as the text they came in as, so nothing is lost by passing through.

// The keys that belong to every entity, whatever its class: never settings.
bool generalEntityKey(const QString& k) {
    static const QSet<QString> keys = {QStringLiteral("classname"), QStringLiteral("targetname"), QStringLiteral("targets"),
                                       QStringLiteral("target"),    QStringLiteral("startState"),  QStringLiteral("script"),
                                       QStringLiteral("physics"),   QStringLiteral("mass"),        QStringLiteral("friction"),
                                       QStringLiteral("bounce")};
    return keys.contains(k);
}

void writeEntitySettings(QJsonObject& e, const EntityProps& props) {
    EntityProps tidy = props;
    tidy.tidySettings();   // (what only says what the class says anyway is not worth writing)
    const EntityClass* cls = entityClass(props.classname);
    for (const auto& [key, value] : tidy.settings) {
        const QString k = QString::fromStdString(key);
        if (generalEntityKey(k)) continue;
        const ClassProperty* p = cls ? cls->property(key) : nullptr;
        if (p && p->kind == ClassProperty::Number) e[k] = tidy.number(key);
        else if (p && p->kind == ClassProperty::Flag) e[k] = tidy.flag(key);
        else e[k] = QString::fromStdString(value);
    }
}

void readEntitySettings(const QJsonObject& e, EntityProps& props) {
    for (auto it = e.begin(); it != e.end(); ++it) {
        if (generalEntityKey(it.key())) continue;
        const std::string key = it.key().toStdString();
        const QJsonValue v = it.value();
        if (v.isString()) props.setText(key, v.toString().toStdString());
        else if (v.isBool()) props.setFlag(key, v.toBool());
        else if (v.isDouble()) props.setNumber(key, v.toDouble());
        else if (const QJsonArray a = v.toArray(); a.size() >= 3) {
            // a colour as it was written before settings were text: three numbers, 0 .. 1
            props.setColour(key, Color(float(a[0].toDouble()), float(a[1].toDouble()), float(a[2].toDouble())));
            // (a func_water with a colour at all meant it to be used)
            if (key == "waterColor") props.setFlag("waterTinted", true);
        }
    }
}

QJsonArray vec(const Vec3& v) { return QJsonArray{v.x, v.y, v.z}; }
Vec3 vec(const QJsonValue& j) {
    QJsonArray a = j.toArray();
    return a.size() >= 3 ? Vec3(a[0].toDouble(), a[1].toDouble(), a[2].toDouble()) : Vec3();
}
QJsonArray ids(const std::vector<Id>& v) {
    QJsonArray a;
    for (Id i : v) a.append(i);
    return a;
}
std::vector<Id> ids(const QJsonValue& j) {
    std::vector<Id> r;
    for (const auto& x : j.toArray()) r.push_back(x.toInt());
    return r;
}

QJsonObject sideToJson(const FaceSide& s) {
    QJsonObject o;
    o["material"] = s.material;
    if (s.tex.valid) {
        QJsonObject uv;
        uv["origin"] = vec(s.tex.origin);
        uv["u"] = vec(s.tex.u);
        uv["v"] = vec(s.tex.v);
        if (s.tex.shared) uv["shared"] = true;
        if (s.tex.projected) uv["projected"] = true;
        if (s.tex.hasCorners()) {
            QJsonArray corners;
            for (size_t k = 0; k < s.tex.cornerPos.size(); ++k) {
                const Vec3& p = s.tex.cornerPos[k];
                corners.append(QJsonArray{p.x, p.y, p.z, s.tex.cornerFix[k].x, s.tex.cornerFix[k].y});
            }
            uv["corners"] = corners;
            QJsonArray loops;
            for (int L : s.tex.cornerLoops) loops.append(L);
            uv["cornerLoops"] = loops;
        }
        o["uv"] = uv;
    }
    if (s.axis.length2() > 0.5) o["axis"] = vec(s.axis);
    return o;
}

FaceSide sideFromJson(const QJsonObject& o) {
    FaceSide s;
    s.material = o.value("material").toInt(kNone);
    if (o.contains("uv")) {
        QJsonObject uv = o["uv"].toObject();
        s.tex.valid = true;
        s.tex.origin = vec(uv["origin"]);
        s.tex.u = vec(uv["u"]);
        s.tex.v = vec(uv["v"]);
        s.tex.shared = uv.value("shared").toBool(false);
        s.tex.projected = uv.value("projected").toBool(false);
        for (const QJsonValue& c : uv.value("corners").toArray()) {
            const QJsonArray a = c.toArray();
            if (a.size() != 5) continue;
            s.tex.cornerPos.push_back(Vec3(a[0].toDouble(), a[1].toDouble(), a[2].toDouble()));
            s.tex.cornerFix.push_back(Vec2(a[3].toDouble(), a[4].toDouble()));
        }
        for (const QJsonValue& L : uv.value("cornerLoops").toArray()) s.tex.cornerLoops.push_back(L.toInt());
    }
    if (o.contains("axis")) s.axis = vec(o["axis"]).normalized();
    return s;
}

} // namespace

namespace {

// Saving or opening a .forma package (format 2, a zip): its files. Saving, each picture and shader goes in as a file
// of its own (once, however many use it) and the JSON names it; opening, they are looked up there.
struct PackOut {
    std::vector<std::pair<QString, QByteArray>> files;
    std::map<QByteArray, QString> byHash;
    QString add(const QString& dir, const QByteArray& bytes, const QString& ext) {
        const QByteArray h = QCryptographicHash::hash(bytes, QCryptographicHash::Sha1).toHex().left(16);
        if (auto it = byHash.find(h + ext.toLatin1()); it != byHash.end()) return it->second;
        const QString name = dir + QLatin1Char('/') + QString::fromLatin1(h) + ext;
        files.push_back({name, bytes});
        byHash[h + ext.toLatin1()] = name;
        return name;
    }
};
thread_local PackOut* gPackOut = nullptr;
std::atomic<IoProgress*> gProgress{nullptr};
void progressStage(IoStage s, int total = 0) {
    if (IoProgress* p = gProgress.load()) p->total = total, p->done = 0, p->stage = int(s);
}
void progressStep() {
    if (IoProgress* p = gProgress.load()) ++p->done;
}
thread_local const std::map<QString, QByteArray>* gPackIn = nullptr;
// The meshes of a binary .forma (core/BodyFile.h), being written or read: the JSON names each by its number here
// ("mesh"). Null: they are in the JSON itself.
thread_local std::vector<QByteArray>* gMeshesOut = nullptr;
thread_local const std::vector<QByteArray>* gMeshesIn = nullptr;
template <class T> struct Scoped {   // (set while it lives)
    T*& at;
    T* was;
    Scoped(T*& at, T* now) : at(at), was(at) { at = now; }
    ~Scoped() { at = was; }
};
std::string_view viewOf(const QByteArray& b) { return {b.constData(), size_t(b.size())}; }
thread_local MaskBudget* gMaskBudget = nullptr;   // (the model being read: what its paint may still take)

QJsonObject textureToJson(const Texture& tex) {
    QJsonObject t;
    t["mime"] = QString::fromStdString(tex.mime);
    t["width"] = tex.worldWidth;
    t["height"] = tex.worldHeight;
    QByteArray bytes(reinterpret_cast<const char*>(tex.data->data()), (qsizetype)tex.data->size());
    if (gPackOut) t["file"] = gPackOut->add(QStringLiteral("textures"), bytes, tex.mime == "image/jpeg" ? QStringLiteral(".jpg") : QStringLiteral(".png"));
    else t["data"] = QString::fromLatin1(bytes.toBase64());
    return t;
}

bool textureFromJson(const QJsonObject& t, Texture& out) {
    Texture tex;
    QByteArray bytes;
    if (t.contains("file") && gPackIn) {   // (in the package: its own file)
        auto it = gPackIn->find(t["file"].toString());
        if (it == gPackIn->end()) return false;
        bytes = it->second;
    } else bytes = QByteArray::fromBase64(t["data"].toString().toLatin1());
    if (!textureFromBytes(bytes, tex)) return false;
    tex.worldWidth = t.value("width").toDouble(1.0);
    tex.worldHeight = t.value("height").toDouble(1.0);
    out = tex;
    return true;
}

const char* objectKindKey(SceneObject::Kind k) {
    switch (k) {
    case SceneObject::SpotLight: return "spot";
    case SceneObject::DirectionalLight: return "directional";
    case SceneObject::ViewCamera: return "camera";
    case SceneObject::SpawnPoint: return "spawn";
    default: return "point";
    }
}

QJsonObject objectToJson(const SceneObject& o) {
    QJsonObject j;
    j["kind"] = objectKindKey(o.kind);
    j["name"] = QString::fromStdString(o.name);
    j["pos"] = vec(o.pos);
    if (o.aims()) j["target"] = vec(o.target);
    if (o.hidden) j["hidden"] = true;
    if (o.locked) j["locked"] = true;
    if (o.isLight()) {
        j["enabled"] = o.enabled;
        j["color"] = QJsonArray{o.color.r, o.color.g, o.color.b, o.color.a};
        j["intensity"] = o.intensity;
        if (o.kind != SceneObject::DirectionalLight) j["range"] = o.range;
        if (o.kind == SceneObject::SpotLight) {
            j["coneAngle"] = o.coneAngle;
            j["softness"] = o.softness;
        }
    } else if (o.isCamera()) {
        j["fov"] = o.fov;
        j["perspective"] = o.perspective;
    }
    return j;
}

SceneObject objectFromJson(const QJsonObject& j) {
    SceneObject o;
    const QString k = j["kind"].toString();
    o.kind = k == "spot" ? SceneObject::SpotLight : k == "directional" ? SceneObject::DirectionalLight
           : k == "camera" ? SceneObject::ViewCamera : k == "spawn" ? SceneObject::SpawnPoint : SceneObject::PointLight;
    o.name = j["name"].toString().toStdString();
    o.pos = vec(j["pos"]);
    o.target = j.contains("target") ? vec(j["target"]) : o.pos;
    o.hidden = j["hidden"].toBool();
    o.locked = j["locked"].toBool();
    o.enabled = j["enabled"].toBool(true);
    QJsonArray c = j["color"].toArray();
    if (c.size() >= 3) o.color = Color((float)c[0].toDouble(), (float)c[1].toDouble(), (float)c[2].toDouble());
    o.intensity = j["intensity"].toDouble(o.intensity);
    o.range = j["range"].toDouble(o.range);
    o.coneAngle = j["coneAngle"].toDouble(o.coneAngle);
    o.softness = j["softness"].toDouble(o.softness);
    o.fov = j["fov"].toDouble(o.fov);
    o.perspective = j["perspective"].toBool(true);
    return o;
}

} // namespace

QJsonObject graphToJson(const MaterialGraph& g) {
    QJsonArray nodes, links;
    for (const GraphNode& n : g.nodes) {
        QJsonObject o{{"id", n.id}, {"type", QString::fromStdString(n.type)}, {"x", n.x}, {"y", n.y}};
        QJsonArray values;
        for (const auto& v : n.values) values.append(QJsonArray{v[0], v[1], v[2], v[3]});
        if (!values.isEmpty()) o["values"] = values;
        QJsonObject opts;
        for (const auto& [k, v] : n.options) opts[QString::fromStdString(k)] = QString::fromStdString(v);
        if (!opts.isEmpty()) o["options"] = opts;
        nodes.append(o);
    }
    for (const GraphLink& l : g.links) links.append(QJsonArray{l.from, l.out, l.to, l.in});
    return QJsonObject{{"nodes", nodes}, {"links", links}};
}

MaterialGraph graphFromJson(const QJsonObject& o) {
    constexpr int kMaxNodes = 4096, kMaxLinks = 16384;
    MaterialGraph g;
    std::set<int> ids;
    for (const QJsonValue& v : o["nodes"].toArray()) {
        if ((int)g.nodes.size() >= kMaxNodes) break;
        const QJsonObject j = v.toObject();
        GraphNode n;
        n.id = j["id"].toInt();
        n.type = j["type"].toString().left(64).toStdString();
        if (n.id <= 0 || !ids.insert(n.id).second) continue;
        n.x = j["x"].toDouble(), n.y = j["y"].toDouble();
        if (!std::isfinite(n.x) || !std::isfinite(n.y)) n.x = n.y = 0;
        for (const QJsonValue& a : j["values"].toArray()) {
            if (n.values.size() >= 16) break;
            const QJsonArray arr = a.toArray();
            std::array<float, 4> val{0, 0, 0, 0};
            for (int i = 0; i < 4 && i < arr.size(); ++i) val[size_t(i)] = (float)arr[i].toDouble();
            n.values.push_back(val);
        }
        const QJsonObject opts = j["options"].toObject();
        for (auto it = opts.begin(); it != opts.end() && n.options.size() < 16; ++it)
            n.options[it.key().left(32).toStdString()] = it.value().toString().left(16384).toStdString();
        g.nodes.push_back(std::move(n));
    }
    for (const QJsonValue& v : o["links"].toArray()) {
        if ((int)g.links.size() >= kMaxLinks) break;
        const QJsonArray a = v.toArray();
        if (a.size() != 4) continue;
        const GraphLink l{a[0].toInt(), a[1].toInt(), a[2].toInt(), a[3].toInt()};
        if (!ids.count(l.from) || !ids.count(l.to) || g.linkInto(l.to, l.in)) continue;
        if (l.from == l.to || g.reaches(l.to, l.from)) continue;   // (no loops)
        g.links.push_back(l);
    }
    g.normalize();
    return g;
}

QJsonObject surfaceToJson(const SurfaceSpec& s) {
    static const char* const patterns[] = {"map", "noise", "stones", "ripples"};
    static const char* const shapes[] = {"rock", "pebble", "tuft", "grass"};
    QJsonObject o;
    if (s.relief > 0) {
        o["relief"] = QJsonObject{{"amount", s.relief}, {"midlevel", s.midlevel}, {"detail", s.detail},
                                  {"pattern", patterns[std::clamp(s.pattern, 0, 3)]}, {"scale", s.patternScale}, {"seed", (double)s.seed}};
    }
    if (s.layers > 0) o["layers"] = QJsonObject{{"count", s.layers}, {"height", s.layerHeight}, {"density", s.layerDensity}};
    QJsonArray sc;
    for (const SurfaceScatter& t : s.scatter)
        sc.append(QJsonObject{{"shape", shapes[std::clamp(t.shape, 0, 3)]}, {"density", t.density}, {"size", QJsonArray{t.sizeMin, t.sizeMax}},
                              {"sink", t.sink}, {"clump", t.clump}, {"clumpScale", t.clumpScale}, {"seed", (double)t.seed},
                              {"tint", QJsonArray{t.tint.r, t.tint.g, t.tint.b}}});
    if (!sc.isEmpty()) o["scatter"] = sc;
    QJsonArray pr;
    for (const SurfaceProp& p : s.props) {
        QJsonObject j{{"density", p.density}, {"size", QJsonArray{p.sizeMin, p.sizeMax}}, {"seed", (double)p.seed},
                      {"random", QJsonArray{p.random[0], p.random[1], p.random[2]}}, {"angle", QJsonArray{p.angle[0], p.angle[1], p.angle[2]}},
                      {"collides", p.collides}};
        if (p.component.empty())
            j["generator"] = QString::fromStdString(p.generator), j["kind"] = QString::fromStdString(p.kind), j["variants"] = p.variants;
        else
            j["component"] = QString::fromStdString(p.component);
        if (p.followGround) j["followGround"] = true;
        pr.append(j);
    }
    if (!pr.isEmpty()) o["props"] = pr;
    if (s.vary || s.varyTint > 0)
        o["variation"] = QJsonObject{{"tiles", s.vary}, {"seed", (double)s.varySeed}, {"tint", s.varyTint}, {"scale", s.varyScale}};
    return o;
}

SurfaceSpec surfaceFromJson(const QJsonObject& o) {
    SurfaceSpec s;
    auto num = [](const QJsonValue& v, double def, double lo, double hi) { return std::clamp(v.toDouble(def), lo, hi); };
    auto seed = [](const QJsonValue& v) { return (uint32_t)std::clamp(v.toDouble(1), 0.0, 4294967295.0); };
    if (const QJsonObject r = o["relief"].toObject(); !r.isEmpty()) {
        s.relief = num(r["amount"], 0, 0, 10);
        s.midlevel = num(r["midlevel"], 0.5, 0, 1);
        s.detail = num(r["detail"], 0.1, 0.01, 10);
        const QString p = r["pattern"].toString();
        s.pattern = p == "noise" ? SurfaceSpec::Noise : p == "stones" ? SurfaceSpec::Stones : p == "ripples" ? SurfaceSpec::Ripples : SurfaceSpec::HeightMap;
        s.patternScale = num(r["scale"], 0.6, 0.005, 100);
        s.seed = seed(r["seed"]);
    }
    if (const QJsonObject l = o["layers"].toObject(); !l.isEmpty()) {
        s.layers = (int)num(l["count"], 0, 0, 64);
        s.layerHeight = num(l["height"], 0.06, 0.001, 5);
        s.layerDensity = num(l["density"], 90, 1, 1000);
    }
    for (const QJsonValue& v : o["scatter"].toArray()) {
        if (s.scatter.size() >= 8) break;
        const QJsonObject t = v.toObject();
        SurfaceScatter c;
        const QString shape = t["shape"].toString();
        c.shape = shape == "pebble" ? SurfaceScatter::Pebble : shape == "tuft" ? SurfaceScatter::Tuft : shape == "grass" ? SurfaceScatter::Grass : SurfaceScatter::Rock;
        c.density = num(t["density"], 1.5, 0, 400);
        const QJsonArray sz = t["size"].toArray();
        if (sz.size() == 2) c.sizeMin = num(sz[0], 0.08, 0.001, 20), c.sizeMax = num(sz[1], 0.3, 0.001, 20);
        c.sink = num(t["sink"], 0.35, 0, 0.95);
        c.clump = num(t["clump"], 0, 0, 1);
        c.clumpScale = num(t["clumpScale"], 4, 0.05, 1000);
        c.seed = seed(t["seed"]);
        const QJsonArray tint = t["tint"].toArray();
        if (tint.size() >= 3) c.tint = Color((float)tint[0].toDouble(), (float)tint[1].toDouble(), (float)tint[2].toDouble());
        s.scatter.push_back(c);
    }
    for (const QJsonValue& v : o["props"].toArray()) {
        if (s.props.size() >= 16) break;
        const QJsonObject t = v.toObject();
        SurfaceProp p;
        p.generator = t["generator"].toString(t.contains("component") ? QString() : QStringLiteral("Tree Generator")).toStdString();
        p.kind = t["kind"].toString().toStdString();
        p.density = num(t["density"], 1, 0, 10000);
        const QJsonArray sz = t["size"].toArray();
        if (sz.size() == 2) p.sizeMin = num(sz[0], 0.8, 0.01, 100), p.sizeMax = num(sz[1], 1.25, 0.01, 100);
        p.variants = (int)num(t["variants"], 4, 1, 32);
        p.seed = seed(t["seed"]);
        p.component = t["component"].toString().left(128).toStdString();
        const QJsonArray rnd = t["random"].toArray(), ang = t["angle"].toArray();
        for (int k = 0; k < 3; ++k) {
            if (rnd.size() == 3) p.random[k] = rnd[k].toBool();
            if (ang.size() == 3) p.angle[k] = num(ang[k], p.angle[k], -360, 360);
        }
        p.followGround = t["followGround"].toBool();
        p.collides = t["collides"].toBool(p.component.empty() && p.generator == "Rock Generator");   // (before: rocks did)
        s.props.push_back(p);
    }
    if (const QJsonObject va = o["variation"].toObject(); !va.isEmpty()) {
        s.vary = va["tiles"].toBool();
        s.varySeed = seed(va["seed"]);
        s.varyTint = num(va["tint"], 0, 0, 1);
        s.varyScale = num(va["scale"], 6, 0.05, 10000);
    }
    return s;
}

QJsonObject materialToJson(const Material& m) {
    QJsonObject o;
    o["name"] = QString::fromStdString(m.name);
    o["color"] = QJsonArray{m.color.r, m.color.g, m.color.b, m.color.a};
    o["opacity"] = m.opacity;
    if (m.hasTexture()) o["texture"] = textureToJson(m.texture);
    if (m.pbr) o["pbr"] = true;
    if (m.advanced()) {
        o["baseStrength"] = m.baseStrength;
        o["emission"] = QJsonArray{m.emission.r, m.emission.g, m.emission.b, m.emission.a};
        if (m.flipNormalY) o["flipNormalY"] = true;
        if (m.blend) o["blend"] = true;
        QJsonObject maps;
        for (int i = 0; i < MapSlotCount; ++i) {
            QJsonObject e;
            e["strength"] = m.maps[i].strength;
            if (m.maps[i].tex.valid()) e["texture"] = textureToJson(m.maps[i].tex);
            maps[QString::fromLatin1(mapSlotKey((MapSlot)i))] = e;
        }
        o["maps"] = maps;
    }
    if (!m.shader.empty()) {
        o["shaderOn"] = m.shaderOn;
        if (gPackOut) o["shaderFile"] = gPackOut->add(QStringLiteral("shaders"), QByteArray::fromStdString(m.shader), QStringLiteral(".glsl"));
        else o["shader"] = QString::fromStdString(m.shader);
        QJsonObject props;
        for (const auto& [name, v] : m.shaderProps) props[QString::fromStdString(name)] = QJsonArray{v[0], v[1], v[2], v[3]};
        if (!props.isEmpty()) o["shaderProps"] = props;
    }
    if (m.fromGraph()) o["graph"] = graphToJson(m.graph);   // (Materia's node graph: the shader is made from it)
    if (m.surface.any()) o["surface"] = surfaceToJson(m.surface);   // (relief, layers, scattered things, variation)
    if (m.cutout) o["cutout"] = true;
    if (m.foliage) o["foliage"] = true;
    if (m.surfaceOnly) o["surfaceOnly"] = true;
    return o;
}

Material materialFromJson(const QJsonObject& o) {
    Material m;
    m.name = o["name"].toString().toStdString();
    QJsonArray c = o["color"].toArray();
    if (c.size() >= 3)
        m.color = Color((float)c[0].toDouble(), (float)c[1].toDouble(), (float)c[2].toDouble(),
                        c.size() > 3 ? (float)c[3].toDouble() : 1.0f);
    m.opacity = (float)o.value("opacity").toDouble(1.0);
    if (o.contains("texture")) textureFromJson(o["texture"].toObject(), m.texture);
    m.pbr = o["pbr"].toBool();
    m.baseStrength = (float)o.value("baseStrength").toDouble(1.0);
    QJsonArray em = o["emission"].toArray();
    if (em.size() >= 3) m.emission = Color((float)em[0].toDouble(), (float)em[1].toDouble(), (float)em[2].toDouble());
    m.flipNormalY = o["flipNormalY"].toBool();
    m.blend = o["blend"].toBool();
    const QJsonObject maps = o["maps"].toObject();
    for (int i = 0; i < MapSlotCount; ++i) {
        const QJsonObject e = maps[QString::fromLatin1(mapSlotKey((MapSlot)i))].toObject();
        m.maps[i].strength = (float)e.value("strength").toDouble(m.maps[i].strength);
        if (e.contains("texture")) textureFromJson(e["texture"].toObject(), m.maps[i].tex);
    }
    m.shaderOn = o["shaderOn"].toBool();
    m.shader = o["shader"].toString().toStdString();
    if (o.contains("shaderFile") && gPackIn)   // (in the package: its own file)
        if (auto it = gPackIn->find(o["shaderFile"].toString()); it != gPackIn->end()) m.shader = it->second.toStdString();
    const QJsonObject props = o["shaderProps"].toObject();
    for (auto it = props.begin(); it != props.end(); ++it) {
        const QJsonArray a = it.value().toArray();
        std::array<float, 4> v{0, 0, 0, 1};
        for (int i = 0; i < 4 && i < a.size(); ++i) v[i] = (float)a[i].toDouble();
        m.shaderProps[it.key().toStdString()] = v;
    }
    if (o["graph"].isObject()) m.graph = graphFromJson(o["graph"].toObject());
    if (o["surface"].isObject()) m.surface = surfaceFromJson(o["surface"].toObject());
    m.cutout = o["cutout"].toBool();
    m.foliage = o["foliage"].toBool();
    m.surfaceOnly = o["surfaceOnly"].toBool();
    return m;
}

namespace {
// A face's Material Brush paint (core/PaintMask.h, "in a file": the pictures' layout, what is kept as read, the
// budget, all Animus'), each picture in a package's masks/.
// A mask's pictures, as PNG (maskToJson names them): made on their own, so a mesh's are made all at once
std::vector<QByteArray> maskPictures(const FaceMask& mk) {
    std::vector<QByteArray> out;
    for (size_t p = 0; p < maskPictureCount(mk.tiles.size()); ++p) {
        int w, h;
        const std::vector<uint8_t> rgba = maskPicture(mk, p, w, h);
        const QImage img(rgba.data(), w, h, w * 4, QImage::Format_RGBA8888);
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        img.save(&buf, "PNG");
        out.push_back(std::move(png));
    }
    return out;
}

QJsonObject maskToJson(const FaceMask& mk, const std::vector<QByteArray>& pngs) {
    QJsonObject o;
    o["origin"] = vec(mk.origin);
    o["u"] = vec(mk.u);
    o["v"] = vec(mk.v);
    o["mats"] = QJsonArray{mk.mats[0], mk.mats[1], mk.mats[2], mk.mats[3]};
    QJsonArray keys, pictures;
    for (const auto& [key, t] : mk.tiles) keys.append(QJsonArray{key.first, key.second});
    for (const QByteArray& png : pngs) {
        if (gPackOut) pictures.append(QJsonObject{{"file", gPackOut->add(QStringLiteral("masks"), png, QStringLiteral(".png"))}});
        else pictures.append(QJsonObject{{"data", QString::fromLatin1(png.toBase64())}});
    }
    o["tiles"] = keys;
    o["pictures"] = pictures;
    return o;
}

// (pack: the package's files, as gPackIn; given, as this runs on threads of its own). Not yet compacted, nor
// taken from the budget: finishedMask.
std::shared_ptr<FaceMask> maskFromJson(const QJsonObject& o, const std::map<QString, QByteArray>* pack, int materials) {
    std::array<int, kMaskSlots> mats{-1, -1, -1, -1};
    const QJsonArray ma = o["mats"].toArray();
    for (int i = 0; i < kMaskSlots && i < ma.size(); ++i) mats[i] = ma[i].toInt(-1);
    auto mk = maskFromFrame(vec(o["origin"]), vec(o["u"]), vec(o["v"]), mats, materials);
    if (!mk) return nullptr;
    const QJsonArray ka = o["tiles"].toArray(), pictures = o["pictures"].toArray();
    if (size_t(pictures.size()) != maskPictureCount(size_t(ka.size()))) return nullptr;
    std::vector<MaskTileKey> keys;
    keys.reserve(size_t(ka.size()));
    for (const auto& kj : ka) {
        const QJsonArray k = kj.toArray();
        keys.push_back(k.size() == 2 && k[0].isDouble() && k[1].isDouble() ? MaskTileKey{k[0].toInt(), k[1].toInt()} : kNoMaskKey);
    }
    for (int p = 0; p < pictures.size(); ++p) {
        const QJsonObject po = pictures[p].toObject();
        QByteArray png;
        if (po.contains("data")) png = QByteArray::fromBase64(po["data"].toString().toLatin1());
        else if (pack) {
            auto it = pack->find(po["file"].toString());
            if (it == pack->end()) return nullptr;
            png = it->second;
        }
        QImage img;
        if (!img.loadFromData(png, "PNG")) return nullptr;
        img = img.convertToFormat(QImage::Format_RGBA8888);
        if (!readMaskPicture(*mk, keys, size_t(p), img.constBits(), img.width(), img.height(), size_t(img.bytesPerLine()))) return nullptr;
    }
    return mk;
}
} // namespace

QJsonObject meshToJson(const Mesh& meshIn) {
    Mesh mesh = meshIn;
    mesh.compact();
    // the faces' paint as pictures, all made at once
    std::vector<const FaceMask*> masks;
    for (const Face& f : mesh.faces)
        if (f.alive && f.mask && !f.mask->tiles.empty()) masks.push_back(f.mask.get());
    std::vector<std::vector<QByteArray>> pngs(masks.size());
    if (!masks.empty()) progressStage(IoStage::Paint, (int)masks.size());
    parallelFor(masks.size(), [&](size_t i) {
        pngs[i] = maskPictures(*masks[i]);
        progressStep();
    });
    if (!masks.empty()) progressStage(IoStage::Model);
    std::map<const FaceMask*, size_t> pngOf;
    for (size_t i = 0; i < masks.size(); ++i) pngOf[masks[i]] = i;
    QJsonObject root;
    if (gMeshesOut) {
        root["mesh"] = (int)gMeshesOut->size();
        gMeshesOut->push_back(QByteArray::fromStdString(packMesh(mesh)));
        QJsonArray painted;
        for (Id f = 0; f < (Id)mesh.faces.size(); ++f)
            if (const auto& mk = mesh.faces[f].mask; mk && !mk->tiles.empty()) painted.append(QJsonArray{f, maskToJson(*mk, pngs[pngOf.at(mk.get())])});
        if (!painted.isEmpty()) root["masks"] = painted;
        return root;
    }
    QJsonArray verts, edges, faces;
    QJsonArray paint;
    for (Id i = 0; i < (Id)mesh.vertices.size(); ++i) {
        const Vertex& v = mesh.vertices[i];
        verts.append(vec(v.p));
        for (const PaintWeight& w : v.paint)
            paint.append(w.scale != 1 ? QJsonArray{i, w.material, w.weight, w.scale} : QJsonArray{i, w.material, w.weight});
    }
    for (const Edge& e : mesh.edges) {
        QJsonObject o;
        o["v"] = QJsonArray{e.v[0], e.v[1]};
        if (e.soft) o["soft"] = true;
        if (e.smooth) o["smooth"] = true;
        if (e.hidden) o["hidden"] = true;
        if (e.curve != kNone) o["curve"] = e.curve;
        edges.append(o);
    }
    for (const Face& f : mesh.faces) {
        QJsonObject o;
        o["outer"] = ids(f.outer);
        if (!f.holes.empty()) {
            QJsonArray hs;
            for (const auto& h : f.holes) hs.append(ids(h));
            o["holes"] = hs;
        }
        o["normal"] = vec(f.normal);
        if (f.hidden) o["hidden"] = true;
        o["front"] = sideToJson(f.front);
        o["back"] = sideToJson(f.back);
        if (f.mask && !f.mask->tiles.empty()) o["mask"] = maskToJson(*f.mask, pngs[pngOf.at(f.mask.get())]);
        faces.append(o);
    }
    root["vertices"] = verts;
    root["edges"] = edges;
    root["faces"] = faces;
    if (!paint.isEmpty()) root["paint"] = paint;
    root["nextCurve"] = mesh.nextCurve();
    return root;
}

bool meshFromJson(const QJsonObject& root, Mesh& mesh, int materials) {
    mesh = Mesh();
    std::vector<std::pair<Id, QJsonObject>> maskJson;   // (the faces' paint, read after them)
    const bool packed = gMeshesIn && root.contains("mesh");
    if (packed) {
        const int n = root["mesh"].toInt(-1);
        std::vector<Id> fileFaces;
        if (n < 0 || n >= (int)gMeshesIn->size() || !unpackMesh(viewOf((*gMeshesIn)[n]), mesh, &fileFaces)) return false;
        std::set<Id> seen;
        for (const auto& pj : root["masks"].toArray()) {
            const QJsonArray a = pj.toArray();
            const int f = a.size() == 2 ? a[0].toInt(-1) : -1;
            if (f >= 0 && f < (int)fileFaces.size() && fileFaces[f] != kNone && seen.insert(f).second) maskJson.push_back({fileFaces[f], a[1].toObject()});
        }
    }
    for (const auto& v : root["vertices"].toArray()) {
        Vertex vx;
        vx.p = vec(v);
        mesh.vertices.push_back(vx);
    }
    const Id nv = (Id)mesh.vertices.size();
    for (const auto& pj : root["paint"].toArray()) {
        QJsonArray a = pj.toArray();
        if (a.size() != 3 && a.size() != 4) continue;   // [vertex, material, weight (, scale)]
        Id v = a[0].toInt(-1);
        float w = (float)a[2].toDouble();
        if (v < 0 || v >= nv || w <= 0) continue;
        const float sc = a.size() == 4 ? std::clamp((float)a[3].toDouble(1), 0.05f, 20.0f) : 1.0f;
        mesh.vertices[v].paint.push_back({a[1].toInt(kNone), std::min(w, 1.0f), sc});
    }
    for (const auto& ej : root["edges"].toArray()) {
        QJsonObject o = ej.toObject();
        QJsonArray va = o["v"].toArray();
        if (va.size() != 2) continue;
        Edge e;
        e.v[0] = va[0].toInt();
        e.v[1] = va[1].toInt();
        if (e.v[0] < 0 || e.v[1] < 0 || e.v[0] >= nv || e.v[1] >= nv || e.v[0] == e.v[1]) continue;
        e.soft = o["soft"].toBool();
        e.smooth = o["smooth"].toBool();
        e.hidden = o["hidden"].toBool();
        e.curve = o.value("curve").toInt(kNone);
        mesh.edges.push_back(e);
    }
    for (const auto& fj : root["faces"].toArray()) {
        QJsonObject o = fj.toObject();
        Face f;
        f.outer = ids(o["outer"]);
        for (const auto& h : o["holes"].toArray()) f.holes.push_back(ids(h));
        bool ok = f.outer.size() >= 3;
        for (Id v : f.outer) ok = ok && v >= 0 && v < nv;
        for (const auto& h : f.holes)
            for (Id v : h) ok = ok && v >= 0 && v < nv;
        if (!ok) continue;
        f.normal = vec(o["normal"]).normalized();
        f.hidden = o["hidden"].toBool();
        f.front = sideFromJson(o["front"].toObject());
        f.back = sideFromJson(o["back"].toObject());
        if (o["mask"].isObject()) maskJson.push_back({(Id)mesh.faces.size(), o["mask"].toObject()});
        mesh.faces.push_back(std::move(f));
    }
    // the faces' paint: its pictures read all at once, each mask made as small as it can be as it is read (masks
    // painted before the Material Brush kept to its faces hold several times the tiles they need)
    const std::map<QString, QByteArray>* pack = gPackIn;
    if (!maskJson.empty()) progressStage(IoStage::Paint, (int)maskJson.size());
    MaskBudget own;   // (the model's, when one is being read: all its meshes' paint together)
    MaskBudget& budget = gMaskBudget ? *gMaskBudget : own;
    parallelFor(maskJson.size(), [&](size_t i) {
        Face& f = mesh.faces[maskJson[i].first];
        auto mk = budget.left.load() > 0 ? maskFromJson(maskJson[i].second, pack, materials) : nullptr;
        progressStep();
        if (!mk) return;
        std::vector<Vec3> corners;
        for (Id v : f.outer)
            if (v >= 0 && v < nv) corners.push_back(mesh.vertices[v].p);
        if (corners.size() != f.outer.size()) corners.clear();
        f.mask = finishedMask(mk, corners, budget);
    });
    if (own.over) qWarning("model: its Material Brush paint is more than %zu MB: what did not fit is left out", kMaxMaskBytes >> 20);
    if (!maskJson.empty()) progressStage(IoStage::Model);
    mesh.compact(); // rebuilds lookup tables
    // Make sure every face loop edge exists, and normals are valid.
    for (Id f = 0; f < (Id)mesh.faces.size(); ++f) {
        if (mesh.faces[f].normal.length2() < 0.5) mesh.recomputeNormal(f);
        auto ensure = [&](const std::vector<Id>& L) {
            for (size_t i = 0; i < L.size(); ++i) mesh.addEdgeRaw(L[i], L[(i + 1) % L.size()]);
        };
        ensure(mesh.faces[f].outer);   // (it adds edges only: the faces stay where they are)
        for (const auto& h : mesh.faces[f].holes) ensure(h);
    }
    if (!packed) mesh.setNextCurve(std::max<Id>(root.value("nextCurve").toInt(1), 1));
    for (const Edge& e : mesh.edges)
        if (e.curve >= mesh.nextCurve()) mesh.setNextCurve(e.curve + 1);
    mesh.touch();
    return true;
}

// A plugin's extra data: kept in the file as the text it is (not re-parsed: the order
// of its keys, which the format it came from may care about, stays as it was).
static QJsonValue extraToJson(const std::string& text) { return QString::fromStdString(text); }
static std::string extraFromJson(const QJsonValue& v) {
    if (v.isObject()) return QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact).toStdString();
    if (v.isArray()) return QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact).toStdString();
    return v.toString().toStdString();
}

namespace {

// A skeleton: its living bones renumbered, bindings by the file's instance numbers, weights by the file's vertex
// numbers of the mesh it weights (saved compacted).
QJsonObject skeletonToJson(const Skeleton& sk, const Mesh& mesh, const std::map<Id, Id>& instMap) {
    std::map<Id, int> boneMap;
    for (Id b = 0; b < (Id)sk.bones.size(); ++b)
        if (sk.bones[b].alive) boneMap[b] = (int)boneMap.size();
    QJsonArray bones, binds, weights;
    for (Id b = 0; b < (Id)sk.bones.size(); ++b) {
        const Bone& bn = sk.bones[b];
        if (!bn.alive) continue;
        QJsonObject o;
        o["name"] = QString::fromStdString(bn.name);
        auto pit = boneMap.find(bn.parent);
        if (pit != boneMap.end()) o["parent"] = pit->second;
        o["head"] = vec(bn.head);
        o["tail"] = vec(bn.tail);
        if (bn.roll != 0) o["roll"] = bn.roll;
        if (bn.hidden) o["hidden"] = true;
        if (bn.locked) o["locked"] = true;
        if (bn.physics)
            o["physics"] = QJsonObject{{"on", true}, {"stiffness", bn.stiffness}, {"damping", bn.damping}, {"gravity", bn.gravity}};
        bones.append(o);
    }
    for (const BoneBinding& x : sk.bindings) {
        auto it = instMap.find(x.instance);
        auto bt = boneMap.find(x.bone);
        if (it != instMap.end() && bt != boneMap.end()) binds.append(QJsonObject{{"instance", (int)it->second}, {"bone", bt->second}});
    }
    Mesh copy = mesh;
    std::vector<Id> vmap;
    copy.compact(&vmap);
    for (const VertexWeights& w : sk.weights) {
        if (w.vertex < 0 || w.vertex >= (Id)vmap.size() || vmap[w.vertex] == kNone) continue;
        QJsonArray bs, ws;
        for (int k = 0; k < 4; ++k) {
            auto bt = boneMap.find(w.bone[k]);
            if (bt == boneMap.end() || w.weight[k] <= 0) continue;
            bs.append(bt->second);
            ws.append(w.weight[k]);
        }
        if (!bs.isEmpty()) weights.append(QJsonObject{{"v", vmap[w.vertex]}, {"bones", bs}, {"weights", ws}});
    }
    QJsonObject sj;
    sj["bones"] = bones;
    if (!binds.isEmpty()) sj["bindings"] = binds;
    if (!weights.isEmpty()) sj["weights"] = weights;
    return sj;
}

void skeletonFromJson(const QJsonObject& sj, Skeleton& sk, size_t vertexCount, const std::map<int, Id>& fileInstance) {
    const QJsonArray bones = sj["bones"].toArray();
    for (const auto& bv : bones) {
        const QJsonObject o = bv.toObject();
        Bone b;
        b.name = o["name"].toString().toStdString();
        const int p = o["parent"].toInt(-1);
        b.parent = p >= 0 && p < (int)bones.size() ? p : kNone;
        b.head = vec(o["head"]);
        b.tail = vec(o["tail"]);
        b.roll = o["roll"].toDouble();
        b.hidden = o["hidden"].toBool();
        b.locked = o["locked"].toBool();
        if (o["physics"].isObject()) {
            const QJsonObject ph = o["physics"].toObject();
            b.physics = ph["on"].toBool(true);
            b.stiffness = std::clamp(ph["stiffness"].toDouble(0.35), 0.0, 1.0);
            b.damping = std::clamp(ph["damping"].toDouble(0.25), 0.0, 1.0);
            b.gravity = std::clamp(ph["gravity"].toDouble(0.3), -1.0, 1.0);
        }
        sk.bones.push_back(b); // (as in the file: names and parents kept even if odd)
    }
    for (const auto& xv : sj["bindings"].toArray()) {
        const QJsonObject o = xv.toObject();
        auto it = fileInstance.find(o["instance"].toInt(-1));
        const int b = o["bone"].toInt(-1);
        if (it != fileInstance.end() && b >= 0 && b < (int)sk.bones.size()) sk.bind(it->second, b);
    }
    for (const auto& wv : sj["weights"].toArray()) {
        const QJsonObject o = wv.toObject();
        const int v = o["v"].toInt(-1);
        if (v < 0 || v >= (int)vertexCount) continue;
        const QJsonArray bs = o["bones"].toArray(), ws = o["weights"].toArray();
        VertexWeights w;
        w.vertex = v;
        float sum = 0;
        for (int k = 0, n = 0; k < bs.size() && k < ws.size() && n < 4; ++k) {
            const int b = bs[k].toInt(-1);
            const float x = (float)ws[k].toDouble();
            if (b < 0 || b >= (int)sk.bones.size() || !(x > 0)) continue;
            w.bone[n] = b, w.weight[n] = x, sum += x, ++n;
        }
        if (sum <= 0) continue;
        for (float& x : w.weight) x /= sum;
        sk.weights.push_back(w);
    }
}

} // namespace

namespace {
QJsonObject modelRoot(const ModelState& stateIn, const QJsonObject& view) {
    const ModelState state = closedState(stateIn);
    QJsonObject root = meshToJson(state.mesh);
    root["format"] = "Forma";
    root["version"] = gPackOut ? 2 : 1;   // (2: in a zip, its files beside it)
    root["units"] = "meter";
    root["up"] = "Z";

    QJsonArray mats;
    for (const Material& m : state.materials) mats.append(materialToJson(m));
    root["materials"] = mats;
    if (!state.extra.empty()) root["extra"] = extraToJson(state.extra);
    if (state.geometryLocked) root["geometryLocked"] = true;
    if (state.maskDensity != kMaskDensity) root["maskDensity"] = state.maskDensity;

    QJsonArray guides;
    for (const Guide& g : state.guides) {
        QJsonObject o;
        o["kind"] = g.kind == Guide::Line ? "line" : "point";
        o["p"] = vec(g.p);
        if (g.kind == Guide::Line) o["dir"] = vec(g.dir);
        guides.append(o);
    }
    root["guides"] = guides;

    // Only definitions in use, renumbered, parents first; only their instances.
    std::map<Id, Id> defMap, instMap;
    std::vector<Id> defOrder, instOrder;
    {
        std::map<Id, std::vector<Id>> kids;
        for (Id i = 0; i < (Id)state.instances.size(); ++i) {
            const Instance& in = state.instances[i];
            if (in.alive && in.parent != kNone && in.def >= 0 && in.def < (Id)state.defs.size()) kids[in.parent].push_back(i);
        }
        // Reversed post-order: a parent comes before all that is inside it, even a
        // definition that is also used elsewhere. The first root's stays number 0.
        std::set<Id> seen;
        std::function<void(Id)> visit = [&](Id d) {
            if (!seen.insert(d).second) return;
            for (auto it = kids[d].rbegin(); it != kids[d].rend(); ++it) visit(state.instances[*it].def);
            defOrder.push_back(d);
        };
        for (Id i = (Id)state.instances.size() - 1; i >= 0; --i) {
            const Instance& in = state.instances[i];
            if (in.alive && in.parent == kNone && in.def >= 0 && in.def < (Id)state.defs.size()) visit(in.def);
        }
        std::reverse(defOrder.begin(), defOrder.end());
        for (Id k = 0; k < (Id)defOrder.size(); ++k) defMap[defOrder[k]] = k;
        for (Id i = 0; i < (Id)state.instances.size(); ++i) {
            const Instance& in = state.instances[i];
            if (!in.alive) continue;
            // A point entity has no component at all (core/EntityClass.h): it is saved by its class and its place.
            const bool point = isPointInstance(state, i);
            if (!point && (in.def < 0 || in.def >= (Id)state.defs.size())) continue;
            if (in.parent != kNone && !defMap.count(in.parent)) continue;
            instMap[i] = (Id)instOrder.size();
            instOrder.push_back(i);
        }
    }
    QJsonArray comps, insts;
    for (Id dd : defOrder) {
        const ComponentDef& d = state.defs[dd];
        QJsonObject c = meshToJson(d.mesh);
        c["name"] = QString::fromStdString(d.name);
        c["uid"] = QString::fromStdString(d.uid);
        if (!d.extra.empty()) c["extra"] = extraToJson(d.extra);
        if (!d.prefab.empty()) c["prefab"] = QString::fromStdString(d.prefab);
        if (d.baked) c["baked"] = true;
        if (!d.skeleton.empty()) c["skeleton"] = skeletonToJson(d.skeleton, d.mesh, instMap);
        if (!d.states.empty()) {
            // Vertex ids as in the file, which holds the mesh compacted.
            Mesh copy = d.mesh;
            std::vector<Id> vmap;
            copy.compact(&vmap);
            QJsonArray states;
            for (const AnimState& as : d.states) {
                QJsonArray vs, ps, kidStates;
                for (size_t k = 0; k < as.verts.size(); ++k) {
                    const Id v = as.verts[k];
                    if (v < 0 || v >= (Id)vmap.size() || vmap[v] == kNone) continue;
                    vs.append(vmap[v]);
                    ps.append(as.pos[k].x);
                    ps.append(as.pos[k].y);
                    ps.append(as.pos[k].z);
                }
                for (const auto& [id, xf] : as.children) {
                    auto it = instMap.find(id);
                    if (it == instMap.end()) continue;
                    QJsonArray t;
                    for (double v : xf.m) t.append(v);
                    kidStates.append(QJsonObject{{"instance", it->second}, {"transform", t}});
                }
                QJsonObject so;
                so["name"] = QString::fromStdString(as.name);
                so["vertices"] = vs;
                so["positions"] = ps;
                if (!kidStates.isEmpty()) so["children"] = kidStates;
                states.append(so);
            }
            c["states"] = states;
        }
        comps.append(c);
    }
    for (Id i : instOrder) {
        const Instance& in = state.instances[i];
        QJsonObject o;
        if (in.def < 0) o["point"] = true;   // a point entity: no component, only where it is and what class it is
        else o["component"] = defMap[in.def];
        if (in.parent != kNone) o["parent"] = defMap[in.parent];
        QJsonArray xf;
        for (double v : in.xf.m) xf.append(v);
        o["transform"] = xf;
        if (in.hidden) o["hidden"] = true;
        if (in.locked) o["locked"] = true;
        if (!in.collides) o["collision"] = false;
        if (in.doubleSided) o["doubleSided"] = true;
        if (in.entity.isLive() || !in.entity.targetname.empty()) {
            QJsonObject e;
            e["classname"] = QString::fromStdString(in.entity.classname);
            e["targetname"] = QString::fromStdString(in.entity.targetname);
            QJsonArray targets;
            for (const EntityTarget& t : in.entity.targets) targets.append(QJsonObject{{"name", QString::fromStdString(t.name)}, {"delay", t.delay}});
            if (!targets.isEmpty()) e["targets"] = targets;
            e["startState"] = QString::fromStdString(in.entity.startState);
            e["script"] = QString::fromStdString(in.entity.script);
            writeEntitySettings(e, in.entity);
            if (in.entity.physics) {
                e["physics"] = true;
                e["mass"] = in.entity.mass;
                e["friction"] = in.entity.friction;
                e["bounce"] = in.entity.bounce;
            }
            o["entity"] = e;
        }
        insts.append(o);
    }
    if (!comps.isEmpty()) {
        root["components"] = comps;
        root["instances"] = insts;
    }
    QJsonArray objects;
    std::map<Id, int> objMap; // object id -> its number in the file
    for (Id i = 0; i < (Id)state.objects.size(); ++i)
        if (state.objects[i].alive) {
            objMap[i] = objects.size();
            objects.append(objectToJson(state.objects[i]));
        }
    if (!objects.isEmpty()) root["objects"] = objects;
    // Its baked shadows (Bake.h), while they fit the geometry: pages as pictures (in a package: lightmaps/), each chart
    // [root, instance, face, page, origin xyz, u xyz, v xyz] by their numbers in the file (-1: the loose geometry)
    if (state.bake && state.bake->signature == bakeSignature(state) && !state.bake->pages.empty()) {
        const BakeData& b = *state.bake;
        auto ranks = [](const Mesh& m) {   // (a face's number in the file: alive ones, in order)
            std::vector<int> r(m.faces.size(), -1);
            int n = 0;
            for (size_t f = 0; f < m.faces.size(); ++f)
                if (m.faces[f].alive) r[f] = n++;
            return r;
        };
        std::map<Id, std::vector<int>> defRanks;
        const std::vector<int> looseRanks = ranks(state.mesh);
        QJsonArray pages, charts;
        for (const std::vector<uint8_t>& pg : b.pages) {
            QImage img(pg.data(), b.pageSize, b.pageSize, b.pageSize * 4, QImage::Format_RGBA8888);
            QByteArray png;
            QBuffer buf(&png);
            buf.open(QIODevice::WriteOnly);
            img.save(&buf, "PNG");
            if (gPackOut) pages.append(gPackOut->add(QStringLiteral("lightmaps"), png, QStringLiteral(".png")));
            else pages.append(QJsonObject{{"data", QString::fromLatin1(png.toBase64())}});
        }
        for (const BakeChart& c : b.charts) {
            int root2 = -1, inst = -1, face = -1;
            if (c.instance == kNone) {
                if (c.face >= 0 && c.face < (Id)looseRanks.size()) face = looseRanks[(size_t)c.face];
            } else {
                auto ri = instMap.find(c.root), ii = instMap.find(c.instance);
                if (ri == instMap.end() || ii == instMap.end() || c.instance >= (Id)state.instances.size()) continue;
                root2 = ri->second, inst = ii->second;
                const Id def = state.instances[c.instance].def;
                if (!defRanks.count(def)) defRanks[def] = ranks(state.defs[def].mesh);
                const auto& r = defRanks[def];
                if (c.face >= 0 && c.face < (Id)r.size()) face = r[(size_t)c.face];
            }
            if (face < 0) continue;
            charts.append(QJsonArray{root2, inst, face, c.page, c.origin.x, c.origin.y, c.origin.z, c.u.x, c.u.y, c.u.z, c.v.x, c.v.y, c.v.z});
        }
        QJsonObject bj;
        bj["sun"] = vec(b.sun);
        bj["texelsPerMeter"] = b.texelsPerMeter;
        bj["size"] = b.pageSize;
        bj["pages"] = pages;
        bj["charts"] = charts;
        root["bake"] = bj;
    }
    // The Animator's timeline; layers whose target is gone are dropped.
    {
        const Timeline& tl = state.timeline;
        QJsonArray layers;
        for (const TimelineLayer& l : tl.layers) {
            int target = -1;
            if (l.kind == TimelineLayer::Instance) {
                auto it = instMap.find(l.target);
                if (it != instMap.end()) target = it->second;
            } else {
                auto it = objMap.find(l.target);
                if (it != objMap.end()) target = it->second;
            }
            if (target < 0) continue;
            QJsonObject lj;
            lj["name"] = QString::fromStdString(l.name);
            lj["kind"] = l.kind == TimelineLayer::Instance ? QStringLiteral("instance") : QStringLiteral("object");
            lj["target"] = target;
            if (l.locked) lj["locked"] = true;
            lj["color"] = QJsonArray{l.color.r, l.color.g, l.color.b};
            QJsonArray keys;
            for (const TimelineKey& k : l.keys) {
                QJsonObject kj;
                kj["frame"] = k.frame;
                kj["tween"] = k.tween;
                kj["transition"] = QString::fromLatin1(transitionName(k.transition));
                if (k.easing != TimelineKey::Linear) kj["easing"] = QString::fromLatin1(easingName(k.easing));
                if (!k.turns.empty()) {
                    // The turns made by hand on the way to it: [axis x, y, z, pivot x, y, z, degrees].
                    QJsonArray turns;
                    for (const HandTurn& h : k.turns)
                        turns.append(QJsonArray{h.axis.x, h.axis.y, h.axis.z, h.pivot.x, h.pivot.y, h.pivot.z, h.angle * 180 / kPi});
                    kj["turns"] = turns;
                }
                if (l.kind == TimelineLayer::Instance) {
                    QJsonArray xf;
                    for (double v : k.xf.m) xf.append(v);
                    kj["transform"] = xf;
                } else {
                    kj["pos"] = vec(k.pos);
                    kj["target"] = vec(k.target);
                    kj["color"] = QJsonArray{k.color.r, k.color.g, k.color.b, k.color.a};
                    kj["intensity"] = k.intensity;
                    kj["range"] = k.range;
                    kj["cone"] = k.cone;
                    kj["fov"] = k.fov;
                    kj["enabled"] = k.enabled;
                }
                keys.append(kj);
            }
            lj["keys"] = keys;
            layers.append(lj);
        }
        if (!layers.isEmpty() || tl.fps != 24 || tl.length != 120)
            root["timeline"] = QJsonObject{{"fps", tl.fps}, {"length", tl.length}, {"layers", layers}};
    }
    // Bones: only the living, renumbered; bindings to instances saved; weights by the file's vertex numbers.
    if (!state.skeleton.empty()) root["skeleton"] = skeletonToJson(state.skeleton, state.mesh, instMap);
    root["view"] = view;
    return root;
}
bool modelFromRoot(const QJsonObject& root, ModelState& st, QJsonObject* view, QString* error);
} // namespace

QByteArray modelToJson(const ModelState& state, const QJsonObject& view) { return QJsonDocument(modelRoot(state, view)).toJson(QJsonDocument::Compact); }

QByteArray modelToPackage(const ModelState& state, const QJsonObject& view) {
    PackOut pack;
    gPackOut = &pack;
    const QByteArray json = modelToJson(state, view);
    gPackOut = nullptr;
    std::vector<std::pair<QString, QByteArray>> files;
    files.push_back({QStringLiteral("model.json"), json});
    for (auto& f : pack.files) files.push_back(std::move(f));
    return makeZip(files);
}

bool isPackage(const QByteArray& bytes) { return bytes.startsWith(QByteArrayLiteral("PK\x03\x04")); }

bool modelFromPackage(const QByteArray& bytes, ModelState& state, QJsonObject* view, QString* error) {
    std::map<QString, QByteArray> files;
    if (!readZip(bytes, files, error)) return false;
    auto it = files.find(QStringLiteral("model.json"));
    if (it == files.end()) {
        if (error) *error = QStringLiteral("Invalid file: no model.json in it");
        return false;
    }
    gPackIn = &files;
    const bool ok = modelFromJson(it->second, state, view, error);
    gPackIn = nullptr;
    return ok;
}


// ---- the formats (FORMATS.md): .scena (a zip: scene.json, body.forma, skeleton.spina, materials/*.materia,
// lightmaps/), .forma (a body), .materia (a material, a zip), .spina (bones). Written by splitting the one model's
// JSON (modelToJson) into them, read by putting them back together into it: one reader for every form ----
namespace {

const char* const kBodyKeys[] = {"mesh", "masks", "vertices", "edges", "faces", "paint", "nextCurve", "components", "instances", "geometryLocked", "units", "up"};

// The body's own mesh and each component's: f(object) for each, put back where it was.
template <class F> void eachMesh(QJsonObject& root, F&& f) {
    f(root);
    QJsonArray comps = root["components"].toArray();
    for (int i = 0; i < comps.size(); ++i) {
        QJsonObject c = comps[i].toObject();
        f(c);
        comps[i] = c;
    }
    if (!comps.isEmpty()) root["components"] = comps;
}

// A .forma file (version 4, core/BodyFile.h) of a body's JSON: with it, those of the pool's meshes it names.
QByteArray formaFile(QJsonObject body, const std::vector<QByteArray>& pool) {
    std::vector<std::string_view> own;
    eachMesh(body, [&](QJsonObject& o) {
        const int n = o["mesh"].toInt(-1);
        if (n < 0 || n >= (int)pool.size()) return;
        o["mesh"] = (int)own.size();
        own.push_back(viewOf(pool[n]));
    });
    body["format"] = "Forma", body["version"] = (int)kBodyVersion;
    return QByteArray::fromStdString(writeBodyFile(viewOf(QJsonDocument(body).toJson(QJsonDocument::Compact)), own));
}

// Its JSON, from a .forma of version 4 (its meshes put into the pool, its "mesh" numbers theirs there) or plain.
bool formaRoot(const QByteArray& bytes, QJsonObject& root, std::vector<QByteArray>& pool, QString* error) {
    QByteArray json = bytes;
    BodyFile file;
    const bool binary = isBodyFile(viewOf(bytes));
    if (binary) {
        std::string why;
        if (!readBodyFile(viewOf(bytes), file, &why)) {
            if (error) *error = QStringLiteral("Invalid file: %1").arg(QString::fromStdString(why));
            return false;
        }
        json = QByteArray(file.json.data(), (qsizetype)file.json.size());
    }
    QJsonParseError pe;
    const QJsonDocument jd = QJsonDocument::fromJson(json, &pe);
    if (!jd.isObject()) {
        if (error) *error = QStringLiteral("Invalid file: %1").arg(pe.errorString());
        return false;
    }
    root = jd.object();
    const int first = (int)pool.size(), count = (int)file.meshes.size();
    for (std::string_view m : file.meshes) pool.push_back(QByteArray(m.data(), (qsizetype)m.size()));
    eachMesh(root, [&](QJsonObject& o) {
        if (!o.contains("mesh")) return;
        const int n = binary ? o["mesh"].toInt(-1) : -1;   // (plain JSON has none to name)
        if (binary) o["mesh"] = n >= 0 && n < count ? first + n : -1;
        else o.remove("mesh");
    });
    return true;
}

// (the thumbnail kept as it is: the system's file previews read it without unpacking, docs/FORMATS.md)
QByteArray zipOf(const std::vector<std::pair<QString, QByteArray>>& files) { return makeZip(files, {QStringLiteral("thumbnail.png")}); }

// the files a part of the JSON names ("file", "shaderFile")
void namedFiles(const QJsonValue& v, QStringList& out, int depth = 0) {
    if (depth > 64) return;
    if (v.isObject()) {
        const QJsonObject o = v.toObject();
        for (auto it = o.begin(); it != o.end(); ++it) {
            if ((it.key() == QLatin1String("file") || it.key() == QLatin1String("shaderFile")) && it.value().isString()) out << it.value().toString();
            else namedFiles(it.value(), out, depth + 1);
        }
    } else if (v.isArray())
        for (const QJsonValue& x : v.toArray()) namedFiles(x, out, depth + 1);
}

// a part of the JSON with the files it names put back in it (a picture's data, a shader's text)
QJsonValue inlined(const QJsonValue& v, const std::map<QString, QByteArray>& files, int depth = 0) {
    if (depth > 64) return v;
    if (v.isObject()) {
        QJsonObject o = v.toObject();
        if (o.contains("file") && !o.contains("data"))
            if (auto it = files.find(o["file"].toString()); it != files.end()) o["data"] = QString::fromLatin1(it->second.toBase64());
        if (o.contains("shaderFile") && !o.contains("shader"))
            if (auto it = files.find(o["shaderFile"].toString()); it != files.end()) o["shader"] = QString::fromUtf8(it->second);
        for (auto it = o.begin(); it != o.end(); ++it) it.value() = inlined(it.value(), files, depth + 1);
        return o;
    }
    if (v.isArray()) {
        QJsonArray a = v.toArray();
        for (int i = 0; i < a.size(); ++i) a[i] = inlined(a[i], files, depth + 1);
        return a;
    }
    return v;
}

QString safeName(const QString& s) {
    QString out;
    for (QChar c : s) out += (c.isLetterOrNumber() || c == QLatin1Char(' ') || c == QLatin1Char('-') || c == QLatin1Char('_')) ? c : QLatin1Char('_');
    return out.left(48).trimmed().isEmpty() ? QStringLiteral("material") : out.left(48).trimmed();
}

std::function<QByteArray(const ModelState&)> gModelThumb;
std::function<QByteArray(const Material&)> gMaterialThumb;

QByteArray materiaOf(QJsonObject m, const std::map<QString, QByteArray>& pool, const QByteArray& thumb = {}) {
    QStringList names;
    namedFiles(m, names);
    m["format"] = "Materia", m["version"] = 1;
    std::vector<std::pair<QString, QByteArray>> files{{QStringLiteral("material.json"), QJsonDocument(m).toJson(QJsonDocument::Compact)}};
    names.removeDuplicates();
    for (const QString& n : names)
        if (auto it = pool.find(n); it != pool.end()) files.push_back({n, it->second});
    if (!thumb.isEmpty()) files.push_back({QStringLiteral("thumbnail.png"), thumb});
    return zipOf(files);
}

// a .materia's material.json with its files back in it
bool materiaJson(const QByteArray& zip, QJsonObject& out, QString* error) {
    std::map<QString, QByteArray> files;
    if (!readZip(zip, files, error)) return false;
    auto it = files.find(QStringLiteral("material.json"));
    if (it == files.end()) {
        if (error) *error = QStringLiteral("not a material: no material.json");
        return false;
    }
    out = inlined(QJsonDocument::fromJson(it->second).object(), files).toObject();
    return !out.isEmpty();
}

} // namespace

// what stays in the body of a component kept in a part file of its own: what it is, not its geometry
const QStringList kPartKeepsInBody = {"name", "uid", "extra", "prefab", "states", "baked", "file"};

namespace {
QByteArray scenaBytes(const ModelState& state, const QJsonObject& view, const QByteArray& thumbnail);
}

QByteArray modelToScena(const ModelState& state, const QJsonObject& view, bool thumbnail) {
    return scenaBytes(state, view, thumbnail ? modelThumbnail(state) : QByteArray());
}

QByteArray modelThumbnail(const ModelState& state) { return gModelThumb ? gModelThumb(state) : QByteArray(); }

namespace {
QByteArray scenaBytes(const ModelState& state, const QJsonObject& view, const QByteArray& thumbnail) {
    progressStage(IoStage::Model);
    PackOut pack;
    std::vector<QByteArray> meshes;
    QJsonObject full;
    {
        const Scoped<PackOut> packing(gPackOut, &pack);
        const Scoped<std::vector<QByteArray>> binary(gMeshesOut, &meshes);
        full = modelRoot(state, view);
    }
    std::map<QString, QByteArray> pool;
    for (const auto& [n, b] : pack.files) pool[n] = b;
    std::vector<std::pair<QString, QByteArray>> files;
    // the body: its shape; what instances do goes to the scene, the rigs to the bones
    QJsonObject body, spina{{"format", "Spina"}, {"version", 1}}, scene{{"format", "Scena"}, {"version", 2}};
    QJsonObject entities, rigs;
    for (const char* k : kBodyKeys)
        if (full.contains(k)) body[k] = full[k];
    QJsonArray comps = body["components"].toArray();
    std::vector<std::pair<QString, QByteArray>> parts;
    for (int i = 0; i < comps.size(); ++i) {
        QJsonObject c = comps[i].toObject();
        if (c.contains("skeleton")) rigs[QString::number(i)] = c["skeleton"], c.remove("skeleton");
        if (c["baked"].toBool()) {   // (what Bake Materials made: a .forma of its own, its geometry; the body names it)
            QJsonObject part;
            for (const QString& k : c.keys())
                if (!kPartKeepsInBody.contains(k)) part[k] = c[k], c.remove(k);
            const QString name = QStringLiteral("parts/%1-%2.forma").arg(i, 2, 10, QLatin1Char('0')).arg(safeName(c["name"].toString()));
            parts.push_back({name, formaFile(part, meshes)});
            c["file"] = name;
        }
        comps[i] = c;
    }
    if (body.contains("components")) body["components"] = comps;
    QJsonArray insts = body["instances"].toArray();
    for (int i = 0; i < insts.size(); ++i) {
        QJsonObject o = insts[i].toObject();
        if (o.contains("entity")) entities[QString::number(i)] = o["entity"], o.remove("entity");
        insts[i] = o;
    }
    if (body.contains("instances")) body["instances"] = insts;
    files.push_back({QStringLiteral("body.forma"), formaFile(body, meshes)});
    for (auto& pt : parts) files.push_back(std::move(pt));
    // (a Forma or Spatia from before version 4 looks for "body": it must say it can't open this, not show it empty)
    scene["body"] = QStringLiteral("(binary: a newer version opens it)");
    scene["binaryBody"] = QStringLiteral("body.forma");
    if (full.contains("skeleton") || !rigs.isEmpty()) {
        if (full.contains("skeleton")) spina["skeleton"] = full["skeleton"];
        if (!rigs.isEmpty()) spina["components"] = rigs;
        files.push_back({QStringLiteral("skeleton.spina"), QJsonDocument(spina).toJson(QJsonDocument::Compact)});
        scene["skeleton"] = QStringLiteral("skeleton.spina");
    }
    // the materials: each a .materia, in their order
    QJsonArray matList;
    const QJsonArray mats = full["materials"].toArray();
    for (int i = 0; i < mats.size(); ++i) {
        const QJsonObject m = mats[i].toObject();
        const QString name = QStringLiteral("materials/%1-%2.materia").arg(i, 2, 10, QLatin1Char('0')).arg(safeName(m["name"].toString()));
        files.push_back({name, materiaOf(m, pool)});
        matList.append(name);
    }
    scene["materials"] = matList;
    if (!entities.isEmpty()) scene["entities"] = entities;
    // the rest is the scene's: lights, cameras, spawn points, the timeline, the avatar, the bake, the view ...
    for (auto it = full.begin(); it != full.end(); ++it) {
        const QString k = it.key();
        if (k == QLatin1String("format") || k == QLatin1String("version") || k == QLatin1String("materials") || k == QLatin1String("skeleton") ||
            std::any_of(std::begin(kBodyKeys), std::end(kBodyKeys), [&](const char* b) { return k == QLatin1String(b); }))
            continue;
        scene[k] = it.value();
    }
    for (const auto& [n, b] : pack.files)
        if (n.startsWith(QStringLiteral("lightmaps/")) || n.startsWith(QStringLiteral("masks/"))) files.push_back({n, b});
    files.insert(files.begin(), {QStringLiteral("scene.json"), QJsonDocument(scene).toJson(QJsonDocument::Compact)});
    if (!thumbnail.isEmpty()) files.push_back({QStringLiteral("thumbnail.png"), thumbnail});
    progressStage(IoStage::Compressing);
    return zipOf(files);
}
} // namespace

namespace {
// (its meshes: in the pool, where its files are binary)
bool scenaRoot(const std::map<QString, QByteArray>& files, QJsonObject& full, std::vector<QByteArray>& pool, QString* error) {
    auto sj = files.find(QStringLiteral("scene.json"));
    if (sj == files.end()) {
        if (error) *error = QStringLiteral("not a scene: no scene.json");
        return false;
    }
    const QJsonObject scene = QJsonDocument::fromJson(sj->second).object();
    auto bj = files.find(scene["binaryBody"].toString(scene["body"].toString(QStringLiteral("body.forma"))));
    if (bj == files.end()) {
        if (error) *error = QStringLiteral("the scene's body is missing");
        return false;
    }
    if (!formaRoot(bj->second, full, pool, error)) return false;
    full["format"] = "Forma", full["version"] = 1;   // (put back together: the one model, as version 1 held it)
    {   // components kept as .forma files of their own (parts/): their geometry back in
        QJsonArray comps = full["components"].toArray();
        bool any = false;
        for (int i = 0; i < comps.size(); ++i) {
            QJsonObject c = comps[i].toObject();
            const QString f = c["file"].toString();
            if (f.isEmpty()) continue;
            auto pf = files.find(f);
            if (pf == files.end()) {
                if (error) *error = QStringLiteral("the scene's part %1 is missing").arg(f);
                return false;
            }
            QJsonObject part;
            if (!formaRoot(pf->second, part, pool, error)) return false;
            for (auto it = part.begin(); it != part.end(); ++it)
                if (it.key() != QLatin1String("format") && it.key() != QLatin1String("version")) c[it.key()] = it.value();
            c.remove("file");
            comps[i] = c;
            any = true;
        }
        if (any) full["components"] = comps;
    }
    if (auto sp = files.find(scene["skeleton"].toString()); sp != files.end()) {
        const QJsonObject spina = QJsonDocument::fromJson(sp->second).object();
        if (spina.contains("skeleton")) full["skeleton"] = spina["skeleton"];
        const QJsonObject rigs = spina["components"].toObject();
        QJsonArray comps = full["components"].toArray();
        for (auto it = rigs.begin(); it != rigs.end(); ++it) {
            const int i = it.key().toInt();
            if (i < 0 || i >= comps.size()) continue;
            QJsonObject c = comps[i].toObject();
            c["skeleton"] = it.value();
            comps[i] = c;
        }
        if (!rigs.isEmpty()) full["components"] = comps;
    }
    const QJsonObject entities = scene["entities"].toObject();
    if (!entities.isEmpty()) {
        QJsonArray insts = full["instances"].toArray();
        for (auto it = entities.begin(); it != entities.end(); ++it) {
            const int i = it.key().toInt();
            if (i < 0 || i >= insts.size()) continue;
            QJsonObject o = insts[i].toObject();
            o["entity"] = it.value();
            insts[i] = o;
        }
        full["instances"] = insts;
    }
    QJsonArray mats;
    for (const QJsonValue& mv : scene["materials"].toArray()) {
        QJsonObject m;
        auto mf = files.find(mv.toString());
        if (mf == files.end() || !materiaJson(mf->second, m, nullptr)) m = QJsonObject{{"name", QStringLiteral("Missing")}};
        m.remove("format"), m.remove("version");
        mats.append(m);
    }
    full["materials"] = mats;
    for (auto it = scene.begin(); it != scene.end(); ++it) {
        const QString k = it.key();
        if (k == QLatin1String("format") || k == QLatin1String("version") || k == QLatin1String("body") || k == QLatin1String("binaryBody") ||
            k == QLatin1String("skeleton") || k == QLatin1String("materials") || k == QLatin1String("entities"))
            continue;
        full[k] = it.value();
    }
    if (full.contains("bake")) {   // (its pages: the pictures beside the scene)
        QJsonObject bake = full["bake"].toObject();
        QJsonArray pages;
        for (const QJsonValue& p : bake["pages"].toArray()) {
            auto f = p.isString() ? files.find(p.toString()) : files.end();
            pages.append(f != files.end() ? QJsonValue(QJsonObject{{"data", QString::fromLatin1(f->second.toBase64())}}) : p);
        }
        bake["pages"] = pages;
        full["bake"] = bake;
    }
    {   // the faces' Material Brush paint (masks/): back in each face
        auto pictured = [&](QJsonObject mk) {
            QJsonArray pictures = mk["pictures"].toArray();
            for (int k = 0; k < pictures.size(); ++k) {
                auto file = files.find(pictures[k].toObject()["file"].toString());
                if (file != files.end()) pictures[k] = QJsonObject{{"data", QString::fromLatin1(file->second.toBase64())}};
            }
            mk["pictures"] = pictures;
            return mk;
        };
        eachMesh(full, [&](QJsonObject& mesh) {
            if (mesh.contains("masks")) {
                QJsonArray masks = mesh["masks"].toArray();
                for (int i = 0; i < masks.size(); ++i)
                    if (const QJsonArray a = masks[i].toArray(); a.size() == 2) masks[i] = QJsonArray{a[0], pictured(a[1].toObject())};
                mesh["masks"] = masks;
            }
            QJsonArray faces = mesh["faces"].toArray();
            bool any = false;
            for (int i = 0; i < faces.size(); ++i) {
                QJsonObject f = faces[i].toObject();
                if (!f["mask"].isObject()) continue;
                f["mask"] = pictured(f["mask"].toObject());
                faces[i] = f;
                any = true;
            }
            if (any) mesh["faces"] = faces;
        });
    }
    return true;
}
} // namespace

bool scenaToJson(const QByteArray& zip, QByteArray& out, QString* error) {
    std::map<QString, QByteArray> files;
    std::vector<QByteArray> pool;
    QJsonObject full;
    if (!readZip(zip, files, error) || !scenaRoot(files, full, pool, error)) return false;
    // its meshes as the JSON has them
    const Scoped<const std::vector<QByteArray>> binary(gMeshesIn, &pool);
    bool ok = true;
    eachMesh(full, [&](QJsonObject& o) {
        if (!o.contains("mesh")) return;
        Mesh m;
        ok = ok && meshFromJson(o, m, (int)full["materials"].toArray().size());
        o.remove("mesh"), o.remove("masks");
        const QJsonObject plain = meshToJson(m);
        for (auto it = plain.begin(); it != plain.end(); ++it) o[it.key()] = it.value();
    });
    if (!ok) {
        if (error) *error = QStringLiteral("Invalid file: a mesh in it is damaged");
        return false;
    }
    out = QJsonDocument(full).toJson(QJsonDocument::Compact);
    return true;
}

bool isScena(const QByteArray& bytes) {
    if (!isPackage(bytes)) return false;
    std::map<QString, QByteArray> files;
    return readZip(bytes, files) && files.count(QStringLiteral("scene.json"));
}

bool modelFromBytes(const QByteArray& bytes, ModelState& st, QJsonObject* view, QString* error) {
    if (isSealedScene(bytes)) {
        if (error) *error = QStringLiteral("This scene is protected by a password");
        return false;
    }
    if (isPackage(bytes)) {
        std::map<QString, QByteArray> files;
        if (!readZip(bytes, files, error)) return false;
        if (files.count(QStringLiteral("scene.json"))) {   // (a .scena)
            QJsonObject root;
            std::vector<QByteArray> pool;
            if (!scenaRoot(files, root, pool, error)) return false;
            const Scoped<const std::vector<QByteArray>> binary(gMeshesIn, &pool);
            return modelFromRoot(root, st, view, error);
        }
        return modelFromPackage(bytes, st, view, error);   // (a .forma of version 2: model.json and its files)
    }
    if (isBodyFile(viewOf(bytes))) {                       // (a body: version 4)
        QJsonObject root;
        std::vector<QByteArray> pool;
        if (!formaRoot(bytes, root, pool, error)) return false;
        const Scoped<const std::vector<QByteArray>> binary(gMeshesIn, &pool);
        return modelFromRoot(root, st, view, error);
    }
    return modelFromJson(bytes, st, view, error);          // (the plain JSON: a body, or version 1's everything)
}

QByteArray modelToBody(const ModelState& state) {
    std::vector<QByteArray> meshes;
    QJsonObject full, body;
    {
        const Scoped<std::vector<QByteArray>> binary(gMeshesOut, &meshes);
        full = modelRoot(state, {});
    }
    for (const char* k : kBodyKeys)
        if (full.contains(k)) body[k] = full[k];
    QJsonArray comps = body["components"].toArray(), insts = body["instances"].toArray();
    for (int i = 0; i < comps.size(); ++i) {
        QJsonObject c = comps[i].toObject();
        c.remove("skeleton");
        comps[i] = c;
    }
    for (int i = 0; i < insts.size(); ++i) {
        QJsonObject o = insts[i].toObject();
        o.remove("entity");
        insts[i] = o;
    }
    if (body.contains("components")) body["components"] = comps;
    if (body.contains("instances")) body["instances"] = insts;
    return formaFile(body, meshes);
}

QByteArray materialToMateria(const Material& m, bool thumbnail) {
    PackOut pack;
    gPackOut = &pack;
    const QJsonObject j = materialToJson(m);
    gPackOut = nullptr;
    std::map<QString, QByteArray> pool;
    for (const auto& [n, b] : pack.files) pool[n] = b;
    return materiaOf(j, pool, thumbnail && gMaterialThumb ? gMaterialThumb(m) : QByteArray());
}

void setThumbnailMakers(std::function<QByteArray(const ModelState&)> model, std::function<QByteArray(const Material&)> material) {
    gModelThumb = std::move(model);
    gMaterialThumb = std::move(material);
}

bool embeddedThumbnail(const QByteArray& zip, QByteArray& png) {
    std::map<QString, QByteArray> files;
    if (!readZip(zip, files)) return false;
    auto it = files.find(QStringLiteral("thumbnail.png"));
    if (it == files.end() || it->second.isEmpty()) return false;
    png = it->second;
    return true;
}

namespace {
quint16 le16(const QByteArray& b, qint64 at) { return quint16(quint8(b[at]) | quint8(b[at + 1]) << 8); }
quint32 le32(const QByteArray& b, qint64 at) {
    return quint32(quint8(b[at])) | quint32(quint8(b[at + 1])) << 8 | quint32(quint8(b[at + 2])) << 16 | quint32(quint8(b[at + 3])) << 24;
}
// A zip's end record and central directory (no zip64: Forma's files stay under 4 GiB)
struct ZipDir {
    qint64 size = 0, eocd = -1;   // (eocd: where its end record starts in the file)
    quint32 entries = 0, cdSize = 0, cdAt = 0;
    QByteArray cd;
    bool has(const QByteArray& name) const {
        for (qint64 p = 0; p + 46 <= cd.size();) {
            if (le32(cd, p) != 0x02014b50) return false;
            const quint16 n = le16(cd, p + 28), x = le16(cd, p + 30), c = le16(cd, p + 32);
            if (cd.mid(p + 46, n) == name) return true;
            p += 46 + qint64(n) + x + c;
        }
        return false;
    }
};
bool readZipDir(QFile& f, ZipDir& z) {
    z.size = f.size();
    if (z.size < 22) return false;
    const qint64 tail = std::min<qint64>(z.size, 65557);
    if (!f.seek(z.size - tail)) return false;
    const QByteArray end = f.read(tail);
    for (qint64 i = end.size() - 22; i >= 0; --i)
        if (le32(end, i) == 0x06054b50) {
            z.eocd = z.size - tail + i;
            z.entries = le16(end, i + 10);
            z.cdSize = le32(end, i + 12);
            z.cdAt = le32(end, i + 16);
            break;
        }
    if (z.eocd < 0 || z.entries == 0xFFFF || z.cdAt == 0xFFFFFFFFu || qint64(z.cdAt) + z.cdSize > z.eocd || !f.seek(z.cdAt)) return false;
    z.cd = f.read(z.cdSize);
    return z.cd.size() == qint64(z.cdSize);
}
} // namespace

int fileThumbnailState(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.peek(4) != QByteArrayLiteral("PK\x03\x04")) return -1;
    ZipDir z;
    if (!readZipDir(f, z)) return -1;
    return z.has(QByteArrayLiteral("thumbnail.png")) ? 1 : 0;
}

bool addThumbnailToFile(const QString& path, const QByteArray& png, QString* error) {
    auto fail = [&](const QString& why) {
        if (error) *error = why;
        return false;
    };
    if (png.isEmpty()) return fail(QStringLiteral("no picture"));
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return fail(f.errorString());
    if (f.peek(4) != QByteArrayLiteral("PK\x03\x04")) return fail(QStringLiteral("not a zip"));
    ZipDir z;
    if (!readZipDir(f, z)) return fail(QStringLiteral("not a zip Forma can add to"));
    if (z.has(QByteArrayLiteral("thumbnail.png"))) return true;
    if (qint64(z.cdAt) + 30 + 13 + png.size() + z.cdSize + 46 + 13 + 22 > 0xFFFFFFFFLL) return fail(QStringLiteral("too big"));
    // Its entries as they are, then the picture, then the directory with it added.
    if (!f.seek(0)) return fail(f.errorString());
    const QByteArray entries = f.read(z.cdAt);
    if (entries.size() != qint64(z.cdAt)) return fail(f.errorString());
    f.close();
    const QByteArray name("thumbnail.png");
    const quint32 crc = quint32(::crc32(0L, reinterpret_cast<const Bytef*>(png.constData()), uInt(png.size())));
    QByteArray local, central;
    auto u16 = [](QByteArray& b, quint16 v) { v = qToLittleEndian(v); b.append(reinterpret_cast<const char*>(&v), 2); };
    auto u32 = [](QByteArray& b, quint32 v) { v = qToLittleEndian(v); b.append(reinterpret_cast<const char*>(&v), 4); };
    u32(local, 0x04034b50); u16(local, 20); u16(local, 0); u16(local, 0); u16(local, 0); u16(local, 0x21);
    u32(local, crc); u32(local, quint32(png.size())); u32(local, quint32(png.size()));
    u16(local, quint16(name.size())); u16(local, 0);
    local += name;
    u32(central, 0x02014b50); u16(central, 20); u16(central, 20); u16(central, 0); u16(central, 0); u16(central, 0); u16(central, 0x21);
    u32(central, crc); u32(central, quint32(png.size())); u32(central, quint32(png.size()));
    u16(central, quint16(name.size())); u16(central, 0); u16(central, 0); u16(central, 0); u16(central, 0); u32(central, 0);
    u32(central, z.cdAt);   // (where the picture's entry starts: where the directory was)
    central += name;
    const quint32 cdAt = z.cdAt + quint32(local.size() + png.size());
    QByteArray end;
    u32(end, 0x06054b50); u16(end, 0); u16(end, 0);
    u16(end, quint16(z.entries + 1)); u16(end, quint16(z.entries + 1));
    u32(end, quint32(z.cd.size() + central.size())); u32(end, cdAt); u16(end, 0);
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) return fail(out.errorString());
    out.write(entries);
    out.write(local);
    out.write(png);
    out.write(z.cd);
    out.write(central);
    out.write(end);
    if (!out.commit()) return fail(out.errorString());
    return true;
}

bool materialFromMateria(const QByteArray& zip, Material& out, QString* error) {
    QJsonObject j;
    if (!materiaJson(zip, j, error)) return false;
    out = materialFromJson(j);
    return true;
}

QByteArray modelToSpina(const ModelState& state) {
    const QJsonObject full = QJsonDocument::fromJson(modelToJson(state)).object();
    QJsonObject spina{{"format", "Spina"}, {"version", 1}}, rigs;
    if (full.contains("skeleton")) spina["skeleton"] = full["skeleton"];
    const QJsonArray comps = full["components"].toArray();
    for (int i = 0; i < comps.size(); ++i)
        if (comps[i].toObject().contains("skeleton")) rigs[QString::number(i)] = comps[i].toObject()["skeleton"];
    if (!rigs.isEmpty()) spina["components"] = rigs;
    return QJsonDocument(spina).toJson(QJsonDocument::Compact);
}

bool spinaIntoModel(const QByteArray& spinaJson, ModelState& st, QString* error) {
    const QJsonObject spina = QJsonDocument::fromJson(spinaJson).object();
    if (spina["format"].toString() != QLatin1String("Spina")) {
        if (error) *error = QStringLiteral("not bones: no \"format\": \"Spina\"");
        return false;
    }
    QJsonObject full = QJsonDocument::fromJson(modelToJson(st)).object();
    full.remove("skeleton");
    if (spina.contains("skeleton")) full["skeleton"] = spina["skeleton"];
    QJsonArray comps = full["components"].toArray();
    const QJsonObject rigs = spina["components"].toObject();
    for (int i = 0; i < comps.size(); ++i) {
        QJsonObject c = comps[i].toObject();
        c.remove("skeleton");
        if (rigs.contains(QString::number(i))) c["skeleton"] = rigs[QString::number(i)];
        comps[i] = c;
    }
    if (!comps.isEmpty()) full["components"] = comps;
    ModelState out;
    if (!modelFromJson(QJsonDocument(full).toJson(QJsonDocument::Compact), out, nullptr, error)) return false;
    out.bake = st.bake;
    st = std::move(out);
    return true;
}

bool saveNative(const Document& doc, const QString& path, const QJsonObject& view, QString* error) {
    const SceneKeyPtr key = sceneKeyOf(doc);
    return writeScena(doc.state, path, view, key ? QByteArray() : modelThumbnail(doc.state), error, key);
}

SceneKeyPtr sceneKeyOf(const Document& doc) { return std::static_pointer_cast<const SceneKey>(doc.seal); }

bool writeScena(const ModelState& state, const QString& path, const QJsonObject& view, const QByteArray& thumbnail, QString* error,
                const SceneKeyPtr& key) {
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    QByteArray bytes = scenaBytes(state, view, thumbnail);   // (a .scena: its body, materials, bones and the rest, each as FORMATS.md says)
    if (key) {
        bytes = sealScene(bytes, *key, error);
        if (bytes.isEmpty()) return false;   // (never written plain instead: the file is left as it was)
    }
    progressStage(IoStage::Writing);
    f.write(bytes);
    if (!f.commit()) {
        if (error) *error = f.errorString();
        return false;
    }
    return true;
}

void setIoProgress(IoProgress* p) { gProgress = p; }

bool modelFromJson(const QByteArray& json, ModelState& st, QJsonObject* view, QString* error) {
    QJsonParseError pe;
    QJsonDocument jd = QJsonDocument::fromJson(json, &pe);
    if (jd.isNull() || !jd.isObject()) {
        if (error) *error = QStringLiteral("Invalid file: %1").arg(pe.errorString());
        return false;
    }
    return modelFromRoot(jd.object(), st, view, error);
}

namespace {
bool modelFromRoot(const QJsonObject& root, ModelState& st, QJsonObject* view, QString* error) {
    // "GNUSketch": models saved before the rename to Forma (.gsketch)
    if (root["format"].toString() != "Forma" && root["format"].toString() != "GNUSketch") {
        if (error) *error = QStringLiteral("Not a Forma model");
        return false;
    }
    st = ModelState();
    const int materials = (int)root["materials"].toArray().size();
    MaskBudget budget;   // (the whole model's paint)
    struct Using {
        MaskBudget* b;
        Using(MaskBudget* b) : b(b) { gMaskBudget = b; }
        ~Using() {
            gMaskBudget = nullptr;
            if (b->over) qWarning("model: its Material Brush paint is more than %zu MB: what did not fit is left out", kMaxMaskBytes >> 20);
        }
    } using_(&budget);
    auto damaged = [&] {   // (never opened without it: saved again, it would be gone)
        if (error) *error = QStringLiteral("Invalid file: a mesh in it is damaged");
        return false;
    };
    if (!meshFromJson(root, st.mesh, materials)) return damaged();
    st.extra = extraFromJson(root["extra"]);
    st.geometryLocked = root["geometryLocked"].toBool();
    st.maskDensity = std::clamp(root["maskDensity"].toDouble(kMaskDensity), 4.0, 1024.0);
    for (const auto& mj : root["materials"].toArray()) st.materials.push_back(materialFromJson(mj.toObject()));
    // Drop dangling material references.
    for (Face& fc : st.mesh.faces) {
        if (fc.front.material >= (Id)st.materials.size()) fc.front.material = kNone;
        if (fc.back.material >= (Id)st.materials.size()) fc.back.material = kNone;
    }
    std::vector<QJsonObject> defSkeletons;   // (read once the instances are there)
    for (const auto& cj : root["components"].toArray()) {
        QJsonObject o = cj.toObject();
        defSkeletons.push_back(o["skeleton"].toObject());
        ComponentDef d;
        if (!meshFromJson(o, d.mesh, materials)) return damaged();
        d.name = o["name"].toString().toStdString();
        d.uid = o["uid"].toString().toStdString();
        d.prefab = o["prefab"].toString().toStdString();
        d.baked = o["baked"].toBool();
        d.extra = extraFromJson(o["extra"]);
        if (d.uid.empty()) d.uid = newComponentUid();
        for (Face& fc : d.mesh.faces) {
            if (fc.front.material >= (Id)st.materials.size()) fc.front.material = kNone;
            if (fc.back.material >= (Id)st.materials.size()) fc.back.material = kNone;
        }
        for (const auto& sj : o["states"].toArray()) {
            const QJsonObject so = sj.toObject();
            AnimState as;
            as.name = so["name"].toString().toStdString();
            const QJsonArray vs = so["vertices"].toArray(), ps = so["positions"].toArray();
            if (ps.size() != vs.size() * 3) continue;
            for (int k = 0; k < vs.size(); ++k) {
                const Id v = vs[k].toInt(kNone);
                if (v < 0 || v >= (Id)d.mesh.vertices.size()) continue;
                as.verts.push_back(v);
                as.pos.emplace_back(ps[k * 3].toDouble(), ps[k * 3 + 1].toDouble(), ps[k * 3 + 2].toDouble());
            }
            for (const auto& kj : so["children"].toArray()) {
                const QJsonObject ko = kj.toObject();
                const QJsonArray t = ko["transform"].toArray();
                if (t.size() != 16) continue;
                Mat4 xf;
                for (int k = 0; k < 16; ++k) xf.m[k] = t[k].toDouble();
                as.children.emplace_back(ko["instance"].toInt(kNone), xf);
            }
            d.states.push_back(std::move(as));
        }
        st.defs.push_back(std::move(d));
    }
    std::map<int, Id> fileInstance; // instance number in the file -> id here
    int fileIndex = -1;
    for (const auto& ij : root["instances"].toArray()) {
        ++fileIndex;
        QJsonObject o = ij.toObject();
        Instance in;
        const bool point = o["point"].toBool();
        in.def = point ? kNone : o["component"].toInt(kNone);
        if (!point && (in.def < 0 || in.def >= (Id)st.defs.size())) continue;
        in.parent = o.value("parent").toInt(kNone);
        // Parents come before what is inside them: a file cannot make a
        // component contain itself. A point entity is inside no component of its own, so only its parent is checked.
        if (in.parent != kNone && (in.parent < 0 || (point ? in.parent >= (Id)st.defs.size() : in.parent >= in.def))) continue;
        QJsonArray xf = o["transform"].toArray();
        if (xf.size() == 16)
            for (int i = 0; i < 16; ++i) in.xf.m[i] = xf[i].toDouble();
        in.hidden = o["hidden"].toBool();
        in.locked = o["locked"].toBool();
        in.collides = o["collision"].toBool(true);
        in.doubleSided = o["doubleSided"].toBool(false);
        if (o.contains("entity")) {
            const QJsonObject e = o["entity"].toObject();
            in.entity.classname = e["classname"].toString().toStdString();
            in.entity.targetname = e["targetname"].toString().toStdString();
            for (const auto& tj : e["targets"].toArray()) {
                const QJsonObject to = tj.toObject();
                in.entity.targets.push_back({to["name"].toString().toStdString(), std::max(0.0, to["delay"].toDouble())});
            }
            // Files from before there could be several.
            if (!e["target"].toString().isEmpty()) in.entity.targets.push_back({e["target"].toString().toStdString(), 0});
            in.entity.startState = e["startState"].toString().toStdString();
            in.entity.script = e["script"].toString().toStdString();
            readEntitySettings(e, in.entity);
            in.entity.physics = e["physics"].toBool();
            in.entity.mass = e.value("mass").toDouble(in.entity.mass);
            in.entity.friction = e.value("friction").toDouble(in.entity.friction);
            in.entity.bounce = e.value("bounce").toDouble(in.entity.bounce);
        }
        st.instances.push_back(in);
        fileInstance[fileIndex] = (Id)st.instances.size() - 1;
    }
    for (ComponentDef& d : st.defs)
        for (AnimState& as : d.states)
            for (auto& [id, xf] : as.children) {
                auto it = fileInstance.find(id);
                id = it == fileInstance.end() ? kNone : it->second;
            }
    for (const auto& gj : root["guides"].toArray()) {
        QJsonObject o = gj.toObject();
        Guide g;
        g.kind = o["kind"].toString() == "point" ? Guide::Point : Guide::Line;
        g.p = vec(o["p"]);
        g.dir = vec(o["dir"]).normalized();
        st.guides.push_back(g);
    }
    for (const auto& oj : root["objects"].toArray()) st.objects.push_back(objectFromJson(oj.toObject()));
    if (root.contains("timeline")) {
        const QJsonObject tj = root["timeline"].toObject();
        Timeline& tl = st.timeline;
        tl.fps = std::clamp(tj["fps"].toDouble(24), 1.0, 240.0);
        tl.length = std::clamp(tj["length"].toInt(120), 1, 100000);
        for (const auto& lv : tj["layers"].toArray()) {
            const QJsonObject lj = lv.toObject();
            TimelineLayer l;
            l.name = lj["name"].toString().toStdString();
            l.kind = lj["kind"].toString() == QLatin1String("object") ? TimelineLayer::Object : TimelineLayer::Instance;
            const int t = lj["target"].toInt(-1);
            if (l.kind == TimelineLayer::Instance) {
                auto it = fileInstance.find(t);
                l.target = it == fileInstance.end() ? kNone : it->second;
            } else {
                l.target = t >= 0 && t < (int)st.objects.size() ? t : kNone;
            }
            if (l.target == kNone) continue;
            l.locked = lj["locked"].toBool();
            const QJsonArray c = lj["color"].toArray();
            if (c.size() >= 3) l.color = Color((float)c[0].toDouble(), (float)c[1].toDouble(), (float)c[2].toDouble());
            for (const auto& kv : lj["keys"].toArray()) {
                const QJsonObject kj = kv.toObject();
                TimelineKey k;
                k.frame = std::max(1, kj["frame"].toInt(1));
                k.tween = kj["tween"].toBool(true);
                // (keyframes from before 0.5 went the shortest way: they still do)
                if (!transitionFromName(kj["transition"].toString().toStdString(), k.transition)) k.transition = TimelineKey::Smooth;
                if (!easingFromName(kj["easing"].toString().toStdString(), k.easing)) k.easing = TimelineKey::Linear;
                for (const auto& tv : kj["turns"].toArray()) {
                    const QJsonArray a = tv.toArray();
                    if (a.size() != 7 || k.turns.size() >= 4096) continue;
                    HandTurn h;
                    h.axis = Vec3(a[0].toDouble(), a[1].toDouble(), a[2].toDouble());
                    h.pivot = Vec3(a[3].toDouble(), a[4].toDouble(), a[5].toDouble());
                    h.angle = a[6].toDouble() * kPi / 180;
                    bool finite = std::isfinite(h.angle) && std::fabs(h.angle) < 1e6;
                    for (int c = 0; c < 3; ++c) finite = finite && std::isfinite(h.axis[c]) && std::isfinite(h.pivot[c]);
                    if (finite && h.axis.length() > 1e-9) h.axis = h.axis.normalized(), k.turns.push_back(h);
                }
                const QJsonArray xf = kj["transform"].toArray();
                if (xf.size() == 16)
                    for (int i = 0; i < 16; ++i) k.xf.m[i] = xf[i].toDouble();
                k.pos = vec(kj["pos"]);
                k.target = vec(kj["target"]);
                const QJsonArray kc = kj["color"].toArray();
                if (kc.size() == 4) k.color = Color((float)kc[0].toDouble(), (float)kc[1].toDouble(), (float)kc[2].toDouble(), (float)kc[3].toDouble());
                k.intensity = kj["intensity"].toDouble();
                k.range = kj["range"].toDouble();
                k.cone = kj["cone"].toDouble();
                k.fov = kj["fov"].toDouble();
                k.enabled = kj["enabled"].toBool(true);
                setKey(l, k);
            }
            tl.layers.push_back(std::move(l));
        }
    }
    if (root.contains("skeleton")) skeletonFromJson(root["skeleton"].toObject(), st.skeleton, st.mesh.vertices.size(), fileInstance);
    // the components' own skeletons (after the instances: bindings name them)
    for (size_t d = 0; d < defSkeletons.size() && d < st.defs.size(); ++d)
        if (!defSkeletons[d].isEmpty()) skeletonFromJson(defSkeletons[d], st.defs[d].skeleton, st.defs[d].mesh.vertices.size(), fileInstance);
    // its baked shadows (by the numbers in the file: the ids as read)
    if (root.contains("bake")) {
        const QJsonObject bj = root["bake"].toObject();
        auto b = std::make_shared<BakeData>();
        b->sun = vec(bj["sun"]).normalized();
        b->texelsPerMeter = bj["texelsPerMeter"].toDouble(8);
        b->pageSize = std::clamp(bj["size"].toInt(2048), 16, 8192);
        bool ok = true;
        for (const auto& pj : bj["pages"].toArray()) {
            QByteArray png;
            if (pj.isString() && gPackIn) {
                auto it = gPackIn->find(pj.toString());
                if (it != gPackIn->end()) png = it->second;
            } else png = QByteArray::fromBase64(pj.toObject()["data"].toString().toLatin1());
            QImage img = QImage::fromData(png).convertToFormat(QImage::Format_RGBA8888);
            if (img.width() != b->pageSize || img.height() != b->pageSize) {
                ok = false;
                break;
            }
            b->pages.emplace_back(img.constBits(), img.constBits() + (size_t)b->pageSize * b->pageSize * 4);
        }
        for (const auto& cj : bj["charts"].toArray()) {
            const QJsonArray a = cj.toArray();
            if (a.size() != 13) continue;
            BakeChart c;
            const int r = a[0].toInt(-1), i = a[1].toInt(-1);
            if (i >= 0) {
                auto ri = fileInstance.find(r), ii = fileInstance.find(i);
                if (ri == fileInstance.end() || ii == fileInstance.end()) continue;
                c.root = ri->second, c.instance = ii->second;
            }
            c.face = a[2].toInt(-1), c.page = a[3].toInt(0);
            c.origin = Vec3(a[4].toDouble(), a[5].toDouble(), a[6].toDouble());
            c.u = Vec3(a[7].toDouble(), a[8].toDouble(), a[9].toDouble()), c.v = Vec3(a[10].toDouble(), a[11].toDouble(), a[12].toDouble());
            if (c.page >= 0 && c.page < (int)b->pages.size()) b->charts.push_back(c);
        }
        if (ok && !b->pages.empty()) {
            b->signature = bakeSignature(st);
            st.bake = b;
        }
    }
    if (view) *view = root["view"].toObject();
    return true;
}
} // namespace

bool loadNative(Document& doc, const QString& path, QJsonObject* view, QString* error, SceneAccess* access) {
    ModelState st;
    SceneAccess none;
    if (!access) access = &none;
    if (!readModelFile(path, st, view, error, access)) return false;
    adoptModel(doc, std::move(st), path, access->key);
    return true;
}

bool readModelFile(const QString& path, ModelState& st, QJsonObject* view, QString* error, SceneAccess* access) {
    progressStage(IoStage::Reading);
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    QByteArray bytes = f.readAll();
    if (access && isSealedScene(bytes)) {
        QByteArray plain;
        if (!openSealedScene(bytes, *access, plain, error)) return false;
        bytes = std::move(plain);
    }
    progressStage(IoStage::Model);
    return modelFromBytes(bytes, st, view, error);
}

void adoptModel(Document& doc, ModelState&& st, const QString& path, SceneKeyPtr key) {
    doc.seal = std::move(key);
    doc.state = std::move(st);
    doc.selection.clear();
    doc.filePath = path.toStdString();
    doc.modified = false;
    doc.currentMaterial = kNone;
    ++doc.materialsRevision;
    doc.clearHistory();
}

namespace {
QJsonArray colorJson(const Color& c) { return QJsonArray{c.r, c.g, c.b, c.a}; }
Color colorFrom(const QJsonValue& j, const Color& def) {
    QJsonArray a = j.toArray();
    return a.size() == 4 ? Color((float)a[0].toDouble(), (float)a[1].toDouble(), (float)a[2].toDouble(), (float)a[3].toDouble()) : def;
}
} // namespace

QJsonObject styleToJson(const RenderStyle& s) {
    QJsonObject st;
    // An older Forma knows only the exclusive styles: the nearest one, then the toggles.
    RenderStyle::FaceStyle legacy = s.faceStyle;
    if (s.materialFaces()) legacy = !s.colors ? RenderStyle::Monochrome : s.textures ? RenderStyle::ShadedTextures : RenderStyle::Shaded;
    st["faceStyle"] = (int)legacy;
    st["colors"] = s.colors;
    st["textures"] = s.textures;
    st["shaders"] = s.shaders;
    st["xray"] = s.xray;
    st["edges"] = s.edges;
    st["backEdges"] = s.backEdges;
    st["profiles"] = s.profiles;
    st["profileWidth"] = s.profileWidth;
    st["axes"] = s.showAxes;
    st["guides"] = s.showGuides;
    st["objects"] = s.showObjects;
    st["sky"] = s.sky;
    st["ground"] = s.ground;
    st["shadows"] = s.shadows;
    st["cinematic"] = s.cinematic;
    st["lightRays"] = s.lightRays;
    st["ambientOcclusion"] = s.ambientOcclusion;
    st["antialiasing"] = s.antialiasing;
    st["backfaceCulling"] = s.backfaceCulling;
    st["highlightSolids"] = s.highlightSolids;
    st["sun"] = s.sun;
    st["sunAzimuth"] = s.sunAzimuth;
    st["sunAltitude"] = s.sunAltitude;
    st["sunIntensity"] = s.sunIntensity;
    st["skyColor"] = colorJson(s.skyColor);
    st["groundColor"] = colorJson(s.groundColor);
    st["background"] = colorJson(s.background);
    st["frontColor"] = colorJson(s.frontColor);
    st["backColor"] = colorJson(s.backColor);
    return st;
}

void styleFromJson(const QJsonObject& st, RenderStyle& s) {
    s.faceStyle = (RenderStyle::FaceStyle)std::clamp(st["faceStyle"].toInt((int)s.faceStyle), 0, 4);
    if (st.contains("textures")) { // the toggles
        if (s.materialFaces()) s.faceStyle = RenderStyle::Shaded;
        s.colors = st["colors"].toBool(true);
        s.textures = st["textures"].toBool(true);
        s.shaders = st["shaders"].toBool(true);
    } else if (s.faceStyle == RenderStyle::Shaded) {
        s.textures = false; // (Shaded was without the images)
    } else {
        s.normalizeFaceStyle();
    }
    s.xray = st["xray"].toBool(s.xray);
    s.edges = st["edges"].toBool(s.edges);
    s.backEdges = st["backEdges"].toBool(s.backEdges);
    s.profiles = st["profiles"].toBool(s.profiles);
    s.profileWidth = (float)st["profileWidth"].toDouble(s.profileWidth);
    s.showAxes = st["axes"].toBool(s.showAxes);
    s.showGuides = st["guides"].toBool(s.showGuides);
    s.showObjects = st["objects"].toBool(s.showObjects);
    s.sky = st["sky"].toBool(s.sky);
    s.ground = st["ground"].toBool(s.ground);
    s.shadows = st["shadows"].toBool(s.shadows);
    s.cinematic = st["cinematic"].toBool(s.cinematic);
    s.lightRays = std::clamp(st["lightRays"].toDouble(s.lightRays), 0.0, 1.0);
    s.ambientOcclusion = st["ambientOcclusion"].toBool(s.ambientOcclusion);
    s.antialiasing = st["antialiasing"].toBool(s.antialiasing);
    s.backfaceCulling = st["backfaceCulling"].toBool(s.backfaceCulling);
    s.highlightSolids = st["highlightSolids"].toBool(s.highlightSolids);
    s.sun = st["sun"].toBool(s.sun);
    s.sunAzimuth = st["sunAzimuth"].toDouble(s.sunAzimuth);
    s.sunAltitude = st["sunAltitude"].toDouble(s.sunAltitude);
    s.sunIntensity = st["sunIntensity"].toDouble(s.sunIntensity);
    s.skyColor = colorFrom(st["skyColor"], s.skyColor);
    if (RenderStyle::formerDefaultSky(s.skyColor)) s.skyColor = RenderStyle::defaultSkyColor();
    s.groundColor = colorFrom(st["groundColor"], s.groundColor);
    s.background = colorFrom(st["background"], s.background);
    s.frontColor = colorFrom(st["frontColor"], s.frontColor);
    s.backColor = colorFrom(st["backColor"], s.backColor);
    {
        const Color old = legacyBackColor();
        auto same = [](float a, float b) { return std::fabs(a - b) < 0.5f / 255.0f; };
        if (same(s.backColor.r, old.r) && same(s.backColor.g, old.g) && same(s.backColor.b, old.b)) s.backColor = defaultBackColor();
    }
}

} // namespace forma
