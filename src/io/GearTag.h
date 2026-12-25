// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - a gear's parameters kept with its component (ComponentDef::extra, JSON "formaGear"), so a later gear can be
// fitted to it, even after saving and opening the model again.
#pragma once

#include "core/GearAdapt.h"
#include "core/MechParts.h"

#include <string>

namespace forma {
using namespace animus;

std::string withGearTag(const std::string& extra, const GearParams& p);
// Also reads the names Forma gives gears ("Spur Gear m1 z20", "Gear Rack m2 × 10"), for gears from before the tag.
bool gearFromComponent(const std::string& extra, const std::string& name, GearParams& out);

// The axis a round part made into a gear turns about, in its component's coordinates ("formaAxis"; other gears: Z).
struct PartAxis {
    Vec3 base, axis = Vec3(0, 0, 1);
};
PartAxis partAxis(const std::string& extra);
// A worm's or a lead screw's thread, in its component's size ("formaThread").
struct ThreadTag {
    double lead = 0;     // m a turn (a left-hand one: less than none)
    double radius = 0;   // m, its pitch line
    double flank = 20;   // degrees
    bool screw = false;  // a lead screw (else a worm)
};
bool threadFromComponent(const std::string& extra, ThreadTag& out);
// After applyGears: what each part became, kept with its component.
void tagGears(ModelState& st, const GearUpPlan& plan, const GearUpOptions& o);

} // namespace forma
