// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma's renderer: Animus' scene renderer (render/SceneRenderer.h), on a GPU device (Vulkan, or OpenGL where there
// is none), with the materials' pictures read by Qt.
#pragma once

#include "render/Camera.h"
#include "render/Gpu.h"
#include "render/SceneRenderer.h"

#include <QImage>
#include <QString>

#include <array>
#include <memory>
#include <vector>

namespace forma {

class Renderer {
public:
    Renderer();
    ~Renderer();
    // on a device the caller keeps (made by GpuWidget, or the offscreen renderer)
    bool initialize(gpu::Device& device, QString* log = nullptr);
    void cleanup();
    bool ready() const { return scene_ != nullptr; }
    gpu::Device* device() { return device_; }

    void setHeatBone(Id b) { if (scene_) scene_->setHeatBone(b); }
    // the model, into the device's screen (in its frame) or a target
    void render(const Document& doc, const Camera& cam, const Preview& preview, double dpr, const SceneRenderer::Target& target = {});
    // a picture painted by Qt over it (premultiplied, the size of the frame in pixels)
    // (its rows with anything on them: animus::SceneRenderer::drawOverlay)
    std::pair<int, int> drawOverlay(const QImage& image, const SceneRenderer::Target& target = {});
    void invalidate() { if (scene_) scene_->invalidate(); }
    bool compileSurfaceShader(const std::string& source, QString* log = nullptr);
    bool animated() const { return scene_ && scene_->animated(); }
    void setSoftShadows(bool on, double radius = 40.0) { soft_ = on, softRadius_ = radius; if (scene_) scene_->setSoftShadows(on, radius); }
    bool softShadows() const { return soft_; }
    // a world walked in (Game Mode): far detail left out, as Spatia does (animus::SceneRenderer::setDetailReach)
    void setDetailReach(bool on) { reach_ = on; if (scene_) scene_->setDetailReach(on); }
    // reflections and the light around from light probes (animus::SceneRenderer::setReflections): their size, 0 none
    void setReflections(int size) { reflections_ = size; if (scene_) scene_->setReflections(size); }
    bool probesSettled() const { return !scene_ || scene_->probesSettled(); }
    int reflections() const { return reflections_; }
    // func_mirror's reflections (animus::SceneRenderer::setMirrors): so many at once, 0 none
    void setMirrors(int most) { mirrors_ = most; if (scene_) scene_->setMirrors(most); }
    // global illumination (animus::SceneRenderer::setGlobalIllumination): rays a probe, 0 none
    void setGlobalIllumination(int rays) { gi_ = rays; if (scene_) scene_->setGlobalIllumination(rays); }

    using BakeBatch = SceneRenderer::BakeBatch;
    static constexpr int kBakeStride = SceneRenderer::kBakeStride;
    bool bakePage(const Document& doc, int size, const std::vector<BakeBatch>& batches, std::array<std::vector<uint8_t>, 5>& out,
                  int passes = 5) {
        return scene_ && scene_->bakePage(doc, size, batches, out, passes);
    }
    const HeightImage* heightImage(const Document& doc, Id mat) { return scene_ ? scene_->heightImage(doc, mat) : nullptr; }

    static Color axisColor(int axis) { return SceneRenderer::axisColor(axis); }
    static constexpr int kMaxLights = SceneRenderer::kMaxLights;

private:
    gpu::Device* device_ = nullptr;
    std::unique_ptr<SceneRenderer> scene_;
    bool soft_ = false, reach_ = false;
    int reflections_ = 0, gi_ = 0, mirrors_ = 0;
    double softRadius_ = 40.0;
};

// A material's picture for the GPU: RGBA8, rows from the bottom, at most maxSide a side.
bool decodeForGpu(const Texture& t, int maxSide, std::vector<uint8_t>& rgba, int& w, int& h);

} // namespace forma
