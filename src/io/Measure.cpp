// SPDX-License-Identifier: AGPL-3.0-or-later
#include "io/Measure.h"

#include "core/SurfaceMesh.h"

#include <algorithm>
#include <cmath>

namespace forma {

namespace {

Vec3 low(const Vec3& a, const Vec3& b) { return Vec3(std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)); }
Vec3 high(const Vec3& a, const Vec3& b) { return Vec3(std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)); }

Vec3 nearestOnTriangle(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c) {   // (Ericson, Real-Time Collision Detection)
    const Vec3 ab = b - a, ac = c - a, ap = p - a;
    const double d1 = ab.dot(ap), d2 = ac.dot(ap);
    if (d1 <= 0 && d2 <= 0) return a;
    const Vec3 bp = p - b;
    const double d3 = ab.dot(bp), d4 = ac.dot(bp);
    if (d3 >= 0 && d4 <= d3) return b;
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0 && d1 - d3 > 0) return a + ab * (d1 / (d1 - d3));
    const Vec3 cp = p - c;
    const double d5 = ab.dot(cp), d6 = ac.dot(cp);
    if (d6 >= 0 && d5 <= d6) return c;
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0 && d2 - d6 > 0) return a + ac * (d2 / (d2 - d6));
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0 && (d4 - d3) + (d5 - d6) > 0) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    const double sum = va + vb + vc;
    if (!(sum > 0)) return a;   // (no area)
    return a + ab * (vb / sum) + ac * (vc / sum);
}

void nearestOfSegments(const Vec3& p1, const Vec3& q1, const Vec3& p2, const Vec3& q2, Vec3& c1, Vec3& c2) {
    const Vec3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
    const double a = d1.dot(d1), e = d2.dot(d2), f = d2.dot(r), c = d1.dot(r), b = d1.dot(d2);
    double s = 0, t = 0;
    if (a > 0 && e > 0) {
        const double den = a * e - b * b;
        s = den > 1e-12 * a * e ? std::clamp((b * f - c * e) / den, 0.0, 1.0) : 0.0;
        t = (b * s + f) / e;
        if (t < 0) t = 0, s = std::clamp(-c / a, 0.0, 1.0);
        else if (t > 1) t = 1, s = std::clamp((b - c) / a, 0.0, 1.0);
    } else if (a > 0) s = std::clamp(-c / a, 0.0, 1.0);
    else if (e > 0) t = std::clamp(f / e, 0.0, 1.0);
    c1 = p1 + d1 * s, c2 = p2 + d2 * t;
}

// Along o + d t: where the triangle is met (t), or -1.
double hitTriangle(const Vec3& o, const Vec3& d, const Vec3& a, const Vec3& b, const Vec3& c) {
    const Vec3 e1 = b - a, e2 = c - a, h = d.cross(e2);
    const double det = e1.dot(h);
    if (std::fabs(det) < 1e-18) return -1;
    const Vec3 s = o - a, q = s.cross(e1);
    const double u = s.dot(h) / det, v = d.dot(q) / det;
    if (u < 0 || v < 0 || u + v > 1) return -1;
    return e2.dot(q) / det;
}

double boxGap2(const Vec3& alo, const Vec3& ahi, const Vec3& blo, const Vec3& bhi) {
    const double x = std::max({0.0, alo.x - bhi.x, blo.x - ahi.x}), y = std::max({0.0, alo.y - bhi.y, blo.y - ahi.y}),
                 z = std::max({0.0, alo.z - bhi.z, blo.z - ahi.z});
    return x * x + y * y + z * z;
}

bool rayMeetsBox(const Vec3& o, const Vec3& d, const Vec3& lo, const Vec3& hi, double far) {
    double t0 = 0, t1 = far;
    const double O[3] = {o.x, o.y, o.z}, D[3] = {d.x, d.y, d.z}, L[3] = {lo.x, lo.y, lo.z}, H[3] = {hi.x, hi.y, hi.z};
    for (int k = 0; k < 3; ++k) {
        if (std::fabs(D[k]) < 1e-15) {
            if (O[k] < L[k] || O[k] > H[k]) return false;
            continue;
        }
        double a = (L[k] - O[k]) / D[k], b = (H[k] - O[k]) / D[k];
        if (a > b) std::swap(a, b);
        t0 = std::max(t0, a), t1 = std::min(t1, b);
        if (t0 > t1 * (1 + 1e-12) + 1e-15) return false;
    }
    return true;
}

} // namespace

TriangleTree::TriangleTree(const Mesh& m, const Mat4& xf) {
    for (Id f = 0; f < (Id)m.faces.size(); ++f) {
        if (!m.faces[f].alive) continue;
        for (const auto& t : faceTriangles(m, f)) tris_.push_back({{xf.transformPoint(m.pos(t[0])), xf.transformPoint(m.pos(t[1])), xf.transformPoint(m.pos(t[2]))}});
    }
    if (tris_.empty()) return;
    // (mirrored: the triangles turned round, so that they still face outwards)
    const Vec3 o = xf.transformPoint(Vec3(0, 0, 0)), x = xf.transformPoint(Vec3(1, 0, 0)) - o, y = xf.transformPoint(Vec3(0, 1, 0)) - o,
               z = xf.transformPoint(Vec3(0, 0, 1)) - o;
    if (x.cross(y).dot(z) < 0)
        for (Tri& t : tris_) std::swap(t.p[1], t.p[2]);
    nodes_.reserve(tris_.size());
    nodes_.emplace_back();
    build(0, 0, (int)tris_.size());
}

TriangleTree::~TriangleTree() = default;

void TriangleTree::build(int node, int first, int count) {
    Vec3 lo(1e300, 1e300, 1e300), hi(-1e300, -1e300, -1e300), mlo = lo, mhi = hi;
    for (int i = first; i < first + count; ++i) {
        for (const Vec3& p : tris_[i].p) lo = low(lo, p), hi = high(hi, p);
        const Vec3 mid = (tris_[i].p[0] + tris_[i].p[1] + tris_[i].p[2]) * (1.0 / 3);
        mlo = low(mlo, mid), mhi = high(mhi, mid);
    }
    nodes_[node].lo = lo, nodes_[node].hi = hi;
    const Vec3 s = mhi - mlo;
    if (count <= 4 || std::max({s.x, s.y, s.z}) <= 0) {
        nodes_[node].first = first, nodes_[node].count = count;
        return;
    }
    const int axis = s.x >= s.y && s.x >= s.z ? 0 : s.y >= s.z ? 1 : 2;
    auto key = [axis](const Tri& t) { return axis == 0 ? t.p[0].x + t.p[1].x + t.p[2].x : axis == 1 ? t.p[0].y + t.p[1].y + t.p[2].y : t.p[0].z + t.p[1].z + t.p[2].z; };
    const int half = count / 2;
    std::nth_element(tris_.begin() + first, tris_.begin() + first + half, tris_.begin() + first + count,
                     [&](const Tri& a, const Tri& b) { return key(a) < key(b); });
    const int kids = (int)nodes_.size();
    nodes_.emplace_back();
    nodes_.emplace_back();
    nodes_[node].first = kids, nodes_[node].count = 0;
    build(kids, first, half);
    build(kids + 1, first + half, count - half);
}

TriangleTree::Gap TriangleTree::gapTo(const TriangleTree& o) const {
    Gap best;
    if (empty() || o.empty()) return best;
    double best2 = 1e300;
    auto take = [&](const Vec3& a, const Vec3& b) {
        const double d = (a - b).dot(a - b);
        if (d < best2) best2 = d, best.a = a, best.b = b;
    };
    auto pair = [&](const Tri& s, const Tri& t) {
        for (int i = 0; i < 3; ++i) {
            take(s.p[i], nearestOnTriangle(s.p[i], t.p[0], t.p[1], t.p[2]));
            take(nearestOnTriangle(t.p[i], s.p[0], s.p[1], s.p[2]), t.p[i]);
            for (int k = 0; k < 3; ++k) {
                Vec3 a, b;
                nearestOfSegments(s.p[i], s.p[(i + 1) % 3], t.p[k], t.p[(k + 1) % 3], a, b);
                take(a, b);
            }
            // an edge of one through the other
            const Vec3 ds = s.p[(i + 1) % 3] - s.p[i], dt = t.p[(i + 1) % 3] - t.p[i];
            double u = hitTriangle(s.p[i], ds, t.p[0], t.p[1], t.p[2]);
            if (u >= 0 && u <= 1) take(s.p[i] + ds * u, s.p[i] + ds * u);
            u = hitTriangle(t.p[i], dt, s.p[0], s.p[1], s.p[2]);
            if (u >= 0 && u <= 1) take(t.p[i] + dt * u, t.p[i] + dt * u);
        }
    };
    struct Pair {
        int a, b;
        double d;
    };
    std::vector<Pair> st{{0, 0, 0}};
    while (!st.empty() && best2 > 0) {
        const Pair p = st.back();
        st.pop_back();
        if (p.d >= best2) continue;
        const Node &x = nodes_[p.a], &y = o.nodes_[p.b];
        if (x.count && y.count) {
            for (int i = 0; i < x.count; ++i)
                for (int k = 0; k < y.count; ++k) pair(tris_[x.first + i], o.tris_[y.first + k]);
            continue;
        }
        const Vec3 sx = x.hi - x.lo, sy = y.hi - y.lo;
        const bool openA = !x.count && (y.count || sx.dot(sx) >= sy.dot(sy));
        Pair kids[2];
        for (int i = 0; i < 2; ++i) {
            kids[i] = openA ? Pair{x.first + i, p.b, 0} : Pair{p.a, y.first + i, 0};
            const Node &c = nodes_[kids[i].a], &e = o.nodes_[kids[i].b];
            kids[i].d = boxGap2(c.lo, c.hi, e.lo, e.hi);
        }
        if (kids[0].d < kids[1].d) std::swap(kids[0], kids[1]);   // (the nearer one first: it is taken from the end)
        for (const Pair& k : kids)
            if (k.d < best2) st.push_back(k);
    }
    best.distance = std::sqrt(best2);
    return best;
}

// The first triangle met beyond `from`, or -1; with hits, all of them are counted.
double TriangleTree::ray(const Vec3& o, const Vec3& d, double from, int* hits) const {
    double best = 1e300;
    std::vector<int> st{0};
    while (!st.empty()) {
        const Node& n = nodes_[st.back()];
        st.pop_back();
        if (!rayMeetsBox(o, d, n.lo, n.hi, hits ? 1e300 : best)) continue;
        if (!n.count) {
            st.push_back(n.first), st.push_back(n.first + 1);
            continue;
        }
        for (int i = n.first; i < n.first + n.count; ++i) {
            const double t = hitTriangle(o, d, tris_[i].p[0], tris_[i].p[1], tris_[i].p[2]);
            if (t <= from) continue;
            if (hits) ++*hits;
            best = std::min(best, t);
        }
    }
    return best < 1e299 ? best : -1;
}

bool TriangleTree::inside(const Vec3& p) const {
    if (empty()) return false;
    int in = 0;   // (three odd directions, the most of them: one may run along an edge)
    for (const Vec3& d : {Vec3(0.5377, 0.8339, 0.1258), Vec3(-0.7318, 0.2621, 0.6291), Vec3(0.1449, -0.6233, 0.7684)}) {
        int hits = 0;
        ray(p, d, 0, &hits);
        in += hits & 1;
    }
    return in >= 2;
}

std::vector<TriangleTree::Wall> TriangleTree::walls() const {
    std::vector<Wall> out;
    out.reserve(tris_.size());
    for (const Tri& t : tris_) {
        const Vec3 n = (t.p[1] - t.p[0]).cross(t.p[2] - t.p[0]);
        const double l = n.length();
        if (l < 1e-16) continue;
        const Vec3 mid = (t.p[0] + t.p[1] + t.p[2]) * (1.0 / 3);
        const double w = ray(mid, n * (-1.0 / l), 1e-7, nullptr);
        if (w > 0) out.push_back({w, mid, l / 2});
    }
    return out;
}

std::vector<std::array<Vec3, 2>> TriangleTree::section(const Vec3& origin, const Vec3& normal) const {
    std::vector<std::array<Vec3, 2>> out;
    const Vec3 n = normal.normalized();
    for (const Tri& t : tris_) {
        double d[3];
        for (int i = 0; i < 3; ++i) d[i] = (t.p[i] - origin).dot(n);
        Vec3 q[2];
        int k = 0;
        for (int i = 0; i < 3 && k < 2; ++i) {   // (a corner on the plane counts as above it)
            const int j = (i + 1) % 3;
            if ((d[i] >= 0) != (d[j] >= 0)) q[k++] = t.p[i] + (t.p[j] - t.p[i]) * (d[i] / (d[i] - d[j]));
        }
        if (k == 2) out.push_back({q[0], q[1]});
    }
    return out;
}

} // namespace forma
