// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - the 3D modelling viewport (OpenGL widget hosting the tools).
#pragma once

#include "Inference.h"
#include "Tool.h"
#include "core/Document.h"
#include "render/Camera.h"
#include "render/Renderer.h"

#include <QColor>
#include <QOpenGLWidget>
#include <QPointF>
#include <cstdio>

#include <memory>

class QTimer;

namespace forma {

class Viewport : public QOpenGLWidget {
    Q_OBJECT
public:
    explicit Viewport(Document* doc, QWidget* parent = nullptr);
    ~Viewport() override;

    Document& doc() { return *doc_; }
    Camera& camera() { return camera_; }
    InferenceEngine& inference() { return *inference_; }
    Tool* tool() const { return tool_.get(); }
    ToolId toolId() const { return tool_ ? tool_->id() : ToolId::Select; }

    void setTool(ToolId id);
    void refreshToolStatus();
    void setVcbValue(const QString& v);
    void vcbEnter(const QString& text);
    void cameraChanged();
    void materialSampled() { emit materialPicked(); }
    void zoomExtents();
    void setStandardView(const Vec3& dir);
    void setPerspective(bool on);
    // What orbiting rotates around: the geometry under the cursor (falling back
    // to the selection, the model and the world origin), or the camera's own
    // target point.
    enum class OrbitPivot { Geometry, CameraTarget };
    OrbitPivot orbitPivot() const { return orbitPivot_; }
    void setOrbitPivot(OrbitPivot p) { orbitPivot_ = p; }
    Vec3 orbitPivotAt(double x, double y);
    void cancelTool();
    bool renderOk() const { return glOk_; }
    // Bones (Skeleton.h) drawn over the model, the one picked in the Bones panel highlighted.
    void setShowBones(bool on) { showBones_ = on; update(); }
    bool showBones() const { return showBones_; }
    void setActiveBone(Id b) {
        if (activeBone_ == b) return;
        activeBone_ = b;
        update();
        refreshToolStatus();   // (a tool that says which bone it works on says it again)
        emit activeBoneChanged(b);
    }
    // a view of its own name ("Top", "Front", "Left"): its name shown in its corner; parallel, and the middle
    // button pans it rather than orbits (it keeps looking the way it was set)
    void setFixedView(const QString& name, const Vec3& dir);
    QString viewName() const { return viewName_; }
    Id activeBone() const { return activeBone_; }
    QString glError() const { return glError_; }
    // Applies an image file as texture to the face under (x, y). Returns true if applied.
    bool dropImage(const QString& path, double x, double y, bool tile);
    // Places an image file as a textured rectangle (1 px = 1 mm) on the axis
    // plane that faces the camera most, centred under (x, y).
    bool addImagePlane(const QString& path, double x, double y);
    bool addImagePlane(Texture tex, const QString& name, double x, double y);
    // Moves the view to a camera placed in the world.
    void lookThrough(Id object);
    // A light or camera where the view looks from, aimed at what it looks at.
    SceneObject objectFromView(SceneObject::Kind kind) const;
    // Point on a surface under (x, y), or on the ground; false if neither is hit.
    bool surfacePointAt(double x, double y, Vec3& out);
    // Puts an instance of a prefab with its base centre at `at`, as one undo
    // step, and selects it. Returns the instance, kNone when it cannot be placed.
    Id placePrefab(const ModelState& prefab, const Vec3& at);
    // Applies a material (as if with the Paint Bucket) to what is under (x, y).
    bool dropMaterial(const Material& m, double x, double y, Qt::KeyboardModifiers mods);
    // What the browsers drag: a material as JSON, a prefab as its file path.
    static const char* materialMime() { return "application/x-forma-material"; }
    static const char* prefabMime() { return "application/x-forma-prefab"; }
    // The others in a LAN session (io/Session.h): where each one looks from, drawn over the view with their name.
    struct PeerMark {
        QString name;
        Vec3 eye, target;
        QColor color;
    };
    void setPeers(std::vector<PeerMark> peers) { peers_ = std::move(peers); update(); }

signals:
    void activated();                     // (clicked or focused: the view the menus act on)
    void painted();                       // (drawn again: the other views follow)
    void activeBoneChanged(forma::Id bone);
    void statusText(const QString& text);
    void boneChosen(Id bone);   // (the Bone tool picked one: the Bones panel follows)
    void vcbChanged(const QString& label, const QString& value);
    void toolChanged(forma::ToolId id);
    void materialPicked();
    void contextMenuAt(const QPoint& globalPos, forma::PickResult pick);
    void imageDropped(const QString& path);
    // Files dropped along with pictures that aren't pictures (models...): the window imports them.
    void filesDropped(const QStringList& paths);
    void glFailed(const QString& log);
    // Game Mode: where the character was placed and which way it looks (radians).
    void characterPlaced(const forma::Vec3& feet, double yaw);

protected:
    void initializeGL() override;
    void paintGL() override;
    void resizeGL(int w, int h) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void keyReleaseEvent(QKeyEvent* e) override;
    bool event(QEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragMoveEvent(QDragMoveEvent* e) override;
    void dropEvent(QDropEvent* e) override;
    void dragLeaveEvent(QDragLeaveEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void focusInEvent(QFocusEvent* e) override;

private:
    MouseEvent toEvent(QMouseEvent* e) const;
    void paintOverlay(QPainter& p, const Preview& pv);
    std::vector<PeerMark> peers_;
    void updateSceneBounds();

    Document* doc_;
    Camera camera_;
    Renderer renderer_;
    std::unique_ptr<InferenceEngine> inference_;
    std::unique_ptr<Tool> tool_;
    bool showBones_ = true;
    QString viewName_;
    bool lockOrbit_ = false;
    Id activeBone_ = kNone;
    bool glOk_ = false;
    QString glError_;

    // Temporary navigation with the middle mouse button.
    enum class Nav { None, Orbit, Pan };
    Nav nav_ = Nav::None;
    QPointF navLast_;
    Vec3 navGrab_, navPivot_;
    OrbitPivot orbitPivot_ = OrbitPivot::Geometry;
    bool navMoved_ = false;
    QPointF mousePos_;
    bool mouseInside_ = false;
    int dropHoverFace_ = -1;
    // Prefab being dragged over the view: its file and where it would land.
    QString dragPrefabPath_;
    std::unique_ptr<ModelState> dragPrefab_;
    bool dragPrefabHit_ = false;
    Vec3 dragPrefabAt_;
    QTimer* animTimer_ = nullptr; // repaints while a custom shader uses _Time
    QString vcbLabel_;
    QString vcbTyped_; // characters typed into the Measurements box from the viewport
    // X/Y/Z held down: which one, and for which tool (it may change meanwhile).
    int heldAxisArrow_ = 0;
    const Tool* heldAxisTool_ = nullptr;
    static int axisArrowForKey(int key);
    static int axisArrowFor(const QKeyEvent* e);
};

} // namespace forma
