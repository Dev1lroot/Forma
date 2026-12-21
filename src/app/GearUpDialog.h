// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - Draw > Mechanical > Make Gears from Selected (core/GearAdapt.h).
#pragma once

#include "core/Document.h"

#include <QString>

class QWidget;

namespace forma {
using namespace animus;

class Viewport;

// The dialog for the selected components: a tooth size and a depth, the gears shown in the model as they will be
// (and turning, with "Try it"), the engineering settings one click away. Makes them as one Undo step when
// accepted; `said` tells what was done. False when cancelled or when the selection holds nothing to make
// gears of (a message then says why and what to select).
bool makeGearsDialog(QWidget* parent, Document& doc, Viewport* vp, QString* said);

} // namespace forma
