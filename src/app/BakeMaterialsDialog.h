// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - Bake Materials' choices: how detailed the pictures are, and for each thing the surfaces make (relief,
// strewn things, grass layers) whether it becomes faces in the file or stays live (made again when the model is
// opened). What each choice costs is shown as it is made: the file's megabytes, the triangles made when opened.
#pragma once

#include "render/MaterialBake.h"

#include <QDialog>

class QComboBox;
class QDoubleSpinBox;
class QLabel;

namespace forma {

class BakeMaterialsDialog : public QDialog {
public:
    // est: bakeMaterials' estimate (estimateOnly), counted at estimatedAt texels a metre
    BakeMaterialsDialog(const MaterialBakeReport::Estimate& est, double estimatedAt, QWidget* parent = nullptr);
    MaterialBakeSettings settings() const;

private:
    void update();
    MaterialBakeReport::Estimate est_;
    double at_;
    QDoubleSpinBox* texels_ = nullptr;
    QComboBox *relief_ = nullptr, *things_ = nullptr, *layers_ = nullptr;
    QLabel *pictures_ = nullptr, *reliefCost_ = nullptr, *thingsCost_ = nullptr, *layersCost_ = nullptr, *total_ = nullptr;
};

} // namespace forma
