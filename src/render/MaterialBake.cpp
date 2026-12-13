// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MaterialBake.h"

#include "OffscreenRenderer.h"
#include "Renderer.h"
#include "core/Components.h"
#include "core/SurfaceMesh.h"
#include "io/ImageUtil.h"

#include <QImage>
#include <QtGlobal>
#include <cstdio>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <limits>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace forma {

namespace {

using PaintList = std::vector<std::pair<int, float>>;

// The affine texture mapping of a triangle's plane that puts its corners p at uv.
TexMap affineMap(const Vec3 p[3], const Vec2 uv[3]) {
    TexMap t;
    const Vec3 e1 = p[1] - p[0], e2 = p[2] - p[0];
    const double g11 = e1.dot(e1), g12 = e1.dot(e2), g22 = e2.dot(e2), det = g11 * g22 - g12 * g12;
    if (std::fabs(det) < 1e-30) return t;
    auto solve = [&](double d1, double d2) {
        const double a = (g22 * d1 - g12 * d2) / det, b = (g11 * d2 - g12 * d1) / det;
        return e1 * a + e2 * b;
    };
    const double du1 = uv[1].x - uv[0].x, du2 = uv[2].x - uv[0].x, dv1 = uv[1].y - uv[0].y, dv2 = uv[2].y - uv[0].y;
    t.u = solve(du1, du2);
    t.v = solve(dv1, dv2);
    // origin: the point of the plane at uv (0, 0)
    const double d2 = du1 * dv2 - du2 * dv1;
    if (std::fabs(d2) < 1e-30) return t;
    const double a = (uv[0].x * dv2 - du2 * uv[0].y) / d2, b = (du1 * uv[0].y - dv1 * uv[0].x) / d2;
    t.origin = p[0] - (e1 * a + e2 * b);
    t.valid = true;
    return t;
}

// three points of a polygon, as far apart as they go (any three not in a line fix an affine map of its plane)
bool spread3(const std::vector<Vec3>& pts, int out[3]) {
    if (pts.size() < 3) return false;
    out[0] = 0;
    double best = -1;
    for (int i = 1; i < (int)pts.size(); ++i)
        if (const double d = (pts[i] - pts[0]).length2(); d > best) best = d, out[1] = i;
    best = -1;
    for (int i = 1; i < (int)pts.size(); ++i)
        if (const double a = (pts[out[1]] - pts[0]).cross(pts[i] - pts[0]).length2(); a > best) best = a, out[2] = i;
    return best > 1e-24;
}

bool plainMaterial(const Material* m) {
    return !m || (!m->hasTexture() && !m->hasAnyMap() && !m->customShader() && !m->surface.any() && !m->cutout);
}

float alphaAt(const PaintList& P, Id L) {
    double rest = 1;
    for (const auto& [mat, w] : P) rest -= w;
    double cum = std::max(rest, 0.0);
    for (Id mat = -1;;) {
        Id next = std::numeric_limits<Id>::max();
        float wn = 0;
        for (const auto& [pm, w] : P)
            if (pm > mat && pm < next) next = pm, wn = w;
        if (next == std::numeric_limits<Id>::max()) return 0.0f;
        cum += wn;
        if (next == L) return cum > 1e-9 ? (float)(wn / cum) : 0.0f;
        mat = next;
    }
}

struct Corner {
    Vec3 p, rest, n;
    const PaintList* paint;
    float height;
};

struct Job {
    Id def = kNone;
    const Mesh* mesh = nullptr;
    double scale = 1;
    std::vector<std::vector<std::array<Id, 3>>> faceTris;
    std::unordered_map<uint64_t, Vec3> smoothN;
    std::vector<PaintList> paint;
    SurfaceOut surf;
    std::map<std::pair<Id, bool>, int> chartOf;   // a baked side -> its chart
    void corners(Id f, std::vector<Corner>& out) const {
        out.clear();
        const Mesh& m = *mesh;
        if (auto it = surf.faceTris.find(f); it != surf.faceTris.end()) {
            for (const auto& t : it->second)
                for (uint32_t k : t) out.push_back({surf.verts[k].p, surf.verts[k].rest, surf.verts[k].n, &surf.paint[k], surf.verts[k].height});
            return;
        }
        for (const auto& t : faceTris[f])
            for (Id v : t) {
                auto it = smoothN.find(vertexFaceKey(v, f));
                out.push_back({m.pos(v), m.pos(v), it != smoothN.end() ? it->second : m.faces[f].normal, &paint[v], 0.5f});
            }
    }
};

struct Chart {
    int job = 0;
    std::vector<std::pair<Id, bool>> sides;
    Vec3 cu, cv;
    double minU = 1e300, minV = 1e300, maxU = -1e300, maxV = -1e300;
    double scale = 1;
    int w = 1, h = 1, page = -1, x = 0, y = 0;
    Vec2 atlas(const Vec3& rest, int pad, int P) const {
        return {(x + pad + (rest.dot(cu) - minU) * scale) / P, (y + pad + (rest.dot(cv) - minV) * scale) / P};
    }
};

// fills what no chart covers from its covered neighbours, `rounds` pixels out
void dilate(std::array<std::vector<uint8_t>, 5>& img, int P, int rounds) {
    std::vector<uint8_t> cov(size_t(P) * P);
    for (size_t i = 0; i < cov.size(); ++i) cov[i] = img[4][i * 4 + 3] > 0;
    std::vector<uint8_t> next;
    for (int r = 0; r < rounds; ++r) {
        next = cov;
        bool any = false;
        for (int y = 0; y < P; ++y)
            for (int x = 0; x < P; ++x) {
                const size_t i = size_t(y) * P + x;
                if (cov[i]) continue;
                int n = 0, sum[5][4] = {};
                const int nb[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
                for (const auto& d : nb) {
                    const int xx = x + d[0], yy = y + d[1];
                    if (xx < 0 || yy < 0 || xx >= P || yy >= P) continue;
                    const size_t j = size_t(yy) * P + xx;
                    if (!cov[j]) continue;
                    ++n;
                    for (int k = 0; k < 5; ++k)
                        for (int c = 0; c < 4; ++c) sum[k][c] += img[k][j * 4 + c];
                }
                if (!n) continue;
                for (int k = 0; k < 5; ++k)
                    for (int c = 0; c < 4; ++c) img[k][i * 4 + c] = uint8_t(sum[k][c] / n);
                next[i] = 1;
                any = true;
            }
        cov.swap(next);
        if (!any) break;
    }
}

// A cut-out picture's clear pixels coloured as its average opaque one (their alpha kept): filtering would otherwise
// blend the black round thin blades into them, a dark fringe that darkens the whole of each blade.
void fillClear(std::vector<uint8_t>& rgba) {
    double sum[3] = {0, 0, 0};
    size_t n = 0;
    for (size_t i = 0; i + 3 < rgba.size(); i += 4)
        if (rgba[i + 3] >= 128) {
            for (int k = 0; k < 3; ++k) sum[k] += rgba[i + k];
            ++n;
        }
    if (!n) return;
    for (size_t i = 0; i + 3 < rgba.size(); i += 4)
        if (rgba[i + 3] < 128)
            for (int k = 0; k < 3; ++k) rgba[i + k] = uint8_t(sum[k] / n + 0.5);
}

Texture pictureOf(const std::vector<uint8_t>& rgba, int P, int channel, bool alpha) {
    QImage q(rgba.data(), P, P, QImage::Format_RGBA8888);
    if (channel < 0) return textureFromImage(alpha ? q.copy() : q.convertToFormat(QImage::Format_RGB888));
    QImage g(P, P, QImage::Format_Grayscale8);
    for (int y = 0; y < P; ++y) {
        uchar* row = g.scanLine(y);
        for (int x = 0; x < P; ++x) row[x] = rgba[(size_t(y) * P + x) * 4 + channel];
    }
    return textureFromImage(g);
}

struct PosKey {
    uint64_t a, b, c;
    bool operator==(const PosKey& o) const { return a == o.a && b == o.b && c == o.c; }
};
struct PosHash {
    size_t operator()(const PosKey& k) const { return size_t(k.a * 0x9E3779B97F4A7C15ULL ^ (k.b + 0x7F4A7C15ULL) * 0xC2B2AE3D27D4EB4FULL ^ k.c); }
};
PosKey posKey(const Vec3& p) {
    PosKey k;
    std::memcpy(&k.a, &p.x, 8);
    std::memcpy(&k.b, &p.y, 8);
    std::memcpy(&k.c, &p.z, 8);
    return k;
}

double segmentDistance(const Vec3& p, const Vec3& a, const Vec3& b) {
    const Vec3 d = b - a;
    const double l2 = d.length2();
    const double t = l2 > 0 ? std::clamp((p - a).dot(d) / l2, 0.0, 1.0) : 0.0;
    return (p - (a + d * t)).length();
}

} // namespace

MaterialBakeCost MaterialBakeCost::of(const MaterialBakeReport::Estimate& e, double tpm, double at, int maxPage) {
    MaterialBakeCost c;
    const double texels = e.texels * (tpm / std::max(at, 1e-9)) * (tpm / std::max(at, 1e-9)) * 1.3;   // (packing's waste)
    const double full = double(maxPage) * maxPage;
    c.pages = std::max(1, (int)std::ceil(texels / full));
    c.pageSize = maxPage;
    if (c.pages == 1)
        for (int P = 256; P <= maxPage; P *= 2)
            if (double(P) * P >= texels) {
                c.pageSize = P;
                break;
            }
    c.pictures = c.pages * double(c.pageSize) * c.pageSize * 1.1;    // (colour, normal, roughness ...: PNG)
    const double face = 160 + (e.shadows ? 80 : 0);                  // (a triangle as JSON, zipped; its shadow chart)
    c.relief = e.relief * face;
    c.things = e.things * face;
    c.layers = e.layers * face + e.layerMaterials * 600e3;
    return c;
}

std::string MaterialBakeReport::text() const {
    std::ostringstream o;
    o << sides << " face sides baked into " << pages << " page(s) of " << pageSize << " px (" << charts << " charts)";
    if (reliefTriangles) o << "; relief: " << reliefTriangles << " triangles";
    if (thingTriangles) o << "; things: " << thingTriangles << " triangles";
    if (layerTriangles) o << "; layers: " << layerTriangles << " triangles, " << layerMaterials << " layer materials";
    if (liveMaterials) o << "; " << liveMaterials << " surface(s) kept live";
    if (droppedMaterials) o << "; " << droppedMaterials << " materials no longer used were dropped";
    if (truncated) o << " (limits reached: not all of the relief or things were made)";
    return o.str();
}

bool bakeMaterials(ModelState& st, const RenderStyle& style, const MaterialBakeSettings& s, MaterialBakeReport* report, std::string* error,
                   const std::function<bool(double)>& progress) {
    auto fail = [&](const std::string& why) {
        if (error) *error = why;
        return false;
    };
    if (st.editing != kNone) return fail("close the component being edited first");
    Renderer* R = OffscreenRenderer::instance().glRenderer();
    if (!R) return fail("no GPU is available (Vulkan or OpenGL 3.3)");
    MaterialBakeReport rep;
    Document doc;
    doc.state.materials = st.materials;
    // what is made into faces now: the parts kept live are left out (they are made again when the model is opened);
    // things and layers stand on the relief, so with it live they stay live too
    bool reliefFaces = s.reliefFaces, thingFaces = s.thingFaces, layerFaces = s.layerFaces;
    for (const Material& mm : st.materials)
        if (mm.surface.hasRelief()) rep.estimate.hasRelief = true;
    if (rep.estimate.hasRelief && !reliefFaces) thingFaces = layerFaces = false;
    if (s.estimateOnly) reliefFaces = thingFaces = layerFaces = true;   // (counted all, to say what each costs)
    std::vector<Material> genMats = st.materials;
    for (Material& mm : genMats) {
        if (!reliefFaces) mm.surface.relief = 0;
        if (!thingFaces) mm.surface.scatter.clear();
        if (!layerFaces) mm.surface.layers = 0;
    }
    doc.style = style;
    const int pad = std::max(1, s.padding);
    const int maxPage = std::clamp(s.maxPage, 256, 8192);

    // ---- the meshes: the loose geometry, each component's (once, however often it is placed)
    std::vector<Job> jobs;
    {
        Job top;
        top.mesh = &st.mesh;
        jobs.push_back(std::move(top));
        std::vector<double> defScale(st.defs.size(), 0);
        for (const Instance& in : st.instances)
            if (in.alive && in.def >= 0 && in.def < (Id)st.defs.size())
                defScale[in.def] = std::max(defScale[in.def], std::cbrt(std::fabs(in.xf.det3())));
        for (Id d = 0; d < (Id)st.defs.size(); ++d) {
            if (defScale[d] <= 0) continue;
            Job j;
            j.def = d;
            j.mesh = &st.defs[d].mesh;
            j.scale = defScale[d];
            jobs.push_back(std::move(j));
        }
    }
    for (Job& J : jobs) {
        const Mesh& m = *J.mesh;
        J.faceTris = triangulateFaces(m);
        J.smoothN = smoothVertexNormals(m);
        J.paint.resize(m.vertices.size());
        for (size_t i = 0; i < m.vertices.size(); ++i)
            for (const PaintWeight& w : m.vertices[i].paint) J.paint[i].push_back({w.material, w.weight});
        generateMeshSurface(m, genMats, J.faceTris, J.smoothN, [&](Id mat) { return R->heightImage(doc, mat); }, J.surf);
        rep.truncated = rep.truncated || J.surf.truncated;
        if (qEnvironmentVariableIsSet("FORMA_BAKE_DEBUG")) {
            size_t rt = 0, pt = 0;
            double area = 0;
            for (const auto& [f, tl] : J.surf.faceTris) rt += tl.size(), area += m.faceArea(f);
            for (const auto& pc : J.surf.pieces) pt += pc.tris.size() / 3;
            std::fprintf(stderr, "mesh %d: %zu faces moved (%.1f m2) into %zu triangles; %zu pieces, %zu triangles%s\n", (int)J.def,
                         J.surf.faceTris.size(), area, rt, J.surf.pieces.size(), pt, J.surf.truncated ? " (truncated)" : "");
        }
    }
    if (progress && !progress(0.1)) return fail("stopped");

    // ---- which sides are baked, and their charts
    std::vector<Chart> charts;
    std::vector<Corner> cs;
    for (int ji = 0; ji < (int)jobs.size(); ++ji) {
        Job& J = jobs[ji];
        const Mesh& m = *J.mesh;
        std::vector<std::pair<Id, bool>> sides;
        for (Id f = 0; f < (Id)m.faces.size(); ++f) {
            const Face& F = m.faces[f];
            if (!F.alive || F.hidden || J.faceTris[f].empty()) continue;
            bool painted = false;
            J.corners(f, cs);
            for (const Corner& c : cs)
                for (const auto& pw : *c.paint)
                    if (const Material* pm = doc.material(pw.first); pm && !pm->surfaceOnly) painted = true;
            for (const bool front : {true, false}) {
                const Id mat = front ? F.front.material : F.back.material;
                bool bake = mat >= 0 && !plainMaterial(doc.material(mat));
                if (painted) bake = bake || mat >= 0 || front == (F.normal.z >= -0.1);
                if (bake) sides.push_back({f, front});
            }
        }
        if (sides.empty()) continue;
        // a terrain's faces (one projection axis, joined by edges) share one chart
        std::map<std::pair<Id, bool>, int> idx;
        for (size_t i = 0; i < sides.size(); ++i) idx[sides[i]] = (int)i;
        std::vector<int> parent(sides.size());
        for (size_t i = 0; i < parent.size(); ++i) parent[i] = (int)i;
        std::function<int(int)> find = [&](int x) { return parent[x] == x ? x : parent[x] = find(parent[x]); };
        auto axisOf = [&](Id f, bool front) { return front ? m.faces[f].front.axis : m.faces[f].back.axis; };
        for (Id e = 0; e < (Id)m.edges.size(); ++e) {
            if (!m.edges[e].alive) continue;
            const auto& fs = m.edgeFaces(e);
            for (size_t a = 0; a < fs.size(); ++a)
                for (size_t b = a + 1; b < fs.size(); ++b)
                    for (const bool front : {true, false}) {
                        auto ia = idx.find({fs[a], front}), ib = idx.find({fs[b], front});
                        if (ia == idx.end() || ib == idx.end()) continue;
                        const Vec3 xa = axisOf(fs[a], front), xb = axisOf(fs[b], front);
                        if (xa.length2() > 0.5 && (xa - xb).length2() < 1e-12) parent[find(ia->second)] = find(ib->second);
                    }
        }
        std::map<int, int> chartOfRoot;
        for (size_t i = 0; i < sides.size(); ++i) {
            const int r = find((int)i);
            auto [it, fresh] = chartOfRoot.try_emplace(r, (int)charts.size());
            if (fresh) {
                Chart c;
                c.job = ji;
                const auto [f, front] = sides[r];
                const Vec3 ax = axisOf(f, front);
                const Vec3 n = ax.length2() > 0.5 ? ax : (front ? m.faces[f].normal : -m.faces[f].normal);
                planeBasis(n, c.cu, c.cv);
                charts.push_back(c);
            }
            Chart& c = charts[it->second];
            c.sides.push_back(sides[i]);
            J.chartOf[sides[i]] = it->second;
            J.corners(sides[i].first, cs);
            for (const Corner& k : cs) {
                const double u = k.rest.dot(c.cu), v = k.rest.dot(c.cv);
                c.minU = std::min(c.minU, u), c.maxU = std::max(c.maxU, u);
                c.minV = std::min(c.minV, v), c.maxV = std::max(c.maxV, v);
            }
        }
        rep.sides += (int)sides.size();
    }
    if (charts.empty()) return fail("nothing to bake: no face has a textured, mapped, shaded, painted or surfaced material");
    if (s.estimateOnly) {
        MaterialBakeReport::Estimate& e = rep.estimate;
        e.shadows = st.bake != nullptr;
        std::set<Id> layered;
        for (const Job& J : jobs) {
            for (const auto& [f, tl] : J.surf.faceTris) e.relief += tl.size();
            for (const SurfacePiece& pc : J.surf.pieces) {
                const size_t n = pc.tris.size() / (pc.twoSided ? 6 : 3);
                if (pc.kind == SurfacePiece::Things) {
                    e.things += n;
                    continue;
                }
                e.layers += n;
                layered.insert(pc.material);
                // (kept live over relief made faces: the layers lie on every relief triangle of the face)
                auto rf = J.surf.faceTris.find(pc.face);
                const size_t coarse = std::max<size_t>(1, J.faceTris[pc.face].size());
                e.layersOnFacedRelief += rf == J.surf.faceTris.end() ? n : n * rf->second.size() / coarse;
            }
        }
        for (Id L : layered)
            if (const Material* lm = doc.material(L)) e.layerMaterials += std::clamp(lm->surface.layers, 1, 64);
        for (const Chart& c : charts) {
            const double sc = s.texelsPerMeter * jobs[c.job].scale;
            e.texels += ((c.maxU - c.minU) * sc + 2 * pad + 1) * ((c.maxV - c.minV) * sc + 2 * pad + 1);
        }
        if (report) *report = rep;
        return true;
    }
    for (Chart& c : charts) {
        const double ext = std::max(c.maxU - c.minU, c.maxV - c.minV);
        c.scale = s.texelsPerMeter * jobs[c.job].scale;
        const double room = maxPage - 2 * pad - 2;
        if (ext * c.scale > room) c.scale = room / std::max(ext, 1e-9);
        c.w = (int)std::ceil((c.maxU - c.minU) * c.scale) + 2 * pad + 1;
        c.h = (int)std::ceil((c.maxV - c.minV) * c.scale) + 2 * pad + 1;
    }

    // ---- packed onto pages (shelves, tallest first); one page as small as it can be, or full pages
    std::vector<int> order(charts.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = (int)i;
    std::sort(order.begin(), order.end(), [&](int a, int b) { return charts[a].h != charts[b].h ? charts[a].h > charts[b].h : charts[a].w > charts[b].w; });
    auto pack = [&](int P, bool many) {
        int page = 0, x = 0, y = 0, shelf = 0;
        for (int i : order) {
            Chart& c = charts[i];
            if (x + c.w > P) x = 0, y += shelf, shelf = 0;
            if (y + c.h > P) {
                if (!many) return -1;
                ++page, x = 0, y = 0, shelf = 0;
            }
            c.page = page, c.x = x, c.y = y;
            x += c.w;
            shelf = std::max(shelf, c.h);
        }
        return page + 1;
    };
    int P = 256, pages = -1;
    for (; P <= maxPage && pages < 0; P *= 2) pages = pack(P, false);
    if (pages < 0) P = maxPage, pages = pack(P, true);
    else P /= 2;
    rep.charts = (int)charts.size();
    rep.pages = pages;
    rep.pageSize = P;

    // ---- the pages, on the GPU: every baked side's material and painted layers, drawn flat
    const Id firstPageMat = (Id)st.materials.size();
    for (int pg = 0; pg < pages; ++pg) {
        std::map<std::pair<Id, bool>, Renderer::BakeBatch> base, painted;
        for (const Chart& c : charts) {
            if (c.page != pg) continue;
            const Job& J = jobs[c.job];
            const Mesh& m = *J.mesh;
            for (const auto& [f, front] : c.sides) {
                const Face& F = m.faces[f];
                const Id mat = front ? F.front.material : F.back.material;
                const Material* mm = doc.material(mat);
                J.corners(f, cs);
                auto vert = [&](std::vector<float>& d, const Corner& k, const Vec2& uv, const Color& col) {
                    const Vec2 at = c.atlas(k.rest, pad, P);
                    const float v[Renderer::kBakeStride] = {(float)k.p.x, (float)k.p.y, (float)k.p.z, (float)k.n.x, (float)k.n.y, (float)k.n.z,
                                                            (float)uv.x, (float)uv.y, (float)uv.x, (float)uv.y,
                                                            col.r, col.g, col.b, col.a, col.r, col.g, col.b, col.a,
                                                            0, 0, 0, k.height, (float)at.x, (float)at.y};
                    d.insert(d.end(), v, v + Renderer::kBakeStride);
                };
                Renderer::BakeBatch& b = base[{mat, front}];
                b.material = mat, b.front = front;
                if (!mm) b.fallback.color = front ? style.frontColor : style.frontColor;
                Color col = mm ? mm->color : style.frontColor;
                col.a = mm ? mm->opacity : 1.0f;
                for (const Corner& k : cs) vert(b.verts, k, faceTexCoord(F, front, k.rest, mm), col);
                std::set<Id> layers;
                for (const Corner& k : cs)
                    for (const auto& pw : *k.paint)
                        if (const Material* pm = doc.material(pw.first); !pm || !pm->surfaceOnly) layers.insert(pw.first);
                for (Id L : layers) {
                    const Material* ml = doc.material(L);
                    Renderer::BakeBatch& pb = painted[{L, front}];
                    pb.material = L, pb.front = front, pb.blend = true;
                    Color lc = ml ? ml->color : style.frontColor;
                    for (size_t t = 0; t + 2 < cs.size(); t += 3) {
                        float a[3];
                        for (int q = 0; q < 3; ++q) a[q] = alphaAt(*cs[t + q].paint, L);
                        if (a[0] <= 0 && a[1] <= 0 && a[2] <= 0) continue;
                        for (int q = 0; q < 3; ++q) {
                            Color ca = lc;
                            ca.a = (ml ? ml->opacity : 1.0f) * a[q];
                            vert(pb.verts, cs[t + q], projectedTexCoord(F, front, cs[t + q].rest, ml), ca);
                        }
                    }
                }
            }
        }
        std::vector<Renderer::BakeBatch> batches;
        for (auto& [k, b] : base) batches.push_back(std::move(b));
        for (auto& [k, b] : painted) batches.push_back(std::move(b));   // (in material order: as they are painted over each other)
        std::array<std::vector<uint8_t>, 5> img;
        if (qEnvironmentVariableIsSet("FORMA_BAKE_DEBUG")) {
            size_t n = 0;
            for (const auto& b : batches) n += b.verts.size() / Renderer::kBakeStride;
            std::fprintf(stderr, "page %d/%d: %d px, %zu batches, %zu vertices; %zu charts\n", pg + 1, pages, P, batches.size(), n, charts.size());
        }
        if (!R->bakePage(doc, P, batches, img)) return fail("the GPU could not draw a page (" + std::to_string(P) + " px)");
        dilate(img, P, pad + 2);
        Material bm;
        bm.name = pages > 1 ? "Baked " + std::to_string(pg + 1) : "Baked";
        bm.color = Color(1, 1, 1);
        bm.pbr = true;
        bm.baseStrength = 1;
        bool see = false, metal = false, occluded = false, glows = false;
        for (size_t i = 0; i < size_t(P) * P; ++i) {
            if (img[4][i * 4 + 3] && img[4][i * 4] < 250) see = true;
            if (img[2][i * 4 + 1] > 2) metal = true;
            if (img[2][i * 4 + 2] < 252) occluded = true;
            if (img[3][i * 4] > 2 || img[3][i * 4 + 1] > 2 || img[3][i * 4 + 2] > 2) glows = true;
        }
        auto sized = [](Texture t) {
            t.worldWidth = t.worldHeight = 1;
            return t;
        };
        bm.texture = sized(pictureOf(img[0], P, -1, false));
        bm.maps[MapNormal] = {sized(pictureOf(img[1], P, -1, false)), 1.0f};
        bm.maps[MapRoughness] = {sized(pictureOf(img[2], P, 0, false)), 1.0f};
        if (metal) bm.maps[MapMetallic] = {sized(pictureOf(img[2], P, 1, false)), 1.0f};
        if (occluded) bm.maps[MapOcclusion] = {sized(pictureOf(img[2], P, 2, false)), 1.0f};
        if (glows) {
            bm.maps[MapEmission] = {sized(pictureOf(img[3], P, -1, false)), 1.0f};
            bm.emission = Color(1, 1, 1);
        }
        if (see) bm.maps[MapOpacity] = {sized(pictureOf(img[4], P, 0, false)), 1.0f};
        st.materials.push_back(bm);
        if (progress && !progress(0.1 + 0.6 * (pg + 1) / pages)) return fail("stopped");
    }

    // ---- the layers' cut-out pictures (one tile each), the things' plain materials
    std::map<std::pair<Id, int>, Id> layerMat;
    std::map<std::tuple<Id, float, float, float>, Id> thingMat;
    auto layerMaterial = [&](Id src, int k, int N) -> Id {
        if (auto it = layerMat.find({src, k}); it != layerMat.end()) return it->second;
        const Material& sm = doc.state.materials[src];
        Renderer::BakeBatch b;
        b.material = src;
        const float L = float(k) / N;
        const float q[6][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 0}, {1, 1}, {0, 1}};
        for (const auto& c : q) {
            const float v[Renderer::kBakeStride] = {c[0], c[1], 0, 0, 0, 1, c[0], c[1], c[0], c[1],
                                                    sm.color.r, sm.color.g, sm.color.b, 1, sm.color.r, sm.color.g, sm.color.b, 1,
                                                    L, 1, 0, 0.5f, c[0], c[1]};
            b.verts.insert(b.verts.end(), v, v + Renderer::kBakeStride);
        }
        std::array<std::vector<uint8_t>, 5> img;
        const int T = std::clamp(s.layerTile, 64, 4096);
        if (!R->bakePage(doc, T, {b}, img, 1)) return kNone;
        fillClear(img[0]);
        Material lm;
        lm.name = sm.name + " · layer " + std::to_string(k);
        lm.color = Color(1, 1, 1);
        lm.pbr = true;
        lm.cutout = true;
        lm.maps[MapRoughness].strength = sm.maps[MapRoughness].strength;
        lm.texture = pictureOf(img[0], T, -1, true);
        double tw = 1, th = 1;
        sm.tileSize(tw, th);
        lm.texture.worldWidth = tw, lm.texture.worldHeight = th;
        st.materials.push_back(lm);
        ++rep.layerMaterials;
        return layerMat[{src, k}] = (Id)st.materials.size() - 1;
    };
    // a grass card's blades, cut out (four sets of them a material, by the card's seed)
    std::map<std::tuple<Id, float, float, float, int>, Id> cardMat;
    auto cardMaterial = [&](Id src, const Color& tint, int set) -> Id {
        const auto key = std::make_tuple(src, tint.r, tint.g, tint.b, set);
        if (auto it = cardMat.find(key); it != cardMat.end()) return it->second;
        const Material& sm = doc.state.materials[src];
        Renderer::BakeBatch b;
        b.material = src;
        const float seed = (set + 0.5f) / 4;
        const Color cf(sm.color.r * tint.r, sm.color.g * tint.g, sm.color.b * tint.b);
        const float q[6][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 0}, {1, 1}, {0, 1}};
        for (const auto& c : q) {
            const float v[Renderer::kBakeStride] = {c[0], c[1], 0, 0, 0, 1, 0.5f, 0.5f, 0.5f, 0.5f,
                                                    cf.r, cf.g, cf.b, 1, tint.r, tint.g, tint.b, 1,
                                                    c[1], 3, seed, c[0], c[0], c[1]};
            b.verts.insert(b.verts.end(), v, v + Renderer::kBakeStride);
        }
        std::array<std::vector<uint8_t>, 5> img;
        const int T = std::clamp(s.layerTile / 2, 64, 4096);
        if (!R->bakePage(doc, T, {b}, img, 1)) return kNone;
        fillClear(img[0]);
        Material cm;
        cm.name = sm.name + " · grass " + std::to_string(set + 1);
        cm.color = Color(1, 1, 1);
        cm.pbr = true;
        cm.cutout = true;
        cm.foliage = true;
        cm.maps[MapRoughness].strength = sm.maps[MapRoughness].strength;
        cm.texture = pictureOf(img[0], T, -1, true);
        cm.texture.worldWidth = cm.texture.worldHeight = 1;   // (a card's mapping: across and up it, 0 .. 1)
        st.materials.push_back(cm);
        ++rep.layerMaterials;
        return cardMat[key] = (Id)st.materials.size() - 1;
    };
    auto thingMaterial = [&](Id src, const Color& tint) -> Id {
        const auto key = std::make_tuple(src, tint.r, tint.g, tint.b);
        if (auto it = thingMat.find(key); it != thingMat.end()) return it->second;
        Material tm = doc.state.materials[src];
        tm.name += " · strewn";
        tm.shaderOn = false;
        tm.shader.clear();
        tm.shaderProps.clear();
        tm.graph = MaterialGraph();
        tm.surface = SurfaceSpec();
        tm.color = Color(tm.color.r * tint.r, tm.color.g * tint.g, tm.color.b * tint.b, tm.color.a);
        st.materials.push_back(tm);
        return thingMat[key] = (Id)st.materials.size() - 1;
    };

    // ---- what is kept live: a surface-only copy of each material whose surface still makes something, painted
    // where that material was (its cover) after the bake, so the surface is made again when the model is opened
    std::vector<Id> carrierOf(st.materials.size(), kNone);
    for (size_t i = 0; i < doc.state.materials.size(); ++i) {
        const Material& src = doc.state.materials[i];
        if (src.surfaceOnly) continue;   // (already one: it stays painted as it is, below)
        SurfaceSpec live = src.surface;
        live.vary = false, live.varyTint = 0;   // (the pictures have that now)
        if (reliefFaces) live.relief = 0;
        if (thingFaces) live.scatter.clear();
        if (layerFaces) live.layers = 0;
        if (!live.geometry()) continue;
        Material c = src;
        c.name += " · surface";
        c.surface = live;
        c.surfaceOnly = true;
        c.shaderOn = false;
        c.shader.clear();
        c.graph = MaterialGraph();
        st.materials.push_back(c);
        carrierOf[i] = (Id)st.materials.size() - 1;
        ++rep.liveMaterials;
    }
    // a vertex's carriers: the materials painted there, and the one its faces are made of (as much as is left)
    auto carriersAt = [&](const PaintList& P, const std::vector<Id>& base, std::vector<PaintWeight>& out) {
        float sum = 0;
        for (const auto& [pm, w] : P) {
            const Material* mm = doc.material(pm);
            if (mm && mm->surfaceOnly) {
                out.push_back({pm, w});   // (a carrier already: kept)
                continue;
            }
            sum += w;
            if (pm >= 0 && pm < (Id)carrierOf.size() && carrierOf[pm] != kNone) out.push_back({carrierOf[pm], w});
        }
        const float rest = std::max(0.0f, 1.0f - sum);
        for (Id b : base)
            if (rest > 0.01f && b >= 0 && b < (Id)carrierOf.size() && carrierOf[b] != kNone) {
                bool had = false;
                for (PaintWeight& pw : out)
                    if (pw.material == carrierOf[b]) pw.weight = std::max(pw.weight, rest), had = true;
                if (!had) out.push_back({carrierOf[b], rest});
            }
    };
    const bool anyLive = std::any_of(carrierOf.begin(), carrierOf.end(), [](Id c) { return c != kNone; }) ||
                         std::any_of(doc.state.materials.begin(), doc.state.materials.end(), [](const Material& mm) { return mm.surfaceOnly; });

    // ---- the new meshes
    std::vector<Mesh> baked(jobs.size()), layersOf(jobs.size()), thingsOf(jobs.size());
    for (size_t ji = 0; ji < jobs.size(); ++ji) {
        Job& J = jobs[ji];
        const Mesh& m = *J.mesh;
        Mesh& nm = baked[ji];
        nm.viewHint = m.viewHint;
        nm.groundFacesDown = m.groundFacesDown;
        const Id orig = (Id)m.vertices.size();
        std::vector<Vec3> restOf;
        for (Id v = 0; v < orig; ++v) {
            const Id id = nm.addVertexRaw(m.vertices[v].p);
            nm.vertices[id].alive = m.vertices[v].alive;
            restOf.push_back(m.vertices[v].p);
        }
        // the relief's vertices: the face's own corners where they were, new ones between
        std::unordered_map<PosKey, Id, PosHash> byRest;
        for (const auto& [f, tl] : J.surf.faceTris) {
            const Face& F = m.faces[f];
            for (Id v : F.outer) byRest[posKey(m.pos(v))] = v;
            for (const auto& h : F.holes)
                for (Id v : h) byRest[posKey(m.pos(v))] = v;
        }
        std::vector<Id> surfId(J.surf.verts.size(), kNone);
        for (const auto& [f, tl] : J.surf.faceTris)
            for (const auto& t : tl)
                for (uint32_t k : t) {
                    if (surfId[k] != kNone) continue;
                    const SurfaceVertex& sv = J.surf.verts[k];
                    auto [it, fresh] = byRest.try_emplace(posKey(sv.rest), kNone);
                    if (fresh) {
                        it->second = nm.addVertexRaw(sv.p);
                        restOf.push_back(sv.rest);
                    } else {
                        nm.vertices[it->second].p = sv.p;
                    }
                    surfId[k] = it->second;
                }
        // the relief's edge is cut finer than the faces beside it that stay put: those get the cuts in their own
        // loops too (corners in a straight line), or they would not meet (a crack, and an outline all round)
        std::unordered_map<uint64_t, std::vector<Id>> onEdge;   // an original edge (lower id first) -> new vertices on it
        auto ekey = [](Id a, Id b) { return a < b ? (uint64_t(uint32_t(a)) << 32) | uint32_t(b) : (uint64_t(uint32_t(b)) << 32) | uint32_t(a); };
        for (const auto& [f, tl] : J.surf.faceTris) {
            const Face& F = m.faces[f];
            std::vector<std::pair<Id, Id>> segs;
            auto loop = [&](const std::vector<Id>& L) {
                for (size_t i = 0; i < L.size(); ++i) segs.push_back({L[i], L[(i + 1) % L.size()]});
            };
            loop(F.outer);
            for (const auto& h : F.holes) loop(h);
            std::unordered_set<Id> seen;
            for (const auto& t : tl)
                for (uint32_t k : t) {
                    const Id v = surfId[k];
                    if (v == kNone || v < orig || !seen.insert(v).second) continue;
                    for (const auto& [a, b] : segs) {
                        const double tol = 1e-9 * (1 + (m.pos(a) - m.pos(b)).length());
                        if (segmentDistance(restOf[v], m.pos(a), m.pos(b)) > tol) continue;
                        auto& l = onEdge[ekey(a, b)];
                        if (std::find(l.begin(), l.end(), v) == l.end()) l.push_back(v);
                        break;
                    }
                }
        }
        auto withCuts = [&](const std::vector<Id>& L) {
            if (onEdge.empty()) return L;
            std::vector<Id> out;
            for (size_t i = 0; i < L.size(); ++i) {
                const Id a = L[i], b = L[(i + 1) % L.size()];
                out.push_back(a);
                auto it = onEdge.find(ekey(a, b));
                if (it == onEdge.end()) continue;
                std::vector<Id> mid = it->second;
                const Vec3 pa = m.pos(a);
                std::sort(mid.begin(), mid.end(), [&](Id x, Id y) { return (restOf[x] - pa).length2() < (restOf[y] - pa).length2(); });
                out.insert(out.end(), mid.begin(), mid.end());
            }
            return out;
        };
        auto bakeSide = [&](Face& nf, const Face& F, bool front, const Vec3 p[3], const Vec3 rest[3]) {
            auto ci = J.chartOf.find({(Id)(&F - m.faces.data()), front});
            FaceSide& sd = front ? nf.front : nf.back;
            if (ci == J.chartOf.end()) return;
            const Chart& c = charts[ci->second];
            Vec2 uv[3];
            for (int k = 0; k < 3; ++k) uv[k] = c.atlas(rest[k], pad, P);
            sd.material = firstPageMat + c.page;
            sd.tex = affineMap(p, uv);
            sd.axis = Vec3();
        };
        std::vector<std::pair<Id, Id>> reliefFaces;   // (new face, the face it came from)
        for (Id f = 0; f < (Id)m.faces.size(); ++f) {
            const Face& F = m.faces[f];
            if (!F.alive) continue;
            if (auto it = J.surf.faceTris.find(f); it != J.surf.faceTris.end()) {
                for (const auto& t : it->second) {
                    const Id a = surfId[t[0]], b = surfId[t[1]], c = surfId[t[2]];
                    if (a == b || b == c || a == c) continue;
                    const Vec3 p[3] = {J.surf.verts[t[0]].p, J.surf.verts[t[1]].p, J.surf.verts[t[2]].p};
                    const Vec3 rest[3] = {J.surf.verts[t[0]].rest, J.surf.verts[t[1]].rest, J.surf.verts[t[2]].rest};
                    const Id nf = nm.addFaceRaw({a, b, c}, {}, (p[1] - p[0]).cross(p[2] - p[0]));
                    if (nf == kNone) continue;
                    Face& N = nm.faces[nf];
                    N.front = F.front, N.back = F.back, N.hidden = F.hidden;
                    N.front.tex = TexMap(), N.back.tex = TexMap();
                    for (const bool front : {true, false}) bakeSide(N, F, front, p, rest);
                    reliefFaces.push_back({nf, f});
                    ++rep.reliefTriangles;
                }
                continue;
            }
            std::vector<std::vector<Id>> holes;
            for (const auto& h : F.holes) holes.push_back(withCuts(h));
            const Id nf = nm.addFaceRaw(withCuts(F.outer), holes, F.normal);
            if (nf == kNone) continue;
            Face& N = nm.faces[nf];
            N.front = F.front, N.back = F.back, N.hidden = F.hidden;
            std::vector<Vec3> pts;
            for (Id v : F.outer) pts.push_back(m.pos(v));
            int s3[3];
            if (spread3(pts, s3)) {
                const Vec3 p[3] = {pts[s3[0]], pts[s3[1]], pts[s3[2]]};
                for (const bool front : {true, false}) bakeSide(N, F, front, p, p);
            }
        }
        // edges: as they were; inside the relief soft and smooth, along its edge as the edge was
        for (Id e = 0; e < (Id)nm.edges.size(); ++e) {
            Edge& E = nm.edges[e];
            const Id oe = (E.v[0] < orig && E.v[1] < orig) ? m.findEdge(E.v[0], E.v[1]) : kNone;
            if (oe != kNone) {
                E.soft = m.edges[oe].soft, E.smooth = m.edges[oe].smooth, E.hidden = m.edges[oe].hidden, E.curve = m.edges[oe].curve;
            } else {   // (inside the relief: smooth, and no outline round every bump)
                E.soft = E.smooth = E.hidden = true;
            }
        }
        for (const auto& [nf, f] : reliefFaces) {
            const Face& F = m.faces[f];
            std::vector<std::pair<Id, Id>> segs;
            auto loop = [&](const std::vector<Id>& L) {
                for (size_t i = 0; i < L.size(); ++i) segs.push_back({L[i], L[(i + 1) % L.size()]});
            };
            loop(F.outer);
            for (const auto& h : F.holes) loop(h);
            for (Id e : nm.faceEdges(nf)) {
                Edge& E = nm.edges[e];
                for (const auto& [a, b] : segs) {
                    const double tol = 1e-9 * (1 + (m.pos(a) - m.pos(b)).length());
                    if (segmentDistance(restOf[E.v[0]], m.pos(a), m.pos(b)) > tol || segmentDistance(restOf[E.v[1]], m.pos(a), m.pos(b)) > tol) continue;
                    const Id oe = m.findEdge(a, b);
                    if (oe == kNone) continue;
                    E.soft = m.edges[oe].soft, E.smooth = m.edges[oe].smooth, E.hidden = m.edges[oe].hidden;
                    // (a soft edge with relief on both its sides: no outline round its bumps either)
                    if (E.soft) {
                        bool inside = true;
                        for (Id of : m.edgeFaces(oe))
                            if (!J.surf.faceTris.count(of)) inside = false;
                        if (inside) E.hidden = true;
                    }
                    break;
                }
            }
        }
        for (Id e = 0; e < (Id)m.edges.size(); ++e)   // (lines on their own)
            if (m.edges[e].alive && m.edgeFaces(e).empty()) {
                const Id ne = nm.addEdgeRaw(m.edges[e].v[0], m.edges[e].v[1]);
                const Edge& O = m.edges[e];
                Edge& E = nm.edges[ne];
                E.soft = O.soft, E.smooth = O.smooth, E.hidden = O.hidden, E.curve = O.curve;
            }

        // the surfaces kept live: their carriers painted on, by cover
        if (anyLive) {
            std::vector<std::vector<Id>> baseOf(nm.vertices.size());   // (the materials of the faces at each vertex)
            auto addBase = [&](Id v, Id mat) {
                if (v >= 0 && v < (Id)baseOf.size() && mat >= 0 && std::find(baseOf[v].begin(), baseOf[v].end(), mat) == baseOf[v].end()) baseOf[v].push_back(mat);
            };
            for (Id f = 0; f < (Id)m.faces.size(); ++f) {
                const Face& F = m.faces[f];
                if (!F.alive || F.hidden) continue;
                for (const Id mat : {F.front.material, F.back.material}) {
                    for (Id v : F.outer) addBase(v, mat);
                    for (const auto& h : F.holes)
                        for (Id v : h) addBase(v, mat);
                    if (auto it = J.surf.faceTris.find(f); it != J.surf.faceTris.end())
                        for (const auto& t : it->second)
                            for (uint32_t k : t) addBase(surfId[k], mat);
                }
            }
            for (Id v = 0; v < orig; ++v)
                if (v < (Id)J.paint.size()) carriersAt(J.paint[v], baseOf[v], nm.vertices[v].paint);
            for (size_t k = 0; k < surfId.size(); ++k)
                if (surfId[k] >= orig && k < J.surf.paint.size() && nm.vertices[surfId[k]].paint.empty())
                    carriersAt(J.surf.paint[k], baseOf[surfId[k]], nm.vertices[surfId[k]].paint);
        }

        // things and layers: real faces now
        for (const SurfacePiece& pc : J.surf.pieces) {
            const Face& F = m.faces[pc.face];
            const Material* src = doc.material(pc.material);
            const bool layers = pc.kind == SurfacePiece::Layers;
            Mesh& target = layers || !pc.solid ? layersOf[ji] : thingsOf[ji];   // (each a component of its own: a part file)
            const int N = src ? std::clamp(src->surface.layers, 1, 64) : 1;
            std::unordered_map<PosKey, Id, PosHash> ids;
            auto vid = [&](const Vec3& p) {
                auto [it, fresh] = ids.try_emplace(posKey(p), kNone);
                if (fresh) it->second = target.addVertexRaw(p);
                return it->second;
            };
            const size_t step = pc.twoSided ? 6 : 3;
            for (size_t t = 0; t + 2 < pc.tris.size(); t += step) {
                const SurfaceVertex* v = &pc.tris[t];
                if (layers && (v[0].cover + v[1].cover + v[2].cover) / 3 < 0.5f) continue;
                Id mat;
                if (layers) mat = layerMaterial(pc.material, std::clamp((int)std::lround(v[0].layer * N), 1, N), N);
                else if (pc.cards) mat = cardMaterial(pc.material, pc.tint, std::clamp(int(v[0].seed * 4), 0, 3));
                else mat = thingMaterial(pc.material, pc.tint);
                if (mat == kNone) continue;
                const Vec3 p[3] = {v[0].p, v[1].p, v[2].p};
                const Id a = vid(p[0]), b = vid(p[1]), c = vid(p[2]);
                if (a == b || b == c || a == c) continue;
                const Id nf = target.addFaceRaw({a, b, c}, {}, (p[1] - p[0]).cross(p[2] - p[0]));
                if (nf == kNone) continue;
                Vec2 uv[3];
                for (int k = 0; k < 3; ++k)
                    uv[k] = pc.cards ? Vec2(v[k].height, v[k].layer)   // (a card: its picture across and up it)
                                     : pc.painted ? projectedTexCoord(F, pc.front, v[k].rest, src) : faceTexCoord(F, pc.front, v[k].rest, src);
                Face& NF = target.faces[nf];
                NF.front.material = mat;
                NF.front.tex = affineMap(p, uv);
                if (layers || pc.twoSided || pc.cards) NF.back = NF.front;
                for (Id e : target.faceEdges(nf)) {
                    Edge& E = target.edges[e];
                    // (made, not drawn: no lines, no outlines round every blade and layer)
                    E.hidden = true;
                    if (pc.smooth) E.soft = E.smooth = true;
                }
                (layers ? rep.layerTriangles : rep.thingTriangles) += 1;
            }
        }
        if (progress && !progress(0.7 + 0.25 * (ji + 1) / jobs.size())) return fail("stopped");
    }

    // ---- in place: the meshes, the layers' components (seen, not walked into), no paint
    for (size_t ji = 0; ji < jobs.size(); ++ji) {
        const Id def = jobs[ji].def;
        (def == kNone ? st.mesh : st.defs[def].mesh) = std::move(baked[ji]);
        if (def != kNone && (!jobs[ji].surf.faceTris.empty() || !jobs[ji].surf.pieces.empty())) st.defs[def].baked = true;
        // what was strewn (walked into) and the layers and tufts (only seen): components of their own, in place
        const std::string owner = def == kNone ? std::string("Model") : st.defs[def].name;
        for (const bool solid : {true, false}) {
            Mesh& made = solid ? thingsOf[ji] : layersOf[ji];
            if (made.aliveFaceCount() == 0) continue;
            ComponentDef d;
            d.name = owner + (solid ? " · baked things" : " · baked layers");
            d.uid = newComponentUid();
            d.mesh = std::move(made);
            d.baked = true;
            st.defs.push_back(std::move(d));
            Instance in;
            in.def = (Id)st.defs.size() - 1;
            in.parent = def;
            in.collides = solid;
            st.instances.push_back(in);
        }
    }
    rep.meshes = (int)jobs.size();

    // ---- materials nothing uses any more: gone, the rest renumbered
    std::vector<char> used(st.materials.size(), 0);
    auto mark = [&](const Mesh& m) {
        for (const Face& F : m.faces)
            if (F.alive)
                for (Id x : {F.front.material, F.back.material})
                    if (x >= 0 && x < (Id)used.size()) used[x] = 1;
        for (const Vertex& v : m.vertices)
            for (const PaintWeight& w : v.paint)
                if (w.material >= 0 && w.material < (Id)used.size()) used[w.material] = 1;
    };
    mark(st.mesh);
    for (const ComponentDef& d : st.defs) mark(d.mesh);
    std::vector<Id> remap(st.materials.size(), kNone);
    std::vector<Material> kept;
    for (size_t i = 0; i < st.materials.size(); ++i)
        if (used[i]) {
            remap[i] = (Id)kept.size();
            kept.push_back(std::move(st.materials[i]));
        } else {
            ++rep.droppedMaterials;
        }
    st.materials = std::move(kept);
    auto renumber = [&](Mesh& m) {
        for (Face& F : m.faces)
            for (FaceSide* sd : {&F.front, &F.back})
                if (sd->material >= 0) sd->material = sd->material < (Id)remap.size() ? remap[sd->material] : kNone;
        for (Vertex& v : m.vertices) {
            for (PaintWeight& w : v.paint) w.material = w.material >= 0 && w.material < (Id)remap.size() ? remap[w.material] : kNone;
            v.paint.erase(std::remove_if(v.paint.begin(), v.paint.end(), [](const PaintWeight& w) { return w.material < 0; }), v.paint.end());
        }
        m.revision = nextMeshRevision();
    };
    renumber(st.mesh);
    for (ComponentDef& d : st.defs) renumber(d.mesh);
    st.bake.reset();   // (the baked shadows were for the geometry before)
    if (report) *report = rep;
    if (progress) progress(1.0);
    return true;
}

} // namespace forma
