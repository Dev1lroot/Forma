// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - Tools > Engineering: Simulate Mechanism (core/Mechanism.h) and Ballistics (core/Ballistics.h).
#pragma once

#include "core/Document.h"

#include <QString>

class QWidget;

namespace forma {
using namespace animus;

// The model's machine: its moving parts, springs, latches, screwed joints and motors in tables, run and drawn as
// curves, and put on the timeline if asked (one Undo step; `said` tells). What is set up is kept with the model.
void mechanismDialog(QWidget* parent, Document& doc, QString* said);
void ballisticsDialog(QWidget* parent);

} // namespace forma
