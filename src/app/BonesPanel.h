// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - the Bones panel: a skeleton for the model (core/Skeleton.h).
//
// The bone picked (in the view, or in the Hierarchy, where the bone tree is) is
// named, parented and placed here (head and tail, roll); bones are added here too;
// the selected component instances are bound to a bone (they follow it as
// rigid parts) and the loose geometry can be weighted to the nearest bones.
// "Avatar Bones" lays out the bones a Spatia avatar is driven by: a head and
// two hands, where the model's head and hands are (or a default height).
// A pose slider turns the picked bone to try the binding out; the pose is not
// kept in the model.
#pragma once

#include "core/Document.h"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;

namespace forma {

class Viewport;

class BonesPanel : public QWidget {
    Q_OBJECT
public:
    BonesPanel(Document* doc, Viewport* vp, QWidget* parent = nullptr);
    void refresh();          // after the document changed
    void selectionChanged(); // the bind buttons follow what is selected
    Id currentBone() const;

private:
    void rebuild();
    void showBone();
    void pickBone(Id b);     // the view's picked bone (the Hierarchy and this panel follow it)
    void addBone();
    void removeBone();
    void addAvatarBones();
    void bindSelection(bool bind);
    void autoWeights();
    void edited();           // a field of the picked bone changed
    void posePreview(int degrees);

    Document* doc_;
    Viewport* vp_;
    QLabel* picked_;
    QLineEdit* name_;
    QComboBox* parent_;
    QDoubleSpinBox* head_[3];
    QDoubleSpinBox* tail_[3];
    QDoubleSpinBox* roll_;
    QCheckBox* swings_;
    QDoubleSpinBox *stiffness_, *damping_, *gravity_;
    QPushButton *add_, *remove_, *avatar_, *bind_, *unbind_, *weights_;
    QCheckBox* show_;
    QSlider* pose_;
    QLabel* info_;
    bool updating_ = false;
    ModelState poseBase_;    // the model before the pose slider moved it
    bool posing_ = false;
};

} // namespace forma
