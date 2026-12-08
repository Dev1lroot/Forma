// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - Bake Materials: what the materials show and make, worked out once and kept as plain geometry and pictures,
// so nothing of it is worked out again when the model is drawn (in Forma, and in Spatia on every player's GPU).
//
//  * Every face side with a material that has anything to work out (a picture, maps, a shader or node graph, a
//    surface, painted materials over it) gets a chart on a page: one combined set of pictures (colour, normal,
//    roughness, metallic, occlusion, emission, opacity) of everything that lay on it, the painted layers and the
//    variation included. A page is one material ("Baked 1" ...); each side gets an explicit texture mapping onto
//    its chart. Faces whose default projection shares an axis (a sculpted terrain) share one chart: no seams.
//  * Relief becomes real faces (the cut and moved triangles, soft and smooth inside, hard where the edge was).
//  * Things strewn on a surface become faces too, with a plain copy of their material; grass layers become stacked
//    faces in a component of their own (not colliding), each layer with a cut-out picture of one tile.
// Painted weights are gone afterwards (they are in the pictures); materials nothing uses any more are dropped. One
// undo step undoes it all.
#pragma once

#include "core/Document.h"

#include <functional>
#include <string>

namespace forma {

struct MaterialBakeSettings {
    double texelsPerMeter = 32;   // the pages' detail
    int maxPage = 4096;           // pixels across a page at most (more pages when it does not fit)
    int padding = 4;              // pixels round each chart (filled from its edge: no seams in mipmaps)
    int layerTile = 1024;         // pixels across one texture tile of a baked layer
    // What the surfaces make, each: faces in the file (true), or kept live: made again whenever the model is opened
    // (from a surface-only copy of its material painted where it was; next to nothing in the file). Things and
    // layers stand on the relief: kept live, it keeps them live too.
    bool reliefFaces = true, thingFaces = true, layerFaces = true;
    bool estimateOnly = false;    // count what it would make (MaterialBakeReport's estimate), change nothing
};

struct MaterialBakeReport {
    int meshes = 0, sides = 0, charts = 0, pages = 0, pageSize = 0, layerMaterials = 0;
    size_t reliefTriangles = 0, thingTriangles = 0, layerTriangles = 0;
    int droppedMaterials = 0, liveMaterials = 0;
    bool truncated = false;
    // the estimate (estimateOnly): what each part would be. Its triangles as faces in the file, or made when the
    // model is opened (layers kept live over relief made faces grow on every relief triangle); the pictures' texels
    struct Estimate {
        size_t relief = 0, things = 0, layers = 0, layersOnFacedRelief = 0;
        int layerMaterials = 0;          // layer tile pictures, baked layers
        double texels = 0;               // the charts' at settings' texelsPerMeter (scales with its square)
        bool shadows = false;            // the model has baked shadows (baked again: a chart a face)
        bool hasRelief = false;
    } estimate;
    std::string text() const;
};

// What a part costs in the file, bytes (rough: measured on the lobby): a baked page's pictures, a face (with its
// shadow chart when shadows are baked), a layer's tile picture.
struct MaterialBakeCost {
    int pages = 0, pageSize = 0;
    double pictures = 0, relief = 0, things = 0, layers = 0;
    static MaterialBakeCost of(const MaterialBakeReport::Estimate& e, double texelsPerMeter, double estimatedAt, int maxPage = 4096);
};

// Bakes the model's materials into it (none open for editing). False, and why, when it cannot (no OpenGL, nothing
// to bake). progress (0 .. 1) stops it by returning false.
bool bakeMaterials(ModelState& st, const RenderStyle& style, const MaterialBakeSettings& s, MaterialBakeReport* report = nullptr,
                   std::string* error = nullptr, const std::function<bool(double)>& progress = {});

} // namespace forma
