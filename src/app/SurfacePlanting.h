// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - planting a surface's props (Material.h, SurfaceProp): trees, bushes, boulders, crystals, where the surface
// is painted, as dense as it is painted there and as big as its painted size says.
//
// A prop is planted the same way wherever and whenever it is asked: its places come from a grid of cells over the
// ground, each with its own hashed numbers (as SurfaceGen strews its things), so planting a patch again gives the
// same trees. What decides is the paint: painting more or erasing it, then planting again, plants or removes them.
// Each kind is made by its generator plugin (Draw > Nature) in a few variants, components every planted one shares
// (ComponentDef::extra keeps which: {"surfaceProp": "Tree Generator|Conifer|3001"}).
#pragma once

#include "core/Document.h"

#include <QString>

#include <vector>

namespace forma {

// One model file (.scena, .forma, .obj, a print file) read on its own as a prefab-shaped model (MainWindow.cpp).
bool loadModelPart(const QString& path, double printMetersPerUnit, ModelState& out, QString* err);

// A surface's props that name a model file ("file:" and its path, as the surface editor leaves them): each file
// brought in as a component (one already brought in is reused), the prop then naming that component. False: one
// could not be read (`err` says which); the others are done.
bool importSurfaceModels(Document& doc, Material& surface, QString* err);

struct PlantResult {
    int planted = 0, removed = 0;
    bool ok = true;
    QString error;   // (a generator missing ...: what was planted still is)
};

// The surface materials painted on `ground` that plant props.
std::vector<Id> plantingSurfaces(const Document& doc);
// Plants surface `surface`'s props over `ground` (the loose geometry, or the component open: world coordinates),
// within `radius` of any of `centres` (none: everywhere), the ones planted there before taken away first. Call it
// inside an operation (beginOp ... commitOp).
PlantResult plantSurface(Document& doc, Id surface, const Mesh& ground, const std::vector<Vec3>& centres = {}, double radius = 0);

// The water bodies (func_water) of the model: where the water is (its outline, round, in world XY) and how high.
struct WaterBody {
    Id instance = kNone;
    std::vector<Vec3> outline;
    double level = 0;
    bool contains(double x, double y) const;
};
std::vector<WaterBody> waterBodies(const Document& doc);
// Fills the hollow dug round `points` (world XY; the ground under `level` near them) with water `level` high: a
// func_water entity, a volume down under the ground it fills: walked into, swum in, seen under in Spatia. Joins a body of water at about the same
// level that it touches.
Id addWater(Document& doc, const Mesh& ground, const std::vector<Vec3>& points, double radius, double level);
// A body of water's shape: `outline` (XY, round) as its top at z = 0, straight sides `depth` down, a bottom; every
// face of `material`, seen from both sides
bool waterPrism(Mesh& m, const std::vector<Vec3>& outline, double depth, Id material);

} // namespace forma
