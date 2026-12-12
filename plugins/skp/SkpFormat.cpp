// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SkpFormat.h"

#include "io/ImageUtil.h"

#include <openskp/create.hpp>
#include <openskp/errors.hpp>
#include <openskp/parser.hpp>

#include <QByteArray>
#include <QFile>
#include <QFileInfo>

#include <cmath>
#include <functional>
#include <map>
#include <set>

namespace forma::skp {

namespace {

constexpr double kInch = 0.0254; // meters

Color colorOf(const openskp::Color4& c) { return Color::rgb8(c[0], c[1], c[2], c[3]); }

// A placement's transformation in meters. OpenSKP gives it in one of two forms:
//   16 values: a 4x4, column-major, translation in inches (2021+ files), a uniform scale possibly in the
//              homogeneous cell (divide by it);
//   13 values: a 3x3 row-major, the translation in inches, then a uniform scale s: p' = s (R p + t)
//              (classic files, SketchUp 3 to 2020, and those OpenSKP writes).
Mat4 matrixOf(const std::vector<double>& m) {
    Mat4 out;
    if (m.size() == 16) {
        for (int i = 0; i < 16; ++i) out.m[i] = m[i];
        const double w = out.at(3, 3);
        if (std::fabs(w) > 1e-12 && std::fabs(w - 1) > 1e-12)
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 4; ++c) out.at(r, c) /= w;
        out.at(3, 0) = out.at(3, 1) = out.at(3, 2) = 0;
        out.at(3, 3) = 1;
    } else if (m.size() >= 12) {
        const double s = m.size() >= 13 && m[12] != 0 ? m[12] : 1.0;
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) out.at(r, c) = s * m[r * 3 + c];
            out.at(r, 3) = s * m[9 + r];
        }
    }
    for (int r = 0; r < 3; ++r) out.at(r, 3) *= kInch;
    return out;
}

struct Counts {
    int faces = 0, badFaces = 0, edges = 0, instances = 0, recoloured = 0;
};

// One definition's geometry into a mesh.
void buildMesh(const openskp::Definition& def, Mesh& mesh, const std::map<openskp::EntityId, Id>& mats, Counts& n) {
    std::map<openskp::EntityId, Id> vid;
    auto vert = [&](openskp::EntityId id) -> Id {
        if (auto it = vid.find(id); it != vid.end()) return it->second;
        auto v = def.vertices.find(id);
        if (v == def.vertices.end()) return kNone;
        const Id f = mesh.addVertex(Vec3(v->second.x, v->second.y, v->second.z) * kInch);
        vid[id] = f;
        return f;
    };
    auto start = [&](const openskp::CoEdge& ce) -> Id {
        auto e = def.edges.find(ce.edge_id);
        if (e == def.edges.end()) return kNone;
        return vert(ce.orientation >= 0 ? e->second.v1_id : e->second.v2_id);
    };
    auto material = [&](const std::optional<openskp::EntityId>& m) {
        if (!m) return kNone;
        auto it = mats.find(*m);
        return it == mats.end() ? kNone : it->second;
    };
    for (const auto& [fid, F] : def.faces) {
        if (F.loops.empty()) continue;
        std::vector<std::vector<Id>> loops;
        bool ok = true;
        for (const auto& L : F.loops) {
            std::vector<Id> loop;
            for (const auto& ce : L) {
                const Id v = start(ce);
                if (v == kNone) ok = false;
                else if (loop.empty() || loop.back() != v) loop.push_back(v);
            }
            if (loop.size() > 1 && loop.front() == loop.back()) loop.pop_back();
            if (loop.size() < 3) ok = ok && &L != &F.loops[0];
            else loops.push_back(std::move(loop));
        }
        if (!ok || loops.empty()) {
            ++n.badFaces;
            continue;
        }
        const Vec3 hint = F.normal ? Vec3((*F.normal)[0], (*F.normal)[1], (*F.normal)[2]) : Vec3();
        const std::vector<Id> outer = loops[0];
        loops.erase(loops.begin());
        const Id f = mesh.addFaceRaw(outer, loops, hint);
        if (f == kNone) {
            ++n.badFaces;
            continue;
        }
        Face& face = mesh.faces[f];
        face.front.material = material(F.material_id);
        face.back.material = material(F.back_material_id);
        face.hidden = F.hidden;
        ++n.faces;
    }
    // Edges: those of faces take their look; the others are loose lines.
    for (const auto& [eid, E] : def.edges) {
        const Id a = vert(E.v1_id), b = vert(E.v2_id);
        if (a == kNone || b == kNone || a == b) continue;
        Id e = mesh.findEdge(a, b);
        if (e == kNone) e = mesh.addEdgeRaw(a, b);
        if (e == kNone) continue;
        mesh.edges[e].soft = E.soft;
        mesh.edges[e].smooth = E.smooth || E.soft;
        mesh.edges[e].hidden = E.hidden;
        ++n.edges;
    }
    mesh.touch();
}

} // namespace

bool importSkp(Document& doc, const QString& path, QStringList* messages) {
    auto say = [&](const QString& s) {
        if (messages) messages->append(s);
    };
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return say(QStringLiteral("Cannot read %1").arg(path)), false;
    const QByteArray bytes = file.readAll();
    openskp::SkpModel model;
    try {
        model = openskp::SkpFile::from_buffer(openskp::ByteBuffer(bytes.begin(), bytes.end())).parse();
    } catch (const std::exception& e) {
        return say(QStringLiteral("OpenSKP could not read the file: %1").arg(QString::fromUtf8(e.what()))), false;
    }
    ModelState& st = doc.state;
    Counts n;

    // Materials, by their ids in the file.
    std::map<openskp::EntityId, Id> mats;
    for (const openskp::Material& M : model.materials) {
        if (!M.id) continue;
        Material m;
        m.name = M.name;
        m.color = colorOf(M.color);
        m.color.a = 1;
        m.opacity = (float)std::clamp(M.transparency, 0.0, 1.0);
        if (M.texture && M.texture->data && !M.texture->data->empty()) {
            const auto& d = *M.texture->data;
            Texture t;
            if (textureFromBytes(QByteArray(reinterpret_cast<const char*>(d.data()), (qsizetype)d.size()), t)) {
                if (M.texture->width > 0) t.worldWidth = M.texture->width * kInch;
                if (M.texture->height > 0) t.worldHeight = M.texture->height * kInch;
                m.texture = t;
            }
        }
        mats[*M.id] = doc.addMaterial(m);
    }

    // Definitions (components and groups) with their geometry.
    std::map<openskp::EntityId, Id> defs;
    for (const auto& [id, D] : model.definitions) {
        if (D.is_image) continue;
        ComponentDef def;
        def.name = !D.name.empty() ? D.name : D.is_group ? std::string("Group") : std::string("Component");
        def.uid = D.guid;
        buildMesh(D, def.mesh, mats, n);
        defs[id] = (Id)st.defs.size();
        st.defs.push_back(std::move(def));
    }
    // The model's own geometry: loose.
    buildMesh(model.root(), doc.mesh(), mats, n);

    // Placements: each definition's (inside its component), then the model's own.
    auto place = [&](const std::vector<openskp::Instance>& list, Id parent) {
        for (const openskp::Instance& I : list) {
            if (!I.ref_idx) continue;
            auto d = defs.find(*I.ref_idx);
            if (d == defs.end()) continue;
            Instance inst;
            inst.def = d->second;
            inst.xf = matrixOf(I.matrix);
            inst.hidden = I.hidden;
            inst.locked = I.locked;
            inst.parent = parent;
            st.instances.push_back(inst);
            ++n.instances;
            if (I.material_id) ++n.recoloured;
        }
    };
    for (const auto& [id, D] : model.definitions)
        if (auto d = defs.find(id); d != defs.end()) place(D.instances, d->second);
    place(model.root().instances, kNone);
    ++doc.materialsRevision;

    say(QStringLiteral("SketchUp %1 file read by OpenSKP: %2 faces, %3 components, %4 placements, %5 materials")
            .arg(QString::fromStdString(model.version))
            .arg(n.faces)
            .arg(defs.size())
            .arg(n.instances)
            .arg(mats.size()));
    if (n.badFaces) say(QStringLiteral("%1 faces could not be made (broken loops) and were left out").arg(n.badFaces));
    if (n.recoloured)
        say(QStringLiteral("%1 placements were painted as a whole in SketchUp: Forma has no such paint, their faces keep their own")
                .arg(n.recoloured));
    if (model.unread_root_entities)
        say(QStringLiteral("OpenSKP could not read %1 of the file's top-level entities: the model may be incomplete")
                .arg((qulonglong)model.unread_root_entities));
    if (!n.faces && !n.instances && !n.edges) say(QStringLiteral("The file holds no geometry"));
    return true;
}

// ---- export ---------------------------------------------------------------------------------------------------------

namespace {

openskp::Point3 inches(const Vec3& p) { return {p.x / kInch, p.y / kInch, p.z / kInch}; }

// One mesh's faces and loose edges into a definition (or the model itself).
template <class Builder>
void writeMesh(Builder& b, const Mesh& m, const std::map<Id, int>& mats, int& faces, int& skipped) {
    std::set<Id> used;
    for (Id f = 0; f < (Id)m.faces.size(); ++f) {
        const Face& F = m.faces[f];
        if (!F.alive || F.outer.size() < 3) continue;
        std::vector<openskp::Point3> pts;
        for (Id v : F.outer) pts.push_back(inches(m.pos(v)));
        openskp::FaceOptions o;
        for (const auto& h : F.holes) {
            std::vector<openskp::Point3> hp;
            for (Id v : h) hp.push_back(inches(m.pos(v)));
            if (hp.size() >= 3) o.holes.push_back(std::move(hp));
        }
        if (auto it = mats.find(F.front.material); it != mats.end()) o.material = it->second;
        if (auto it = mats.find(F.back.material); it != mats.end()) o.back_material = it->second;
        o.hidden = F.hidden;
        // (OpenSKP sets the look of a face's new edges for the whole face: soft when most of them are)
        int soft = 0, hidden = 0, all = 0;
        for (Id e : m.faceEdges(f)) {
            ++all;
            soft += m.edges[e].soft;
            hidden += m.edges[e].hidden;
            used.insert(e);
        }
        o.soft_edges = o.smooth_edges = 2 * soft > all;
        o.hidden_edges = 2 * hidden > all;
        try {
            b.add_face(pts, o);
            ++faces;
        } catch (const std::exception&) {
            ++skipped;
        }
    }
    for (Id e = 0; e < (Id)m.edges.size(); ++e) {
        const Edge& E = m.edges[e];
        if (!E.alive || used.count(e) || E.hidden) continue;
        try {
            b.add_polyline({inches(m.pos(E.v[0])), inches(m.pos(E.v[1]))});
        } catch (const std::exception&) {
        }
    }
}

} // namespace

bool exportSkp(const Document& doc, const QString& path, QStringList* messages) {
    auto say = [&](const QString& s) {
        if (messages) messages->append(s);
    };
    const ModelState& st = doc.state;
    int faces = 0, skipped = 0, placements = 0;
    try {
        auto builder = openskp::create();
        openskp::SkpBuilder& b = *builder;
        // Materials that are used.
        std::map<Id, int> mats;
        auto useMaterial = [&](Id id) {
            if (id == kNone || mats.count(id) || !doc.material(id)) return;
            const Material& m = *doc.material(id);
            auto c8 = [](float v) { return (std::uint8_t)std::clamp((int)std::lround(v * 255), 0, 255); };
            const std::string name = m.name.empty() ? "Material " + std::to_string(id) : m.name;
            if (m.texture.valid()) {
                openskp::TextureMaterialOptions o;
                o.color = {c8(m.color.r), c8(m.color.g), c8(m.color.b)};
                o.transparency = m.opacity;
                o.width = m.texture.worldWidth / kInch;
                o.height = m.texture.worldHeight / kInch;
                o.filename = name + "." + m.texture.fileExtension();
                mats[id] = b.add_texture_material_bytes(name, openskp::ByteBuffer(m.texture.data->begin(), m.texture.data->end()), o);
            } else {
                mats[id] = b.add_material(name, openskp::Color4{c8(m.color.r), c8(m.color.g), c8(m.color.b), 255},
                                          m.opacity < 1 ? std::optional<double>(m.opacity) : std::nullopt);
            }
        };
        auto useMeshMaterials = [&](const Mesh& m) {
            for (const Face& F : m.faces)
                if (F.alive) useMaterial(F.front.material), useMaterial(F.back.material);
        };
        useMeshMaterials(st.mesh);
        for (const ComponentDef& d : st.defs) useMeshMaterials(d.mesh);

        // Which definitions are placed, children before the components they are in (a definition is closed
        // before it can be placed).
        std::map<Id, std::vector<Id>> kids;
        std::vector<Id> top;
        for (Id i = 0; i < (Id)st.instances.size(); ++i) {
            const Instance& I = st.instances[i];
            if (!I.alive || I.def < 0 || I.def >= (Id)st.defs.size()) continue;
            (I.parent == kNone ? top : kids[I.parent]).push_back(i);
        }
        std::map<Id, openskp::ComponentDefinitionBuilder*> built;
        auto placement = [&](const Instance& I) {
            openskp::InstanceOptions o;
            o.translation = {I.xf.at(0, 3) / kInch, I.xf.at(1, 3) / kInch, I.xf.at(2, 3) / kInch};
            openskp::Matrix3x3 r;
            for (int row = 0; row < 3; ++row)
                for (int col = 0; col < 3; ++col) r[row * 3 + col] = I.xf.at(row, col);
            o.matrix3x3 = r;
            o.hidden = I.hidden;
            o.locked = I.locked;
            return o;
        };
        std::set<Id> visiting;
        std::function<openskp::ComponentDefinitionBuilder*(Id)> build = [&](Id def) -> openskp::ComponentDefinitionBuilder* {
            if (auto it = built.find(def); it != built.end()) return it->second;
            if (!visiting.insert(def).second) return nullptr; // (a component inside itself)
            // its children's definitions first
            for (Id c : kids[def]) build(st.instances[c].def);
            const ComponentDef& D = st.defs[def];
            openskp::ComponentDefinitionBuilder& cb = b.add_component_definition(D.name.empty() ? "Component" : D.name);
            writeMesh(cb, D.mesh, mats, faces, skipped);
            for (Id c : kids[def])
                if (auto* child = built.count(st.instances[c].def) ? built[st.instances[c].def] : nullptr) {
                    cb.add_instance(*child, placement(st.instances[c]));
                    ++placements;
                }
            cb.close();
            visiting.erase(def);
            return built[def] = &cb;
        };
        for (Id i : top) build(st.instances[i].def);
        writeMesh(b, st.mesh, mats, faces, skipped);
        for (Id i : top)
            if (auto* d = built.count(st.instances[i].def) ? built[st.instances[i].def] : nullptr) {
                b.add_instance(*d, placement(st.instances[i]));
                ++placements;
            }
        const openskp::ByteBuffer out = b.to_bytes();
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(reinterpret_cast<const char*>(out.data()), (qint64)out.size()) != (qint64)out.size())
            return say(QStringLiteral("Cannot write %1").arg(path)), false;
    } catch (const std::exception& e) {
        return say(QStringLiteral("OpenSKP could not write the file: %1").arg(QString::fromUtf8(e.what()))), false;
    }
    say(QStringLiteral("Written by OpenSKP (SketchUp 2017 format): %1 faces, %2 placements").arg(faces).arg(placements));
    if (skipped) say(QStringLiteral("%1 faces OpenSKP would not take (not flat enough) were left out").arg(skipped));
    say(QStringLiteral("Not in a .skp: bones, animations, lights, scripts and PBR or shader materials (their colours and pictures are kept)"));
    return true;
}

} // namespace forma::skp
