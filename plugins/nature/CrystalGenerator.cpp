// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - Draw > Nature > Crystal Generator: a cluster of crystals (prisms with pointed tips) fanning out from a
// rock, in a see-through glowing colour.
#include "NatureKit.h"
#include "plugin/GeneratorPlugin.h"

#include <QObject>

#include <cmath>

using namespace nature;

class CrystalGenerator : public QObject, public forma::GeneratorPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID FORMA_GENERATOR_PLUGIN_IID FILE "crystal.json")
    Q_INTERFACES(forma::GeneratorPlugin)

public:
    CrystalGenerator() : form_(QStringLiteral("Crystal Generator"), QStringLiteral("generators/crystal")) {
        form_.integer(QStringLiteral("count"), QStringLiteral("Crystals:"), 9, 1, 60);
        form_.number(QStringLiteral("length"), QStringLiteral("Longest:"), 0.6, 0.02, 20, 2, QStringLiteral("m"));
        form_.number(QStringLiteral("thickness"), QStringLiteral("Thickness:"), 0.16, 0.05, 0.5);
        form_.integer(QStringLiteral("sides"), QStringLiteral("Sides:"), 6, 3, 12);
        form_.number(QStringLiteral("spread"), QStringLiteral("Spread:"), 40, 0, 85, 0, QStringLiteral("°"));
        form_.number(QStringLiteral("tip"), QStringLiteral("Tip length:"), 0.3, 0.05, 1.5);
        form_.color(QStringLiteral("colour"), QStringLiteral("Colour:"), QColor(150, 90, 220));
        form_.number(QStringLiteral("glow"), QStringLiteral("Glow:"), 0.25, 0, 2);
        form_.number(QStringLiteral("clarity"), QStringLiteral("See-through:"), 0.25, 0, 0.9);
        form_.check(QStringLiteral("base"), QStringLiteral("Growing out of a rock"), true);
        form_.seed();
    }
    QString commandName() const override { return QStringLiteral("Crystal Generator"); }
    QString menuPath() const override { return QStringLiteral("Nature"); }
    QString description() const override { return QStringLiteral("A cluster of pointed crystals fanning out of a rock, see-through and glowing"); }
    bool configure(QWidget* parent) override { return form_.exec(parent); }

    bool generate(forma::Generated& out, QString* error) override {
        (void)error;
        Params p;
        p.colour = form_.colour(QStringLiteral("colour"));
        p.clarity = form_.num(QStringLiteral("clarity"));
        p.glow = form_.num(QStringLiteral("glow"));
        p.base = form_.flag(QStringLiteral("base"));
        p.seed = uint32_t(form_.whole(QStringLiteral("seed")));
        p.count = form_.whole(QStringLiteral("count"));
        p.sides = form_.whole(QStringLiteral("sides"));
        p.longest = form_.num(QStringLiteral("length"));
        p.thick = form_.num(QStringLiteral("thickness"));
        p.spread = form_.num(QStringLiteral("spread"));
        p.tip = form_.num(QStringLiteral("tip"));
        make(p, out);
        return true;
    }

    QStringList kinds() const override {
        return {QStringLiteral("Amethyst"), QStringLiteral("Sapphire"), QStringLiteral("Emerald"), QStringLiteral("Amber"), QStringLiteral("Quartz")};
    }

    bool generateKind(const QString& kind, uint32_t seed, forma::Generated& out, QString* error) override {
        const int k = int(kinds().indexOf(kind));
        if (k < 0) {
            if (error) *error = QStringLiteral("no kind \"%1\" (there are: %2)").arg(kind, kinds().join(QStringLiteral(", ")));
            return false;
        }
        static const QColor colours[] = {QColor(150, 90, 220), QColor(70, 120, 235), QColor(60, 190, 110), QColor(235, 150, 40), QColor(225, 230, 240)};
        Rng rng(seed * 3 + 17);
        Params p;
        p.colour = colours[k];
        p.clarity = k == 4 ? 0.5 : 0.25;
        p.glow = k == 4 ? 0.1 : 0.3;
        p.seed = seed;
        p.count = rng.range(5, 10);
        p.sides = 6;
        p.longest = rng.uniform(0.4, 0.9);
        p.thick = rng.uniform(0.13, 0.2);
        p.spread = rng.uniform(30, 50);
        make(p, out);
        return true;
    }

private:
    struct Params {
        QColor colour = QColor(150, 90, 220);
        double clarity = 0.25, glow = 0.25, longest = 0.6, thick = 0.16, spread = 40, tip = 0.3;
        bool base = true;
        int count = 9, sides = 6;
        uint32_t seed = 1;
    };

    static void make(const Params& p, forma::Generated& out) {
        const QColor col = p.colour;
        Material cm;
        cm.name = "Crystal " + col.name().toStdString();
        cm.pbr = true;
        cm.color = forma::Color(float(col.redF()), float(col.greenF()), float(col.blueF()));
        cm.opacity = float(1 - p.clarity);
        const float glow = float(p.glow);
        cm.emission = forma::Color(cm.color.r * glow, cm.color.g * glow, cm.color.b * glow);
        cm.maps[forma::MapRoughness].strength = 0.08f;
        cm.maps[forma::MapMetallic].strength = 0.0f;
        out.materials.push_back(cm);
        const bool base = p.base;
        if (base) {
            Material stone = libraryMaterial("Rock", QColor(110, 105, 100));
            stone.surface = forma::SurfaceSpec();
            out.materials.push_back(stone);
        }

        Builder b(out.mesh);
        const uint32_t seed = p.seed;
        Rng rng(seed);
        const int count = p.count, sides = p.sides;
        const double longest = p.longest, thick = p.thick;
        const double spread = p.spread * M_PI / 180, tipShare = p.tip;
        const double footprint = longest * 0.35;
        for (int i = 0; i < count; ++i) {
            // the first stands up in the middle, longest; the others lean out round it, shorter the further out
            const double out01 = i == 0 ? 0 : std::sqrt(rng.uniform(0.15, 1.0));
            const double az = rng.uniform(0, 2 * M_PI);
            const double tilt = i == 0 ? rng.uniform(0, 0.12) : spread * out01 * rng.uniform(0.7, 1.15);
            const Vec3 axis(std::sin(tilt) * std::cos(az), std::sin(tilt) * std::sin(az), std::cos(tilt));
            const double len = longest * (i == 0 ? 1.0 : rng.uniform(0.35, 0.85) * (1.1 - 0.5 * out01));
            const double rad = len * thick * rng.uniform(0.8, 1.2) / 2;
            const Vec3 root = Vec3(std::cos(az), std::sin(az), 0) * (footprint * out01 * 0.8) - axis * (rad * 1.5);
            Vec3 u = perpendicular(axis), v = axis.cross(u);
            const double spin = rng.uniform(0, 2 * M_PI);
            const double bodyLen = len * (1 - std::min(tipShare, 0.9) * 0.5);
            const double tipLen = len - bodyLen + rad * tipShare * 2;
            std::vector<Id> bottom, top;
            for (int k = 0; k < sides; ++k) {
                const double a = spin + 2 * M_PI * k / sides;
                const double rr = rad * rng.uniform(0.85, 1.15);   // (uneven faces: not a turned pencil)
                const Vec3 d = u * (std::cos(a) * rr) + v * (std::sin(a) * rr);
                bottom.push_back(b.vertex(root + d));
                top.push_back(b.vertex(root + d + axis * bodyLen));
            }
            const Vec3 apexOff = (u * rng.uniform(-0.25, 0.25) + v * rng.uniform(-0.25, 0.25)) * rad;
            const Id apex = b.vertex(root + axis * (bodyLen + tipLen) + apexOff);
            for (int k = 0; k < sides; ++k) {
                const int n = (k + 1) % sides;
                b.quad(bottom[k], bottom[n], top[n], top[k], 0, true);   // (flat: one face a side)
                b.tri(top[k], top[n], apex, 0, true);   // (both sides: seen through it)
            }
            std::vector<Id> cap(bottom.rbegin(), bottom.rend());
            if (const Id f = out.mesh.addFaceRaw(cap, {}, axis * -1.0); f != forma::kNone) out.mesh.faces[f].front.material = out.mesh.faces[f].back.material = 0;
        }
        if (base) {
            RockShape r;
            r.width = footprint * 2.6, r.depth = footprint * 2.2, r.height = footprint * 1.1;
            r.roughness = 0.6, r.facets = 10, r.detail = 3, r.sink = 0.35, r.seed = seed + 77;
            double tw = 2, th = 2;
            out.materials.back().tileSize(tw, th);
            r.tile = tw;
            addRock(b, r, Vec3(), rng.uniform(0, 2 * M_PI), 1, forma::kNone);
        }
        b.smoothByAngle(28);
        char buf[64];
        std::snprintf(buf, sizeof buf, "Crystals %.2f m", longest);
        out.name = buf;
    }

    Form form_;
};

#include "CrystalGenerator.moc"
