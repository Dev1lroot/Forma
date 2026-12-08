// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - pictures of files for the system's file previews (Dolphin, Nautilus, Thunar ...): `forma --thumbnail`.
// A .scena or .materia keeps one (thumbnail.png, made when it is saved); anything else Forma reads is drawn.
#pragma once

#include <QImage>
#include <QList>
#include <QString>

namespace forma {

// view: eye x y z, target x y z (a model drawn from there, with its own style; empty: the usual picture)
QImage fileThumbnail(const QString& path, int size, QString* error = nullptr, const QList<double>& view = {});
// From now on, .scena and .materia files saved keep a picture of themselves (NativeFormat's thumbnail makers).
void keepThumbnailsInFiles();

// The library's materials with a surface (ArchMaterials: Meadow, Cobblestone ...): each as a .materia, and a picture
// of a patch of ground made of it, into dir. How many written, or -1.
int writeSurfaceSamples(const QString& dir, int size = 900);

} // namespace forma
