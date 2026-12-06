// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - ready-made architectural materials with generated PBR maps.
#pragma once

#include "core/Material.h"

#include <string>
#include <vector>

namespace forma {

int architecturalMaterialCount();
std::string architecturalMaterialName(int index);
// The material, with its maps generated on first use (a fraction of a second).
// Safe from any thread; the same object comes back every time.
const Material& architecturalMaterial(int index);
// Nature: grass, soil, sand, gravel, rock, bark, leaves, snow, water ... (the same, their maps generated too).
int natureMaterialCount();
std::string natureMaterialName(int index);
const Material& natureMaterial(int index);
// Starts generating them all (both kinds) in the background.
void prepareArchitecturalMaterials();

} // namespace forma
