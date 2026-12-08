// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - Draw > Nature > Tree Generator: broadleaf trees, conifers and birches. Branches grow from the trunk level by
// level (bending, thinning, turning round the trunk as leaves do: a golden angle apart), as tubes of bark; the
// thinnest end in clusters of leaves: crossed cards with a picture of leaves painted here, cut out round them and lit
// as the ground they stand over (Material::foliage), the same as Forma's grass.
#include "NatureKit.h"
#include "plugin/GeneratorPlugin.h"

#include <QImage>
#include <QObject>
#include <QPainter>
#include <QPainterPath>

#include <cmath>

using namespace nature;

namespace {

enum Kind { Broadleaf, Conifer, Birch, Bush };

struct Settings {
    int kind = Broadleaf;
    double height = 8, trunk = 0.35, crown = 0.55;
    int levels = 3, branching = 5, sides = 7;
    double leafDensity = 1, leafSize = 0.7;
    QColor leaf;
    uint32_t seed = 1;
    uint32_t pictureSeed = 0;   // (0: from the seed; planted ones share one picture a kind)
    bool tiers = false;         // conifers: whorls of sprays round the trunk, no branches (light: planted by the hundred)
};

// a picture of leaves (one cluster, or a spray of needles), transparent round them, bottom row first in uv
QImage leafPicture(const Settings& s, Rng& rng) {
    const int N = 512;
    QImage img(N, N, QImage::Format_ARGB32);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    auto tone = [&](double light, double spread) {
        float h, sat, v;
        s.leaf.getHsvF(&h, &sat, &v);
        QColor c = QColor::fromHsvF(std::fmod(h + rng.uniform(-0.03, 0.03) + 1, 1.0), std::clamp(sat * rng.uniform(0.85, 1.1), 0.0, 1.0),
                                    std::clamp(v * light * rng.uniform(1 - spread, 1 + spread), 0.0, 1.0));
        return c;
    };
    if (s.kind == Conifer) {
        // a spray: a twig up the middle, needles off it both ways, shorter to the tip; two side twigs
        auto twig = [&](QPointF a, QPointF b, double needle, int count) {
            p.setPen(QPen(QColor(70, 50, 35), 3));
            p.drawLine(a, b);
            for (int i = 0; i < count; ++i) {
                const double t = double(i) / count;
                const QPointF at = a + (b - a) * t;
                const QPointF dir = (b - a) / std::hypot(b.x() - a.x(), b.y() - a.y());
                const QPointF side(-dir.y(), dir.x());
                const double len = needle * (1 - 0.55 * t) * rng.uniform(0.8, 1.1);
                for (const double sgn : {-1.0, 1.0}) {
                    p.setPen(QPen(tone(rng.uniform(0.7, 1.05), 0.1), s.tiers ? 6.0 : 2.6, Qt::SolidLine, Qt::RoundCap));
                    p.drawLine(at, at + (side * sgn * 0.85 + dir * 0.5) * len);
                }
            }
        };
        twig({N * 0.5, N * 0.98}, {N * 0.5, N * 0.04}, N * (s.tiers ? 0.24 : 0.2), 70);
        twig({N * 0.5, N * 0.6}, {N * 0.16, N * 0.22}, N * 0.13, 36);
        twig({N * 0.5, N * 0.5}, {N * 0.84, N * 0.14}, N * 0.13, 36);
        if (s.tiers) {   // (a whorl's spray is big: twigs all along it)
            twig({N * 0.5, N * 0.85}, {N * 0.12, N * 0.5}, N * 0.14, 40);
            twig({N * 0.5, N * 0.78}, {N * 0.88, N * 0.42}, N * 0.14, 40);
            twig({N * 0.5, N * 0.35}, {N * 0.22, N * 0.08}, N * 0.1, 26);
            twig({N * 0.5, N * 0.3}, {N * 0.78, N * 0.06}, N * 0.1, 26);
        }
    } else {
        // a cluster: leaves on short stalks radiating from the middle, the further ones lighter (the sun's side)
        const int count = s.kind == Birch ? 70 : s.kind == Bush ? 60 : 46;
        const double L = N * (s.kind == Birch ? 0.11 : 0.17);
        for (int i = 0; i < count; ++i) {
            const double a = rng.uniform(0, 2 * M_PI), r = N * 0.4 * std::sqrt(rng.uniform(0.05, 1.0));
            const QPointF c(N / 2.0 + std::cos(a) * r, N / 2.0 + std::sin(a) * r);
            const double turn = a * 180 / M_PI + rng.uniform(-40, 40) + 90;
            const double len = L * rng.uniform(0.75, 1.2), wid = len * (s.kind == Birch ? 0.62 : 0.42);
            p.save();
            p.translate(c);
            p.rotate(turn);
            QPainterPath leaf;
            leaf.moveTo(0, len / 2);
            leaf.cubicTo(wid * 0.75, len * 0.25, wid * 0.6, -len * 0.3, 0, -len / 2);
            leaf.cubicTo(-wid * 0.6, -len * 0.3, -wid * 0.75, len * 0.25, 0, len / 2);
            const QColor col = tone(0.75 + 0.35 * r / (N * 0.4), 0.12);
            p.fillPath(leaf, col);
            p.setPen(QPen(col.darker(135), 1.6));
            p.drawLine(QPointF(0, len / 2), QPointF(0, -len * 0.4));   // (its midrib)
            p.restore();
        }
    }
    p.end();
    return img.flipped(Qt::Vertical);   // (Forma's v runs up from the bottom row)
}

class Tree {
public:
    Tree(const Settings& s, forma::Generated& out) : s_(s), out_(out), b_(out.mesh), rng_(s.seed) {}

    void build() {
        // materials: 0 the bark, 1 the leaves
        Material bark = libraryMaterial("Tree Bark", QColor(90, 70, 55));
        bark.surface = forma::SurfaceSpec();
        if (s_.kind == Birch) {   // (white, the library's bark faintly under it)
            bark.name = "Birch Bark";
            bark.pbr = true;
            bark.color = forma::Color(0.88f, 0.86f, 0.82f);
            bark.baseStrength = 0.3f;
        }
        bark.tileSize(barkW_, barkH_);
        out_.materials.push_back(bark);
        Material leaves;
        const char* kinds[] = {"Broadleaf", "Needles", "Birch Leaves", "Bush Leaves"};
        leaves.name = std::string(s_.tiers ? "Spruce Needles" : kinds[s_.kind]) + " " + s_.leaf.name().toStdString();
        leaves.pbr = true;
        leaves.cutout = true;
        leaves.foliage = true;
        leaves.color = forma::Color(1, 1, 1);
        leaves.maps[forma::MapRoughness].strength = 0.75f;
        Rng pic((s_.pictureSeed ? s_.pictureSeed : s_.seed) * 13 + 5);
        leaves.texture = pictureTexture(leafPicture(s_, pic), 1.0);
        out_.materials.push_back(leaves);

        const double H = s_.height, R = s_.trunk / 2;
        if (s_.kind == Conifer && s_.tiers) {
            tiered(H, R);
        } else if (s_.kind == Conifer) {
            grow(0, Vec3(0, 0, -0.15), Vec3(0, 0, 1), H + 0.15, R, 12, 0.02);
        } else if (s_.kind == Bush) {
            // stems from the ground, leaning out round it (no trunk): each a branch of the first level
            const int stems = std::max(3, s_.branching);
            double az = rng_.uniform(0, 2 * M_PI);
            for (int i = 0; i < stems; ++i) {
                az += 2.39996 + rng_.uniform(-0.3, 0.3);
                const double lean = rng_.uniform(0.25, 0.75);
                const Vec3 d(std::sin(lean) * std::cos(az), std::sin(lean) * std::sin(az), std::cos(lean));
                grow(1, Vec3(0, 0, -0.05), d, H * rng_.uniform(0.75, 1.0), R * rng_.uniform(0.6, 1.0), 5, 0.12);
            }
        } else {
            // the trunk up into the crown, its leader on to the top; the crown starts a third of the way up
            grow(0, Vec3(0, 0, -0.15), Vec3(rng_.uniform(-0.05, 0.05), rng_.uniform(-0.05, 0.05), 1), H * 0.82, R, 10, 0.06);
        }
        b_.smoothByAngle(55);
        char buf[64];
        const char* names[] = {"Broadleaf Tree", "Conifer", "Birch", "Bush"};
        std::snprintf(buf, sizeof buf, "%s %.1f m", names[s_.kind], H);
        out_.name = buf;
    }

private:
    // a branch: a tube from `start` along `dir` (bending as it goes), its children along it, leaves at the end
    void grow(int level, Vec3 start, Vec3 dir, double length, double radius, int segments, double wander) {
        std::vector<Vec3> P;
        std::vector<double> Rr;
        Vec3 p = start, d = dir.normalized();
        const bool conifer = s_.kind == Conifer;
        for (int i = 0; i <= segments; ++i) {
            const double t = double(i) / segments;
            P.push_back(p);
            double r = radius * (1 - 0.82 * std::pow(t, conifer && level == 0 ? 1.0 : 0.8));
            if (level == 0 && t < 0.08) r *= 1 + (0.08 - t) * 4;   // (its foot flaring out)
            Rr.push_back(std::max(r, 0.004));
            // bending: a little at random, branches up towards the light, conifers' and birches' twigs drooping
            const Vec3 jitter(rng_.uniform(-1, 1), rng_.uniform(-1, 1), rng_.uniform(-1, 1));
            double lift = level == 0 ? 0.15 : (conifer ? -0.12 : s_.kind == Birch && level >= 2 ? -0.18 : 0.1);
            d = (d + jitter * wander + Vec3(0, 0, lift * 0.25)).normalized();
            p = p + d * (length / segments);
        }
        tube(P, Rr, level == 0 ? s_.sides : std::max(3, s_.sides - 2 * level));

        // the children: a golden angle apart round it, from where the crown starts to the tip
        const int maxLevel = conifer ? std::min(s_.levels, 2) : s_.levels;
        if (level < maxLevel && ++branches_ < 4000) {   // (at most this many branches: a tree, not a hedge of them)
            const int n = conifer && level == 0 ? int(std::round(s_.height * 3.2 * s_.branching / 5.0))
                                                : std::max(1, int(std::round(s_.branching * (level == 0 ? 1.4 : 1.0))));
            const double from = level == 0 ? (conifer ? 0.12 : 0.36) : 0.25, to = level == 0 ? 0.97 : 0.92;
            double az = rng_.uniform(0, 2 * M_PI);
            for (int j = 0; j < n; ++j) {
                const double t = from + (to - from) * (n == 1 ? 0.5 : double(j) / (n - 1)) + rng_.uniform(-0.03, 0.03);
                const int seg = std::clamp(int(t * segments), 0, segments - 1);
                const double f = t * segments - seg;
                const Vec3 at = P[seg] * (1 - f) + P[seg + 1] * f;
                const Vec3 along = (P[seg + 1] - P[seg]).normalized();
                const double rHere = Rr[seg] * (1 - f) + Rr[seg + 1] * f;
                az += 2.39996 + rng_.uniform(-0.3, 0.3);
                Vec3 side = perpendicular(along);
                const Vec3 side2 = along.cross(side);
                side = (side * std::cos(az) + side2 * std::sin(az)).normalized();
                double pitch, len;   // (how far from the parent's way it turns, how long it is)
                if (conifer && level == 0) {
                    pitch = rng_.uniform(1.6, 1.85);   // (out, a little down)
                    len = s_.height * s_.crown * 0.55 * std::pow(1 - t, 0.85) + 0.15;
                } else if (level == 0) {
                    pitch = rng_.uniform(0.6, 1.05) * (s_.kind == Birch ? 0.75 : 1.0);
                    len = s_.height * s_.crown * (0.75 - 0.4 * (t - from) / (to - from)) * rng_.uniform(0.8, 1.1);
                } else {
                    pitch = rng_.uniform(0.5, 0.9);
                    len = length * rng_.uniform(0.4, 0.6) * (1.1 - 0.5 * t) * (s_.kind == Bush ? 1.3 : 1.0);
                }
                const Vec3 cd = (along * std::cos(pitch) + side * std::sin(pitch)).normalized();
                grow(level + 1, at - cd * (rHere * 0.5), cd, len, rHere * rng_.uniform(0.5, 0.68),
                     std::max(3, segments - 3), 0.1 + 0.05 * level);
            }
        }
        // leaves: on the thinnest, along their outer part
        if (s_.leafDensity > 0 && (level >= maxLevel || (conifer && level >= 1))) {
            const double from = conifer ? 0.15 : 0.35;
            const double step = s_.leafSize * (conifer ? 0.4 : 0.55) / std::max(0.05, s_.leafDensity);
            double total = 0;
            for (size_t i = 1; i < P.size(); ++i) total += (P[i] - P[i - 1]).length();
            for (double at = total * from; at <= total + 1e-9; at += step * rng_.uniform(0.7, 1.3)) {
                double walked = 0;
                for (size_t i = 1; i < P.size(); ++i) {
                    const double seg = (P[i] - P[i - 1]).length();
                    if (walked + seg >= at || i + 1 == P.size()) {
                        const double f = std::clamp((at - walked) / std::max(seg, 1e-9), 0.0, 1.0);
                        cluster(P[i - 1] * (1 - f) + P[i] * f, (P[i] - P[i - 1]).normalized());
                        break;
                    }
                    walked += seg;
                }
            }
            if (!conifer) cluster(P.back(), (P.back() - P[P.size() - 2]).normalized());
        }
    }

    // a tube of bark through the points (rings of `sides`), to a point at its end; its picture wraps round it
    void tube(const std::vector<Vec3>& P, const std::vector<double>& R, int sides) {
        Mesh& m = b_.mesh();
        Vec3 u = perpendicular(P[1] - P[0]);
        std::vector<std::vector<Id>> rings;
        std::vector<Vec3> us;
        for (size_t i = 0; i + 1 < P.size(); ++i) {
            const Vec3 t = (i + 1 < P.size() ? P[i + 1] - P[i] : P[i] - P[i - 1]).normalized();
            u = (u - t * u.dot(t)).normalized();   // (carried along: no twist)
            const Vec3 v = t.cross(u);
            std::vector<Id> ring;
            for (int k = 0; k < sides; ++k) {
                const double a = 2 * M_PI * k / sides;
                ring.push_back(b_.vertex(P[i] + (u * std::cos(a) + v * std::sin(a)) * R[i]));
            }
            rings.push_back(ring);
        }
        const Id tip = b_.vertex(P.back());
        double along = 0;
        const double tw = 1 / std::max(barkW_, 0.05), th = 1 / std::max(barkH_, 0.05);
        auto mapped = [&](Id f, const Vec3& corner, const Vec3& tan, const Vec3& ax, double s0, double l0) {
            if (f == forma::kNone) return;
            m.faces[f].front.tex = mapping(corner - tan * s0 - ax * l0, tan * tw, ax * th);
        };
        for (size_t i = 0; i < rings.size(); ++i) {
            const bool last = i + 1 == rings.size();
            const Vec3 ax = (P[i + 1] - P[i]).normalized();
            const double arc = 2 * M_PI * R[i] / sides;
            for (int k = 0; k < sides; ++k) {
                const int n = (k + 1) % sides;
                const Id a = rings[i][k], bb = rings[i][n];
                const Vec3 pa = m.vertices[a].p;
                Vec3 tan = m.vertices[bb].p - pa;
                tan = (tan - ax * tan.dot(ax)).normalized();
                if (last) {
                    mapped(b_.tri(a, bb, tip, 0), pa, tan, ax, k * arc, along);
                } else {
                    const Id c = rings[i + 1][n], d = rings[i + 1][k];
                    mapped(b_.tri(a, bb, c, 0), pa, tan, ax, k * arc, along);
                    mapped(b_.tri(a, c, d, 0), pa, tan, ax, k * arc, along);
                }
            }
            along += (P[i + 1] - P[i]).length();
        }
    }

    // a conifer as whorls: a straight trunk, and round it, level over level, sprays of needles drooping out from it,
    // shorter towards the top; a crossed pair at the very top
    void tiered(double H, double R) {
        std::vector<Vec3> P;
        std::vector<double> Rr;
        for (int i = 0; i <= 4; ++i) {
            const double t = i / 4.0;
            P.push_back(Vec3(0, 0, -0.15 + (H + 0.15) * t));
            Rr.push_back(std::max(R * (1 - 0.85 * t), 0.01));
        }
        tube(P, Rr, std::max(3, s_.sides));
        const int levels = std::clamp(int(std::round(H * 0.75)), 5, 12);
        double az = rng_.uniform(0, 2 * M_PI);
        for (int k = 0; k < levels; ++k) {
            const double t = 0.1 + 0.85 * k / (levels - 1.0);
            const double reach = H * s_.crown * 0.6 * std::pow(1 - t, 0.85) + 0.45;
            const int n = t > 0.85 ? 4 : 6;
            az += 2.39996;
            for (int j = 0; j < n; ++j) {
                const double a = az + 2 * M_PI * j / n + rng_.uniform(-0.2, 0.2);
                const Vec3 out(std::cos(a), std::sin(a), 0);
                const double r = reach * rng_.uniform(0.85, 1.1);
                const Vec3 along = (out * r + Vec3(0, 0, -r * rng_.uniform(0.25, 0.45)));   // (drooping)
                const Vec3 side = Vec3(0, 0, 1).cross(out).normalized() * (r * 0.8);
                const Vec3 base(0, 0, t * H);
                spray(base + along * 0.5, side, along * 1.05);
                // (and one upright across it: seen from the side too, not edge on)
                spray(base + along * 0.5 + Vec3(0, 0, -r * 0.05), (Vec3(0, 0, 1) * 0.85 + side.normalized() * 0.3).normalized() * (r * 0.6), along * 1.0);
            }
        }
        const double top = H * s_.crown * 0.12 + 0.4;
        spray(Vec3(0, 0, H - top * 0.4), Vec3(top, 0, 0), Vec3(0, 0, top * 1.4));
        spray(Vec3(0, 0, H - top * 0.4), Vec3(0, top, 0), Vec3(0, 0, top * 1.4));
    }

    // one card of leaves, the picture filling it (its twig along h): seen from both sides, its outline not drawn
    void spray(const Vec3& centre, const Vec3& w, const Vec3& h) {
        Mesh& m = b_.mesh();
        const Vec3 c0 = centre - w * 0.5 - h * 0.5;
        const Id a = b_.vertex(c0), bb = b_.vertex(c0 + w), c = b_.vertex(c0 + w + h), d = b_.vertex(c0 + h);
        const Id f = b_.quad(a, bb, c, d, 1, true);
        if (f == forma::kNone) return;
        const forma::TexMap tm = mapping(c0, w * (1 / w.length2()), h * (1 / h.length2()));
        m.faces[f].front.tex = m.faces[f].back.tex = tm;
        for (Id e : m.faceEdges(f)) m.edges[e].hidden = true;
    }

    // a cluster of leaves: two (conifers: lying along the twig) cards crossed, the picture filling each
    void cluster(const Vec3& at, const Vec3& along) {
        const double S = s_.leafSize * rng_.uniform(0.8, 1.2) * (s_.kind == Conifer ? 1.7 : 1.0);   // (sprays: long)
        auto card = [&](const Vec3& centre, Vec3 w, Vec3 h) {
            Mesh& m = b_.mesh();
            const Vec3 c0 = centre - w * 0.5 - h * 0.5;
            const Id a = b_.vertex(c0), bb = b_.vertex(c0 + w), c = b_.vertex(c0 + w + h), d = b_.vertex(c0 + h);
            const Id f = b_.quad(a, bb, c, d, 1, true);
            if (f == forma::kNone) return;
            const forma::TexMap tm = mapping(c0, w * (1 / w.length2()), h * (1 / h.length2()));
            m.faces[f].front.tex = m.faces[f].back.tex = tm;
            for (Id e : m.faceEdges(f)) m.edges[e].hidden = true;   // (a card's outline: not drawn)
        };
        if (s_.kind == Conifer) {
            // a spray along the twig, flat-ish, and a second one turned a little about it
            Vec3 side = Vec3(0, 0, 1).cross(along);
            if (side.length2() < 1e-6) side = perpendicular(along);
            side = side.normalized();
            const Vec3 up = along.cross(side).normalized();
            const Vec3 w = side * S, h = along * (S * 1.1);
            card(at + along * (S * 0.3), w, h);
            card(at + along * (S * 0.3), (side * 0.5 + up * 0.85).normalized() * S, h);
            return;
        }
        const Vec3 n1 = Vec3(rng_.uniform(-1, 1), rng_.uniform(-1, 1), rng_.uniform(-0.4, 1)).normalized();
        const Vec3 a1 = perpendicular(n1), a2 = n1.cross(a1);
        const double turn = rng_.uniform(0, M_PI);
        const Vec3 w1 = (a1 * std::cos(turn) + a2 * std::sin(turn)) * S, h1 = (a2 * std::cos(turn) - a1 * std::sin(turn)) * S;
        card(at, w1, h1);
        card(at, w1, n1 * S);   // (across the first)
    }

    const Settings& s_;
    forma::Generated& out_;
    Builder b_;
    Rng rng_;
    double barkW_ = 1, barkH_ = 1;
    int branches_ = 0;
};

} // namespace

class TreeGenerator : public QObject, public forma::GeneratorPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID FORMA_GENERATOR_PLUGIN_IID FILE "tree.json")
    Q_INTERFACES(forma::GeneratorPlugin)

public:
    TreeGenerator() : form_(QStringLiteral("Tree Generator"), QStringLiteral("generators/tree")) {
        form_.choice(QStringLiteral("kind"), QStringLiteral("Kind:"), kinds());
        form_.number(QStringLiteral("height"), QStringLiteral("Height:"), 8, 0.5, 60, 1, QStringLiteral("m"));
        form_.number(QStringLiteral("trunk"), QStringLiteral("Trunk thickness:"), 0.35, 0.02, 4, 2, QStringLiteral("m"));
        form_.number(QStringLiteral("crown"), QStringLiteral("Crown width:"), 0.55, 0.15, 1.2);
        form_.integer(QStringLiteral("levels"), QStringLiteral("Branch levels:"), 3, 1, 4);
        form_.integer(QStringLiteral("branching"), QStringLiteral("Branches on each:"), 5, 2, 10);
        form_.number(QStringLiteral("leaves"), QStringLiteral("Leaves:"), 1, 0, 3);
        form_.number(QStringLiteral("leafSize"), QStringLiteral("Leaf cluster size:"), 0.7, 0.1, 4, 2, QStringLiteral("m"));
        form_.color(QStringLiteral("leafColour"), QStringLiteral("Leaf colour:"), QColor(78, 122, 44));
        form_.integer(QStringLiteral("sides"), QStringLiteral("Trunk sides:"), 8, 4, 16);
        form_.seed();
        form_.note(QStringLiteral("Leaves are cut-out cards: drawn from both sides, lit as the ground under them."));
    }
    QString commandName() const override { return QStringLiteral("Tree Generator"); }
    QString menuPath() const override { return QStringLiteral("Nature"); }
    QString description() const override { return QStringLiteral("Broadleaf trees, conifers and birches: branches level by level, bark, cut-out leaves"); }
    bool configure(QWidget* parent) override { return form_.exec(parent); }

    bool generate(forma::Generated& out, QString* error) override {
        (void)error;
        Settings s;
        s.kind = form_.whole(QStringLiteral("kind"));
        s.height = form_.num(QStringLiteral("height"));
        s.trunk = form_.num(QStringLiteral("trunk"));
        s.crown = form_.num(QStringLiteral("crown"));
        s.levels = form_.whole(QStringLiteral("levels"));
        s.branching = form_.whole(QStringLiteral("branching"));
        s.leafDensity = form_.num(QStringLiteral("leaves"));
        s.leafSize = form_.num(QStringLiteral("leafSize"));
        s.leaf = form_.colour(QStringLiteral("leafColour"));
        s.sides = form_.whole(QStringLiteral("sides"));
        s.seed = uint32_t(form_.whole(QStringLiteral("seed")));
        if (s.kind == Birch) s.trunk *= 0.6;
        if (s.kind == Bush) s.trunk *= 0.25;
        Tree(s, out).build();
        return true;
    }

    QStringList kinds() const override { return {QStringLiteral("Broadleaf"), QStringLiteral("Conifer"), QStringLiteral("Birch"), QStringLiteral("Bush")}; }

    bool generateKind(const QString& kind, uint32_t seed, forma::Generated& out, QString* error) override {
        const int k = int(kinds().indexOf(kind));
        if (k < 0) {
            if (error) *error = QStringLiteral("no kind \"%1\" (there are: %2)").arg(kind, kinds().join(QStringLiteral(", ")));
            return false;
        }
        Rng rng(seed * 7 + 3);
        Settings s;
        s.kind = k;
        s.seed = seed;
        s.pictureSeed = uint32_t(k + 1);   // (one leaf picture a kind: they share the material)
        s.sides = 5;
        s.levels = 2;   // (light: planted by the hundred)
        switch (k) {
        case Conifer:
            s.height = rng.uniform(9, 14), s.trunk = s.height * 0.035, s.crown = 0.5, s.tiers = true;
            s.leaf = QColor(46, 84, 44), s.sides = 5;
            break;
        case Birch:
            s.height = rng.uniform(7, 10.5), s.trunk = s.height * 0.022, s.crown = 0.45, s.branching = 4;
            s.leafDensity = 0.5, s.leafSize = 1.2, s.leaf = QColor(104, 146, 52);
            break;
        case Bush:
            s.height = rng.uniform(0.9, 1.6), s.trunk = 0.05, s.crown = 0.8, s.branching = 4, s.levels = 1;
            s.leafDensity = 0.7, s.leafSize = 0.75, s.leaf = QColor(70, 112, 42), s.sides = 3;
            break;
        default:
            s.height = rng.uniform(7, 10), s.trunk = s.height * 0.04, s.crown = 0.55, s.branching = 4;
            s.leafDensity = 0.5, s.leafSize = 1.4, s.leaf = QColor(78, 122, 44);
        }
        Tree(s, out).build();
        return true;
    }

private:
    Form form_;
};

#include "TreeGenerator.moc"
