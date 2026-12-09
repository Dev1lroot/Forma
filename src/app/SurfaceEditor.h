// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - editing a surface (the Surface Painter's): its name, its colour, and its list of what it strews (grass,
// tufts, pebbles, rocks: made live) and plants (a generator plugin's kinds: trees, bushes, boulders, crystals; or a
// component of the model, or a model file), each as dense and as big as wanted, turned at random or exactly about
// each axis.
#pragma once

#include "core/Document.h"
#include "core/Material.h"

class QWidget;

namespace forma {

// A dialog over `parent` editing `surface` (a surfaceOnly material); `model`'s components may be planted. A model
// file chosen is left as a prop naming "file:" and its path (SurfacePlanting.h: importSurfaceModels brings it in).
// False: cancelled (it is left as it was).
bool editSurface(QWidget* parent, Material& surface, const ModelState& model);

} // namespace forma
