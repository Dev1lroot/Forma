// SPDX-License-Identifier: AGPL-3.0-or-later
#include "BoneTool.h"
#include "Viewport.h"

#include <QKeyEvent>
#include <QRegularExpression>

#include <cmath>

namespace forma {

namespace {
const Color kBone = Color::rgb8(40, 170, 240), kBoneHot = Color::rgb8(255, 160, 0);

// "<dx,dy,dz>" (relative) or "[x,y,z]" (absolute)
bool coords(const QString& text, const Units& units, Vec3& out, bool& relative) {
    const QString t = text.trimmed();
    if (t.size() < 2) return false;
    if (t.startsWith('<') && t.endsWith('>')) relative = true;
    else if (t.startsWith('[') && t.endsWith(']')) relative = false;
    else return false;
    const QStringList parts = t.mid(1, t.size() - 2).split(QRegularExpression("[;,]"));
    if (parts.size() != 3) return false;
    for (int i = 0; i < 3; ++i) {
        double v;
        if (!units.parseLength(parts[i].toStdString(), v)) return false;
        out[i] = v;
    }
    return true;
}
} // namespace

Skeleton& BoneTool::sk() { return doc().state.activeSkeleton(); }

QString BoneTool::status() const {
    if (chain_)
        return QStringLiteral("Click the bone's tail, or type its length or <x,y,z>. Each click goes on with the next bone of the chain; "
                              "Esc, Enter or a double-click ends it.");
    return QStringLiteral("Click a bone's head, then its tail (or drag). Click a bone's point to add a bone from there; Ctrl+click a bone "
                          "to remove it. Move and Rotate move bones.");
}

QString BoneTool::vcbLabel() const { return QStringLiteral("Length"); }

void BoneTool::reset() {
    chain_ = false;
    parent_ = kNone;
    dragging_ = false;
    clearLocks();
    setVcb(QString());
    refreshStatus();
    update();
}

void BoneTool::activate() {
    if (doc().posing()) doc().exitPose();
}

void BoneTool::choose(Id bone) {
    vp_->setActiveBone(bone);
    emit vp_->boneChosen(bone);
}

BoneTool::Part BoneTool::partAt(double x, double y, bool withLocked) const {
    const Skeleton& s = const_cast<BoneTool*>(this)->sk();
    auto skip = [&](Id b) { return !s.bones[b].alive || s.bones[b].hidden || (s.bones[b].locked && !withLocked); };
    Part best;
    double bestD = 14;
    for (Id b = 0; b < (Id)s.bones.size(); ++b) {   // the points first: the nearest within 14 px
        if (skip(b)) continue;
        for (int k = 0; k < 2; ++k) {
            double sx, sy;
            if (!vp_->camera().project(k ? vp_->doc().boneTail(b) : vp_->doc().boneHead(b), sx, sy)) continue;
            const double d = std::hypot(sx - x, sy - y);
            if (d < bestD) bestD = d, best = {b, k};
        }
    }
    if (best.bone != kNone) return best;
    bestD = 6;
    for (Id b = 0; b < (Id)s.bones.size(); ++b) {   // else the body: within 6 px of it
        if (skip(b)) continue;
        double ax, ay, bx, by;
        if (!vp_->camera().project(vp_->doc().boneHead(b), ax, ay) || !vp_->camera().project(vp_->doc().boneTail(b), bx, by)) continue;
        const double dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
        const double t = l2 > 1e-12 ? std::clamp(((x - ax) * dx + (y - ay) * dy) / l2, 0.0, 1.0) : 0.0;
        const double d = std::hypot(ax + dx * t - x, ay + dy * t - y);
        if (d < bestD) bestD = d, best = {b, 2};
    }
    return best;
}

Vec3 BoneTool::pointOf(const Part& p) { return p.part ? sk().bones[p.bone].tail : sk().bones[p.bone].head; }

void BoneTool::addBone(const Vec3& tail) {
    if ((tail - head_).length() < kTol) return;
    Bone b;
    b.name = parent_ != kNone && parent_ < (Id)sk().bones.size() ? sk().bones[parent_].name : "bone";
    b.parent = parent_;
    b.head = head_;
    b.tail = tail;
    doc().beginOp("Add Bone");
    const Id id = sk().add(b);
    doc().commitOp();
    doc().notifyChanged();
    choose(id);
    // the chain goes on from its tail
    head_ = tail;
    parent_ = id;
    clearLocks();
    setVcb(QString());
}

void BoneTool::mousePress(const MouseEvent& e) {
    if (e.button != Qt::LeftButton) return;
    lastMouse_ = e;
    const Part p = partAt(e.x, e.y, true);
    const bool onPoint = p.bone != kNone && p.part != 2;
    if (chain_) {
        // the chain's own last point: it ends. A bone's point: the tail goes right there. Else where it infers
        if (onPoint && pointOf(p).nearlyEquals(head_)) reset();
        else addBone(onPoint ? pointOf(p) : inferPoint(e, head_).p);
    } else if (p.bone != kNone && e.ctrl()) {
        doc().beginOp("Remove Bone");
        sk().remove(p.bone);
        doc().commitOp();
        doc().notifyChanged();
        choose(kNone);
    } else if (onPoint) {
        // a new bone from there: off a tail it hangs from that bone, off a head from that bone's parent (a branch)
        head_ = pointOf(p);
        parent_ = p.part == 1 ? p.bone : sk().bones[p.bone].parent;
        chain_ = true;
        choose(p.bone);
    } else if (p.bone != kNone) {
        choose(p.bone);
    } else {
        head_ = inferPoint(e, std::nullopt).p;
        parent_ = kNone;
        chain_ = true;
        dragging_ = true, travelled_ = false;
        pressX_ = e.x, pressY_ = e.y;
    }
    refreshStatus();
    update();
}

void BoneTool::mouseMove(const MouseEvent& e) {
    lastMouse_ = e;
    if (dragging_) travelled_ = travelled_ || std::hypot(e.x - pressX_, e.y - pressY_) > 6;
    hot_ = partAt(e.x, e.y, true);
    if (chain_) setVcb(fmtLen((inferPoint(e, head_).p - head_).length()));
    else inferPoint(e, std::nullopt);
    update();
}

void BoneTool::mouseRelease(const MouseEvent& e) {
    if (e.button != Qt::LeftButton) return;
    travelled_ = travelled_ || std::hypot(e.x - pressX_, e.y - pressY_) > 6;
    if (dragging_ && travelled_ && chain_ && parent_ == kNone) {   // a bone drawn by dragging
        const Part p = partAt(e.x, e.y, true);
        addBone(p.bone != kNone && p.part != 2 ? pointOf(p) : inferPoint(e, head_).p);
    }
    dragging_ = false;
    update();
}

void BoneTool::mouseDoubleClick(const MouseEvent&) {
    if (chain_) reset();
}

bool BoneTool::keyPress(QKeyEvent* e) {
    if (chain_ && (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter)) {
        reset();
        return true;
    }
    return Tool::keyPress(e);
}

bool BoneTool::vcbEnter(const QString& text) {
    if (!chain_) return false;
    Vec3 c;
    bool rel = false;
    if (coords(text, doc().units, c, rel)) {
        addBone(rel ? head_ + c : c);
        return true;
    }
    double len;
    if (!parseLen(text, len) || std::fabs(len) < kTol) return false;
    Vec3 dir = inf_.p - head_;
    if (dir.length() < kTol) dir = lockDir_ ? *lockDir_ : Vec3(0, 0, 1);
    addBone(head_ + dir.normalized() * len);
    return true;
}

void BoneTool::buildPreview(Preview& pv) {
    using MK = Preview::MarkerKind;
    const Skeleton& s = sk();
    for (Id b = 0; b < (Id)s.bones.size(); ++b) {   // every bone's points, to start from (the view draws the bones themselves)
        if (!s.bones[b].alive || s.bones[b].hidden) continue;
        for (int k = 0; k < 2; ++k) {
            const bool hot = hot_.bone == b && hot_.part == k;
            pv.markers.push_back({k ? s.bones[b].tail : s.bones[b].head, hot ? MK::GripHot : MK::Grip});
        }
        if (hot_.bone == b && hot_.part == 2 && !chain_) pv.line(s.bones[b].head, s.bones[b].tail, kBoneHot, 4.0f);
    }
    if (chain_) {   // the bone being drawn
        const bool snap = hot_.bone != kNone && hot_.part != 2;
        const Vec3 to = snap ? (hot_.part ? s.bones[hot_.bone].tail : s.bones[hot_.bone].head) : inf_.p;
        pv.line(head_, to, hasLock() ? lockColor() : kBone, 3.0f);
        pv.markers.push_back({head_, MK::GripHot});
        if (parent_ != kNone && parent_ < (Id)s.bones.size() && !s.bones[parent_].tail.nearlyEquals(head_))
            pv.line(s.bones[parent_].tail, head_, kBone, 1.0f, Dash::Dotted);
    }
    if (chain_ || hot_.bone == kNone) engine().addPreview(inf_, pv);
}

} // namespace forma
