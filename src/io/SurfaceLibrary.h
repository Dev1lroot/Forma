// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - the library of surfaces: what grows on the ground or lies on it, painted over any material with the
// Surface Painter (Terraform). A surface is a material that is only a surface (Material::surfaceOnly): it never takes
// the place of the texture under it, it only strews (grass, tufts, pebbles, stones: made live, as SurfaceGen makes
// them, in Forma and in Spatia) and plants (trees, bushes, boulders, crystals: SurfaceProp, made by the generator
// plugins and put down as components).
#pragma once

#include "core/Material.h"

#include <string>

namespace forma {

int surfaceLibraryCount();
std::string surfaceLibraryName(int index);
std::string surfaceLibraryDescription(int index);
// The library's surface (its pictures loaded on the first call).
Material surfaceLibraryMaterial(int index);
// By name; false when there is none.
bool surfaceLibraryMaterial(const std::string& name, Material& out);

} // namespace forma
