// SPDX-License-Identifier: AGPL-3.0-or-later
#include "WeightTool.h"
#include "Viewport.h"

#include <QKeyEvent>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <unordered_map>

namespace forma {

double WeightTool::radius = 40;
double WeightTool::strength = 0.35;

QString WeightTool::status() const {
    if (vp_->activeBone() == kNone || vp_->activeBone() >= (Id)vp_->doc().state.activeSkeleton().bones.size())
        return QStringLiteral("Pick a bone first (Window > Bones, or click one with the Bone tool, or Alt+click the model).");
    return QStringLiteral("Drag over the model to give it to \"%1\" (red: all of it); Ctrl+drag takes it off, Shift+drag smooths, Alt+click picks a bone. "
                          "[ ] the brush's size.")
        .arg(QString::fromStdString(vp_->doc().state.activeSkeleton().bones[vp_->activeBone()].name));
}

void WeightTool::activate() {
    // the heat map while painting (the style before it comes back after)
    RenderStyle& st = doc().style;
    if (st.faceStyle != RenderStyle::BoneWeights) previousStyle_ = st.faceStyle, st.faceStyle = RenderStyle::BoneWeights;
    showVcb();
    doc().notifyChanged();
}

void WeightTool::deactivate() {
    if (stroking_) doc().commitOp(), stroking_ = false;
    RenderStyle& st = doc().style;
    if (previousStyle_ >= 0 && st.faceStyle == RenderStyle::BoneWeights) st.faceStyle = (RenderStyle::FaceStyle)previousStyle_;
    previousStyle_ = -1;
    doc().notifyChanged();
}

void WeightTool::showVcb() { setVcb(QStringLiteral("%1px, %2").arg(int(std::round(radius))).arg(strength, 0, 'g', 2)); }

QCursor WeightTool::cursor() const { return Qt::CrossCursor; }

int WeightTool::dab(double x, double y, int mode) {
    const Id bone = vp_->activeBone();
    Skeleton& sk = doc().state.activeSkeleton();
    const Mesh& m = doc().state.activeMesh();
    if (bone == kNone || bone >= (Id)sk.bones.size() || !sk.bones[bone].alive) return 0;
    // the vertices under the brush (as the view shows them; those facing away from it left out), and how near the middle
    std::vector<std::pair<Id, float>> under;
    const Camera& cam = vp_->camera();
    for (Id v = 0; v < (Id)m.vertices.size(); ++v) {
        if (!m.vertices[v].alive) continue;
        double sx, sy;
        if (!vp_->camera().project(m.vertices[v].p, sx, sy)) continue;
        const double d = std::hypot(sx - x, sy - y);
        if (d > radius) continue;
        bool facing = false, any = false;   // (one of its faces turned to the eye)
        for (Id e : m.vertexEdges(v))
            for (Id f : m.edgeFaces(e)) {
                if (!m.faces[f].alive) continue;
                any = true;
                const Vec3 toEye = cam.perspective ? cam.eye - m.vertices[v].p : cam.forward() * -1.0;
                facing = facing || m.faces[f].normal.dot(toEye) > 0;
            }
        if (any && !facing && !doc().style.xray) continue;
        const double k = 1 - d / radius;
        under.push_back({v, float(k * k * (3 - 2 * k))});   // (smooth falloff)
    }
    if (under.empty()) return 0;
    auto weightOf = [&](Id v) {
        if (const VertexWeights* w = sk.weightsOf(v))
            for (int i = 0; i < 4; ++i)
                if (w->bone[i] == bone) return w->weight[i];
        return 0.0f;
    };
    std::unordered_map<Id, float> target;
    if (mode == 0) {   // smooth: the mean of each vertex's neighbours (by its edges)
        for (const auto& [v, k] : under) {
            float sum = weightOf(v);
            int n = 1;
            for (Id e : m.vertexEdges(v)) {
                const Edge& E = m.edges[e];
                if (!E.alive) continue;
                sum += weightOf(E.v[0] == v ? E.v[1] : E.v[0]), ++n;
            }
            target[v] = sum / float(n);
        }
    }
    int changed = 0;
    for (const auto& [v, k] : under) {
        const float cur = weightOf(v), goal = mode > 0 ? 1.0f : mode < 0 ? 0.0f : target[v];
        const float nw = std::clamp(cur + (goal - cur) * float(strength) * k, 0.0f, 1.0f);
        if (std::fabs(nw - cur) < 1e-4f) continue;
        sk.setWeight(v, bone, nw < 0.002f ? 0.0f : nw);
        ++changed;
    }
    return changed;
}

void WeightTool::mousePress(const MouseEvent& e) {
    if (e.button != Qt::LeftButton) return;
    mouseX_ = e.x, mouseY_ = e.y;
    if (e.alt()) {   // the bone that pulls the vertex under the cursor most: picked
        const Skeleton& sk = doc().state.activeSkeleton();
        const Mesh& m = doc().state.activeMesh();
        double best = 1e18;
        Id bestV = kNone;
        for (Id v = 0; v < (Id)m.vertices.size(); ++v) {
            double sx, sy;
            if (!m.vertices[v].alive || !vp_->camera().project(m.vertices[v].p, sx, sy)) continue;
            const double d = std::hypot(sx - e.x, sy - e.y);
            if (d < best) best = d, bestV = v;
        }
        if (bestV != kNone && best < 30)
            if (const VertexWeights* w = sk.weightsOf(bestV)) {
                vp_->setActiveBone(w->bone[0]);
                emit vp_->boneChosen(w->bone[0]);
            }
        refreshStatus();
        update();
        return;
    }
    mode_ = e.ctrl() ? -1 : e.shift() ? 0 : 1;
    doc().beginOp(mode_ > 0 ? "Paint Weights" : mode_ < 0 ? "Take Weights Off" : "Smooth Weights");
    stroking_ = true;
    dab(e.x, e.y, mode_);
    lastX_ = e.x, lastY_ = e.y;
    doc().notifyChanged();
    update();
}

void WeightTool::mouseMove(const MouseEvent& e) {
    mouseX_ = e.x, mouseY_ = e.y;
    if (stroking_ && std::hypot(e.x - lastX_, e.y - lastY_) > std::max(2.0, radius * 0.2)) {   // (dabs a fifth of the brush apart)
        dab(e.x, e.y, mode_);
        lastX_ = e.x, lastY_ = e.y;
        doc().notifyChanged();
    }
    update();
}

void WeightTool::mouseRelease(const MouseEvent& e) {
    if (e.button != Qt::LeftButton || !stroking_) return;
    stroking_ = false;
    doc().commitOp();
    doc().notifyChanged();
    update();
}

bool WeightTool::keyPress(QKeyEvent* e) {
    if (e->key() == Qt::Key_BracketLeft || e->key() == Qt::Key_BracketRight) {
        radius = std::clamp(radius * (e->key() == Qt::Key_BracketRight ? 1.2 : 1 / 1.2), 4.0, 600.0);
        showVcb();
        update();
        return true;
    }
    return Tool::keyPress(e);
}

bool WeightTool::wheel(double steps, Qt::KeyboardModifiers mods) {
    if (!(mods & Qt::ControlModifier)) return false;
    radius = std::clamp(radius * std::pow(1.15, steps), 4.0, 600.0);
    showVcb();
    update();
    return true;
}

bool WeightTool::vcbEnter(const QString& text) {
    // "60" or "60px": the size; "0.3": the strength; "60, 0.3": both
    bool any = false;
    for (QString part : text.split(',')) {
        part = part.trimmed();
        const bool px = part.endsWith(QStringLiteral("px"));
        if (px) part.chop(2);
        bool ok = false;
        const double v = part.toDouble(&ok);
        if (!ok) continue;
        if (px || v > 1) radius = std::clamp(v, 4.0, 600.0);
        else strength = std::clamp(v, 0.01, 1.0);
        any = true;
    }
    showVcb();
    update();
    return any;
}

void WeightTool::paintOverlay(QPainter& p) {
    if (mouseX_ < 0) return;
    p.setRenderHint(QPainter::Antialiasing);
    const QColor c = mode_ < 0 && stroking_ ? QColor(60, 140, 255) : stroking_ && mode_ == 0 ? QColor(60, 220, 120) : QColor(255, 90, 60);
    p.setPen(QPen(c, 2));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(QPointF(mouseX_, mouseY_), radius, radius);
    p.setPen(QPen(QColor(255, 255, 255, 160), 1, Qt::DashLine));
    p.drawEllipse(QPointF(mouseX_, mouseY_), radius * std::sqrt(strength), radius * std::sqrt(strength));
}

} // namespace forma
