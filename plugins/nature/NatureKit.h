// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - what the nature generators (Tree, Rock, Crystal) share: seeded numbers, noise, building a mesh out of
// triangles, tubes and an icosphere, texture mappings, materials from Forma's library, and their settings dialogs.
#pragma once

#include "core/Material.h"
#include "core/Mesh.h"

#include <QColor>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

class QWidget;

namespace nature {

using forma::Id;
using forma::Material;
using forma::Mesh;
using forma::Vec3;

// ---- numbers: the same on every machine for the same seed
struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed * 0x9E3779B97F4A7C15ULL + 0x632BE59BD9B4E019ULL) {}
    uint64_t next();
    double uniform(double a = 0, double b = 1);   // [a, b)
    int range(int a, int b);                      // [a, b]
};
double noise3(uint32_t seed, double x, double y, double z);                 // smooth, 0 .. 1
double fbm3(uint32_t seed, double x, double y, double z, int octaves = 4);  // 0 .. 1

// ---- building: triangles with materials (both sides the same: leaves, or one side), edges smoothed by angle
class Builder {
public:
    explicit Builder(Mesh& m) : m_(m) {}
    Id vertex(const Vec3& p) { return m_.addVertexRaw(p); }
    // a triangle wound a -> b -> c round its front; kNone when it is degenerate
    Id tri(Id a, Id b, Id c, Id material, bool twoSided = false);
    Id quad(Id a, Id b, Id c, Id d, Id material, bool twoSided = false);   // planar: one face; else two triangles
    // every edge between two faces turning less than `degrees`: soft and smooth (curved); more: a crisp edge
    void smoothByAngle(double degrees);
    Mesh& mesh() { return m_; }

private:
    Mesh& m_;
};

// an explicit texture mapping: uv = ((p - origin) . u, (p - origin) . v), u and v in tiles a metre
forma::TexMap mapping(const Vec3& origin, const Vec3& uPerMetre, const Vec3& vPerMetre);
// a vector at right angles to n
Vec3 perpendicular(const Vec3& n);

// an icosphere of radius 1, `level` times subdivided (level 0: 20 triangles, 4: 5120)
struct Sphere {
    std::vector<Vec3> v;
    std::vector<std::array<int, 3>> f;
};
Sphere icosphere(int level);

// ---- a rock: an icosphere roughened by noise, chipped flat by planes (the faces it broke along), flattened under,
// standing on Z = 0 (sunk a little) at `at`. Its texture runs along whichever axis each face looks most (no stretching).
struct RockShape {
    double width = 1, depth = 0.8, height = 0.6;   // metres
    double roughness = 0.5;                         // 0 smooth .. 1 lumpy
    int facets = 12;                                // flat broken faces
    int detail = 3;                                 // icosphere level (3: 1280 triangles)
    double sink = 0.12;                             // the share of its height below the ground
    double moss = 0;                                // 0 .. 1: moss painted over its top
    double tile = 2;                                // metres a texture tile
    uint32_t seed = 1;
};
void addRock(Builder& b, const RockShape& r, const Vec3& at, double turn, Id material, Id moss);

// ---- materials
// Forma's library material of this name (Draw > Materials: "Rock", "Tree Bark", "Moss" ...), or a plain one
Material libraryMaterial(const std::string& name, const QColor& fallback);
// a picture as a material's texture (PNG), `metres` across one tile
forma::Texture pictureTexture(const class QImage& img, double metres);

// ---- settings: a dialog of rows, each remembered (QSettings, under the group given)
class Form {
public:
    Form(const QString& title, const QString& group);
    ~Form();
    void number(const QString& key, const QString& label, double def, double lo, double hi, int decimals = 2, const QString& suffix = {});
    void integer(const QString& key, const QString& label, int def, int lo, int hi);
    void choice(const QString& key, const QString& label, const QStringList& items, int def = 0);
    void check(const QString& key, const QString& label, bool def);
    void color(const QString& key, const QString& label, const QColor& def);
    void seed(const QString& key = QStringLiteral("seed"));   // a number, and a button for a new one
    void note(const QString& text);
    bool exec(QWidget* parent);   // false: cancelled (nothing remembered)
    // the values (after exec: the ones chosen; before: the remembered ones)
    double num(const QString& key) const;
    int whole(const QString& key) const;
    bool flag(const QString& key) const;
    QColor colour(const QString& key) const;

private:
    struct Row;
    QString title_, group_;
    std::vector<std::shared_ptr<Row>> rows_;
    std::map<QString, QVariant> values_;
    std::shared_ptr<Row> find(const QString& key) const;
};

} // namespace nature
