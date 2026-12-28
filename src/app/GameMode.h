// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - Game Mode: place a character on the model, then walk around in a
// separate window (WASD + mouse).
//
// The game window is its own process working on a snapshot of the model. On
// Wayland that process runs through XWayland, because a Wayland client cannot
// warp the pointer: mouse look needs an endless relative motion, which XWayland
// provides for a hidden cursor on every common compositor.
#pragma once

#include "Tool.h"
#include "core/Walker.h"
#include "io/EntityScript.h"
#include "render/Camera.h"
#include "render/Renderer.h"

#include <QElapsedTimer>
#include "GpuWidget.h"
#include <QPoint>

#include <algorithm>
#include <cmath>
#include <memory>
#include <set>

namespace forma {

// The player's (viewer's) settings for Game Mode: kept in the app's settings ("game/player/..."), set in
// Properties while the Game Mode tool is in hand, read by the game window when it starts.
struct PlayerSettings {
    WalkerParams walker;      // height, eye height, width, speeds, jump, step, slope
    double fovDegrees = 60;   // field of view, vertical
    double mouseSensitivity = 1; // x the default turn per pixel
    // Jump height (m) <-> the walker's take-off speed.
    double jumpHeight() const { return walker.jumpSpeed * walker.jumpSpeed / (2 * walker.gravity); }
    void setJumpHeight(double h) { walker.jumpSpeed = std::sqrt(2 * walker.gravity * std::max(0.0, h)); }
    static PlayerSettings load();
    void save() const;
    static void reset();
};

class PlaceCharacterTool : public Tool {
public:
    explicit PlaceCharacterTool(Viewport* vp) : Tool(vp) {}
    ToolId id() const override { return ToolId::PlaceCharacter; }
    QString status() const override;
    void mouseMove(const MouseEvent& e) override;
    void mousePress(const MouseEvent& e) override;
    void buildPreview(Preview& pv) override;

private:
    bool spotUnder(const MouseEvent& e, Vec3& feet);
    bool hasSpot_ = false;
    Vec3 spot_;
};

class GameWindow : public GpuWidget {
    Q_OBJECT
public:
    explicit GameWindow(QWidget* parent = nullptr);
    ~GameWindow() override;

    // Loads a saved model and places the character (busy: a window saying how it goes, the file read on a thread of
    // its own meanwhile).
    bool load(const QString& path, const Vec3& feet, double yaw, QString* error = nullptr, class BusyWindow* busy = nullptr);
    Walker& walker() { return walker_; }
    const CollisionWorld& world() const { return world_; }
    const WalkerParams& walkerParams() const { return walker_.params(); }
    const Camera& camera() const { return camera_; } // as of the last frame
    bool mouseCaptured() const { return captured_; }
    // Runs the simulation with the keys currently held.
    void simulate(double seconds);
    EntityWorld* entities() const { return entities_.get(); }
    // The entity the character is looking at within reach, or -1.
    int aimedEntity() const;
    // Presses what the character looks at (E or a click).
    void useAimed();

protected:
    void renderReady() override;
    void drawFrame() override;
    void keyPressEvent(QKeyEvent* e) override;
    void keyReleaseEvent(QKeyEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void focusOutEvent(QFocusEvent* e) override;

private:
    enum Action { Forward, Back, Left, Right, Run, Jump, LookLeft, LookRight, LookUp, LookDown };
    static int actionOf(const QKeyEvent* e);
    void setCaptured(bool on);
    QPoint centre() const;

    Document doc_;
    CollisionWorld world_;
    std::unique_ptr<EntityWorld> entities_;
    PlayerSettings player_; // (before walker_: it is made with these)
    Walker walker_;
    Vec3 spawn_;
    double spawnYaw_ = 0;
    Camera camera_;
    double shadowRadius_ = 40.0;
    std::set<int> held_;
    QElapsedTimer clock_;
    // (F3: what a frame takes)
    struct Timed { int frames = 0; double all = 0, worst = 0, simulate = 0, draw = 0, hud = 0; } timed_;
    QString times_;
    bool showTimes_ = false;
    // Keep it smooth (F6), as Spatia's: what a graphics card can't keep up with is left out, a step at a time
    static constexpr int kEaseSteps = 5;
    void ease(RenderStyle& s) const;
    void setEased(int step);
    bool smooth_ = true, stalled_ = false;
    int eased_ = 0, slow_ = 0, quiet_ = 6;
    bool captured_ = false;
    bool canWarp_ = true;
    bool skipMotion_ = false;
    QPoint lastPos_;
};

// Runs the game window in this process (the `--game` command line). Returns the exit code.
int runGameWindow(const QString& path, const Vec3& feet, double yaw);

} // namespace forma
