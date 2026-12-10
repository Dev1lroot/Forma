// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SurfacePlanting.h"

#include "Plugins.h"
#include "core/Components.h"
#include "core/SurfaceGen.h"
#include "io/ArchMaterials.h"

#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <unordered_map>

namespace forma {

namespace {

constexpr double kTurn = 2 * 3.14159265358979323846;

std::string propTag(const SurfaceProp& p, int variant) {
    return p.generator + "|" + p.kind + "|" + std::to_string(uint64_t(p.seed) * 1000 + uint64_t(variant));
}

std::string tagOf(const ComponentDef& d) {
    if (d.extra.empty() || d.extra.find("surfaceProp") == std::string::npos) return {};
    const QJsonObject o = QJsonDocument::fromJson(QByteArray::fromStdString(d.extra)).object();
    return o.value(QStringLiteral("surfaceProp")).toString().toStdString();
}

// Adds what a generator made as a new component (its materials the model's own where it has the same ones).
Id addGenerated(Document& doc, Generated&& made, const std::string& extra) {
    std::vector<Id> to(made.materials.size(), kNone);
    for (size_t i = 0; i < made.materials.size(); ++i) {
        for (size_t j = 0; j < doc.state.materials.size() && to[i] == kNone; ++j)
            if (doc.state.materials[j].name == made.materials[i].name && sameMaterial(doc.state.materials[j], made.materials[i])) to[i] = (Id)j;
        if (to[i] == kNone) {
            doc.state.materials.push_back(std::move(made.materials[i]));
            to[i] = (Id)doc.state.materials.size() - 1;
        }
    }
    auto remap = [&](Id& m) { m = m >= 0 && m < (Id)to.size() ? to[m] : kNone; };
    for (Face& f : made.mesh.faces) remap(f.front.material), remap(f.back.material);
    for (Vertex& v : made.mesh.vertices)
        for (PaintWeight& w : v.paint) remap(w.material);
    if (!made.materials.empty()) doc.materialsRevision++;
    ComponentDef def;
    def.name = uniqueComponentName(doc.state, made.name.empty() ? std::string("Prop") : made.name);
    def.uid = newComponentUid();
    def.mesh = std::move(made.mesh);
    def.mesh.touch();
    def.extra = extra;
    doc.state.defs.push_back(std::move(def));
    return (Id)doc.state.defs.size() - 1;
}

GeneratorPlugin* generatorNamed(const std::string& name) {
    Plugins::load();
    for (const LoadedPlugin& p : Plugins::all())
        if (p.generator && p.generator->commandName().toStdString() == name) return p.generator;
    return nullptr;
}

double cross2(const Vec3& a, const Vec3& b, const Vec3& c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); }

// the convex hull of points in XY (counter-clockwise)
std::vector<Vec3> hull2(std::vector<Vec3> p) {
    std::sort(p.begin(), p.end(), [](const Vec3& a, const Vec3& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    p.erase(std::unique(p.begin(), p.end(), [](const Vec3& a, const Vec3& b) { return std::fabs(a.x - b.x) < 1e-6 && std::fabs(a.y - b.y) < 1e-6; }), p.end());
    if (p.size() < 3) return p;
    std::vector<Vec3> h(2 * p.size());
    size_t k = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        while (k >= 2 && cross2(h[k - 2], h[k - 1], p[i]) <= 0) --k;
        h[k++] = p[i];
    }
    for (size_t i = p.size() - 1, t = k + 1; i > 0; --i) {
        while (k >= t && cross2(h[k - 2], h[k - 1], p[i - 1]) <= 0) --k;
        h[k++] = p[i - 1];
    }
    h.resize(k - 1);
    return h;
}

} // namespace

bool importSurfaceModels(Document& doc, Material& surface, QString* err) {
    bool ok = true;
    for (SurfaceProp& p : surface.surface.props) {
        if (p.component.rfind("file:", 0) != 0) continue;
        const QString path = QString::fromStdString(p.component.substr(5));
        ModelState part;
        QString why;
        if (!loadModelPart(path, 1e-3, part, &why) || part.defs.empty()) {
            if (err) *err = QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), why.isEmpty() ? QStringLiteral("could not be read") : why);
            p.component.clear(), ok = false;
            continue;
        }
        const Id def = importDefinition(doc, part, 0);
        if (def < 0 || def >= (Id)doc.state.defs.size()) {
            p.component.clear(), ok = false;
            continue;
        }
        if (doc.state.defs[def].uid.empty()) doc.state.defs[def].uid = newComponentUid();
        p.component = doc.state.defs[def].uid;
    }
    // (a prop left with no component, nor a generator's, would plant nothing: gone)
    auto& pr = surface.surface.props;
    pr.erase(std::remove_if(pr.begin(), pr.end(), [](const SurfaceProp& p) { return p.component.empty() && p.generator.empty(); }), pr.end());
    return ok;
}

std::vector<Id> plantingSurfaces(const Document& doc) {
    std::vector<Id> out;
    for (Id i = 0; i < (Id)doc.state.materials.size(); ++i)
        if (doc.state.materials[i].surfaceOnly && !doc.state.materials[i].surface.props.empty()) out.push_back(i);
    return out;
}

PlantResult plantSurface(Document& doc, Id surface, const Mesh& ground, const std::vector<Vec3>& centres, double radius) {
    PlantResult res;
    if (surface < 0 || surface >= (Id)doc.state.materials.size()) return res;
    const std::vector<SurfaceProp> props = doc.state.materials[surface].surface.props;   // (a copy: materials grow below)
    auto inRegion = [&](double x, double y) {
        if (centres.empty()) return true;
        for (const Vec3& c : centres)
            if ((x - c.x) * (x - c.x) + (y - c.y) * (y - c.y) <= radius * radius) return true;
        return false;
    };

    // the variants of each prop: found among the components (made before), else made now
    std::map<std::string, Id> defOfTag;
    for (Id d = 0; d < (Id)doc.state.defs.size(); ++d)
        if (std::string t = tagOf(doc.state.defs[d]); !t.empty()) defOfTag.emplace(t, d);
    std::vector<std::vector<Id>> variants(props.size());
    std::set<std::string> mine;
    for (size_t i = 0; i < props.size(); ++i) {
        const SurfaceProp& p = props[i];
        if (!p.component.empty()) {   // (a component of the model: as it is)
            Id found = kNone;
            for (Id d = 0; d < (Id)doc.state.defs.size() && found == kNone; ++d)
                if (doc.state.defs[d].uid == p.component) found = d;
            for (Id d = 0; d < (Id)doc.state.defs.size() && found == kNone; ++d)
                if (doc.state.defs[d].name == p.component) found = d;
            if (found == kNone || found == doc.state.activeDef()) {
                res.ok = false, res.error = QStringLiteral("no component \"%1\" to plant").arg(QString::fromStdString(p.component));
                continue;
            }
            variants[i].push_back(found);
            continue;
        }
        GeneratorPlugin* gen = nullptr;
        for (int v = 0; v < std::max(1, p.variants); ++v) {
            const std::string tag = propTag(p, v);
            mine.insert(tag);
            if (auto it = defOfTag.find(tag); it != defOfTag.end()) {
                variants[i].push_back(it->second);
                continue;
            }
            if (!gen && !(gen = generatorNamed(p.generator))) {
                res.ok = false, res.error = QStringLiteral("no generator \"%1\" (Help > Plugins)").arg(QString::fromStdString(p.generator));
                break;
            }
            QString kind = QString::fromStdString(p.kind);
            if (kind.isEmpty() && !gen->kinds().isEmpty()) kind = gen->kinds().first();
            Generated made;
            QString why;
            if (!gen->generateKind(kind, uint32_t(p.seed) * 1000 + uint32_t(v), made, &why)) {
                res.ok = false, res.error = QStringLiteral("%1: %2").arg(QString::fromStdString(p.generator), why);
                break;
            }
            QJsonObject tag_;
            tag_[QStringLiteral("surfaceProp")] = QString::fromStdString(tag);
            const Id d = addGenerated(doc, std::move(made), QJsonDocument(tag_).toJson(QJsonDocument::Compact).toStdString());
            defOfTag.emplace(tag, d);
            variants[i].push_back(d);
        }
    }

    // the ones planted here before: taken away
    // (a component's: those it planted, as func_detail, not ones placed by hand)
    std::vector<char> isMine(doc.state.defs.size(), 0);
    for (Id d = 0; d < (Id)doc.state.defs.size(); ++d)
        if (std::string t = tagOf(doc.state.defs[d]); !t.empty() && mine.count(t)) isMine[d] = 1;
    for (size_t i = 0; i < props.size(); ++i)
        if (!props[i].component.empty())
            for (Id d : variants[i]) isMine[d] = 2;
    // (each planted one names the surface that planted it: two surfaces planting the same thing keep their own;
    // those planted before that was so name none)
    const std::string by = "surface:" + doc.state.materials[surface].name;
    const Id level = doc.state.activeDef();
    for (Id i = 0; i < (Id)doc.state.instances.size(); ++i) {
        Instance& in = doc.state.instances[i];
        if (!in.alive || in.parent != level || in.def < 0 || in.def >= (Id)isMine.size() || !isMine[in.def]) continue;
        if (in.entity.classname != "func_detail" && isMine[in.def] == 2) continue;
        if (in.entity.targetname != by && !(isMine[in.def] == 1 && in.entity.targetname.empty())) continue;
        const Vec3 at = in.xf.transformPoint(Vec3());
        if (!inRegion(at.x, at.y)) continue;
        in.alive = false;
        doc.selection.instances.erase(i);
        ++res.removed;
    }

    // where it is painted: the triangles, the surface's weight and size at their corners
    struct Tri {
        Vec3 p[3];
        float w[3], s[3];
    };
    std::vector<Tri> tris;
    for (const Face& F : ground.faces) {
        if (!F.alive || F.outer.size() < 3 || !F.holes.empty()) continue;
        auto at = [&](Id v, float& w, float& s) {
            w = 0, s = 1;
            for (const PaintWeight& pw : ground.vertices[v].paint)
                if (pw.material == surface) w = pw.weight, s = pw.scale;
        };
        for (size_t k = 1; k + 1 < F.outer.size(); ++k) {   // (a fan: the sculpted ground is triangles)
            Tri t;
            const Id ids[3] = {F.outer[0], F.outer[k], F.outer[k + 1]};
            bool any = false;
            for (int c = 0; c < 3; ++c) {
                t.p[c] = ground.pos(ids[c]);
                at(ids[c], t.w[c], t.s[c]);
                any = any || t.w[c] > 0;
            }
            if (any) tris.push_back(t);
        }
    }
    const std::vector<WaterBody> water = waterBodies(doc);

    for (size_t i = 0; i < props.size(); ++i) {
        const SurfaceProp& p = props[i];
        if (variants[i].empty() || p.density <= 0) continue;
        const bool solid = p.collides;
        const double cell = std::max(0.3, std::sqrt(100.0 / p.density));
        const uint32_t sd = uint32_t(p.seed) * 2654435761U + uint32_t(i) * 40503U + uint32_t(surface) * 977U + 17U;
        for (const Tri& t : tris) {
            const double area = cross2(t.p[0], t.p[1], t.p[2]);
            if (std::fabs(area) < 1e-9) continue;   // (upright: nothing stands on it)
            const double x0 = std::min({t.p[0].x, t.p[1].x, t.p[2].x}), x1 = std::max({t.p[0].x, t.p[1].x, t.p[2].x});
            const double y0 = std::min({t.p[0].y, t.p[1].y, t.p[2].y}), y1 = std::max({t.p[0].y, t.p[1].y, t.p[2].y});
            for (int64_t j = (int64_t)std::floor(y0 / cell); j <= (int64_t)std::floor(y1 / cell); ++j)
                for (int64_t k = (int64_t)std::floor(x0 / cell); k <= (int64_t)std::floor(x1 / cell); ++k) {
                    const Vec3 q((k + 0.1 + 0.8 * surfaceHash(sd, k, j, 1)) * cell, (j + 0.1 + 0.8 * surfaceHash(sd, k, j, 2)) * cell, 0);
                    // (barycentric, in XY)
                    const double w0 = cross2(t.p[1], t.p[2], q) / area, w1 = cross2(t.p[2], t.p[0], q) / area, w2 = 1 - w0 - w1;
                    if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                    if (!inRegion(q.x, q.y)) continue;
                    const double weight = w0 * t.w[0] + w1 * t.w[1] + w2 * t.w[2];
                    if (surfaceHash(sd, k, j, 3) >= weight) continue;
                    const Vec3 P = t.p[0] * w0 + t.p[1] * w1 + t.p[2] * w2;
                    bool wet = false;
                    for (const WaterBody& wb : water)
                        if (P.z < wb.level + 0.05 && wb.contains(P.x, P.y)) wet = true;
                    if (wet) continue;   // (nothing planted under water)
                    const double grow = std::clamp(w0 * t.s[0] + w1 * t.s[1] + w2 * t.s[2], 0.05, 20.0);
                    const double size = (p.sizeMin + (std::max(p.sizeMax, p.sizeMin) - p.sizeMin) * surfaceHash(sd, k, j, 4)) * grow;
                    // its turns: X, then Y, then Z (Z's hash the one trees always had: what was planted stays)
                    double turn[3];
                    for (int a = 0; a < 3; ++a) {
                        const double h = a == 2 ? surfaceHash(sd, k, j, 5) : surfaceHash(sd, k, j, 7 + uint32_t(a));
                        turn[a] = (p.random[a] ? (2 * h - 1) * p.angle[a] : p.angle[a]) * kTurn / 360;
                    }
                    Mat4 turned = Mat4::rotation(Vec3(0, 0, 1), turn[2]) * Mat4::rotation(Vec3(0, 1, 0), turn[1]) * Mat4::rotation(Vec3(1, 0, 0), turn[0]);
                    if (p.followGround) {   // (square to the slope: up turned onto the ground's normal)
                        Vec3 n = (t.p[1] - t.p[0]).cross(t.p[2] - t.p[0]).normalized();
                        if (n.z < 0) n = n * -1.0;
                        const Vec3 axis = Vec3(0, 0, 1).cross(n);
                        if (axis.length() > 1e-6) turned = Mat4::rotation(axis.normalized(), std::acos(std::clamp(n.z, -1.0, 1.0))) * turned;
                    }
                    const Id def = variants[i][std::min(variants[i].size() - 1, size_t(surfaceHash(sd, k, j, 6) * variants[i].size()))];
                    Instance in;
                    in.def = def;
                    in.parent = level;
                    in.collides = solid;   // (trees, bushes and crystals: only seen, their leaves walked through)
                    in.entity.classname = "func_detail";   // (left out far off: Spatia's level of detail)
                    in.entity.targetname = by;
                    in.xf = Mat4::translation(P) * turned * Mat4::scale(Vec3(size, size, size));
                    doc.state.instances.push_back(in);
                    ++res.planted;
                }
        }
    }
    return res;
}

bool WaterBody::contains(double x, double y) const {
    if (outline.size() < 3) return false;
    bool in = false;
    for (size_t i = 0, j = outline.size() - 1; i < outline.size(); j = i++) {
        const Vec3 &a = outline[i], &b = outline[j];
        if ((a.y > y) != (b.y > y) && x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

std::vector<WaterBody> waterBodies(const Document& doc) {
    std::vector<WaterBody> out;
    for (Id i = 0; i < (Id)doc.state.instances.size(); ++i) {
        const Instance& in = doc.state.instances[i];
        if (!in.alive || in.entity.classname != "func_water" || in.def < 0 || in.def >= (Id)doc.state.defs.size()) continue;
        const Mesh& m = doc.state.defs[in.def].mesh;
        WaterBody wb;
        wb.instance = i;
        double top = -1e300;
        for (const Face& f : m.faces) {
            if (!f.alive || f.outer.size() < 3) continue;
            std::vector<Vec3> pts;
            for (Id v : f.outer) pts.push_back(in.xf.transformPoint(m.pos(v)));
            double z = 0;
            for (const Vec3& p : pts) z += p.z;
            z /= double(pts.size());
            if (z > top) top = z, wb.outline = pts;
        }
        if (wb.outline.size() < 3) continue;
        wb.level = top;
        out.push_back(std::move(wb));
    }
    return out;
}

bool waterPrism(Mesh& m, const std::vector<Vec3>& outline, double depth, Id material) {
    if (outline.size() < 3 || depth <= 0) return false;
    Vec3 mid;
    for (const Vec3& p : outline) mid += p;
    mid = mid * (1.0 / double(outline.size()));
    const size_t n = outline.size();
    std::vector<Id> top, bottom;
    for (const Vec3& p : outline) top.push_back(m.addVertexRaw(Vec3(p.x, p.y, 0)));
    for (const Vec3& p : outline) bottom.push_back(m.addVertexRaw(Vec3(p.x, p.y, -depth)));
    for (size_t i = 0; i < n; ++i) {
        m.addEdgeRaw(top[i], top[(i + 1) % n]);
        m.addEdgeRaw(bottom[i], bottom[(i + 1) % n]);
        m.addEdgeRaw(top[i], bottom[i]);
    }
    auto face = [&](const std::vector<Id>& loop, const Vec3& out) {
        const Id f = m.addFaceRaw(loop, {}, out);
        if (f == kNone) return false;
        m.faces[f].front.material = m.faces[f].back.material = material;   // (seen from inside it too)
        return true;
    };
    if (!face(top, Vec3(0, 0, 1))) return false;
    std::vector<Id> under(bottom.rbegin(), bottom.rend());
    face(under, Vec3(0, 0, -1));
    for (size_t i = 0; i < n; ++i) {
        const size_t j = (i + 1) % n;
        Vec3 out = (outline[i] + outline[j]) * 0.5 - mid;
        out.z = 0;
        face({top[i], bottom[i], bottom[j], top[j]}, out.length() > 1e-9 ? out.normalized() : Vec3(1, 0, 0));
    }
    m.touch();
    return true;
}

Id addWater(Document& doc, const Mesh& ground, const std::vector<Vec3>& points, double radius, double level) {
    if (points.empty()) return kNone;
    // what lies under the water: the ground's corners below it, near where it was dug
    std::vector<Vec3> wet;
    double bx0 = 1e300, by0 = 1e300, bx1 = -1e300, by1 = -1e300;
    double deepest = level;   // (the deepest ground under it: where the volume's bottom goes)
    for (const Vertex& v : ground.vertices) {
        if (!v.alive || v.p.z >= level) continue;
        bool near = false;
        for (const Vec3& c : points)
            if ((v.p.x - c.x) * (v.p.x - c.x) + (v.p.y - c.y) * (v.p.y - c.y) <= radius * radius * 1.5) near = true;
        if (!near) continue;
        wet.push_back(Vec3(v.p.x, v.p.y, 0));
        deepest = std::min(deepest, v.p.z);
        bx0 = std::min(bx0, v.p.x), bx1 = std::max(bx1, v.p.x), by0 = std::min(by0, v.p.y), by1 = std::max(by1, v.p.y);
    }
    if (wet.size() < 3) return kNone;
    // joined to water at about the same level that it touches
    Id joined = kNone;
    for (const WaterBody& wb : waterBodies(doc)) {
        if (std::fabs(wb.level - level) > 0.35) continue;
        double ax0 = 1e300, ay0 = 1e300, ax1 = -1e300, ay1 = -1e300;
        for (const Vec3& p : wb.outline) ax0 = std::min(ax0, p.x), ax1 = std::max(ax1, p.x), ay0 = std::min(ay0, p.y), ay1 = std::max(ay1, p.y);
        if (ax0 > bx1 + radius || bx0 > ax1 + radius || ay0 > by1 + radius || by0 > ay1 + radius) continue;
        joined = wb.instance;
        level = wb.level;
        {   // (its own bottom, as deep as it went)
            const Instance& ji = doc.state.instances[joined];
            for (const Vertex& v : doc.state.defs[ji.def].mesh.vertices)
                if (v.alive) deepest = std::min(deepest, ji.xf.transformPoint(v.p).z);
        }
        for (const Vec3& p : wb.outline) wet.push_back(Vec3(p.x, p.y, 0));
        break;
    }
    std::vector<Vec3> h = hull2(wet);
    if (h.size() < 3) return kNone;
    // out a little under the banks, so it meets them with no gap
    Vec3 mid;
    for (const Vec3& p : h) mid += p;
    mid = mid * (1.0 / double(h.size()));
    for (Vec3& p : h) {
        Vec3 d = p - mid;
        d.z = 0;
        if (d.length() > 1e-6) p += d.normalized() * 0.4;
    }

    // a volume, not a face: the outline as its top, straight sides down under the deepest ground, a bottom. Spatia
    // swims in what is inside it and sees through the water's shader while the eye is in it
    const double down = std::max(0.5, level - deepest + 0.3);
    Id water = kNone;
    for (Id i = 0; i < (Id)doc.state.materials.size(); ++i)
        if (doc.state.materials[i].name == "Water") water = i;
    if (water == kNone) {
        Material w;
        for (int i = 0; i < natureMaterialCount(); ++i)
            if (natureMaterialName(i) == "Water") w = natureMaterial(i);
        w.name = "Water";
        if (!w.hasTexture()) w.color = Color(0.16f, 0.36f, 0.42f), w.opacity = 0.65f;
        w.pbr = true;
        w.blend = true;
        w.maps[MapRoughness].strength = 0.04f;
        w.surface = SurfaceSpec();
        doc.state.materials.push_back(w);
        water = (Id)doc.state.materials.size() - 1;
        doc.materialsRevision++;
    }
    Mesh m;
    if (!waterPrism(m, h, down, water)) return kNone;
    m.touch();
    if (joined != kNone) {
        doc.state.defs[doc.state.instances[joined].def].mesh = std::move(m);
        doc.state.instances[joined].xf = Mat4::translation(Vec3(0, 0, level));
        return joined;
    }
    ComponentDef def;
    def.name = uniqueComponentName(doc.state, "Water");
    def.uid = newComponentUid();
    def.mesh = std::move(m);
    doc.state.defs.push_back(std::move(def));
    Instance in;
    in.def = (Id)doc.state.defs.size() - 1;
    in.parent = doc.state.activeDef();
    in.xf = Mat4::translation(Vec3(0, 0, level));
    in.entity.classname = "func_water";
    in.entity.targetname = "water";
    in.collides = false;   // (walked through: swum in)
    doc.state.instances.push_back(in);
    return (Id)doc.state.instances.size() - 1;
}

} // namespace forma
