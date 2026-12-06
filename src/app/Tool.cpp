// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Tool.h"

#include "Icons.h"
#include "Viewport.h"

#include <QKeyEvent>

namespace forma {

Document& Tool::doc() { return vp_->doc(); }
Mesh& Tool::mesh() { return vp_->doc().mesh(); }
Camera& Tool::cam() { return vp_->camera(); }

Vec3 Tool::viewPlaneNormal() {
    Vec3 f = cam().forward();
    if (std::fabs(f.z) >= 0.25) return Vec3(0, 0, 1);
    return std::fabs(f.x) > std::fabs(f.y) ? Vec3(1, 0, 0) : Vec3(0, 1, 0);
}
InferenceEngine& Tool::engine() { return vp_->inference(); }
void Tool::update() { vp_->update(); }
void Tool::refreshStatus() { vp_->refreshToolStatus(); }
void Tool::setVcb(const QString& value) { vp_->setVcbValue(value); }
QCursor Tool::cursor() const { return Icons::toolCursor(id()); }

QString Tool::fmtLen(double m) const { return QString::fromStdString(vp_->doc().units.format(m)); }

bool Tool::parseLen(const QString& text, double& meters) const {
    return vp_->doc().units.parseLength(text.toStdString(), meters);
}

bool Tool::parseLen2(const QString& text, std::optional<double>& a, std::optional<double>& b) const {
    QString t = text;
    t.replace(';', '|');
    // "1,5m" is ambiguous with a decimal comma; a single comma between two
    // numbers is treated as a separator when both halves parse.
    QStringList parts = t.contains('|') ? t.split('|') : t.split(',');
    if (parts.size() == 1) {
        double v;
        if (!parseLen(parts[0], v)) return false;
        a = v;
        return true;
    }
    if (parts.size() != 2) return false;
    double v;
    if (!parts[0].trimmed().isEmpty()) {
        if (!parseLen(parts[0], v)) return false;
        a = v;
    }
    if (!parts[1].trimmed().isEmpty()) {
        if (!parseLen(parts[1], v)) return false;
        b = v;
    }
    return true;
}

void Tool::clearLocks() {
    lockDir_.reset();
    lockAxis_ = -1;
    shiftLock_ = false;
}

void Tool::holdAxis(int axis) {
    heldAxis_ = axis;
    mouseMove(lastMouse_);
    update();
}

Color Tool::lockColor() const {
    if (heldAxis_ >= 0) return Renderer::axisColor(heldAxis_);
    if (lockAxis_ >= 0) return Renderer::axisColor(lockAxis_);
    return Color::rgb8(220, 0, 220);
}

Color Tool::lineColor(const Vec3& a, const Vec3& b) const {
    // An axis forced with the arrow keys or X/Y/Z wins over every inference.
    if (forcedAxis() >= 0) return Renderer::axisColor(forcedAxis());
    Vec3 d = (b - a).normalized();
    // Square to the edge the line starts from: blue-green, over the axis colours.
    if (baseDir_ && (b - a).length() > kTol && std::fabs(d.dot(baseDir_->normalized())) < 1e-6) return InferenceEngine::squareColor();
    if (inf_.type == InferenceResult::Perpendicular && inf_.square && inf_.p.nearlyEquals(b)) return InferenceEngine::squareColor();
    if (inf_.type == InferenceResult::Perpendicular && inf_.p.nearlyEquals(b)) return Color::rgb8(220, 0, 220);
    for (int i = 0; i < 3; ++i)
        if (std::fabs(d[i]) > 1 - 1e-9) return Renderer::axisColor(i);
    if (lockDir_ && lockAxis_ < 0) return Color::rgb8(220, 0, 220);
    // Following the direction of existing geometry.
    if ((inf_.type == InferenceResult::AlongEdge || inf_.type == InferenceResult::Parallel || inf_.type == InferenceResult::Angle) &&
        inf_.p.nearlyEquals(b))
        return Color::rgb8(220, 0, 220);
    return Color::rgb8(0, 0, 0);
}

InferenceResult Tool::inferPoint(const MouseEvent& e, std::optional<Vec3> ref, std::optional<Plane> plane,
                                 const std::set<Id>* exclude, bool axes) {
    InferenceEngine::Options o;
    o.ref = ref;
    if (ref && heldAxis_ >= 0) {
        static const Vec3 axes[3] = {Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1)};
        o.lockDir = axes[heldAxis_];
        o.lockAxis = heldAxis_;
    } else if (ref && lockDir_) {
        o.lockDir = lockDir_;
        o.lockAxis = lockAxis_;
    }
    o.plane = plane;
    o.excludeVerts = exclude;
    o.axes = axes;
    if (ref && baseDir_) {
        o.baseDir = baseDir_;
        o.angleStepDeg = angleStep_ ? 5.0 : 0.0;
    }
    if (ref) o.squareDirs = squareDirs_;
    inf_ = engine().infer(e.x, e.y, o);
    // Length snapping: a free point moves along its direction from the
    // reference to the nearest whole step.
    if (ref && snapDistance_ && lengthSnappable(inf_)) {
        bool keep = true;
        if (inf_.type == InferenceResult::OnFace && inf_.face != kNone) // stays on the face only if ref is in its plane
            keep = mesh().facePlane(inf_.face).contains(*ref, kTol * 10);
        const Vec3 d = inf_.p - *ref;
        const double len = d.length();
        if (keep && len > kTol) {
            const double s = snapLen(len);
            if (s > kTol && std::fabs(s - len) > 1e-12) inf_.p = *ref + d * (s / len);
        }
    }
    return inf_;
}

double Tool::snapLen(double meters) { return doc().units.snapped(meters); }

bool Tool::lengthSnappable(const InferenceResult& r) {
    switch (r.type) {
    case InferenceResult::Free:
    case InferenceResult::Ground:
    case InferenceResult::AxisX:
    case InferenceResult::AxisY:
    case InferenceResult::AxisZ:
    case InferenceResult::Locked:
    case InferenceResult::OnPlane:
    case InferenceResult::OnFace:
    case InferenceResult::AlongEdge:
    case InferenceResult::Parallel:
    case InferenceResult::Perpendicular:
    case InferenceResult::Angle:
    case InferenceResult::FaceNormal: return true;
    default: return false;
    }
}

bool Tool::keyPress(QKeyEvent* e) {
    static const Vec3 axes[3] = {Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1)};
    auto toggleAxis = [&](int a) {
        if (lockAxis_ == a && !shiftLock_) {
            clearLocks();
        } else {
            lockDir_ = axes[a];
            lockAxis_ = a;
            shiftLock_ = false;
        }
        mouseMove(lastMouse_);
        update();
        return true;
    };
    switch (e->key()) {
    case Qt::Key_Right: return toggleAxis(0);
    case Qt::Key_Left: return toggleAxis(1);
    case Qt::Key_Up: return toggleAxis(2);
    case Qt::Key_Down:
        // Lock to the last inferred non-axis direction (parallel to an edge).
        if (lockDir_ && lockAxis_ < 0) clearLocks();
        else if (inf_.hasDir) {
            lockDir_ = inf_.dir;
            lockAxis_ = -1;
            for (int i = 0; i < 3; ++i)
                if (std::fabs(inf_.dir.dot(axes[i])) > 1 - 1e-9) lockAxis_ = i;
        }
        mouseMove(lastMouse_);
        update();
        return true;
    case Qt::Key_Shift:
        if (!e->isAutoRepeat() && !lockDir_ && inf_.hasDir) {
            lockDir_ = inf_.dir;
            lockAxis_ = -1;
            for (int i = 0; i < 3; ++i)
                if (std::fabs(inf_.dir.dot(axes[i])) > 1 - 1e-9) lockAxis_ = i;
            shiftLock_ = true;
            update();
        }
        return false;
    default: break;
    }
    return false;
}

bool Tool::keyRelease(QKeyEvent* e) {
    if (e->key() == Qt::Key_Shift && !e->isAutoRepeat() && shiftLock_) {
        clearLocks();
        mouseMove(lastMouse_);
        update();
    }
    return false;
}

} // namespace forma
