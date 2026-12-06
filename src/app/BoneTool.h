// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - the Bone tool: adds bones. It never moves them: that is the Move and
// Rotate tools' work (with the bones selected, or dragged from a bone's point).
//
//   click, click             a bone: its head, then its tail (or type its length or
//                            <x,y,z>); each click after makes the next bone of the chain,
//                            hanging from the one before. Esc, Enter, a double-click or a
//                            click on the chain's own last point ends the chain.
//   click a bone's point     a new bone starts there: from a tail it hangs from that bone,
//                            from a head it hangs from that bone's parent (a branch)
//   drag                     a bone from where the drag started to where it ends
//   click a bone's body      it is picked (the one the Bones panel edits)
//   Ctrl+click a bone        it is removed (its children hang from its parent)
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
    bool busy() const override { return chain_; }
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
    // (hidden bones are never found; locked ones only when `withLocked`: selecting passes them by)
    Part partAt(double x, double y, bool withLocked = false) const;

private:
    Skeleton& sk();
    void addBone(const Vec3& tail);
    Vec3 pointOf(const Part& p);
    void choose(Id bone);

    bool chain_ = false;     // a bone's head placed: the next click is its tail
    Vec3 head_;
    Id parent_ = kNone;
    Part hot_;
    bool dragging_ = false, travelled_ = false;
    double pressX_ = 0, pressY_ = 0;
};

} // namespace forma
