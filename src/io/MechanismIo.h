// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - machines made of a model's components, simulated (core/Mechanism.h), and flights through the air
// (core/Ballistics.h), as JSON: for the command API and the dialogs. API.md describes the JSON.
//
// What the model knows is not asked for: a component's mass and inertia come from its solids, and gears, racks, worms
// and lead screws made in Forma mesh by themselves where they stand, with the play their distance gives them.
#pragma once

#include "core/Document.h"
#include "core/Mechanism.h"

#include <QJsonObject>
#include <QString>

#include <vector>

namespace forma {
using namespace animus;

struct MechanismSetup {
    Mechanism m;
    MechOptions o;
    struct Part {
        Id instance = kNone;   // (kNone: only a number, nothing in the model)
        Vec3 origin, dir;      // the axis, in the model
    };
    std::vector<Part> parts;   // by axis
    struct Mesh {
        QString kind;          // "gears", "worm", "screw"
        GearPairParams p;      // (gears)
        GearPairInfo info;
        bool selfLocking = false;
        double ratio = 0;      // the second's movement for one of the first's
    };
    std::vector<Mesh> meshes;  // by m.meshes
    QStringList notes;
};

bool mechanismFromJson(const ModelState& st, const QJsonObject& j, MechanismSetup& out, QString* error);
QJsonObject mechanismResult(const MechanismSetup& s, const MechResult& r);
// The run as keyframes, `slow` times slower than it was. The model must have no component open.
bool mechanismToTimeline(ModelState& st, const MechanismSetup& s, const MechResult& r, double slow, QString* error);
// How far apart the samples must be for that, at the timeline's frame rate.
double timelineSample(const ModelState& st, double slow);

// The machine kept with the model (saved with it).
QJsonObject modelMechanism(const ModelState& st);
void setModelMechanism(ModelState& st, const QJsonObject& j);   // (empty: none)

bool flightFromJson(const QJsonObject& j, QJsonObject& result, QString* error);
bool coilSpringFromJson(const QJsonObject& j, QJsonObject& result, QString* error);
bool boltedJointFromJson(const QJsonObject& j, QJsonObject& result, QString* error);

} // namespace forma
