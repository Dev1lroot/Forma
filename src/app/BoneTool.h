// SPDX-License-Identifier: GPL-3.0-or-later
// Forma - the Bone tool: places bones and moves their parts with the same
// point control as the 3D Curve's anchors.
//
//   click, click             a bone: its head, then its tail (or type its length); each
//                            click after makes the next bone of the chain, hanging from
//                            the one before. Esc, Enter, a double-click or a click on a
//                            bone's point ends the chain (the point clicked is picked up).
//   drag a grip              a bone's head or tail moves (or click it, move, click); the
//                            inference, the axis locks (arrows, X/Y/Z) and typed <x,y,z>
//                            or a distance work as for any point
//   drag a bone's body       the whole bone moves
//   Shift+click a tail       a new bone from there, hanging from that one
//   Ctrl+click a bone        it is removed (its children hang from its parent)
// The bone clicked is the Bones panel's picked one too.
#pragma once

#include "Tool.h"
#include "core/Skeleton.h"

#include <tuple>
#include <vector>

namespace forma {

class BoneTool : public Tool {
public:
    using Tool::Tool;
    ToolId id() const override { return ToolId::Bone; }
    QString status() const override;
    QString vcbLabel() const override;
    void reset() override;
    void activate() override;   // (bones are put right at rest: Pose Mode is left)
    bool busy() const override { return chain_ || moving_.bone != kNone; }
    void mousePress(const MouseEvent& e) override;
    void mouseMove(const MouseEvent& e) override;
    void mouseRelease(const MouseEvent& e) override;
    void mouseDoubleClick(const MouseEvent& e) override;
    bool keyPress(QKeyEvent* e) override;
    bool vcbEnter(const QString& text) override;
    void buildPreview(Preview& pv) override;

    // what is under (x, y): a bone and which part of it (0 head, 1 tail, 2 its body), or bone kNone
    struct Part {
        Id bone = kNone;
        int part = 0;
    };
    Part partAt(double x, double y) const;

private:
    Skeleton& sk();
    void addBone(const Vec3& tail);
    void pick(const Part& p, const MouseEvent& e);
    void place(const MouseEvent& e);   // the part being moved, where the mouse infers
    void finishMove();
    void choose(Id bone);

    bool chain_ = false;     // a bone's head placed: the next click is its tail
    Vec3 head_;
    Id parent_ = kNone;
    Part moving_, hot_;
    Vec3 origHead_, origTail_, origPoint_;   // (the moving bone before it moved)
    std::vector<std::tuple<Id, int, Vec3>> joined_;   // every bone point moving with it (joined there), where it was
    bool dragging_ = false, travelled_ = false;
    double pressX_ = 0, pressY_ = 0;
};

} // namespace forma
