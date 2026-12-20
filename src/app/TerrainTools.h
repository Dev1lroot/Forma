// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - Terraform tools: Mountain, Pit and Flatten sculpting brushes.
#pragma once

#include "Tool.h"
#include "core/Terrain.h"

#include <QElapsedTimer>
#include <QObject>

#include <memory>
#include <optional>

class QTimer;

namespace forma {

// Brush settings shared by the three Terraform tools (edited in the tray,
// remembered between sessions).
class TerrainSettings : public QObject {
    Q_OBJECT
public:
    static TerrainSettings& instance();
    const TerrainBrush& brush() const { return brush_; }
    void setBrush(const TerrainBrush& b);
    // The Surface Painter: the surface painted (its name: one of the model's, or the library's, added when painted),
    // how dense (0 .. 1 of what the surface says) and how big (times its own size).
    const QString& surface() const { return surface_; }
    double surfaceDensity() const { return surfDensity_; }
    double surfaceScale() const { return surfScale_; }
    void setSurface(const QString& name, double density, double scale);
    // The Water brush: how deep its floor is under the bank.
    double waterDepth() const { return waterDepth_; }
    void setWaterDepth(double d);
    // The Material Brush: paints the chosen material, or a colour of its own (graffiti), over the faces' masks.
    bool paintColour() const { return paintColour_; }
    const Color& paintColor() const { return paintColor_; }
    void setPaint(bool colour, const Color& c);

signals:
    void changed();

private:
    TerrainSettings();
    TerrainBrush brush_;
    QString surface_ = QStringLiteral("Meadow Grass");
    double surfDensity_ = 1, surfScale_ = 1, waterDepth_ = 1.5;
    bool paintColour_ = false;
    Color paintColor_ = Color::rgb8(220, 40, 40);
};

bool isTerrainTool(ToolId id);

// Press and hold on a surface: Mountain raises it, Pit sinks it and Flatten
// levels it to the height under the cursor where the stroke started. The
// brush follows the cursor while the button is held.
class TerrainTool : public Tool {
public:
    TerrainTool(Viewport* vp, ToolId id);
    ~TerrainTool() override;
    ToolId id() const override { return id_; }
    QString status() const override;
    QString vcbLabel() const override { return QStringLiteral("Radius"); }
    void reset() override;
    bool busy() const override { return stroke_.has_value(); }
    void mousePress(const MouseEvent& e) override;
    void mouseMove(const MouseEvent& e) override;
    void mouseRelease(const MouseEvent& e) override;
    bool keyPress(QKeyEvent* e) override;
    bool keyRelease(QKeyEvent* e) override;
    bool vcbEnter(const QString& text) override;
    bool wheel(double steps, Qt::KeyboardModifiers mods) override;
    void buildPreview(Preview& pv) override;

private:
    TerrainMode mode() const;
    bool surfaceAt(double x, double y, Vec3& p, Id& face, Vec3& toViewer);
    void tick();
    void applyElapsed();
    // Brush direction: the surface normal, or the vertical axis while Shift is held.
    Vec3 brushDirection() const { return vertical_ ? terrainVertical(surfaceNormal_) : surfaceNormal_; }
    void setVertical(bool on);
    // The surface painted (added to the model from the library first, if it isn't in it): inside the stroke's op.
    Id surfaceForStroke();

    ToolId id_;
    std::optional<TerrainStroke> stroke_;
    std::unique_ptr<QTimer> timer_;
    QElapsedTimer clock_;
    double applied_ = 0; // seconds of brushing applied in this stroke
    // Brush under the cursor.
    bool onSurface_ = false;
    Vec3 center_, surfaceNormal_ = Vec3(0, 0, 1);
    bool vertical_ = false; // Shift: brush along the vertical axis only
    bool erasing_ = false;  // Surface Painter: Ctrl held when the stroke began
    Id strokeSurface_ = kNone;
    std::vector<Vec3> swept_;   // where the stroke went (to plant, or to fill with water, when it ends)
};

} // namespace forma
