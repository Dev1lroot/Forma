// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - a gear's parameters kept with its component (ComponentDef::extra, JSON "formaGear"), so a later gear can be
// fitted to it, even after saving and opening the model again.
#pragma once

#include "core/MechParts.h"

#include <string>

namespace forma {
using namespace animus;

std::string withGearTag(const std::string& extra, const GearParams& p);
// Also reads the names Forma gives gears ("Spur Gear m1 z20", "Gear Rack m2 × 10"), for gears from before the tag.
bool gearFromComponent(const std::string& extra, const std::string& name, GearParams& out);

} // namespace forma
