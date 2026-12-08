// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - editing a surface (the Surface Painter's): its name, its colour, and its list of what it strews (grass,
// tufts, pebbles, rocks: made live) and plants (a generator plugin's kinds: trees, bushes, boulders, crystals), each
// as dense and as big as wanted.
#pragma once

#include "core/Material.h"

class QWidget;

namespace forma {

// A dialog over `parent` editing `surface` (a surfaceOnly material). False: cancelled (it is left as it was).
bool editSurface(QWidget* parent, Material& surface);

} // namespace forma
