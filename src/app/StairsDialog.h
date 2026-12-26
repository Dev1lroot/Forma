// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - the stairs dialog (Draw > Stairs): stairs from scratch by a building standard, or in the place of a ramp.
#pragma once

#include "core/Stairs.h"

#include <optional>

class QWidget;

namespace forma {
using namespace animus;

class ShapeView;

// Asks what stairs to make (remembering the last), shown in `view` meanwhile, at `at`. With `ramp`: stairs in its
// place, `keepRamp` whether it stays. False when cancelled.
bool stairsDialog(QWidget* parent, StairParams& out, ShapeView* view, const Vec3& spot, const RampShape* ramp = nullptr, bool* keepRamp = nullptr);
// Where stairs with their start at `spot` go: the middle of the first step's edge there.
Mat4 stairsAt(const StairParams& p, const Vec3& spot);

} // namespace forma
