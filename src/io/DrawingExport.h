// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - a 2D drawing (core/Drawing.h) written out or painted:
//   SVG  sheet-sized, in millimetres, the ISO 128 line widths, a class per line type
//   DXF  AutoCAD R12 ASCII (every CAD reads it): layers VISIBLE, HIDDEN (DASHED
//        linetype), DIMENSIONS, CENTER, FRAME, TITLEBLOCK, TEXT, FILL; units mm
//   PDF  vector, the sheet's paper size
//   PNG  a picture of it at a resolution
#pragma once

#include "core/Drawing.h"

#include <QByteArray>
#include <QImage>
#include <QString>
#include <QStringList>

#include <vector>

class QPainter;
class QRectF;

namespace forma {

enum class DrawingFormat { Svg, Dxf, Pdf, Png };

QByteArray drawingToSvg(const Drawing& d);
QByteArray drawingToDxf(const Drawing& d);
bool drawingToPdf(const Drawing& d, const QString& path, QString* error = nullptr);
QImage drawingToImage(const Drawing& d, double pixelsPerMm, bool white = true);
// Paints the sheet into target (kept in proportion, centred).
void paintDrawing(QPainter& p, const Drawing& d, const QRectF& target);

// Several sheets: PDF one page each (each its own paper size).
bool drawingsToPdf(const std::vector<Drawing>& sheets, const QString& path, QString* error = nullptr);
// Several sheets side by side, 20 mm apart, as one drawing (DXF keeps them in one file so).
Drawing sideBySide(const std::vector<Drawing>& sheets, double gapMm = 20);

// By the file's extension (.svg .dxf .pdf .png); false for another.
bool drawingFormatFor(const QString& path, DrawingFormat& f);
bool saveDrawing(const Drawing& d, const QString& path, QString* error = nullptr);
// Several sheets: one PDF with a page each, one DXF with them side by side, or (SVG, PNG) a file each, numbered
// "name-1.svg", "name-2.svg"... (one sheet: the path itself). `written` gets the files.
bool saveDrawings(const std::vector<Drawing>& sheets, const QString& path, QString* error = nullptr, QStringList* written = nullptr);
QString sheetFileName(const QString& path, int index, int count); // "name-2.svg" (count 1: path)

} // namespace forma
