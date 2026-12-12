// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma plugin: SketchUp (.skp) files, read and written by OpenSKP.
//
// OpenSKP (https://github.com/iamahsanmehmood/openskp, MIT) is a third-party library; its authors
// reverse engineered the .skp format. This file only converts between OpenSKP's model and Forma's:
//   definitions (components and groups) -> component definitions, with their geometry
//   placements -> instances, nested as they were (a placement's matrix is relative to its parent)
//   the model's own geometry -> the loose geometry
//   faces with their holes, both sides' materials; edges soft, smooth or hidden; hidden faces and placements
//   materials: colour, opacity, texture image and its size
// Lengths: SketchUp keeps inches, Forma meters.
#pragma once

#include "core/Document.h"

#include <QString>
#include <QStringList>

namespace forma::skp {

// Adds the file's model to doc (its loose geometry to the mesh being edited).
bool importSkp(Document& doc, const QString& path, QStringList* messages);
// Writes the model as a .skp (SketchUp 2017 format, as OpenSKP writes it).
bool exportSkp(const Document& doc, const QString& path, QStringList* messages);

} // namespace forma::skp
