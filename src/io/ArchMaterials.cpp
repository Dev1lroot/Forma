// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ArchMaterials.h"

#include "ImageUtil.h"

#include <QBuffer>
#include <QImage>
#include <QRunnable>
#include <QThreadPool>

#include <algorithm>
#include <cmath>
#include <functional>
#include <mutex>
#include <random>

namespace forma {

namespace {

constexpr int N = 512;

float frac(float x) { return x - std::floor(x); }
float smooth(float t) { return t * t * (3 - 2 * t); }
float mixf(float a, float b, float t) { return a + (b - a) * t; }
float clamp01(float v) { return std::clamp(v, 0.f, 1.f); }
float box(float e0, float e1, float x) { return smooth(clamp01((x - e0) / (e1 - e0))); }

uint32_t hash2(int x, int y, int seed) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + uint32_t(seed) * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
float rnd(int x, int y, int seed) { return float(hash2(x, y, seed) & 0xffffff) / float(0xffffff); }

// Value noise that repeats every `period` lattice cells: the maps tile seamlessly.
float noise(float u, float v, int period, int seed) {
    const float x = u * period, y = v * period;
    const int xi = (int)std::floor(x), yi = (int)std::floor(y);
    const float fx = smooth(x - xi), fy = smooth(y - yi);
    auto at = [&](int a, int b) { return rnd(((a % period) + period) % period, ((b % period) + period) % period, seed); };
    return mixf(mixf(at(xi, yi), at(xi + 1, yi), fx), mixf(at(xi, yi + 1), at(xi + 1, yi + 1), fx), fy);
}
float fbm(float u, float v, int period, int octaves, int seed) {
    float sum = 0, amp = 0.5f, total = 0;
    for (int i = 0; i < octaves; ++i) {
        sum += noise(u, v, period, seed + i) * amp;
        total += amp;
        amp *= 0.5f;
        period *= 2;
    }
    return sum / total;
}

struct Rgb {
    float r, g, b;
};
Rgb lerp(const Rgb& a, const Rgb& b, float t) { return {mixf(a.r, b.r, t), mixf(a.g, b.g, t), mixf(a.b, b.b, t)}; }
Rgb rgb8(int r, int g, int b) { return {r / 255.f, g / 255.f, b / 255.f}; }

struct Pixel {
    Rgb color{0.5f, 0.5f, 0.5f};
    float height = 0.5f; // 1 = highest
    float rough = 0.7f;
    float metal = 0;
};
using Shader = std::function<Pixel(float u, float v)>;

QByteArray encode(const QImage& img) {
    // JPEG keeps a saved model small: these end up embedded in its file.
    QByteArray bytes;
    QBuffer buf(&bytes);
    buf.open(QIODevice::WriteOnly);
    img.save(&buf, "JPEG", 92);
    return bytes;
}

Texture texture(const QImage& img, double w, double h) {
    Texture t;
    textureFromBytes(encode(img), t);
    t.worldWidth = w;
    t.worldHeight = h;
    return t;
}

struct Spec {
    const char* name;
    double tileW, tileH;
    float normalScale; // steepness of the normal map
    bool heightMap;    // real relief worth parallax
    bool metalMap;
    Shader shade;
    std::function<void(Material&)> tweak;
};

void build(const Spec& s, Material& m) {
    std::vector<Pixel> px(size_t(N) * N);
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) px[size_t(y) * N + x] = s.shade((x + 0.5f) / N, (y + 0.5f) / N);
    auto at = [&](int x, int y) -> const Pixel& { return px[size_t((y + N) % N) * N + (x + N) % N]; };
    QImage base(N, N, QImage::Format_RGB32), normal(base), rough(base), occ(base), height(base), metal(base);
    double sr = 0, sg = 0, sb = 0;
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) {
            const Pixel& p = at(x, y);
            base.setPixel(x, y, qRgb(int(clamp01(p.color.r) * 255), int(clamp01(p.color.g) * 255), int(clamp01(p.color.b) * 255)));
            sr += p.color.r;
            sg += p.color.g;
            sb += p.color.b;
            // Images have their first row at the top, so "up" in the image is -y.
            const float dx = (at(x + 1, y).height - at(x - 1, y).height) * s.normalScale;
            const float dy = (at(x, y - 1).height - at(x, y + 1).height) * s.normalScale;
            const float len = std::sqrt(dx * dx + dy * dy + 1);
            normal.setPixel(x, y, qRgb(int((-dx / len * 0.5f + 0.5f) * 255), int((-dy / len * 0.5f + 0.5f) * 255), int((1 / len * 0.5f + 0.5f) * 255)));
            const int r8 = int(clamp01(p.rough) * 255);
            rough.setPixel(x, y, qRgb(r8, r8, r8));
            const int h8 = int(clamp01(p.height) * 255);
            height.setPixel(x, y, qRgb(h8, h8, h8));
            const int m8 = int(clamp01(p.metal) * 255);
            metal.setPixel(x, y, qRgb(m8, m8, m8));
            // Cavities: lower than the surroundings means less light gets in.
            float around = 0;
            for (int k = 0; k < 8; ++k) {
                static const int ox[8] = {-6, 6, 0, 0, -4, 4, -4, 4}, oy[8] = {0, 0, -6, 6, -4, 4, 4, -4};
                around += at(x + ox[k], y + oy[k]).height;
            }
            const int o8 = int(clamp01(1 - std::max(0.f, around / 8 - p.height) * 4.f) * 255);
            occ.setPixel(x, y, qRgb(o8, o8, o8));
        }
    m.name = s.name;
    m.pbr = true;
    const double n = double(N) * N;
    m.color = Color(float(sr / n), float(sg / n), float(sb / n));
    m.texture = texture(base, s.tileW, s.tileH);
    m.maps[MapNormal].tex = texture(normal, s.tileW, s.tileH);
    m.maps[MapRoughness].tex = texture(rough, s.tileW, s.tileH);
    m.maps[MapRoughness].strength = 1;
    m.maps[MapOcclusion].tex = texture(occ, s.tileW, s.tileH);
    if (s.heightMap) m.maps[MapHeight].tex = texture(height, s.tileW, s.tileH);
    if (s.heightMap) m.maps[MapHeight].strength = 0.3f;
    if (s.metalMap) {
        m.maps[MapMetallic].tex = texture(metal, s.tileW, s.tileH);
        m.maps[MapMetallic].strength = 1;
    }
    if (s.tweak) s.tweak(m);
}

// Courses of bricks in running bond.
Pixel brick(float u, float v, const Rgb& a, const Rgb& b, const Rgb& mortar, int seed) {
    constexpr int kRows = 8, kCols = 4;
    const float y = v * kRows;
    const int row = (int)std::floor(y);
    const float x = u * kCols + (row % 2 ? 0.5f : 0.f);
    const int col = (int)std::floor(x);
    const float fx = x - col, fy = y - row;
    const float wob = (fbm(u, v, 16, 2, seed) - 0.5f) * 0.03f;
    const float edge = std::min({fx * 2, (1 - fx) * 2, fy, 1 - fy}) + wob; // about equal joints both ways
    const float inBrick = box(0.05f, 0.1f, edge);
    const float id = rnd(((col % kCols) + kCols) % kCols, row, seed);
    const float grain = fbm(u, v, 32, 4, seed + 7);
    Rgb c = lerp(a, b, id * 0.8f + grain * 0.4f);
    c = lerp(c, rgb8(40, 30, 28), std::max(0.f, fbm(u, v, 64, 2, seed + 11) - 0.62f) * 2);
    Pixel p;
    p.color = lerp(lerp(mortar, rgb8(80, 78, 74), fbm(u, v, 64, 2, seed + 3) * 0.4f), c, inBrick);
    p.height = inBrick * (0.75f + grain * 0.2f + (id - 0.5f) * 0.08f) + (1 - inBrick) * (0.2f + grain * 0.05f);
    p.rough = mixf(0.95f, 0.72f + grain * 0.2f, inBrick);
    return p;
}

const std::vector<Spec>& specs() {
    static const std::vector<Spec> all = [] {
        std::vector<Spec> v;
        auto glass = [](const char* name, Color c, float opacity, float rough, float bump, int seed) {
            return Spec{name, 1.0, 1.0, bump, false, false,
                        [=](float u, float w) {
                            Pixel p;
                            const float n = fbm(u, w, 32, 3, seed);
                            p.color = {c.r, c.g, c.b};
                            p.height = n;
                            p.rough = rough * (0.8f + 0.4f * fbm(u, w, 64, 2, seed + 3));
                            return p;
                        },
                        [=](Material& m) {
                            m.opacity = opacity;
                            m.maps[MapOcclusion] = MaterialMap();
                        }};
        };
        v.push_back(glass("Clear Glass", Color(0.86f, 0.94f, 0.96f), 0.14f, 0.04f, 0.4f, 21));
        v.push_back(glass("Frosted Glass", Color(0.9f, 0.95f, 0.96f), 0.62f, 0.55f, 5.f, 22));
        v.push_back(glass("Tinted Glass", Color(0.32f, 0.42f, 0.42f), 0.5f, 0.05f, 0.4f, 23));
        v.push_back({"Red Brick", 0.9, 0.6, 10.f, true, false,
                     [](float u, float w) { return brick(u, w, rgb8(142, 62, 44), rgb8(176, 88, 62), rgb8(170, 164, 152), 31); }, {}});
        v.push_back({"Painted White Brick", 0.9, 0.6, 9.f, true, false,
                     [](float u, float w) {
                         Pixel p = brick(u, w, rgb8(226, 224, 216), rgb8(240, 238, 232), rgb8(206, 204, 196), 32);
                         p.rough *= 0.8f;
                         return p;
                     }, {}});
        v.push_back({"Concrete", 2.0, 2.0, 5.f, false, false,
                     [](float u, float w) {
                         Pixel p;
                         const float big = fbm(u, w, 4, 5, 41), fine = fbm(u, w, 64, 3, 42);
                         const float pore = box(0.72f, 0.78f, noise(u, w, 96, 43));
                         p.color = lerp(rgb8(142, 140, 134), rgb8(186, 184, 178), big * 0.7f + fine * 0.3f);
                         p.color = lerp(p.color, rgb8(92, 90, 86), pore * 0.7f);
                         // Formwork seams.
                         const float seam = box(0.0f, 0.008f, std::min({frac(u * 2), 1 - frac(u * 2), frac(w * 1), 1 - frac(w * 1)}));
                         p.color = lerp(rgb8(112, 110, 106), p.color, seam);
                         p.height = 0.6f + fine * 0.15f - pore * 0.3f - (1 - seam) * 0.3f;
                         p.rough = 0.78f + fine * 0.15f;
                         return p;
                     }, {}});
        v.push_back({"Polished Concrete", 2.5, 2.5, 0.8f, false, false,
                     [](float u, float w) {
                         Pixel p;
                         const float big = fbm(u, w, 3, 5, 51), speck = noise(u, w, 200, 52);
                         p.color = lerp(rgb8(120, 120, 118), rgb8(164, 163, 158), big);
                         p.color = lerp(p.color, rgb8(70, 68, 64), box(0.8f, 0.86f, speck));
                         p.height = 0.5f + big * 0.1f;
                         p.rough = 0.16f + big * 0.16f;
                         return p;
                     }, {}});
        v.push_back({"White Plaster", 1.5, 1.5, 7.f, false, false,
                     [](float u, float w) {
                         Pixel p;
                         const float n = fbm(u, w, 16, 5, 61);
                         p.color = lerp(rgb8(218, 214, 204), rgb8(238, 235, 228), n);
                         p.height = n;
                         p.rough = 0.85f + n * 0.1f;
                         return p;
                     }, {}});
        v.push_back({"Oak Floor", 1.2, 1.2, 4.f, false, false,
                     [](float u, float w) {
                         constexpr int kPlanks = 6;
                         const float x = u * kPlanks;
                         const int plank = (int)std::floor(x);
                         const float fx = x - plank;
                         const float shift = rnd(plank, 0, 71);
                         const float along = frac(w + shift);
                         const float joint = box(0.0f, 0.025f, std::min({fx, 1 - fx})) * box(0.0f, 0.004f, std::min(along, 1 - along));
                         const float warp = fbm(u, along, 4, 3, 72 + plank) * 2;
                         const float rings = 0.5f + 0.5f * std::sin((fx * 5 + warp * 3 + shift * 9) * 6.283f);
                         const float fibre = fbm(fx / kPlanks + plank * 0.37f, along * 0.06f, 64, 3, 73);
                         Pixel p;
                         Rgb c = lerp(rgb8(150, 106, 62), rgb8(196, 150, 96), rings * 0.55f + fibre * 0.45f);
                         c = lerp(c, rgb8(172, 124, 76), shift * 0.6f);
                         p.color = lerp(rgb8(50, 34, 22), c, joint);
                         p.height = joint * (0.7f + fibre * 0.15f);
                         p.rough = mixf(0.9f, 0.34f + fibre * 0.25f, joint);
                         return p;
                     }, {}});
        v.push_back({"White Marble", 1.6, 1.6, 0.4f, false, false,
                     [](float u, float w) {
                         Pixel p;
                         const float warp = fbm(u, w, 4, 5, 81);
                         const float vein = 1 - std::abs(std::sin((u * 2 + w * 3 + warp * 5) * 3.14159f));
                         const float thin = std::pow(vein, 14.f), broad = std::pow(vein, 3.f);
                         p.color = lerp(rgb8(238, 236, 232), rgb8(198, 198, 200), broad * 0.5f + fbm(u, w, 8, 4, 82) * 0.2f);
                         p.color = lerp(p.color, rgb8(102, 104, 112), thin * 0.8f);
                         p.height = 0.5f;
                         p.rough = 0.1f + thin * 0.1f;
                         return p;
                     }, {}});
        v.push_back({"Ceramic Tile", 0.6, 0.6, 6.f, false, false,
                     [](float u, float w) {
                         const float fx = frac(u * 2), fy = frac(w * 2);
                         const float e = std::min({fx, 1 - fx, fy, 1 - fy});
                         const float tile = box(0.012f, 0.03f, e);
                         const float id = rnd((int)std::floor(u * 2), (int)std::floor(w * 2), 91);
                         Pixel p;
                         p.color = lerp(rgb8(128, 124, 116), lerp(rgb8(226, 224, 218), rgb8(238, 236, 230), id), tile);
                         p.height = tile * 0.8f + box(0.03f, 0.07f, e) * 0.1f;
                         p.rough = mixf(0.9f, 0.12f + fbm(u, w, 16, 2, 92) * 0.08f, tile);
                         return p;
                     }, {}});
        v.push_back({"Stone Wall", 1.5, 1.5, 12.f, true, false,
                     [](float u, float w) {
                         // Rounded stones: distance to the nearest and second nearest cell point.
                         constexpr int kCells = 6;
                         float d1 = 9, d2 = 9;
                         int id = 0;
                         const float wu = u + (fbm(u, w, 8, 2, 101) - 0.5f) * 0.03f, wv = w + (fbm(u, w, 8, 2, 102) - 0.5f) * 0.03f;
                         const int cx = (int)std::floor(wu * kCells), cy = (int)std::floor(wv * kCells);
                         for (int y = cy - 1; y <= cy + 1; ++y)
                             for (int x = cx - 1; x <= cx + 1; ++x) {
                                 const int hx = ((x % kCells) + kCells) % kCells, hy = ((y % kCells) + kCells) % kCells;
                                 const float px = (x + 0.2f + rnd(hx, hy, 103) * 0.6f) / kCells, py = (y + 0.2f + rnd(hx, hy, 104) * 0.6f) / kCells;
                                 const float d = std::hypot((wu - px) * 1.3f, wv - py);
                                 if (d < d1) {
                                     d2 = d1;
                                     d1 = d;
                                     id = hash2(hx, hy, 105) & 255;
                                 } else if (d < d2) {
                                     d2 = d;
                                 }
                             }
                         const float e = (d2 - d1) * kCells;
                         const float stone = box(0.04f, 0.2f, e);
                         const float g = fbm(u, w, 32, 4, 106);
                         Pixel p;
                         const Rgb c = lerp(lerp(rgb8(124, 116, 104), rgb8(170, 160, 142), id / 255.f), rgb8(96, 90, 82), g * 0.5f);
                         p.color = lerp(rgb8(70, 66, 60), c, stone);
                         p.height = stone * (0.55f + std::min(e, 0.6f) * 0.4f + g * 0.15f);
                         p.rough = 0.8f + g * 0.2f;
                         return p;
                     }, {}});
        v.push_back({"Asphalt", 2.0, 2.0, 7.f, false, false,
                     [](float u, float w) {
                         Pixel p;
                         const float a = noise(u, w, 180, 111), big = fbm(u, w, 4, 3, 112);
                         p.color = lerp(rgb8(36, 36, 38), rgb8(70, 70, 72), big * 0.5f + a * 0.5f);
                         p.color = lerp(p.color, rgb8(128, 126, 122), box(0.88f, 0.94f, a));
                         p.height = a;
                         p.rough = 0.85f + a * 0.15f;
                         return p;
                     }, {}});
        v.push_back({"Slate Roof", 1.2, 1.2, 12.f, true, false,
                     [](float u, float w) {
                         constexpr int kRows = 8, kCols = 5;
                         const float y = w * kRows;
                         const int row = (int)std::floor(y);
                         const float x = u * kCols + (row % 2 ? 0.5f : 0.f);
                         const int col = (int)std::floor(x);
                         const float fx = x - col, fy = y - row;
                         const float id = rnd(((col % kCols) + kCols) % kCols, row, 121);
                         const float g = fbm(u, w, 32, 3, 122);
                         const float side = box(0.0f, 0.04f, std::min(fx, 1 - fx));
                         Pixel p;
                         p.color = lerp(rgb8(50, 54, 60), rgb8(86, 90, 96), id * 0.7f + g * 0.3f);
                         p.color = lerp(rgb8(24, 24, 26), p.color, side * box(0.0f, 0.05f, fy));
                         // Each slate rises towards its lower edge, over the next row.
                         p.height = (0.2f + fy * 0.7f + g * 0.1f) * side;
                         p.rough = 0.55f + g * 0.3f;
                         return p;
                     }, {}});
        v.push_back({"Corrugated Metal", 1.0, 1.0, 5.f, false, true,
                     [](float u, float w) {
                         Pixel p;
                         const float wave = 0.5f + 0.5f * std::sin(u * 12 * 6.283f);
                         const float rust = box(0.58f, 0.68f, fbm(u, w, 6, 5, 131));
                         p.color = lerp(rgb8(168, 172, 174), rgb8(112, 62, 38), rust);
                         p.height = wave;
                         p.rough = mixf(0.42f, 0.9f, rust);
                         p.metal = 1 - rust;
                         return p;
                     }, {}});
        v.push_back({"Brushed Steel", 1.0, 1.0, 0.6f, false, true,
                     [](float u, float w) {
                         Pixel p;
                         const float n = fbm(u * 0.03125f, w, 128, 3, 141);
                         p.color = lerp(rgb8(168, 170, 172), rgb8(200, 202, 204), n);
                         p.height = n;
                         p.rough = 0.3f + n * 0.2f;
                         p.metal = 1;
                         return p;
                     }, {}});
        return v;
    }();
    return all;
}


// Distance to the nearest and the second nearest of `cells` x `cells` jittered points (tiling): stones, leaves, cells.
struct Cell {
    float d1 = 9, d2 = 9;
    int id = 0;
};
Cell worley(float u, float v, int cells, float jitter, int seed, float stretch = 1) {
    Cell c;
    const int cx = (int)std::floor(u * cells), cy = (int)std::floor(v * cells);
    for (int y = cy - 1; y <= cy + 1; ++y)
        for (int x = cx - 1; x <= cx + 1; ++x) {
            const int hx = ((x % cells) + cells) % cells, hy = ((y % cells) + cells) % cells;
            const float px = (x + 0.5f + (rnd(hx, hy, seed) - 0.5f) * jitter) / cells, py = (y + 0.5f + (rnd(hx, hy, seed + 1) - 0.5f) * jitter) / cells;
            const float d = std::hypot((u - px) * stretch, v - py);
            if (d < c.d1) {
                c.d2 = c.d1;
                c.d1 = d;
                c.id = hash2(hx, hy, seed + 2) & 255;
            } else if (d < c.d2) {
                c.d2 = d;
            }
        }
    return c;
}

// Grass seen from above: blades in clumps, darker at their roots, their tips paler and drier here and there.
Pixel grass(float u, float w, const Rgb& root, const Rgb& tip, const Rgb& dry, float dryness, int seed) {
    const float blade = noise(u, w, 192, seed), fine = noise(u, w, 384, seed + 1);
    const float clump = fbm(u, w, 6, 4, seed + 2), patch = fbm(u, w, 3, 3, seed + 3);
    const float h = blade * 0.6f + fine * 0.4f;
    Pixel p;
    p.color = lerp(root, tip, clamp01(h * 0.9f + clump * 0.3f));
    p.color = lerp(p.color, dry, clamp01(box(0.55f, 0.85f, patch) * dryness + box(0.8f, 0.95f, fine) * 0.25f));
    p.height = h * (0.7f + clump * 0.3f);
    p.rough = 0.82f + fine * 0.15f;
    return p;
}

const std::vector<Spec>& natureSpecs() {
    static const std::vector<Spec> all = [] {
        std::vector<Spec> v;
        v.push_back({"Grass", 1.0, 1.0, 7.f, false, false,
                     [](float u, float w) { return grass(u, w, rgb8(34, 64, 22), rgb8(104, 150, 50), rgb8(150, 148, 72), 0.35f, 201); }, {}});
        v.push_back({"Dry Grass", 1.0, 1.0, 7.f, false, false,
                     [](float u, float w) { return grass(u, w, rgb8(86, 78, 40), rgb8(186, 166, 98), rgb8(206, 190, 130), 0.6f, 211); }, {}});
        v.push_back({"Moss", 0.8, 0.8, 9.f, true, false,
                     [](float u, float w) {
                         Pixel p;
                         const float lump = fbm(u, w, 8, 5, 221), fine = noise(u, w, 256, 222);
                         p.color = lerp(rgb8(36, 58, 18), rgb8(92, 126, 34), lump * 0.7f + fine * 0.3f);
                         p.color = lerp(p.color, rgb8(140, 150, 60), box(0.78f, 0.95f, fine) * 0.4f);
                         p.height = lump * 0.8f + fine * 0.2f;
                         p.rough = 0.95f;
                         return p;
                     }, {}});
        v.push_back({"Soil", 1.5, 1.5, 6.f, false, false,
                     [](float u, float w) {
                         Pixel p;
                         const float big = fbm(u, w, 5, 5, 231), fine = noise(u, w, 220, 232);
                         const float speck = box(0.86f, 0.92f, noise(u, w, 140, 233));
                         p.color = lerp(rgb8(62, 44, 30), rgb8(110, 82, 56), big * 0.75f + fine * 0.25f);
                         p.color = lerp(p.color, rgb8(150, 140, 126), speck * 0.7f);
                         p.height = big * 0.6f + fine * 0.2f + speck * 0.3f;
                         p.rough = 0.92f + fine * 0.08f;
                         return p;
                     }, {}});
        v.push_back({"Mud", 2.0, 2.0, 5.f, false, false,
                     [](float u, float w) {
                         Pixel p;
                         const float big = fbm(u, w, 4, 5, 241), fine = fbm(u, w, 64, 3, 242);
                         const float wet = box(0.38f, 0.3f, big);   // (puddles where it is lowest)
                         p.color = lerp(rgb8(70, 52, 36), rgb8(98, 76, 52), fine);
                         p.color = lerp(p.color, rgb8(42, 32, 24), wet * 0.8f);
                         p.height = big * 0.7f + fine * 0.3f * (1 - wet);
                         p.rough = mixf(0.85f, 0.12f, wet);
                         return p;
                     }, {}});
        v.push_back({"Sand", 2.0, 2.0, 4.f, false, false,
                     [](float u, float w) {
                         Pixel p;
                         const float warp = fbm(u, w, 4, 3, 251), grain = noise(u, w, 384, 252);
                         const float ripple = 0.5f + 0.5f * std::sin((w * 9 + warp * 1.5f) * 6.2832f);
                         p.color = lerp(rgb8(196, 170, 124), rgb8(226, 206, 160), ripple * 0.4f + grain * 0.4f + warp * 0.2f);
                         p.color = lerp(p.color, rgb8(120, 104, 82), box(0.9f, 0.97f, grain) * 0.5f);
                         p.height = ripple * 0.6f + grain * 0.2f;
                         p.rough = 0.9f;
                         return p;
                     }, {}});
        v.push_back({"Gravel", 1.0, 1.0, 10.f, true, false,
                     [](float u, float w) {
                         const Cell c = worley(u, w, 16, 0.9f, 261);
                         const float e = (c.d2 - c.d1) * 16, stone = box(0.02f, 0.25f, e);
                         const float g = noise(u, w, 256, 262), shade = c.id / 255.f;
                         Pixel p;
                         const Rgb s = lerp(lerp(rgb8(98, 96, 92), rgb8(168, 164, 156), shade), rgb8(138, 120, 100), box(0.7f, 1.f, shade) * 0.6f);
                         p.color = lerp(rgb8(44, 40, 36), lerp(s, rgb8(70, 68, 66), g * 0.3f), stone);
                         p.height = stone * (0.5f + std::min(e, 0.6f) * 0.6f) + g * 0.05f;
                         p.rough = 0.8f + g * 0.15f;
                         return p;
                     }, {}});
        v.push_back({"Pebbles", 1.0, 1.0, 12.f, true, false,
                     [](float u, float w) {
                         const Cell c = worley(u, w, 8, 0.8f, 271, 1.3f);
                         const float e = (c.d2 - c.d1) * 8, stone = box(0.03f, 0.2f, e);
                         const float g = fbm(u, w, 64, 2, 272), shade = c.id / 255.f;
                         static const Rgb tones[4] = {rgb8(130, 128, 124), rgb8(150, 132, 108), rgb8(96, 98, 104), rgb8(176, 170, 160)};
                         Pixel p;
                         p.color = lerp(rgb8(54, 48, 40), lerp(tones[c.id & 3], tones[(c.id >> 2) & 3], shade * 0.4f + g * 0.3f), stone);
                         p.height = stone * (0.45f + std::sqrt(std::min(e, 0.7f)) * 0.55f);
                         p.rough = mixf(0.95f, 0.45f + g * 0.25f, stone);
                         return p;
                     }, {}});
        v.push_back({"Rock", 2.0, 2.0, 11.f, true, false,
                     [](float u, float w) {
                         Pixel p;
                         const float big = fbm(u, w, 3, 6, 281), mid = fbm(u, w, 12, 4, 282), fine = noise(u, w, 256, 283);
                         const float crack = 1 - box(0.0f, 0.035f, std::abs(fbm(u, w, 5, 4, 284) - 0.5f));
                         const float strata = 0.5f + 0.5f * std::sin((w * 6 + big * 2) * 6.2832f);
                         p.color = lerp(rgb8(92, 90, 86), rgb8(150, 146, 138), mid * 0.6f + strata * 0.25f + fine * 0.15f);
                         p.color = lerp(p.color, rgb8(110, 96, 78), box(0.6f, 0.8f, big) * 0.35f);
                         p.color = lerp(p.color, rgb8(40, 38, 36), crack * 0.8f);
                         p.height = big * 0.5f + mid * 0.35f + fine * 0.1f - crack * 0.35f;
                         p.rough = 0.82f + fine * 0.15f;
                         return p;
                     }, {}});
        v.push_back({"Forest Floor", 1.5, 1.5, 9.f, true, false,
                     [](float u, float w) {
                         // Fallen leaves over soil, a twig here and there.
                         const Cell c = worley(u, w, 14, 1.0f, 291, 1.8f);
                         const float leaf = box(0.04f, 0.3f, (c.d2 - c.d1) * 14);
                         const float shade = c.id / 255.f, g = fbm(u, w, 32, 3, 292);
                         static const Rgb tones[4] = {rgb8(120, 74, 34), rgb8(150, 104, 44), rgb8(92, 60, 36), rgb8(110, 100, 48)};
                         const float twig = box(0.0f, 0.012f, std::abs(frac(u * 3 + fbm(u, w, 4, 2, 293) * 1.5f) - 0.5f)) * box(0.62f, 0.7f, fbm(u, w, 6, 2, 294));
                         Pixel p;
                         p.color = lerp(rgb8(46, 34, 24), lerp(tones[c.id & 3], rgb8(60, 44, 28), shade * 0.5f + g * 0.2f), leaf);
                         p.color = lerp(p.color, rgb8(74, 58, 40), twig);
                         p.height = leaf * (0.5f + shade * 0.3f) + twig * 0.4f + g * 0.1f;
                         p.rough = 0.9f;
                         return p;
                     }, {}});
        v.push_back({"Tree Bark", 0.8, 1.2, 14.f, true, false,
                     [](float u, float w) {
                         // Ridges running up the trunk, split by deep fissures that wander.
                         const float warp = fbm(u, w, 4, 4, 301);
                         const float x = u * 9 + warp * 1.6f;
                         const float ridge = std::pow(std::abs(std::sin(x * 3.14159f)), 0.6f);
                         const float plates = box(0.3f, 0.6f, fbm(u, w, 16, 3, 302));
                         const float g = noise(u, w, 256, 303);
                         Pixel p;
                         p.color = lerp(rgb8(44, 34, 26), lerp(rgb8(96, 80, 64), rgb8(132, 118, 100), plates * 0.6f + g * 0.4f), ridge);
                         p.color = lerp(p.color, rgb8(86, 98, 62), box(0.7f, 0.85f, fbm(u, w, 6, 3, 304)) * 0.3f * ridge);
                         p.height = ridge * (0.6f + plates * 0.3f) + g * 0.08f;
                         p.rough = 0.9f + g * 0.1f;
                         return p;
                     }, {}});
        v.push_back({"Leaves", 1.0, 1.0, 8.f, true, false,
                     [](float u, float w) {
                         // A canopy's leaves, overlapping, dark gaps between them.
                         const Cell c = worley(u, w, 10, 1.0f, 311, 1.6f);
                         const float leaf = box(0.03f, 0.25f, (c.d2 - c.d1) * 10), shade = c.id / 255.f;
                         const float vein = box(0.0f, 0.02f, std::abs(frac(u * 10 + 0.5f) - 0.5f)) * leaf;
                         Pixel p;
                         p.color = lerp(rgb8(16, 32, 12), lerp(rgb8(46, 96, 30), rgb8(96, 140, 46), shade), leaf);
                         p.color = lerp(p.color, rgb8(120, 160, 70), vein * 0.4f);
                         p.height = leaf * (0.6f + shade * 0.4f);
                         p.rough = mixf(0.95f, 0.55f, leaf);
                         return p;
                     }, {}});
        v.push_back({"Snow", 2.0, 2.0, 3.f, false, false,
                     [](float u, float w) {
                         Pixel p;
                         const float drift = fbm(u, w, 4, 5, 321), fine = noise(u, w, 384, 322);
                         p.color = lerp(rgb8(206, 216, 230), rgb8(246, 248, 252), drift * 0.7f + fine * 0.3f);
                         p.height = drift * 0.8f + fine * 0.1f;
                         p.rough = box(0.97f, 0.995f, fine) > 0.5f ? 0.2f : 0.7f;   // (sparkles)
                         return p;
                     }, {}});
        v.push_back({"Ice", 2.0, 2.0, 2.f, false, false,
                     [](float u, float w) {
                         Pixel p;
                         const float big = fbm(u, w, 4, 4, 331);
                         const Cell c = worley(u, w, 6, 1.0f, 332);
                         const float crack = 1 - box(0.0f, 0.015f, c.d2 - c.d1);
                         p.color = lerp(rgb8(150, 190, 210), rgb8(210, 232, 242), big);
                         p.color = lerp(p.color, rgb8(236, 246, 250), crack * 0.7f);
                         p.height = 0.5f + big * 0.1f - crack * 0.2f;
                         p.rough = 0.06f + crack * 0.3f;
                         return p;
                     },
                     [](Material& m) { m.opacity = 0.85f; }});
        v.push_back({"Water", 3.0, 3.0, 3.f, false, false,
                     [](float u, float w) {
                         Pixel p;
                         const float wave = fbm(u, w, 6, 4, 341), ripple = 0.5f + 0.5f * std::sin((u * 7 + w * 4 + wave * 3) * 6.2832f);
                         p.color = lerp(rgb8(22, 62, 84), rgb8(46, 102, 124), wave * 0.6f + ripple * 0.2f);
                         p.height = wave * 0.7f + ripple * 0.3f;
                         p.rough = 0.04f;
                         return p;
                     },
                     [](Material& m) {
                         m.opacity = 0.7f;
                         m.maps[MapOcclusion] = MaterialMap();
                     }});
        // Surfaces: the pictures of one of the above (or of an architectural one), and what the surface makes of a
        // face besides (Material.h, SurfaceSpec): relief, layers (moss), grass, strewn things, tiles that do not repeat.
        auto surfaced = [&](const char* from, const char* name, std::function<void(SurfaceSpec&)> make) {
            const Spec* src = nullptr;
            for (const Spec& e : v)
                if (std::string(e.name) == from) src = &e;
            for (const Spec& e : specs())
                if (!src && std::string(e.name) == from) src = &e;
            if (!src) return;
            Spec c = *src;
            c.name = name;
            auto before = src->tweak;
            c.tweak = [before, make](Material& m) {
                if (before) before(m);
                make(m.surface);
            };
            v.push_back(c);
        };
        // (what grows or lies on them, grass, tufts, moss, stones: surfaces of their own, painted over them with the
        // Surface Painter: io/SurfaceLibrary)
        surfaced("Grass", "Meadow", [&](SurfaceSpec& s) { s.vary = true, s.varySeed = 7, s.varyTint = 0.35, s.varyScale = 9; });
        surfaced("Dry Grass", "Steppe", [&](SurfaceSpec& s) { s.vary = true, s.varySeed = 4, s.varyTint = 0.4, s.varyScale = 12; });
        surfaced("Stone Wall", "Cobblestone", [&](SurfaceSpec& s) {   // the stones of its own Height map, really raised
            s.relief = 0.06, s.midlevel = 0.5, s.detail = 0.12, s.pattern = SurfaceSpec::HeightMap, s.seed = 5;
            s.vary = true, s.varySeed = 2, s.varyTint = 0.2, s.varyScale = 4;
        });
        surfaced("Rock", "Rocky Ground", [&](SurfaceSpec& s) {
            s.relief = 0.18, s.midlevel = 0.4, s.detail = 0.15, s.pattern = SurfaceSpec::Noise, s.patternScale = 1.5, s.seed = 9;
            s.vary = true, s.varySeed = 3, s.varyTint = 0.25, s.varyScale = 6;
        });
        surfaced("Sand", "Rippled Sand", [&](SurfaceSpec& s) {
            s.relief = 0.025, s.midlevel = 0.5, s.detail = 0.08, s.pattern = SurfaceSpec::Ripples, s.patternScale = 0.45, s.seed = 2;
            s.vary = true, s.varySeed = 8, s.varyTint = 0.2, s.varyScale = 5;
        });
        surfaced("Forest Floor", "Varied Forest Floor", [&](SurfaceSpec& s) { s.vary = true, s.varySeed = 6, s.varyTint = 0.3, s.varyScale = 5; });
        return v;
    }();
    return all;
}

struct Slot {
    std::once_flag once;
    Material material;
};
std::vector<Slot>& allSlots() {
    static std::vector<Slot> s(specs().size());
    return s;
}
std::vector<Slot>& natureSlots() {
    static std::vector<Slot> s(natureSpecs().size());
    return s;
}

} // namespace

int architecturalMaterialCount() { return (int)specs().size(); }
std::string architecturalMaterialName(int index) { return specs()[index].name; }

const Material& architecturalMaterial(int index) {
    Slot& slot = allSlots()[index];
    std::call_once(slot.once, [&] { build(specs()[index], slot.material); });
    return slot.material;
}

int natureMaterialCount() { return (int)natureSpecs().size(); }
std::string natureMaterialName(int index) { return natureSpecs()[index].name; }

const Material& natureMaterial(int index) {
    Slot& slot = natureSlots()[index];
    std::call_once(slot.once, [&] { build(natureSpecs()[index], slot.material); });
    return slot.material;
}

void prepareArchitecturalMaterials() {
    static std::once_flag started;
    std::call_once(started, [] {
        for (int i = 0; i < architecturalMaterialCount(); ++i) QThreadPool::globalInstance()->start([i] { architecturalMaterial(i); });
        for (int i = 0; i < natureMaterialCount(); ++i) QThreadPool::globalInstance()->start([i] { natureMaterial(i); });
    });
}

} // namespace forma
