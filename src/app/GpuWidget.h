// SPDX-License-Identifier: AGPL-3.0-or-later
// A widget drawn by Animus' renderer: on Vulkan (a window of its own inside the widget, presented by its swapchain),
// or on OpenGL where there is no Vulkan (FORMA_RENDERER=opengl, or Vulkan failing). Without a screen (Qt's
// offscreen platform: thumbnails, tests) Vulkan draws with no window and the frame is read back.
//
// The widget keeps its own events: the surface it draws on takes no input, so the mouse and the keys reach it as
// they would any widget. What Qt paints over the model (markers, labels) is painted into a picture and drawn over
// the frame (overlayImage, Renderer::drawOverlay).
#pragma once

#include "render/Renderer.h"

#include <QImage>
#include <QString>
#include <QWidget>

#include <memory>

class QVulkanInstance;
class QWindow;

namespace forma {

class GpuWidget : public QWidget {
    Q_OBJECT
public:
    explicit GpuWidget(QWidget* parent = nullptr);
    ~GpuWidget() override;

    // a new frame asked for (instead of QWidget::update: the frame is the surface's)
    void update();
    bool renderOk() const { return renderer_.ready(); }
    QString renderError() const { return error_; }
    QString backendName() const;
    // a frame drawn now, as it is shown
    QImage grabFramebuffer();
    Renderer& renderer() { return renderer_; }
    const Renderer& renderer() const { return renderer_; }

signals:
    void frameSwapped();                     // (a frame shown: a game asks for the next)
    void renderFailed(const QString& log);

protected:
    // In the device's frame: draw with renderer() (render(), then drawOverlay()).
    virtual void drawFrame() = 0;
    // The renderer is made (or could not be: renderOk()).
    virtual void renderReady() {}
    // A transparent picture the size of the frame, for QPainter (its device pixel ratio set).
    // The same picture each frame, empty again: give it to showOverlay() when it is painted (its painter ended).
    QImage& overlayImage();
    void showOverlay();
    // The GPU's objects given back, while the device is there (a subclass's destructor, before its own go).
    void releaseGpu();

    void showEvent(QShowEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void paintEvent(QPaintEvent* e) override;

private:
    enum class Mode { None, VulkanWindow, VulkanReadback, OpenGL };
    friend class GpuSurfaceWindow;
    friend class GpuGLChild;
    void setUp();
    bool setUpVulkan(bool window);
    void setUpOpenGL();
    void renderNow();      // a frame, drawn and shown (Vulkan)
    void paintGL();        // (the OpenGL child's)
    void initGL();
    void ready(const QString& error);

    Mode mode_ = Mode::None;
    std::unique_ptr<gpu::Device> device_;
    Renderer renderer_;
    QString error_;
    QWindow* window_ = nullptr;          // Vulkan: the surface
    QWidget* container_ = nullptr;       // its place among the widgets
    QVulkanInstance* qvk_ = nullptr;
    class GpuGLChild* gl_ = nullptr;     // OpenGL
    QImage overlay_;                      // (overlayImage's)
    std::pair<int, int> overlayRows_{0, 0};   // its rows painted last, not emptied yet
    QImage readback_;                    // Vulkan without a window: the last frame
    bool drawing_ = false;
    bool pending_ = false;   // (a frame asked for, not drawn yet)
};

} // namespace forma
