// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - renders thumbnails and checks shaders without any window.
#pragma once

#include "core/Document.h"
#include "render/Camera.h"
#include "render/Gpu.h"

#include <QImage>
#include <QObject>

#include <memory>

class QOffscreenSurface;
class QOpenGLContext;

namespace forma {

class Renderer;

// How Materia (and anything else that wants it) shows a material: on what, turned how, in front of what.
struct MaterialView {
    enum Shape { Sphere, Cube, Plane, Cylinder };
    enum Backdrop { Studio, Dark, Checker, Sky };
    Shape shape = Sphere;
    Backdrop backdrop = Studio;
    double yaw = 0, pitch = 0;   // the shape turned (degrees), the light staying where it is
    double tiles = 2;            // tiles of texture around the sphere and cylinder, across the cube's sides and the plane
    bool shadows = false;
};

class OffscreenRenderer : public QObject {
    Q_OBJECT
public:
    // The shared instance; it frees its GL objects when the application quits.
    static OffscreenRenderer& instance();
    ~OffscreenRenderer() override;

    // A ball with the material on it (null image if no GPU is available).
    QImage materialBall(const Material& m, int size);
    // The same ball with nothing behind it: ARGB, see-through round it (and through glass), for file previews.
    QImage materialSphere(const Material& m, int size);
    // The model seen from a three-quarter view.
    QImage modelThumbnail(const ModelState& state, int size);
    // The model seen from eye towards target, with its own style (sky, sun, shadows) when given.
    QImage modelView(const ModelState& state, const Vec3& eye, const Vec3& target, int size, const RenderStyle* style = nullptr);
    // The model as a view shows it (its eye, its field of view, its shape: size the longer side), drawn with that
    // style, without the axes, guides and hidden things: the picture a saved file keeps.
    QImage modelSeen(const ModelState& state, const Camera& seen, const RenderStyle& style, int size);
    // The material on a shape with real texture coordinates (procedural graphs need them), size x size.
    QImage materialPreview(const Material& m, int size, const MaterialView& view);
    // The last render drew a shader that uses _Time: render again to see it move.
    bool animated() const { return animated_; }
    bool compileShader(const std::string& source, QString* log);
    // Its renderer (null if no GPU is available), its OpenGL context made current when it is OpenGL's: for work done
    // on the GPU without a window (Bake Materials).
    Renderer* glRenderer() { return ensure() ? renderer_.get() : nullptr; }

private:
    OffscreenRenderer();
    bool ensure();
    QImage renderDocument(Document& doc, const Camera& cam, int size);
    // backdrop: a checker behind what light passes through; background: the colour behind it (else the usual);
    // plain: one shade (Monochrome), the same whatever is round it
    QImage ball(const Material& m, int size, bool backdrop, const Color* background, bool plain);
    void shutdown();

    void release();   // (an OpenGL context made current no longer)

    std::unique_ptr<QOffscreenSurface> surface_;   // OpenGL (no Vulkan): its context
    std::unique_ptr<QOpenGLContext> context_;
    std::unique_ptr<gpu::Device> device_;
    std::unique_ptr<Renderer> renderer_;
    gpu::Texture color_, depth_;   // what a picture is drawn into (twice its size: smoothed down)
    int targetSize_ = 0;
    bool failed_ = false;
    bool animated_ = false;
};

} // namespace forma
