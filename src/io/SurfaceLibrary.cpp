// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SurfaceLibrary.h"

#include "ArchMaterials.h"

#include <functional>
#include <vector>

namespace forma {

namespace {

struct Entry {
    const char* name;
    const char* description;
    const char* picture;   // the library material whose pictures colour its grass and stones ("": a plain colour)
    Color color;
    std::function<void(SurfaceSpec&)> make;
};

SurfaceScatter strew(int shape, double density, double lo, double hi, double sink, double clump, uint32_t seed, Color tint = Color(1, 1, 1)) {
    SurfaceScatter t;
    t.shape = shape, t.density = density, t.sizeMin = lo, t.sizeMax = hi, t.sink = sink, t.clump = clump, t.seed = seed, t.tint = tint;
    t.clumpScale = 4;
    return t;
}

SurfaceProp plant(const char* generator, const char* kind, double per100, double lo, double hi, int variants, uint32_t seed) {
    SurfaceProp p;
    p.generator = generator, p.kind = kind, p.density = per100, p.sizeMin = lo, p.sizeMax = hi, p.variants = variants, p.seed = seed;
    p.collides = p.generator == "Rock Generator";
    return p;
}

const std::vector<Entry>& entries() {
    static const std::vector<Entry> all = [] {
        using S = SurfaceScatter;
        std::vector<Entry> v;
        v.push_back({"Lawn", "Short, thick grass: a mown lawn", "Grass", Color::rgb8(96, 140, 60), [](SurfaceSpec& s) {
                         s.scatter.push_back(strew(S::Grass, 26, 0.05, 0.1, 0, 0, 101));
                     }});
        v.push_back({"Meadow Grass", "Grass a hand high, taller tufts in patches", "Grass", Color::rgb8(98, 140, 58), [](SurfaceSpec& s) {
                         s.scatter.push_back(strew(S::Grass, 14, 0.1, 0.2, 0, 0.2, 1));
                         s.scatter.push_back(strew(S::Tuft, 1.2, 0.2, 0.4, 0, 0.6, 3, Color(0.85f, 1.05f, 0.75f)));
                     }});
        v.push_back({"Tall Grass", "Knee-high grass and tall tufts, swaying in clumps", "Grass", Color::rgb8(104, 138, 56), [](SurfaceSpec& s) {
                         s.scatter.push_back(strew(S::Grass, 10, 0.4, 0.75, 0, 0.35, 11, Color(1.0f, 1.02f, 0.9f)));
                         s.scatter.push_back(strew(S::Tuft, 2.5, 0.55, 0.95, 0, 0.5, 12, Color(0.95f, 1.05f, 0.8f)));
                     }});
        v.push_back({"Dry Grass", "Pale steppe grass, a stone here and there", "Dry Grass", Color::rgb8(170, 150, 90), [](SurfaceSpec& s) {
                         s.scatter.push_back(strew(S::Grass, 10, 0.15, 0.35, 0, 0.5, 2, Color(1.05f, 1.0f, 0.85f)));
                         s.scatter.push_back(strew(S::Tuft, 0.8, 0.3, 0.55, 0, 0.7, 5, Color(1.1f, 1.0f, 0.8f)));
                         s.scatter.push_back(strew(S::Rock, 0.05, 0.15, 0.4, 0.4, 0.3, 6, Color(0.9f, 0.85f, 0.8f)));
                     }});
        v.push_back({"Reeds", "Tall tufts of reeds, for the edge of a pond", "Dry Grass", Color::rgb8(120, 130, 70), [](SurfaceSpec& s) {
                         s.scatter.push_back(strew(S::Tuft, 4, 0.9, 1.6, 0, 0.5, 21, Color(0.8f, 1.0f, 0.65f)));
                         s.scatter.push_back(strew(S::Grass, 6, 0.3, 0.6, 0, 0.4, 22, Color(0.85f, 1.0f, 0.7f)));
                     }});
        v.push_back({"Moss", "A thin, soft moss over the ground", "Moss", Color::rgb8(80, 110, 50), [](SurfaceSpec& s) {
                         s.layers = 6, s.layerHeight = 0.025, s.layerDensity = 140;
                     }});
        v.push_back({"Pebbles", "Small round pebbles strewn about", "Rock", Color::rgb8(150, 145, 138), [](SurfaceSpec& s) {
                         s.scatter.push_back(strew(S::Pebble, 10, 0.02, 0.07, 0.35, 0.5, 31, Color(0.8f, 0.78f, 0.75f)));
                     }});
        v.push_back({"Stones", "Broken stones and pebbles", "Rock", Color::rgb8(140, 135, 128), [](SurfaceSpec& s) {
                         s.scatter.push_back(strew(S::Rock, 0.6, 0.15, 0.5, 0.25, 0.6, 41));
                         s.scatter.push_back(strew(S::Pebble, 4, 0.03, 0.09, 0.3, 0.4, 42, Color(0.9f, 0.88f, 0.85f)));
                     }});
        v.push_back({"Boulders", "Boulders and clusters of rocks, mossy on top", "", Color(1, 1, 1), [](SurfaceSpec& s) {
                         s.props.push_back(plant("Rock Generator", "Boulder", 1.2, 0.6, 1.4, 5, 1));
                         s.props.push_back(plant("Rock Generator", "Rocks", 0.4, 0.7, 1.2, 3, 7));
                         s.props.push_back(plant("Rock Generator", "Stone", 4, 0.7, 1.5, 5, 13));
                     }});
        v.push_back({"Bushes", "Leafy bushes", "", Color(1, 1, 1), [](SurfaceSpec& s) {
                         s.props.push_back(plant("Tree Generator", "Bush", 8, 0.7, 1.4, 5, 1));
                     }});
        v.push_back({"Broadleaf Forest", "Broadleaf trees and birches, bushes under them, tufts on the ground", "Grass", Color::rgb8(90, 120, 55), [](SurfaceSpec& s) {
                         s.props.push_back(plant("Tree Generator", "Broadleaf", 2.5, 0.8, 1.3, 6, 1));
                         s.props.push_back(plant("Tree Generator", "Birch", 1.0, 0.85, 1.2, 4, 21));
                         s.props.push_back(plant("Tree Generator", "Bush", 3, 0.7, 1.3, 4, 41));
                         s.scatter.push_back(strew(S::Tuft, 1.5, 0.2, 0.45, 0, 0.6, 51, Color(0.85f, 1.0f, 0.75f)));
                     }});
        v.push_back({"Pine Forest", "Conifers, close together, a few bushes and stones", "Grass", Color::rgb8(84, 110, 54), [](SurfaceSpec& s) {
                         s.props.push_back(plant("Tree Generator", "Conifer", 4, 0.75, 1.3, 6, 3));
                         s.props.push_back(plant("Tree Generator", "Bush", 1.5, 0.6, 1.1, 3, 43));
                         s.props.push_back(plant("Rock Generator", "Stone", 0.4, 0.7, 1.4, 3, 17));
                         s.scatter.push_back(strew(S::Tuft, 0.3, 0.2, 0.4, 0, 0.6, 52, Color(0.8f, 0.95f, 0.7f)));
                     }});
        v.push_back({"Crystals", "Clusters of glowing crystals", "", Color(1, 1, 1), [](SurfaceSpec& s) {
                         s.props.push_back(plant("Crystal Generator", "Amethyst", 3, 0.8, 1.6, 4, 1));
                         s.props.push_back(plant("Crystal Generator", "Sapphire", 1, 0.8, 1.4, 3, 9));
                     }});
        return v;
    }();
    return all;
}

} // namespace

int surfaceLibraryCount() { return (int)entries().size(); }
std::string surfaceLibraryName(int index) { return index >= 0 && index < surfaceLibraryCount() ? entries()[index].name : std::string(); }
std::string surfaceLibraryDescription(int index) { return index >= 0 && index < surfaceLibraryCount() ? entries()[index].description : std::string(); }

Material surfaceLibraryMaterial(int index) {
    Material m;
    if (index < 0 || index >= surfaceLibraryCount()) return m;
    const Entry& e = entries()[index];
    if (*e.picture) {   // (the pictures of a library material: its grass coloured as its picture is)
        for (int i = 0; i < natureMaterialCount(); ++i)
            if (natureMaterialName(i) == e.picture) m = natureMaterial(i);
        for (int i = 0; i < architecturalMaterialCount() && m.name.empty(); ++i)
            if (architecturalMaterialName(i) == e.picture) m = architecturalMaterial(i);
    }
    if (m.name.empty()) m.color = e.color;
    m.name = e.name;
    m.surface = SurfaceSpec();
    e.make(m.surface);
    m.surfaceOnly = true;
    m.cutout = m.foliage = m.blend = false;
    return m;
}

bool surfaceLibraryMaterial(const std::string& name, Material& out) {
    for (int i = 0; i < surfaceLibraryCount(); ++i)
        if (entries()[i].name == name) return out = surfaceLibraryMaterial(i), true;
    return false;
}

} // namespace forma
