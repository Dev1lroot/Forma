// SPDX-License-Identifier: GPL-3.0-or-later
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

Skeleton& BoneTool::sk() { return doc().state.skeleton; }

QString BoneTool::status() const {
    if (moving_.bone != kNone)
        return QStringLiteral("Click where it goes, or type a distance or <x,y,z>. Arrow keys or X/Y/Z lock an axis, Shift the inference. Esc puts it back.");
    if (chain_)
        return QStringLiteral("Click the bone's tail, or type its length. Each click goes on with the next bone of the chain; Esc, Enter, a double-click "
                              "or a click on a bone's point ends it (that point is picked up to move).");
    return QStringLiteral("Click a bone's head, then its tail. Click or drag a bone's points (or its body) to move them, any time after; "
                          "Shift+click a tail to go on from it; Ctrl+click a bone to remove it.");
}

QString BoneTool::vcbLabel() const { return chain_ ? QStringLiteral("Length") : QStringLiteral("Distance"); }

void BoneTool::reset() {
    if (moving_.bone != kNone) {   // Esc while moving: put back
        doc().cancelOp();
        moving_ = {};
        dragging_ = false;
        clearLocks();
        doc().notifyChanged();
        refreshStatus();
        update();
        return;
    }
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

BoneTool::Part BoneTool::partAt(double x, double y) const {
    const Skeleton& s = const_cast<BoneTool*>(this)->sk();
    Part best;
    double bestD = 14;
    for (Id b = 0; b < (Id)s.bones.size(); ++b) {   // the grips first: the nearest within 14 px
        if (!s.bones[b].alive) continue;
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
        if (!s.bones[b].alive) continue;
        double ax, ay, bx, by;
        if (!vp_->camera().project(vp_->doc().boneHead(b), ax, ay) || !vp_->camera().project(vp_->doc().boneTail(b), bx, by)) continue;
        const double dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
        const double t = l2 > 1e-12 ? std::clamp(((x - ax) * dx + (y - ay) * dy) / l2, 0.0, 1.0) : 0.0;
        const double d = std::hypot(ax + dx * t - x, ay + dy * t - y);
        if (d < bestD) bestD = d, best = {b, 2};
    }
    return best;
}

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

void BoneTool::pick(const Part& p, const MouseEvent& e) {
    const Bone& b = sk().bones[p.bone];
    doc().beginOp(p.part == 2 ? "Move Bone" : p.part == 0 ? "Move Bone Head" : "Move Bone Tail");
    moving_ = p;
    origHead_ = b.head, origTail_ = b.tail;
    origPoint_ = p.part == 1 ? b.tail : p.part == 0 ? b.head : (b.head + b.tail) * 0.5;
    // the points that move: this one (both, for its body), and every other bone's joined there, so none come apart
    joined_.clear();
    for (int k = 0; k < 2; ++k) {
        if (p.part != 2 && p.part != k) continue;
        const Vec3 at = k ? b.tail : b.head;
        for (const auto& [ob, ok] : sk().pointsAt(at, 1e-6)) joined_.push_back({ob, ok, at});
    }
    dragging_ = true;
    travelled_ = false;
    pressX_ = e.x, pressY_ = e.y;
    clearLocks();
    choose(p.bone);
    refreshStatus();
}

void BoneTool::place(const MouseEvent& e) {
    if (moving_.bone == kNone) return;
    const InferenceResult r = inferPoint(e, origPoint_);
    const Vec3 d = r.p - origPoint_;
    for (const auto& [ob, k, at] : joined_) (k ? sk().bones[ob].tail : sk().bones[ob].head) = at + d;
    setVcb(fmtLen(d.length()));
    doc().notifyChanged();
}

void BoneTool::finishMove() {
    if (moving_.bone == kNone) return;
    doc().commitOp();
    moving_ = {};
    clearLocks();
    doc().notifyChanged();
    refreshStatus();
}

void BoneTool::mousePress(const MouseEvent& e) {
    if (e.button != Qt::LeftButton) return;
    lastMouse_ = e;
    if (moving_.bone != kNone) {   // click-move-click: the second click places it
        place(e);
        finishMove();
    } else if (chain_) {
        // on a bone's point already there: the chain ends, and that point is picked up (to put it right); on the
        // chain's own last point: the chain ends. Else the next bone of the chain
        const Part p = partAt(e.x, e.y);
        const bool onPoint = p.bone != kNone && p.part != 2;
        const Vec3 at = onPoint ? (p.part ? sk().bones[p.bone].tail : sk().bones[p.bone].head) : Vec3();
        if (onPoint && at.nearlyEquals(head_)) reset();
        else if (onPoint && !e.shift()) chain_ = false, parent_ = kNone, setVcb(QString()), pick(p, e);
        else addBone(inferPoint(e, head_).p);
    } else if (const Part p = partAt(e.x, e.y); p.bone != kNone) {
        if (e.ctrl()) {
            doc().beginOp("Remove Bone");
            sk().remove(p.bone);
            doc().commitOp();
            doc().notifyChanged();
            choose(kNone);
        } else if (e.shift() && p.part == 1) {   // on from its tail: a child
            head_ = sk().bones[p.bone].tail;
            parent_ = p.bone;
            chain_ = true;
            choose(p.bone);
        } else {
            pick(p, e);
        }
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
    if (moving_.bone != kNone) place(e);
    else if (chain_) setVcb(fmtLen((inferPoint(e, head_).p - head_).length())), hot_ = partAt(e.x, e.y);
    else {
        inferPoint(e, std::nullopt);
        hot_ = partAt(e.x, e.y);
    }
    update();
}

void BoneTool::mouseRelease(const MouseEvent& e) {
    if (e.button != Qt::LeftButton) return;
    travelled_ = travelled_ || std::hypot(e.x - pressX_, e.y - pressY_) > 6;
    if (dragging_ && travelled_) {
        if (moving_.bone != kNone) place(e), finishMove();             // dragged: put down where it was let go
        else if (chain_ && parent_ == kNone) addBone(inferPoint(e, head_).p);   // a bone drawn by dragging
    }
    dragging_ = false;   // (released where pressed: it follows the mouse till the next click)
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
    const bool r = Tool::keyPress(e);
    if (moving_.bone != kNone) place(lastMouse_);   // (an axis lock applies at once)
    return r;
}

bool BoneTool::vcbEnter(const QString& text) {
    Vec3 c;
    bool rel = false;
    if (chain_) {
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
    if (moving_.bone == kNone) return false;
    Bone& b = sk().bones[moving_.bone];
    Vec3 d;
    if (coords(text, doc().units, c, rel)) d = rel ? c : c - origPoint_;
    else {
        double len;
        const Vec3 now = moving_.part == 1 ? b.tail : moving_.part == 0 ? b.head : (b.head + b.tail) * 0.5;
        const Vec3 dir = now - origPoint_;
        if (!parseLen(text, len) || dir.length() < kTol) return false;
        d = dir.normalized() * len;
    }
    (void)b;
    for (const auto& [ob, k, at] : joined_) (k ? sk().bones[ob].tail : sk().bones[ob].head) = at + d;
    finishMove();
    update();
    return true;
}

void BoneTool::buildPreview(Preview& pv) {
    using MK = Preview::MarkerKind;
    const Skeleton& s = sk();
    for (Id b = 0; b < (Id)s.bones.size(); ++b) {   // every bone's grips (the view draws the bones themselves)
        if (!s.bones[b].alive) continue;
        for (int k = 0; k < 2; ++k) {
            const bool hot = (hot_.bone == b && hot_.part == k) || (moving_.bone == b && (moving_.part == k || moving_.part == 2));
            pv.markers.push_back({k ? s.bones[b].tail : s.bones[b].head, hot ? MK::GripHot : MK::Grip});
        }
        if (hot_.bone == b && hot_.part == 2 && moving_.bone == kNone) pv.line(s.bones[b].head, s.bones[b].tail, kBoneHot, 4.0f);
    }
    if (moving_.bone != kNone) {   // how far it moved, in the colour of the axis it follows
        const Bone& b = s.bones[moving_.bone];
        const Vec3 now = moving_.part == 1 ? b.tail : moving_.part == 0 ? b.head : (b.head + b.tail) * 0.5;
        if (!now.nearlyEquals(origPoint_)) pv.line(origPoint_, now, hasLock() ? lockColor() : lineColor(origPoint_, now), 2.0f, Dash::Dashed);
    }
    if (chain_) {   // the bone being drawn
        pv.line(head_, inf_.p, hasLock() ? lockColor() : kBone, 3.0f);
        pv.markers.push_back({head_, MK::GripHot});
        if (parent_ != kNone && parent_ < (Id)s.bones.size()) pv.line(s.bones[parent_].tail, head_, kBone, 1.0f, Dash::Dotted);
    }
    if (chain_ || moving_.bone != kNone || hot_.bone == kNone) engine().addPreview(inf_, pv);
}

} // namespace forma
