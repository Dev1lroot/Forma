// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TerrainTools.h"

#include "SurfacePlanting.h"
#include "Viewport.h"
#include "io/SurfaceLibrary.h"

#include <QApplication>
#include <QColor>
#include <QKeyEvent>
#include <QSettings>
#include <QTimer>

#include <cmath>

namespace forma {

namespace {

constexpr int kTickMs = 33;
// A click without holding still applies this much brushing.
constexpr double kMinStroke = 1.0 / 30.0;
// A Material Brush click lays down a visible dab.
constexpr double kMinPaintStroke = 0.1;
constexpr int kCircleSegments = 64;
// Ctrl+wheel scales the radius by this factor per notch; Alt+wheel changes
// the hardness by this much.
constexpr double kRadiusStep = 1.1;
constexpr double kHardnessStep = 0.05;
constexpr double kForceStep = 1.25;   // (Shift+wheel: the force, a quarter more or less a notch)

} // namespace

TerrainSettings& TerrainSettings::instance() {
    static TerrainSettings s;
    return s;
}

TerrainSettings::TerrainSettings() {
    QSettings s;
    brush_.radius = std::max(s.value("terrain/radius", brush_.radius).toDouble(), 1e-3);
    brush_.force = std::max(s.value("terrain/force", brush_.force).toDouble(), 1e-4);
    brush_.hardness = std::clamp(s.value("terrain/hardness", brush_.hardness).toDouble(), 0.0, 1.0);
    // Плотность сетки / детализация (целевой размер ребра или полигонов на метр)
    brush_.density = std::max(s.value("terrain/density", 1.0).toDouble(), 0.01); 
    surface_ = s.value("terrain/surface", surface_).toString();
    surfDensity_ = std::clamp(s.value("terrain/surfaceDensity", 1.0).toDouble(), 0.0, 1.0);
    surfScale_ = std::clamp(s.value("terrain/surfaceScale", 1.0).toDouble(), 0.1, 10.0);
    waterDepth_ = std::clamp(s.value("terrain/waterDepth", 1.5).toDouble(), 0.1, 50.0);
    paintColour_ = s.value("terrain/paintColour", false).toBool();
    if (const QColor c(s.value("terrain/paintColor").toString()); c.isValid()) paintColor_ = Color(c.redF(), c.greenF(), c.blueF());
}

void TerrainSettings::setPaint(bool colour, const Color& c) {
    paintColour_ = colour;
    paintColor_ = Color(c.r, c.g, c.b);
    QSettings s;
    s.setValue("terrain/paintColour", paintColour_);
    s.setValue("terrain/paintColor", QColor::fromRgbF(c.r, c.g, c.b).name());
    emit changed();
}

void TerrainSettings::setSurface(const QString& name, double density, double scale) {
    surface_ = name;
    surfDensity_ = std::clamp(density, 0.0, 1.0);
    surfScale_ = std::clamp(scale, 0.1, 10.0);
    QSettings s;
    s.setValue("terrain/surface", surface_);
    s.setValue("terrain/surfaceDensity", surfDensity_);
    s.setValue("terrain/surfaceScale", surfScale_);
    emit changed();
}

void TerrainSettings::setWaterDepth(double d) {
    waterDepth_ = std::clamp(d, 0.1, 50.0);
    QSettings().setValue("terrain/waterDepth", waterDepth_);
    emit changed();
}

void TerrainSettings::setBrush(const TerrainBrush& b) {
    brush_ = b;
    brush_.radius = std::max(brush_.radius, 1e-3);
    brush_.force = std::max(brush_.force, 1e-4);
    brush_.hardness = std::clamp(brush_.hardness, 0.0, 1.0);
    // 0 = automatic (Terrain.h); a set density stays in a usable range.
    brush_.density = brush_.density <= 0 ? 0.0 : std::clamp(brush_.density, 0.01, 10.0);
    QSettings s;
    s.setValue("terrain/radius", brush_.radius);
    s.setValue("terrain/force", brush_.force);
    s.setValue("terrain/hardness", brush_.hardness);
    s.setValue("terrain/density", brush_.density);
    emit changed();
}

bool isTerrainTool(ToolId id) {
    return id == ToolId::Mountain || id == ToolId::Pit || id == ToolId::Flatten || id == ToolId::MaterialBrush || id == ToolId::SurfacePainter ||
           id == ToolId::WaterBrush;
}

TerrainTool::TerrainTool(Viewport* vp, ToolId id) : Tool(vp), id_(id), timer_(std::make_unique<QTimer>()) {
    timer_->setInterval(kTickMs);
    QObject::connect(timer_.get(), &QTimer::timeout, [this] { tick(); });
}

TerrainTool::~TerrainTool() = default;

TerrainMode TerrainTool::mode() const {
    switch (id_) {
    case ToolId::Pit: return TerrainMode::Lower;
    case ToolId::Flatten: return TerrainMode::Flatten;
    case ToolId::MaterialBrush: return TerrainMode::Paint;
    case ToolId::SurfacePainter: return TerrainMode::Surface;
    case ToolId::WaterBrush: return TerrainMode::Water;
    default: return TerrainMode::Raise;
    }
}

QString TerrainTool::status() const {
    const TerrainBrush& b = TerrainSettings::instance().brush();
    const TerrainSettings& ts = TerrainSettings::instance();
    if (mode() == TerrainMode::Surface)
        return QStringLiteral("Press and hold to paint %1 over the ground: density %2%, size %3×, radius %4 (trees, bushes and rocks are "
                              "planted when you let go). Ctrl: erase. Ctrl+wheel: radius, Alt+wheel: hardness, Shift+wheel: density.")
            .arg(ts.surface())
            .arg(std::lround(ts.surfaceDensity() * 100))
            .arg(ts.surfaceScale(), 0, 'g', 3)
            .arg(fmtLen(b.radius));
    if (mode() == TerrainMode::Water)
        return QStringLiteral("Press and hold where the bank is to dig a pond %1 deep and fill it with water; drag to make it bigger. "
                              "Radius %2, hardness %3% (hard: a pool). Ctrl+wheel: radius, Alt+wheel: hardness, Shift+wheel: force.")
            .arg(fmtLen(ts.waterDepth()), fmtLen(b.radius))
            .arg(std::lround(b.hardness * 100));
    if (mode() == TerrainMode::Paint) {
        const Material* mat = vp_->doc().material(vp_->doc().currentMaterial);
        const QString what = ts.paintColour() ? QStringLiteral("colour %1").arg(QColor::fromRgbF(ts.paintColor().r, ts.paintColor().g, ts.paintColor().b).name())
                             : mat         ? QString::fromStdString(mat->name)
                                           : QStringLiteral("Default (erases painted textures)");
        return QStringLiteral("Press and hold to paint %1 over any surface, as finely as its faces' paint resolution (%2 px/m, Model Info). "
                              "Radius %3, hardness %4% (hard: crisp edges). Ctrl: erase. Ctrl+wheel: radius, Alt+wheel: hardness.")
            .arg(what)
            .arg(std::lround(vp_->doc().state.maskDensity))
            .arg(fmtLen(b.radius))
            .arg(std::lround(b.hardness * 100));
    }
    QString what = mode() == TerrainMode::Raise   ? QStringLiteral("raise a mountain")
                   : mode() == TerrainMode::Lower ? QStringLiteral("sink a pit")
                                                  : QStringLiteral("flatten to the height under the cursor");
    return QStringLiteral("Press and hold on a surface to %1. Radius %2, force %3 cm/s, hardness %4%, density %5. "
                          "Shift: vertical only. Ctrl+wheel: radius, Alt+wheel: hardness, Shift+wheel: force.")
        .arg(what, fmtLen(b.radius))
        .arg(b.force * 100, 0, 'g', 4)
        .arg(std::lround(b.hardness * 100))
        .arg(fmtLen(b.density));
}

bool TerrainTool::surfaceAt(double x, double y, Vec3& p, Id& face, Vec3& toViewer) {
    double t;
    face = engine().pickFace(x, y, &t);
    if (face == kNone) return false;
    Ray r = cam().ray(x, y);
    p = r.at(t);
    toViewer = -r.dir;
    return true;
}

void TerrainTool::reset() {
    timer_->stop();
    if (stroke_) {
        stroke_.reset();
        doc().cancelOp();
    }
    refreshStatus();
    update();
}

void TerrainTool::mousePress(const MouseEvent& e) {
    lastMouse_ = e;
    if (e.button != Qt::LeftButton || stroke_) return;
    Vec3 p, toViewer;
    Id f;
    if (!surfaceAt(e.x, e.y, p, f, toViewer)) return;
    static const char* names[] = {"Mountain", "Pit", "Flatten", "Material Brush", "Surface Painter", "Water"};
    doc().beginOp(names[(int)mode()]);
    stroke_.emplace(mode(), TerrainSettings::instance().brush());
    stroke_->setPaintMaterial(doc().currentMaterial);
    erasing_ = e.ctrl();
    swept_ = {p};
    strokeSurface_ = kNone;
    if (mode() == TerrainMode::Surface) {
        strokeSurface_ = surfaceForStroke();
        if (strokeSurface_ == kNone) {
            stroke_.reset();
            doc().cancelOp();
            return;
        }
        stroke_->setPaintMaterial(strokeSurface_);
        const TerrainSettings& ts = TerrainSettings::instance();
        stroke_->setSurfacePaint(erasing_ ? 0.0 : ts.surfaceDensity(), ts.surfaceScale());
    }
    if (mode() == TerrainMode::Water) stroke_->setWaterDepth(TerrainSettings::instance().waterDepth());
    if (mode() == TerrainMode::Paint) {   // (on the faces' masks: the material chosen, or a colour; Ctrl wipes both)
        const TerrainSettings& ts = TerrainSettings::instance();
        const Color& c = ts.paintColor();
        if (erasing_) stroke_->setPaintMaterial(kNone);
        stroke_->setPaintColour(ts.paintColour() && !erasing_, c.r, c.g, c.b);
        stroke_->setMaskDensity(doc().state.maskDensity);
    }
    {   // (painting textures leaves the surfaces be)
        std::vector<char> overlay(doc().state.materials.size(), 0);
        for (size_t i = 0; i < overlay.size(); ++i) overlay[i] = doc().state.materials[i].surfaceOnly;
        stroke_->setOverlay(std::move(overlay));
    }
    if (!stroke_->begin(mesh(), p, f, toViewer)) {
        stroke_.reset();
        doc().cancelOp();
        return;
    }
    center_ = p;
    surfaceNormal_ = stroke_->direction();
    vertical_ = e.shift();
    stroke_->setDirection(brushDirection());
    onSurface_ = true;
    applied_ = 0;
    clock_.start();
    timer_->start();
    update();
}

Id TerrainTool::surfaceForStroke() {
    const std::string name = TerrainSettings::instance().surface().toStdString();
    for (Id i = 0; i < (Id)doc().state.materials.size(); ++i)
        if (doc().state.materials[i].surfaceOnly && doc().state.materials[i].name == name) return i;
    Material m;
    if (!surfaceLibraryMaterial(name, m)) {
        emit vp_->statusText(QStringLiteral("There is no surface \"%1\": pick one in the Properties panel.").arg(QString::fromStdString(name)));
        return kNone;
    }
    doc().state.materials.push_back(std::move(m));
    doc().materialsRevision++;
    return (Id)doc().state.materials.size() - 1;
}

void TerrainTool::applyElapsed() {
    double dt = std::min(clock_.restart() / 1000.0, 0.1);
    if (!onSurface_ || dt <= 0) return;
    if (swept_.empty() || (swept_.back() - center_).length() > TerrainSettings::instance().brush().radius * 0.25) swept_.push_back(center_);
    stroke_->apply(mesh(), center_, dt);
    applied_ += dt;
}

void TerrainTool::tick() {
    if (!stroke_) {
        timer_->stop();
        return;
    }
    // Follow the surface under the (possibly still) cursor as it changes.
    Vec3 p, toViewer;
    Id f;
    onSurface_ = surfaceAt(lastMouse_.x, lastMouse_.y, p, f, toViewer);
    if (onSurface_) center_ = p;
    applyElapsed();
    update();
}

void TerrainTool::setVertical(bool on) {
    if (vertical_ == on) return;
    vertical_ = on;
    if (stroke_) stroke_->setDirection(brushDirection());
    update();
}

bool TerrainTool::keyPress(QKeyEvent* e) {
    if (e->key() != Qt::Key_Shift) return false;
    setVertical(true);
    return true;
}

bool TerrainTool::keyRelease(QKeyEvent* e) {
    if (e->key() != Qt::Key_Shift) return false;
    setVertical(false);
    return true;
}

void TerrainTool::mouseMove(const MouseEvent& e) {
    lastMouse_ = e;
    setVertical(e.shift());
    Vec3 p, toViewer;
    Id f;
    onSurface_ = surfaceAt(e.x, e.y, p, f, toViewer);
    if (onSurface_) {
        center_ = p;
        if (!stroke_) surfaceNormal_ = terrainNormal(mesh(), p, f, toViewer, TerrainSettings::instance().brush().radius);
    }
    update();
}

void TerrainTool::mouseRelease(const MouseEvent& e) {
    if (e.button != Qt::LeftButton || !stroke_) return;
    timer_->stop();
    applyElapsed();
    const double minStroke = mode() == TerrainMode::Paint ? kMinPaintStroke : kMinStroke;
    if (applied_ < minStroke && onSurface_) stroke_->apply(mesh(), center_, minStroke - applied_);
    stroke_->finish(mesh(), center_);
    const double R = TerrainSettings::instance().brush().radius;
    if (mode() == TerrainMode::Surface && strokeSurface_ != kNone && !doc().state.materials[strokeSurface_].surface.props.empty()) {
        // its trees, bushes and rocks: planted again over the patch painted, as it is painted now
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const PlantResult r = plantSurface(doc(), strokeSurface_, mesh(), swept_, R * 1.05);
        QApplication::restoreOverrideCursor();
        if (!r.ok) emit vp_->statusText(r.error);
        else if (r.planted || r.removed) emit vp_->statusText(QStringLiteral("%1 planted, %2 taken away.").arg(r.planted).arg(r.removed));
    }
    if (mode() == TerrainMode::Water) {
        // the water: a little under the bank where the stroke started
        const double depth = TerrainSettings::instance().waterDepth();
        const double level = stroke_->origin().z - std::min(0.25, depth * 0.2);
        if (addWater(doc(), mesh(), swept_, R, level) == kNone) emit vp_->statusText(QStringLiteral("Nothing was dug under the water's level: hold the brush longer."));
    }
    stroke_.reset();
    swept_.clear();
    doc().commitOp();
    update();
}

bool TerrainTool::wheel(double steps, Qt::KeyboardModifiers mods) {
    const bool ctrl = mods & Qt::ControlModifier;
    const bool alt = mods & Qt::AltModifier;
    const bool shift = mods & Qt::ShiftModifier;

    // Если задействовано ровно одно из назначений
    if ((ctrl + alt + shift) != 1) return false; 

    TerrainBrush b = TerrainSettings::instance().brush();
    if (ctrl) {
        b.radius *= std::pow(kRadiusStep, steps);
        setVcb(fmtLen(b.radius));
    } else if (alt) {
        b.hardness = std::clamp(std::round((b.hardness + steps * kHardnessStep) / kHardnessStep) * kHardnessStep, 0.0, 1.0);
    } else if (shift && mode() == TerrainMode::Surface) {
        TerrainSettings& ts = TerrainSettings::instance();
        ts.setSurface(ts.surface(), std::clamp(std::round((ts.surfaceDensity() + steps * 0.05) * 20) / 20, 0.0, 1.0), ts.surfaceScale());
        setVcb(QStringLiteral("%1%").arg(std::lround(ts.surfaceDensity() * 100)));
    } else if (shift && mode() != TerrainMode::Paint) {   // (the Material Brush has no force: it paints as it is held)
        // its force: how fast the brush moves the ground (the length of the upright line in the brush shows it)
        b.force = std::clamp(b.force * std::pow(kForceStep, steps), 0.001, 100.0);
        setVcb(QStringLiteral("%1 cm/s").arg(b.force * 100, 0, 'f', b.force < 0.1 ? 1 : 0));
    }
    
    TerrainSettings::instance().setBrush(b);
    if (stroke_) stroke_->setBrush(TerrainSettings::instance().brush());
    refreshStatus();
    update();
    return true;
}

bool TerrainTool::vcbEnter(const QString& text) {
    double r;
    if (!parseLen(text, r) || r <= 0) return false;
    TerrainBrush b = TerrainSettings::instance().brush();
    b.radius = r;
    TerrainSettings::instance().setBrush(b);
    setVcb(fmtLen(r));
    refreshStatus();
    return true;
}

void TerrainTool::buildPreview(Preview& pv) {
    if (!onSurface_) return;
    const TerrainBrush& b = TerrainSettings::instance().brush();
    const Color color = mode() == TerrainMode::Raise   ? Color::rgb8(200, 110, 20)
                        : mode() == TerrainMode::Lower ? Color::rgb8(30, 110, 220)
                        : mode() == TerrainMode::Paint ? Color::rgb8(200, 40, 160)
                        : mode() == TerrainMode::Surface ? (erasing_ && stroke_ ? Color::rgb8(220, 60, 40) : Color::rgb8(60, 170, 40))
                        : mode() == TerrainMode::Water ? Color::rgb8(40, 140, 230)
                                                       : Color::rgb8(30, 160, 60);
    const Vec3 normal = brushDirection();
    Vec3 u, v;
    planeBasis(normal, u, v);
    // Lift the rings a little off the surface so they read on flat ground.
    const Vec3 c = center_ + normal * (b.radius * 0.01);
    auto ring = [&](double r, Dash dash, float width) {
        for (int i = 0; i < kCircleSegments; ++i) {
            double a0 = 2 * M_PI * i / kCircleSegments, a1 = 2 * M_PI * (i + 1) / kCircleSegments;
            pv.line(c + (u * std::cos(a0) + v * std::sin(a0)) * r, c + (u * std::cos(a1) + v * std::sin(a1)) * r, color,
                    width, dash);
        }
    };
    ring(b.radius, Dash::None, 2.0f);
    if (b.hardness > 0.02) ring(b.radius * std::min(b.hardness, 0.95), Dash::Dashed, 1.0f);
    // The upright line: its length the force, how far the ground moves in a second of holding (kept between a
    // twentieth of the radius and three radii, so it always reads); up for Mountain, down for Pit and Water, both
    // ways through a level cross for Flatten.
    const double len = b.radius * 0.35;
    const double force = std::clamp(b.force, b.radius * 0.05, b.radius * 3);
    switch (mode()) {
    case TerrainMode::Raise: pv.line(c, c + normal * force, color, 2.0f); break;
    case TerrainMode::Lower: pv.line(c, c - normal * force, color, 2.0f); break;
    case TerrainMode::Paint:
    case TerrainMode::Surface: break;
    case TerrainMode::Water: pv.line(c, c - normal * force, color, 2.0f); break;
    case TerrainMode::Flatten:
        pv.line(c - u * (len * 0.5), c + u * (len * 0.5), color, 2.0f);
        pv.line(c - v * (len * 0.5), c + v * (len * 0.5), color, 2.0f);
        pv.line(c - normal * (force * 0.5), c + normal * (force * 0.5), color, 2.0f);
        break;
    }
    pv.markers.push_back({center_, Preview::MarkerKind::Plain});
}

} // namespace forma
