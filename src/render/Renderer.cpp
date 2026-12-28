// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Renderer.h"

#include "io/ImageUtil.h"

#include <cstring>

namespace forma {

bool decodeForGpu(const Texture& t, int maxSide, std::vector<uint8_t>& rgba, int& w, int& h) {
    QImage img = decodeTexture(t);
    if (img.isNull()) return false;
    if (img.width() > maxSide || img.height() > maxSide) img = img.scaled(maxSide, maxSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    img = img.convertToFormat(QImage::Format_RGBA8888);
    w = img.width(), h = img.height();
    rgba.resize(size_t(w) * size_t(h) * 4);
    for (int y = 0; y < h; ++y)   // (the GPU's rows from the bottom)
        std::memcpy(rgba.data() + size_t(y) * size_t(w) * 4, img.constScanLine(h - 1 - y), size_t(w) * 4);
    return true;
}

Renderer::Renderer() = default;
Renderer::~Renderer() { cleanup(); }

bool Renderer::initialize(gpu::Device& device, QString* log) {
    cleanup();
    device_ = &device;
    scene_ = std::make_unique<SceneRenderer>(device, decodeForGpu);
    std::string err;
    if (!scene_->initialize(&err)) {
        if (log) *log = QString::fromStdString(err);
        scene_.reset();
        device_ = nullptr;
        return false;
    }
    scene_->setSoftShadows(soft_, softRadius_);
    scene_->setDetailReach(reach_);
    scene_->setReflections(reflections_);
    scene_->setGlobalIllumination(gi_);
    scene_->setMirrors(mirrors_);
    return true;
}

void Renderer::cleanup() {
    if (scene_) scene_->cleanup();
    scene_.reset();
    device_ = nullptr;
}

void Renderer::render(const Document& doc, const Camera& cam, const Preview& preview, double dpr, const SceneRenderer::Target& target) {
    if (scene_) scene_->render(doc, cam, preview, dpr, target);
}

std::pair<int, int> Renderer::drawOverlay(const QImage& image, const SceneRenderer::Target& target) {
    if (!scene_ || image.isNull()) return {0, 0};
    const QImage img = image.format() == QImage::Format_RGBA8888_Premultiplied ? image : image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    if (img.bytesPerLine() == img.width() * 4) {
        return scene_->drawOverlay(img.constBits(), img.width(), img.height(), target);
    }
    std::vector<uint8_t> rows(size_t(img.width()) * size_t(img.height()) * 4);
    for (int y = 0; y < img.height(); ++y) std::memcpy(rows.data() + size_t(y) * img.width() * 4, img.constScanLine(y), size_t(img.width()) * 4);
    return scene_->drawOverlay(rows.data(), img.width(), img.height(), target);
}

bool Renderer::compileSurfaceShader(const std::string& source, QString* log) {
    if (!scene_) {
        if (log) *log = QStringLiteral("The renderer is not ready.");
        return false;
    }
    std::string err;
    const bool ok = scene_->compileSurfaceShader(source, &err);
    if (log) *log = QString::fromStdString(err).trimmed();
    return ok;
}

} // namespace forma
