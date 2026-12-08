// SPDX-License-Identifier: AGPL-3.0-or-later
#include "NatureKit.h"

#include "io/ArchMaterials.h"

#include <QBuffer>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QPushButton>
#include <QRandomGenerator>
#include <QSettings>
#include <QSpinBox>

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace nature {

// ---- numbers
uint64_t Rng::next() {
    uint64_t z = (s += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}
double Rng::uniform(double a, double b) { return a + (b - a) * double(next() >> 11) * (1.0 / 9007199254740992.0); }
int Rng::range(int a, int b) { return b <= a ? a : a + int(next() % uint64_t(b - a + 1)); }

namespace {
uint32_t mix32(uint32_t h) {
    h ^= h >> 16, h *= 0x7FEB352DU, h ^= h >> 15, h *= 0x846CA68BU, h ^= h >> 16;
    return h;
}
double lattice(uint32_t seed, int64_t x, int64_t y, int64_t z) {
    uint32_t h = mix32(seed ^ mix32(uint32_t(x) * 0x8DA6B343U ^ mix32(uint32_t(y) * 0xD8163841U ^ uint32_t(z) * 0xCB1AB31FU)));
    return double(h) / 4294967295.0;
}
double fade(double t) { return t * t * (3 - 2 * t); }
} // namespace

double noise3(uint32_t seed, double x, double y, double z) {
    const double fx = std::floor(x), fy = std::floor(y), fz = std::floor(z);
    const int64_t ix = int64_t(fx), iy = int64_t(fy), iz = int64_t(fz);
    const double tx = fade(x - fx), ty = fade(y - fy), tz = fade(z - fz);
    auto L = [&](int a, int b, int c) { return lattice(seed, ix + a, iy + b, iz + c); };
    auto lerp = [](double a, double b, double t) { return a + (b - a) * t; };
    return lerp(lerp(lerp(L(0, 0, 0), L(1, 0, 0), tx), lerp(L(0, 1, 0), L(1, 1, 0), tx), ty),
                lerp(lerp(L(0, 0, 1), L(1, 0, 1), tx), lerp(L(0, 1, 1), L(1, 1, 1), tx), ty), tz);
}

double fbm3(uint32_t seed, double x, double y, double z, int octaves) {
    double sum = 0, amp = 0.5, norm = 0;
    for (int o = 0; o < octaves; ++o) {
        sum += amp * noise3(seed + uint32_t(o) * 131U, x, y, z);
        norm += amp;
        x *= 2.03, y *= 2.03, z *= 2.03, amp *= 0.5;
    }
    return sum / norm;
}

// ---- building
Id Builder::tri(Id a, Id b, Id c, Id material, bool twoSided) {
    const Vec3 &A = m_.vertices[a].p, &B = m_.vertices[b].p, &C = m_.vertices[c].p;
    const Vec3 n = (B - A).cross(C - A);
    if (n.length2() < 1e-18 || a == b || b == c || a == c) return forma::kNone;
    const Id f = m_.addFaceRaw({a, b, c}, {}, n);
    if (f == forma::kNone) return f;
    m_.faces[f].front.material = material;
    if (twoSided) m_.faces[f].back.material = material;
    return f;
}

Id Builder::quad(Id a, Id b, Id c, Id d, Id material, bool twoSided) {
    const Vec3 &A = m_.vertices[a].p, &B = m_.vertices[b].p, &C = m_.vertices[c].p, &D = m_.vertices[d].p;
    const Vec3 n = (C - A).cross(D - B);
    const double len = std::max({(B - A).length(), (C - B).length(), (D - C).length(), (A - D).length()});
    if (n.length2() > 1e-18 && std::fabs((D - A).dot(n.normalized())) < len * 1e-4) {   // (flat: one face)
        const Id f = m_.addFaceRaw({a, b, c, d}, {}, n);
        if (f != forma::kNone) {
            m_.faces[f].front.material = material;
            if (twoSided) m_.faces[f].back.material = material;
            return f;
        }
    }
    const Id f = tri(a, b, c, material, twoSided);
    tri(a, c, d, material, twoSided);
    return f;
}

void Builder::smoothByAngle(double degrees) {
    const double cosLimit = std::cos(degrees * M_PI / 180.0);
    std::unordered_map<Id, std::vector<Id>> facesOf;
    for (Id f = 0; f < (Id)m_.faces.size(); ++f) {
        if (!m_.faces[f].alive) continue;
        for (Id e : m_.faceEdges(f)) facesOf[e].push_back(f);
    }
    for (auto& [e, fs] : facesOf) {
        forma::Edge& E = m_.edges[e];
        if (fs.size() != 2) continue;
        const bool gentle = m_.faces[fs[0]].normal.dot(m_.faces[fs[1]].normal) >= cosLimit;
        E.soft = E.smooth = gentle;
    }
    m_.touch();
}

forma::TexMap mapping(const Vec3& origin, const Vec3& u, const Vec3& v) {
    forma::TexMap t;
    t.valid = true, t.origin = origin, t.u = u, t.v = v;
    return t;
}

Vec3 perpendicular(const Vec3& n) { return forma::anyPerpendicular(n.normalized()); }

Sphere icosphere(int level) {
    Sphere s;
    const double t = (1 + std::sqrt(5.0)) / 2;
    s.v = {{-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0}, {0, -1, t}, {0, 1, t}, {0, -1, -t}, {0, 1, -t}, {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1}};
    for (Vec3& p : s.v) p = p.normalized();
    s.f = {{0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
           {3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8}, {3, 8, 9}, {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1}};
    for (int l = 0; l < std::clamp(level, 0, 6); ++l) {
        std::map<std::pair<int, int>, int> mid;
        auto midpoint = [&](int a, int b) {
            const auto key = std::minmax(a, b);
            if (auto it = mid.find(key); it != mid.end()) return it->second;
            s.v.push_back(((s.v[a] + s.v[b]) * 0.5).normalized());
            return mid[key] = int(s.v.size()) - 1;
        };
        std::vector<std::array<int, 3>> nf;
        for (const auto& f : s.f) {
            const int a = midpoint(f[0], f[1]), b = midpoint(f[1], f[2]), c = midpoint(f[2], f[0]);
            nf.push_back({f[0], a, c}), nf.push_back({f[1], b, a}), nf.push_back({f[2], c, b}), nf.push_back({a, b, c});
        }
        s.f = std::move(nf);
    }
    return s;
}

// ---- a rock
void addRock(Builder& b, const RockShape& r, const Vec3& at, double turn, Id material, Id moss) {
    Mesh& m = b.mesh();
    const Sphere sp = icosphere(r.detail);
    Rng rng(r.seed * 7919ULL + 17);
    std::vector<Vec3> p = sp.v;
    // lumps, then the breaks (planes: what is beyond one is pressed onto it), then the underside flattened
    for (Vec3& q : p) {
        const double n1 = fbm3(r.seed, q.x * 1.6 + 5, q.y * 1.6, q.z * 1.6, 3), n2 = fbm3(r.seed + 9, q.x * 5, q.y * 5, q.z * 5, 2);
        q = q * (1 + r.roughness * (0.45 * (n1 - 0.5) + 0.12 * (n2 - 0.5)));
    }
    for (int k = 0; k < r.facets; ++k) {
        const double az = rng.uniform(0, 2 * M_PI), el = std::asin(rng.uniform(-0.35, 0.95));
        const Vec3 n(std::cos(el) * std::cos(az), std::cos(el) * std::sin(az), std::sin(el));
        const double d = rng.uniform(0.62, 0.9);
        for (Vec3& q : p)
            if (const double over = q.dot(n) - d; over > 0) q = q - n * over;
    }
    for (Vec3& q : p)
        if (q.z < -0.45) q.z = -0.45 + (q.z + 0.45) * 0.2;
    double lowest = 1e9;
    const double c = std::cos(turn), s = std::sin(turn);
    for (Vec3& q : p) {
        const Vec3 sc(q.x * r.width / 2, q.y * r.depth / 2, q.z * r.height / 2);
        q = Vec3(sc.x * c - sc.y * s, sc.x * s + sc.y * c, sc.z);
        lowest = std::min(lowest, q.z);
    }
    std::vector<Id> ids(p.size());
    for (size_t i = 0; i < p.size(); ++i) ids[i] = b.vertex(at + p[i] + Vec3(0, 0, -lowest - r.sink * r.height));
    std::vector<Vec3> vn(p.size());
    for (const auto& f : sp.f) {
        const Vec3 n = (p[f[1]] - p[f[0]]).cross(p[f[2]] - p[f[0]]);
        for (int k : f) vn[k] = vn[k] + n;
        const Id face = b.tri(ids[f[0]], ids[f[1]], ids[f[2]], material);
        if (face == forma::kNone) continue;
        // the texture along the axis the face looks most along: the same for its neighbours (no seams there)
        const Vec3 fn = m.faces[face].normal;
        const double ax = std::fabs(fn.x), ay = std::fabs(fn.y), az = std::fabs(fn.z), t = 1 / std::max(r.tile, 0.05);
        if (az >= ax && az >= ay) m.faces[face].front.tex = mapping(Vec3(), Vec3(t, 0, 0), Vec3(0, t, 0));
        else if (ax >= ay) m.faces[face].front.tex = mapping(Vec3(), Vec3(0, t, 0), Vec3(0, 0, t));
        else m.faces[face].front.tex = mapping(Vec3(), Vec3(t, 0, 0), Vec3(0, 0, t));
    }
    if (moss != forma::kNone && r.moss > 0)   // (painted on where the rock looks up, more the more it does)
        for (size_t i = 0; i < p.size(); ++i) {
            const double up = vn[i].normalized().z;
            const double w = std::clamp((up - (0.75 - 0.6 * r.moss)) / 0.35, 0.0, 1.0) * std::min(1.0, r.moss * 1.5) *
                             (0.6 + 0.4 * fbm3(r.seed + 3, p[i].x * 3, p[i].y * 3, p[i].z * 3, 2));
            if (w > 0.02) m.vertices[ids[i]].paint.push_back({moss, float(std::min(w, 1.0))});
        }
}

// ---- materials
Material libraryMaterial(const std::string& name, const QColor& fallback) {
    for (int i = 0; i < forma::natureMaterialCount(); ++i)
        if (forma::natureMaterialName(i) == name) return forma::natureMaterial(i);
    for (int i = 0; i < forma::architecturalMaterialCount(); ++i)
        if (forma::architecturalMaterialName(i) == name) return forma::architecturalMaterial(i);
    Material m;
    m.name = name;
    m.color = forma::Color(float(fallback.redF()), float(fallback.greenF()), float(fallback.blueF()));
    return m;
}

forma::Texture pictureTexture(const QImage& img, double metres) {
    QByteArray bytes;
    QBuffer buf(&bytes);
    buf.open(QIODevice::WriteOnly);
    img.save(&buf, "PNG");
    forma::Texture t;
    t.data = std::make_shared<const std::vector<uint8_t>>(bytes.begin(), bytes.end());
    t.mime = "image/png";
    t.pixelWidth = img.width(), t.pixelHeight = img.height();
    t.worldWidth = t.worldHeight = metres;
    static uint64_t revision = 1;
    t.revision = ++revision;
    return t;
}

// ---- settings
struct Form::Row {
    enum Kind { Number, Integer, Choice, Check, Colour, Seed, Note } kind;
    QString key, label, suffix, text;
    double def = 0, lo = 0, hi = 0;
    int decimals = 2;
    QStringList items;
    QColor colourDef;
    QWidget* widget = nullptr;
    QColor picked;
};

Form::Form(const QString& title, const QString& group) : title_(title), group_(group) {}
Form::~Form() = default;

std::shared_ptr<Form::Row> Form::find(const QString& key) const {
    for (const auto& r : rows_)
        if (r->key == key) return r;
    return nullptr;
}

void Form::number(const QString& key, const QString& label, double def, double lo, double hi, int decimals, const QString& suffix) {
    auto r = std::make_shared<Row>();
    r->kind = Row::Number, r->key = key, r->label = label, r->def = def, r->lo = lo, r->hi = hi, r->decimals = decimals, r->suffix = suffix;
    rows_.push_back(r);
    values_[key] = std::clamp(QSettings().value(group_ + '/' + key, def).toDouble(), lo, hi);
}
void Form::integer(const QString& key, const QString& label, int def, int lo, int hi) {
    auto r = std::make_shared<Row>();
    r->kind = Row::Integer, r->key = key, r->label = label, r->def = def, r->lo = lo, r->hi = hi;
    rows_.push_back(r);
    values_[key] = std::clamp(QSettings().value(group_ + '/' + key, def).toInt(), lo, hi);
}
void Form::choice(const QString& key, const QString& label, const QStringList& items, int def) {
    auto r = std::make_shared<Row>();
    r->kind = Row::Choice, r->key = key, r->label = label, r->items = items, r->def = def;
    rows_.push_back(r);
    values_[key] = std::clamp(QSettings().value(group_ + '/' + key, def).toInt(), 0, int(items.size()) - 1);
}
void Form::check(const QString& key, const QString& label, bool def) {
    auto r = std::make_shared<Row>();
    r->kind = Row::Check, r->key = key, r->label = label, r->def = def;
    rows_.push_back(r);
    values_[key] = QSettings().value(group_ + '/' + key, def).toBool();
}
void Form::color(const QString& key, const QString& label, const QColor& def) {
    auto r = std::make_shared<Row>();
    r->kind = Row::Colour, r->key = key, r->label = label, r->colourDef = def;
    rows_.push_back(r);
    const QColor c(QSettings().value(group_ + '/' + key, def.name()).toString());
    values_[key] = c.isValid() ? c : def;
}
void Form::seed(const QString& key) {
    auto r = std::make_shared<Row>();
    r->kind = Row::Seed, r->key = key, r->label = QStringLiteral("Seed:");
    rows_.push_back(r);
    values_[key] = QSettings().value(group_ + '/' + key, 1).toInt();
}
void Form::note(const QString& text) {
    auto r = std::make_shared<Row>();
    r->kind = Row::Note, r->text = text;
    rows_.push_back(r);
}

bool Form::exec(QWidget* parent) {
    QDialog dlg(parent);
    dlg.setWindowTitle(title_);
    dlg.setObjectName(QString(group_).replace('/', '_'));
    auto* fl = new QFormLayout(&dlg);
    for (const auto& r : rows_) {
        switch (r->kind) {
        case Row::Number: {
            auto* sb = new QDoubleSpinBox(&dlg);
            sb->setObjectName(r->key);
            sb->setDecimals(r->decimals), sb->setRange(r->lo, r->hi);
            sb->setSingleStep(std::pow(10.0, -std::min(r->decimals, 2)) * ((r->hi - r->lo) > 10 ? 10 : 1));
            if (!r->suffix.isEmpty()) sb->setSuffix(' ' + r->suffix);
            sb->setValue(values_[r->key].toDouble());
            r->widget = sb;
            fl->addRow(r->label, sb);
            break;
        }
        case Row::Integer: {
            auto* sb = new QSpinBox(&dlg);
            sb->setObjectName(r->key);
            sb->setRange(int(r->lo), int(r->hi));
            sb->setValue(values_[r->key].toInt());
            r->widget = sb;
            fl->addRow(r->label, sb);
            break;
        }
        case Row::Choice: {
            auto* cb = new QComboBox(&dlg);
            cb->setObjectName(r->key);
            cb->addItems(r->items);
            cb->setCurrentIndex(values_[r->key].toInt());
            r->widget = cb;
            fl->addRow(r->label, cb);
            break;
        }
        case Row::Check: {
            auto* cb = new QCheckBox(r->label, &dlg);
            cb->setObjectName(r->key);
            cb->setChecked(values_[r->key].toBool());
            r->widget = cb;
            fl->addRow(QString(), cb);
            break;
        }
        case Row::Colour: {
            auto* b = new QPushButton(&dlg);
            b->setObjectName(r->key);
            r->picked = values_[r->key].value<QColor>();
            auto paint = [b, r] { b->setText(r->picked.name()), b->setStyleSheet(QStringLiteral("background:%1; color:%2").arg(r->picked.name(), r->picked.lightness() > 128 ? "black" : "white")); };
            paint();
            QObject::connect(b, &QPushButton::clicked, &dlg, [&dlg, r, paint] {
                const QColor c = QColorDialog::getColor(r->picked, &dlg);
                if (c.isValid()) r->picked = c, paint();
            });
            r->widget = b;
            fl->addRow(r->label, b);
            break;
        }
        case Row::Seed: {
            auto* row = new QWidget(&dlg);
            auto* hl = new QHBoxLayout(row);
            hl->setContentsMargins(0, 0, 0, 0);
            auto* sb = new QSpinBox(row);
            sb->setObjectName(r->key);
            sb->setRange(0, 999999);
            sb->setValue(values_[r->key].toInt());
            auto* dice = new QPushButton(QStringLiteral("New"), row);
            dice->setObjectName(r->key + QStringLiteral("New"));
            dice->setToolTip(QStringLiteral("Another seed: another one of the same kind"));
            QObject::connect(dice, &QPushButton::clicked, sb, [sb] { sb->setValue(int(QRandomGenerator::global()->bounded(1000000))); });
            hl->addWidget(sb, 1), hl->addWidget(dice);
            r->widget = sb;
            fl->addRow(r->label, row);
            break;
        }
        case Row::Note: {
            auto* l = new QLabel(r->text, &dlg);
            l->setWordWrap(true);
            fl->addRow(l);
            break;
        }
        }
    }
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    bb->button(QDialogButtonBox::Ok)->setText(QStringLiteral("Place"));
    QObject::connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    fl->addRow(bb);
    if (dlg.exec() != QDialog::Accepted) return false;
    QSettings st;
    for (const auto& r : rows_) {
        QVariant v;
        switch (r->kind) {
        case Row::Number: v = static_cast<QDoubleSpinBox*>(r->widget)->value(); break;
        case Row::Integer:
        case Row::Seed: v = static_cast<QSpinBox*>(r->widget)->value(); break;
        case Row::Choice: v = static_cast<QComboBox*>(r->widget)->currentIndex(); break;
        case Row::Check: v = static_cast<QCheckBox*>(r->widget)->isChecked(); break;
        case Row::Colour: v = r->picked; break;
        case Row::Note: continue;
        }
        values_[r->key] = v;
        st.setValue(group_ + '/' + r->key, r->kind == Row::Colour ? QVariant(r->picked.name()) : v);
    }
    return true;
}

double Form::num(const QString& key) const { auto it = values_.find(key); return it == values_.end() ? 0 : it->second.toDouble(); }
int Form::whole(const QString& key) const { auto it = values_.find(key); return it == values_.end() ? 0 : it->second.toInt(); }
bool Form::flag(const QString& key) const { auto it = values_.find(key); return it != values_.end() && it->second.toBool(); }
QColor Form::colour(const QString& key) const {
    auto it = values_.find(key);
    return it == values_.end() ? QColor() : it->second.value<QColor>();
}

} // namespace nature
