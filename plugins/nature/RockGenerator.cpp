// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - Draw > Nature > Rock Generator: a boulder, or a cluster of them, broken along flat faces, lumpy between them,
// moss on top if wanted. Made of Forma's library stone and moss.
#include "NatureKit.h"
#include "plugin/GeneratorPlugin.h"

#include <QObject>

#include <cmath>

using namespace nature;

class RockGenerator : public QObject, public forma::GeneratorPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID FORMA_GENERATOR_PLUGIN_IID FILE "rock.json")
    Q_INTERFACES(forma::GeneratorPlugin)

public:
    RockGenerator() : form_(QStringLiteral("Rock Generator"), QStringLiteral("generators/rock")) {
        form_.choice(QStringLiteral("shape"), QStringLiteral("Shape:"), {QStringLiteral("Boulder"), QStringLiteral("Cluster"), QStringLiteral("Standing stone"), QStringLiteral("Flat slab")});
        form_.number(QStringLiteral("size"), QStringLiteral("Size:"), 1.2, 0.05, 30, 2, QStringLiteral("m"));
        form_.number(QStringLiteral("roughness"), QStringLiteral("Roughness:"), 0.5, 0, 1);
        form_.integer(QStringLiteral("facets"), QStringLiteral("Broken faces:"), 12, 0, 60);
        form_.integer(QStringLiteral("detail"), QStringLiteral("Detail (1 - 5):"), 3, 1, 5);
        form_.choice(QStringLiteral("stone"), QStringLiteral("Stone:"), stones());
        form_.number(QStringLiteral("moss"), QStringLiteral("Moss on top:"), 0.3, 0, 1);
        form_.seed();
    }
    QString commandName() const override { return QStringLiteral("Rock Generator"); }
    QString menuPath() const override { return QStringLiteral("Nature"); }
    QString description() const override { return QStringLiteral("A boulder or a cluster of rocks, broken along flat faces, moss on top if wanted"); }
    bool configure(QWidget* parent) override { return form_.exec(parent); }

    bool generate(forma::Generated& out, QString* error) override {
        (void)error;
        Params p;
        p.shape = form_.whole(QStringLiteral("shape"));
        p.size = form_.num(QStringLiteral("size"));
        p.roughness = form_.num(QStringLiteral("roughness"));
        p.facets = form_.whole(QStringLiteral("facets"));
        p.detail = form_.whole(QStringLiteral("detail"));
        p.stone = stones()[form_.whole(QStringLiteral("stone"))].toStdString();
        p.moss = form_.num(QStringLiteral("moss"));
        p.seed = uint32_t(form_.whole(QStringLiteral("seed")));
        make(p, out);
        return true;
    }

    // (Stone: a small one, half a metre or less, a few hundred faces)
    QStringList kinds() const override {
        return {QStringLiteral("Boulder"), QStringLiteral("Rocks"), QStringLiteral("Standing Stone"), QStringLiteral("Slab"), QStringLiteral("Stone")};
    }

    bool generateKind(const QString& kind, uint32_t seed, forma::Generated& out, QString* error) override {
        const int k = int(kinds().indexOf(kind));
        if (k < 0) {
            if (error) *error = QStringLiteral("no kind \"%1\" (there are: %2)").arg(kind, kinds().join(QStringLiteral(", ")));
            return false;
        }
        Rng rng(seed * 5 + 11);
        Params p;
        p.seed = seed;
        p.shape = k == 4 ? 0 : k;
        p.roughness = rng.uniform(0.35, 0.65);
        p.facets = rng.range(6, 14);
        p.detail = k == 4 || k == 1 ? 2 : 3;   // (a cluster: many rocks, each lighter)
        p.moss = k == 4 ? 0 : rng.uniform(0.15, 0.45);
        static const double sizes[][2] = {{0.9, 1.8}, {1.2, 2.2}, {1.2, 2.0}, {1.0, 2.0}, {0.25, 0.5}};
        p.size = rng.uniform(sizes[k][0], sizes[k][1]);
        make(p, out);
        return true;
    }

private:
    struct Params {
        int shape = 0;
        double size = 1.2, roughness = 0.5, moss = 0.3;
        int facets = 12, detail = 3;
        std::string stone = "Rock";
        uint32_t seed = 1;
    };

    static void make(const Params& p, forma::Generated& out) {
        Material stone = libraryMaterial(p.stone, QColor(120, 115, 108));
        stone.surface = forma::SurfaceSpec();   // (its own relief and strewn things: not on a rock)
        double tw = 2, th = 2;
        stone.tileSize(tw, th);
        out.materials.push_back(stone);
        const bool moss = p.moss > 0;
        if (moss) {
            Material m = libraryMaterial("Moss", QColor(80, 110, 50));
            m.surface = forma::SurfaceSpec();
            out.materials.push_back(m);
        }
        Builder b(out.mesh);
        RockShape r;
        r.roughness = p.roughness;
        r.facets = p.facets;
        r.detail = p.detail;
        r.moss = p.moss;
        r.tile = tw;
        Rng rng(p.seed);
        const int shape = p.shape;
        const double size = p.size;
        auto proportions = [&](double s) {
            switch (shape) {
            case 2: r.width = s * rng.uniform(0.45, 0.6), r.depth = s * rng.uniform(0.35, 0.5), r.height = s * rng.uniform(1.4, 1.9), r.sink = 0.08; break;
            case 3: r.width = s * rng.uniform(1.0, 1.3), r.depth = s * rng.uniform(0.7, 1.0), r.height = s * rng.uniform(0.18, 0.28), r.sink = 0.2; break;
            default: r.width = s * rng.uniform(0.9, 1.1), r.depth = s * rng.uniform(0.65, 0.9), r.height = s * rng.uniform(0.55, 0.8), r.sink = 0.12;
            }
        };
        const Id mossId = moss ? 1 : forma::kNone;
        if (shape == 1) {   // a cluster: one big, smaller ones leaning round it
            const int n = rng.range(4, 7);
            for (int i = 0; i < n; ++i) {
                const double s = i == 0 ? size * 0.75 : size * rng.uniform(0.2, 0.5);
                proportions(s);
                r.seed = p.seed * 31 + uint32_t(i);
                if (i > 0) r.detail = std::max(1, p.detail - 1);
                const double a = rng.uniform(0, 2 * M_PI), d = i == 0 ? 0 : size * rng.uniform(0.35, 0.6);
                addRock(b, r, Vec3(std::cos(a) * d, std::sin(a) * d, 0), rng.uniform(0, 2 * M_PI), 0, mossId);
            }
        } else {
            proportions(size);
            r.seed = p.seed;
            addRock(b, r, Vec3(), rng.uniform(0, 2 * M_PI), 0, mossId);
        }
        b.smoothByAngle(32);
        static const char* const names[] = {"Boulder", "Rocks", "Standing Stone", "Slab"};
        char buf[64];
        std::snprintf(buf, sizeof buf, "%s %.1f m", names[std::clamp(shape, 0, 3)], size);
        out.name = buf;
    }

    static QStringList stones() { return {QStringLiteral("Rock"), QStringLiteral("Stone Wall"), QStringLiteral("Slate Roof"), QStringLiteral("Concrete"), QStringLiteral("Snow")}; }
    Form form_;
};

#include "RockGenerator.moc"
