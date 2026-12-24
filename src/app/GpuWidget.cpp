// SPDX-License-Identifier: AGPL-3.0-or-later
#include "GpuWidget.h"

#include <QGuiApplication>
#include <QOpenGLContext>
#include <QOpenGLWidget>
#include <QPainter>
#include <QPlatformSurfaceEvent>
#include <QResizeEvent>
#include <QTimer>
#include <QWindow>
#include <QtGui/qtgui-config.h>
#if QT_CONFIG(vulkan)
#include <QVulkanInstance>
#endif

#include <cstring>

namespace forma {

// The Vulkan surface: a window inside the widget, which takes no input (the widget below it has it).
class GpuSurfaceWindow : public QWindow {
public:
    explicit GpuSurfaceWindow(GpuWidget* owner) : owner_(owner) {
#if QT_CONFIG(vulkan)
        setSurfaceType(QSurface::VulkanSurface);
#endif
        setFlags(flags() | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus);
    }

protected:
    bool event(QEvent* e) override {
        if (e->type() == QEvent::UpdateRequest) {
            owner_->renderNow();
            return true;
        }
        // (Qt destroys the surface when the widget moves to another parent, and makes another: the swapchain on it
        // given up first, the new one taken at the next frame)
        if (e->type() == QEvent::PlatformSurface &&
            static_cast<QPlatformSurfaceEvent*>(e)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed && owner_->device_)
            owner_->device_->surfaceLost();
        return QWindow::event(e);
    }
    void exposeEvent(QExposeEvent*) override {
        if (isExposed()) owner_->renderNow();
    }

private:
    GpuWidget* owner_;
};

// OpenGL: Qt's GL widget under the widget, its framebuffer the device's screen.
class GpuGLChild : public QOpenGLWidget {
public:
    explicit GpuGLChild(GpuWidget* owner) : QOpenGLWidget(owner), owner_(owner) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setFocusPolicy(Qt::NoFocus);
        QSurfaceFormat fmt = format();
        fmt.setSamples(0);   // (Animus multisamples the frame itself, and resolves it into this framebuffer)
        setFormat(fmt);
        connect(this, &QOpenGLWidget::frameSwapped, owner, &GpuWidget::frameSwapped);
    }

protected:
    void initializeGL() override { owner_->initGL(); }
    void paintGL() override { owner_->paintGL(); }

private:
    GpuWidget* owner_;
};

GpuWidget::GpuWidget(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_OpaquePaintEvent);
}

GpuWidget::~GpuWidget() { releaseGpu(); }

void GpuWidget::releaseGpu() {
    if (gl_ && gl_->context()) {
        gl_->makeCurrent();
        renderer_.cleanup();
        device_.reset();
        gl_->doneCurrent();
    }
    renderer_.cleanup();
    device_.reset();   // (Vulkan: gives the surface back through the window, then the instance goes)
    delete container_;  // (the window with it)
    container_ = nullptr;
    window_ = nullptr;
#if QT_CONFIG(vulkan)
    delete qvk_;
#endif
    qvk_ = nullptr;
}

QString GpuWidget::backendName() const {
    if (!device_) return mode_ == Mode::OpenGL ? QStringLiteral("OpenGL") : QStringLiteral("none");
    return QString::fromStdString(device_->description());
}

void GpuWidget::ready(const QString& error) {
    error_ = error;
    if (renderer_.ready()) qInfo("Renderer: %s", qPrintable(backendName()));
    else {
        qCritical("The renderer could not be made: %s", qPrintable(error));
        QTimer::singleShot(0, this, [this, error] { emit renderFailed(error); });
    }
    renderReady();
}

void GpuWidget::setUp() {
    if (mode_ != Mode::None) return;
    const QByteArray want = qgetenv("FORMA_RENDERER").toLower();
    const QString platform = QGuiApplication::platformName();
    const bool noScreen = platform == QLatin1String("offscreen") || platform == QLatin1String("minimal");
    if (want != "opengl" && gpu::vulkanBuilt()) {
        if (!noScreen && setUpVulkan(true)) return;
        if (setUpVulkan(false)) return;
    }
    setUpOpenGL();
}

bool GpuWidget::setUpVulkan(bool window) {
#if QT_CONFIG(vulkan)
    gpu::VulkanSetup s;
    s.validation = qEnvironmentVariableIsSet("ANIMUS_VALIDATION");
    s.software = qgetenv("FORMA_RENDERER").toLower() == "llvmpipe";
    if (window) {
        const QString platform = QGuiApplication::platformName();
        const char* ext = platform.startsWith(QLatin1String("wayland")) ? "VK_KHR_wayland_surface"
                        : platform == QLatin1String("xcb")             ? "VK_KHR_xcb_surface"
                        : platform == QLatin1String("windows")         ? "VK_KHR_win32_surface"
                        : platform == QLatin1String("cocoa")           ? "VK_EXT_metal_surface"
                                                                       : nullptr;
        if (!ext) return false;
        s.instanceExtensions = {"VK_KHR_surface", ext};
        // (put in its place among the widgets before its surface is made: made as a window of its own first and
        // moved in after, it would get another surface under the swapchain on Wayland)
        window_ = new GpuSurfaceWindow(this);
        container_ = QWidget::createWindowContainer(window_, this);
        container_->setAttribute(Qt::WA_TransparentForMouseEvents);
        container_->setFocusPolicy(Qt::NoFocus);
        container_->setGeometry(rect());
        container_->show();
        s.surface = [this](void* instance) -> uint64_t {   // (asked again after the surface was lost)
            if (!qvk_) {
                qvk_ = new QVulkanInstance;
                qvk_->setVkInstance(reinterpret_cast<VkInstance>(instance));
                if (!qvk_->create()) return 0;
                window_->setVulkanInstance(qvk_);
            }
            if (!window_->handle()) window_->create();
            return uint64_t(QVulkanInstance::surfaceForWindow(window_));
        };
        // (the surface is the window's: given back with its platform window, before the instance goes)
        s.destroySurface = [this](void*, uint64_t) {
            if (window_) window_->destroy();
        };
        s.size = [this](int& w, int& h) {
            const qreal dpr = window_ ? window_->devicePixelRatio() : devicePixelRatioF();
            w = qRound(width() * dpr), h = qRound(height() * dpr);
        };
    } else {
        s.size = [this](int& w, int& h) {
            w = qRound(width() * devicePixelRatioF()), h = qRound(height() * devicePixelRatioF());
        };
    }
    std::string err;
    device_ = gpu::createVulkan(s, err);
    if (!device_) {
        qInfo("Vulkan%s: %s", window ? "" : " (no window)", err.c_str());
        delete container_;   // (and the window in it)
        container_ = nullptr;
        window_ = nullptr;
        delete qvk_;
        qvk_ = nullptr;
        return false;
    }
    QString log;
    if (!renderer_.initialize(*device_, &log)) {
        qWarning("Vulkan renderer: %s", qPrintable(log));
        device_.reset();
        delete container_;
        container_ = nullptr;
        window_ = nullptr;
        delete qvk_;
        qvk_ = nullptr;
        return false;
    }
    if (window) {
        mode_ = Mode::VulkanWindow;
    } else {
        mode_ = Mode::VulkanReadback;
    }
    ready(QString());
    return true;
#else
    (void)window;
    return false;
#endif
}

void GpuWidget::setUpOpenGL() {
    mode_ = Mode::OpenGL;
    gl_ = new GpuGLChild(this);
    gl_->setGeometry(rect());
    gl_->show();
}

void GpuWidget::initGL() {
    QOpenGLContext* ctx = gl_->context();
    gpu::GLSetup s;
    s.getProc = [ctx](const char* name) { return reinterpret_cast<void*>(ctx->getProcAddress(name)); };
    s.screen = [this] { return unsigned(gl_->defaultFramebufferObject()); };
    s.size = [this](int& w, int& h) {
        w = qRound(gl_->width() * gl_->devicePixelRatioF()), h = qRound(gl_->height() * gl_->devicePixelRatioF());
    };
    std::string err;
    device_ = gpu::createOpenGL(s, err);
    QString log = QString::fromStdString(err);
    if (device_ && !renderer_.initialize(*device_, &log)) device_.reset();
    connect(ctx, &QOpenGLContext::aboutToBeDestroyed, this, [this] {
        gl_->makeCurrent();
        renderer_.cleanup();
        device_.reset();
        gl_->doneCurrent();
    });
    ready(device_ ? QString() : (log.isEmpty() ? QStringLiteral("OpenGL 3.3 core is not available") : log));
}

void GpuWidget::paintGL() {
    if (!device_ || drawing_) return;
    drawing_ = true;
    int w = 0, h = 0;
    if (device_->beginFrame(w, h)) {
        drawFrame();
        device_->endFrame();
    }
    drawing_ = false;
}

void GpuWidget::renderNow() {
    if (!device_ || drawing_ || mode_ == Mode::OpenGL) return;
    if (mode_ == Mode::VulkanWindow && (!window_ || !window_->isExposed())) return;
    drawing_ = true;
    int w = 0, h = 0;
    if (device_->beginFrame(w, h)) {
        drawFrame();
        device_->endFrame();
        if (mode_ == Mode::VulkanReadback) {
            std::vector<uint8_t> rgba;
            int rw = 0, rh = 0;
            if (device_->readPixels(gpu::Texture{}, rgba, rw, rh) && rw > 0 && rh > 0) {
                readback_ = QImage(rw, rh, QImage::Format_RGBA8888);
                for (int y = 0; y < rh; ++y)   // (rows from the bottom)
                    std::memcpy(readback_.scanLine(rh - 1 - y), rgba.data() + size_t(y) * rw * 4, size_t(rw) * 4);
                readback_.setDevicePixelRatio(devicePixelRatioF());
            }
        }
        emit frameSwapped();
    }
    drawing_ = false;
}

void GpuWidget::update() {
    QWidget::update();
    if (mode_ == Mode::VulkanWindow && window_) {   // (drawn on the event loop's next turn, as a GL widget's is; once)
        if (pending_) return;
        pending_ = true;
        QMetaObject::invokeMethod(this, [this] {
            pending_ = false;
            renderNow();
        }, Qt::QueuedConnection);
    } else if (mode_ == Mode::OpenGL && gl_) {
        gl_->update();
    }
}

QImage GpuWidget::grabFramebuffer() {
    setUp();
    if (mode_ == Mode::OpenGL) return gl_ ? gl_->grabFramebuffer() : QImage();
    if (!device_) return {};
    if (mode_ == Mode::VulkanWindow && (!window_ || !window_->isExposed())) {   // (not shown: drawn all the same)
        int w = 0, h = 0;
        drawing_ = true;
        if (device_->beginFrame(w, h)) drawFrame(), device_->endFrame();
        drawing_ = false;
    } else {
        renderNow();
    }
    device_->finish();
    std::vector<uint8_t> rgba;
    int w = 0, h = 0;
    if (!device_->readPixels(gpu::Texture{}, rgba, w, h) || w <= 0 || h <= 0) return {};
    QImage img(w, h, QImage::Format_RGBA8888);
    for (int y = 0; y < h; ++y) std::memcpy(img.scanLine(h - 1 - y), rgba.data() + size_t(y) * w * 4, size_t(w) * 4);
    img.setDevicePixelRatio(devicePixelRatioF());
    return img;
}

QImage& GpuWidget::overlayImage() {
    // (a screen of pixels made and emptied anew was a good part of a frame's time: only the rows painted are)
    const qreal dpr = devicePixelRatioF();
    const QSize size(qMax(1, qRound(width() * dpr)), qMax(1, qRound(height() * dpr)));
    if (overlay_.size() != size) {
        overlay_ = QImage(size, QImage::Format_RGBA8888_Premultiplied);
        overlay_.fill(Qt::transparent);
    } else if (overlayRows_.second > overlayRows_.first) {
        std::memset(overlay_.scanLine(overlayRows_.first), 0, size_t(overlayRows_.second - overlayRows_.first) * size_t(overlay_.bytesPerLine()));
    }
    overlay_.setDevicePixelRatio(dpr);
    overlayRows_ = {0, overlay_.height()};   // (till showOverlay tells which)
    return overlay_;
}

void GpuWidget::showOverlay() {
    if (renderer_.ready()) overlayRows_ = renderer_.drawOverlay(overlay_);
}

void GpuWidget::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    setUp();
    update();
}

void GpuWidget::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    if (container_) container_->setGeometry(rect());
    if (gl_) gl_->setGeometry(rect());
    update();
}

void GpuWidget::paintEvent(QPaintEvent*) {
    if (mode_ == Mode::None) setUp();
    if (mode_ == Mode::VulkanReadback) {   // (no window: the frame drawn here, read back)
        renderNow();
        QPainter p(this);
        if (!readback_.isNull()) p.drawImage(QPoint(0, 0), readback_);
        else p.fillRect(rect(), Qt::black);
        return;
    }
    if (mode_ == Mode::VulkanWindow && window_) renderNow();   // (repaint(): drawn now)
    if (!renderOk() && mode_ != Mode::OpenGL) {
        QPainter p(this);
        p.fillRect(rect(), QColor(230, 230, 230));
        p.drawText(rect().adjusted(20, 20, -20, -20), Qt::AlignCenter | Qt::TextWordWrap,
                   QStringLiteral("The renderer (Vulkan, or OpenGL 3.3 core) could not be made.\n\n") + error_);
    }
}

} // namespace forma
