// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - the Weight Paint tool: paints how much the picked bone pulls the loose geometry's vertices (Skeleton.h
// VertexWeights), seen as a heat map (the Bone Weight Paint style, turned on while the tool is used).
//
//   drag                     paints the picked bone's weight on, towards 1 (red)
//   Ctrl+drag                takes it off, towards 0 (blue)
//   Shift+drag               smooths: each vertex towards the mean of those around it
//   Alt+click                picks the bone that pulls the vertex under the cursor most
//   [ ] or the wheel+Ctrl    the brush's size; type a size (px) or a strength (e.g. 0.3) in the box
// The bone painted is the Bones panel's picked one (or the Bone tool's last); each stroke is one undo step.
#pragma once

#include "Tool.h"

namespace forma {

class WeightTool : public Tool {
public:
    using Tool::Tool;
    ToolId id() const override { return ToolId::WeightPaint; }
    QString status() const override;
    QString vcbLabel() const override { return QStringLiteral("Size, strength"); }
    void activate() override;
    void deactivate() override;
    bool busy() const override { return stroking_; }
    void mousePress(const MouseEvent& e) override;
    void mouseMove(const MouseEvent& e) override;
    void mouseRelease(const MouseEvent& e) override;
    bool keyPress(QKeyEvent* e) override;
    bool wheel(double steps, Qt::KeyboardModifiers mods) override;
    bool vcbEnter(const QString& text) override;
    void paintOverlay(QPainter& p) override;
    QCursor cursor() const override;

    static double radius;     // pixels
    static double strength;   // 0..1 per dab

    // one dab at (x, y): mode 1 on, -1 off, 0 smooth. Returns the vertices it changed (for tests)
    int dab(double x, double y, int mode);

private:
    void showVcb();
    bool stroking_ = false;
    int mode_ = 1;
    double lastX_ = -1e9, lastY_ = -1e9, mouseX_ = -1, mouseY_ = -1;
    int previousStyle_ = -1;
};

} // namespace forma
