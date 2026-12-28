// SPDX-License-Identifier: AGPL-3.0-or-later
#include "GameMode.h"

#include "BusyWindow.h"

#include <QSettings>

#include "Viewport.h"
#include "core/Components.h"
#include "io/NativeFormat.h"

#include <QApplication>
#include <QFile>
#include <QCursor>
#include <QGuiApplication>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QSurfaceFormat>
#include <QTimer>

#include <cmath>
#include <cstdio>
#include <utility>

namespace forma {

// ---------------------------------------------------------------------------
// Placing the character
// ---------------------------------------------------------------------------

QString PlaceCharacterTool::status() const {
    return QStringLiteral("Click where the character should stand (it is 1.80 m tall). A game window opens: WASD + mouse to walk.");
}

PlayerSettings PlayerSettings::load() {
    PlayerSettings p;
    QSettings s;
    s.beginGroup(QStringLiteral("game/player"));
    WalkerParams& w = p.walker;
    auto get = [&](const char* key, double& v, double lo, double hi) { v = std::clamp(s.value(QLatin1String(key), v).toDouble(), lo, hi); };
    get("height", w.height, 0.3, 4.0);
    get("eyeHeight", w.eyeHeight, 0.2, 4.0);
    get("radius", w.radius, 0.05, 1.0);
    get("walkSpeed", w.walkSpeed, 0.1, 50);
    get("runSpeed", w.runSpeed, 0.1, 100);
    get("jumpSpeed", w.jumpSpeed, 0, 30);
    get("stepHeight", w.stepHeight, 0, 2);
    get("maxSlope", w.maxSlopeDegrees, 0, 89);
    get("fov", p.fovDegrees, 20, 120);
    get("mouseSensitivity", p.mouseSensitivity, 0.1, 5);
    // The eyes inside the body, the body at least as tall as it is wide.
    w.height = std::max(w.height, 2 * w.radius + 0.05);
    w.eyeHeight = std::min(w.eyeHeight, w.height - 0.02);
    return p;
}

void PlayerSettings::save() const {
    QSettings s;
    s.beginGroup(QStringLiteral("game/player"));
    s.setValue("height", walker.height);
    s.setValue("eyeHeight", walker.eyeHeight);
    s.setValue("radius", walker.radius);
    s.setValue("walkSpeed", walker.walkSpeed);
    s.setValue("runSpeed", walker.runSpeed);
    s.setValue("jumpSpeed", walker.jumpSpeed);
    s.setValue("stepHeight", walker.stepHeight);
    s.setValue("maxSlope", walker.maxSlopeDegrees);
    s.setValue("fov", fovDegrees);
    s.setValue("mouseSensitivity", mouseSensitivity);
}

void PlayerSettings::reset() {
    QSettings s;
    s.remove(QStringLiteral("game/player"));
}

bool PlaceCharacterTool::spotUnder(const MouseEvent& e, Vec3& feet) {
    PickResult pr = engine().pick(e.x, e.y, 3.0);
    if (pr.face != kNone || pr.edge != kNone || pr.instance != kNone) {
        feet = pr.p;
        return true;
    }
    Ray r = cam().ray(e.x, e.y);
    double t;
    if (r.dir.z < -1e-6 && intersectRayPlane(r, Plane(Vec3(0, 0, 1), Vec3()), t)) {
        feet = r.at(t);
        return true;
    }
    return false;
}

void PlaceCharacterTool::mouseMove(const MouseEvent& e) {
    lastMouse_ = e;
    hasSpot_ = spotUnder(e, spot_);
    update();
}

void PlaceCharacterTool::mousePress(const MouseEvent& e) {
    if (e.button != Qt::LeftButton || !spotUnder(e, spot_)) return;
    const Vec3 f = cam().forward();
    const double yaw = std::atan2(f.y, f.x);
    Viewport* vp = vp_;
    const Vec3 feet = spot_;
    // Replaces this tool, so not from inside its own event handler.
    QTimer::singleShot(0, vp, [vp, feet, yaw] {
        vp->setTool(ToolId::Select);
        emit vp->characterPlaced(feet, yaw);
    });
}

void PlaceCharacterTool::buildPreview(Preview& pv) {
    if (!hasSpot_) return;
    // The character's collision capsule (as Properties sets it).
    const WalkerParams p = PlayerSettings::load().walker;
    const Color c = Color::rgb8(20, 150, 60);
    constexpr int kSides = 20;
    auto ring = [&](double z, double radius) {
        for (int i = 0; i < kSides; ++i) {
            const double a0 = 2 * kPi * i / kSides, a1 = 2 * kPi * (i + 1) / kSides;
            pv.line(spot_ + Vec3(std::cos(a0) * radius, std::sin(a0) * radius, z),
                    spot_ + Vec3(std::cos(a1) * radius, std::sin(a1) * radius, z), c, 1.5f);
        }
    };
    ring(p.radius, p.radius);
    ring(p.height - p.radius, p.radius);
    ring(p.radius * 0.25, p.radius * 0.66);
    ring(p.height - p.radius * 0.25, p.radius * 0.66);
    for (int i = 0; i < 4; ++i) {
        const double a = kPi / 2 * i;
        const Vec3 d(std::cos(a) * p.radius, std::sin(a) * p.radius, 0);
        pv.line(spot_ + d + Vec3(0, 0, p.radius), spot_ + d + Vec3(0, 0, p.height - p.radius), c, 1.5f);
    }
    pv.markers.push_back({spot_, Preview::MarkerKind::Plain});
}

// ---------------------------------------------------------------------------
// The game window
// ---------------------------------------------------------------------------

GameWindow::GameWindow(QWidget* parent)
    : GpuWidget(parent), player_(PlayerSettings::load()), walker_(world_, player_.walker) {
    setWindowTitle(QStringLiteral("Forma - Game Mode"));
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    resize(1280, 720);
    canWarp_ = !QGuiApplication::platformName().startsWith(QLatin1String("wayland"));
    camera_.fovY = player_.fovDegrees;
    camera_.perspective = true;
    // Keeps animating: each finished frame asks for the next.
    connect(this, &GpuWidget::frameSwapped, this, [this] { update(); });
}

GameWindow::~GameWindow() { releaseGpu(); }

bool GameWindow::load(const QString& path, const Vec3& feet, double yaw, QString* error, BusyWindow* busy) {
    QJsonObject view;
    // A protected model comes protected, with a password made for this one game, on the standard input (launchGame).
    SceneAccess access;
    if (isSealedFile(path)) {
        QFile in;
        if (in.open(stdin, QIODevice::ReadOnly)) access.password = QString::fromLatin1(in.readLine(256)).trimmed();
    }
    if (busy) {
        ModelState st;
        if (!busy->run([&] { return readModelFile(path, st, &view, error, &access); })) return false;
        adoptModel(doc_, std::move(st), path);
        busy->say(QStringLiteral("Building the world: what you walk on, and what moves…"));
    } else if (!loadNative(doc_, path, &view, error, &access)) {
        return false;
    }
    if (view.contains("style")) styleFromJson(view["style"].toObject(), doc_.style);
    // Only the world shows: no modelling aids, and a style one can walk around in.
    RenderStyle& s = doc_.style;
    s.showAxes = s.showGuides = s.showHidden = s.showObjects = false;
    s.playing = true;   // a world being played: a func_trigger's volume and a point entity's marker are not drawn
    s.xray = s.backEdges = false;
    s.edges = false;
    // faces' fronts only, as Spatia draws a world: their backs (the red-dotted ones) and the not-a-solid marks are for
    // modelling
    s.backfaceCulling = true;
    s.highlightSolids = false;
    if (s.faceStyle == RenderStyle::Wireframe || s.faceStyle == RenderStyle::HiddenLine) {
        s.faceStyle = RenderStyle::Shaded;
        s.colors = s.textures = s.shaders = true;
    }
    // Real sun shadows: always on here, sharp near the player with soft,
    // contact-hardening edges (Renderer::setSoftShadows).
    s.shadows = true;
    doc_.selection.clear();

    // Entities first: their parts leave the static collision world.
    entities_ = std::make_unique<EntityWorld>(doc_.state);
    world_.buildFromModel(doc_.state);
    entities_->start(world_);
    spawn_ = feet;
    spawnYaw_ = yaw;
    walker_.spawn(feet);
    walker_.setYaw(yaw);

    Vec3 mn, mx;
    bool any;
    modelBounds(doc_.state, mn, mx, any);
    if (any) camera_.setSceneRadius((mn + mx) * 0.5, (mx - mn).length() * 0.5);
    // The sharp shadow area: the whole of a small model, 40 m around the
    // player in a large one (the rest uses the coarser whole-model map).
    shadowRadius_ = any ? std::clamp((mx - mn).length() * 0.6, 6.0, 40.0) : 40.0;
    renderer().setSoftShadows(true, shadowRadius_);
    renderer().setDetailReach(true);
    renderer().setMirrors(3);
    renderer().setReflections(QSettings().value(QStringLiteral("view/reflections"), true).toBool() ? 128 : 0);
    renderer().setGlobalIllumination(QSettings().value(QStringLiteral("view/globalIllumination"), true).toBool() ? 32 : 0);
    return true;
}

void GameWindow::renderReady() {
    renderer().setSoftShadows(true, shadowRadius_);
    renderer().setDetailReach(true);
    renderer().setMirrors(3);
    renderer().setReflections(QSettings().value(QStringLiteral("view/reflections"), true).toBool() ? 128 : 0);
    renderer().setGlobalIllumination(QSettings().value(QStringLiteral("view/globalIllumination"), true).toBool() ? 32 : 0);
    smooth_ = QSettings().value(QStringLiteral("game/keepSmooth"), true).toBool();
    clock_.start();
}

void GameWindow::simulate(double seconds) {
    WalkInput in;
    auto holds = [&](int a) { return held_.count(a) != 0; };
    in.forward = (holds(Forward) ? 1 : 0) - (holds(Back) ? 1 : 0);
    in.strafe = (holds(Right) ? 1 : 0) - (holds(Left) ? 1 : 0);
    in.run = holds(Run);
    in.jump = holds(Jump);
    const double turn = 2.0 * seconds;
    walker_.look(((holds(LookLeft) ? 1 : 0) - (holds(LookRight) ? 1 : 0)) * turn,
                 ((holds(LookUp) ? 1 : 0) - (holds(LookDown) ? 1 : 0)) * turn * 0.7);
    walker_.advance(seconds, in);
    if (entities_) {
        entities_->update(seconds);
        // Which way the character is trying to go, whether or not it gets there.
        const Vec3 facing(std::cos(walker_.yaw()), std::sin(walker_.yaw()), 0);
        const Vec3 side(std::sin(walker_.yaw()), -std::cos(walker_.yaw()), 0);
        Vec3 wish = facing * in.forward + side * in.strafe;
        for (int i = 0; i < entities_->count(); ++i) {
            const EntityProps& props = entities_->entity(i).props;
            // A func_trigger is in no collision world: whether the character is inside it is worked out from its
            // own volume, at the feet and at the eye, so a low one and a high one both notice.
            if (props.trigger()) {
                entities_->setInside(i, entities_->contains(i, walker_.feet() + Vec3(0, 0, 0.1)) ||
                                            entities_->contains(i, walker_.eye()));
                continue;
            }
            bool touching = false;
            for (const AnimPart& p : entities_->entity(i).parts)
                touching = touching || (p.body >= 0 && walker_.touches(p.body, 0.08));
            entities_->setTouching(i, touching);
            if (touching && entities_->isPhysical(i) && wish.length2() > 0.01) {
                // A person's shove, about 400 N at waist height: heavy things stay put.
                const Vec3 force = wish.normalized() * (in.run ? 600.0 : 400.0);
                entities_->pushBy(i, force, walker_.feet() + Vec3(0, 0, 1.0) + wish.normalized() * walker_.params().radius, seconds);
            }
        }
    }
}

int GameWindow::aimedEntity() const {
    if (!entities_ || entities_->count() == 0) return -1;
    double t = 0;
    int body = -1;
    if (!world_.raycast(walker_.eye(), walker_.lookDirection(), 2.5, t, body) || body < 0) return -1;
    return entities_->entityOfBody(body);
}

void GameWindow::useAimed() {
    const int e = aimedEntity();
    if (e >= 0) entities_->use(e);
}

// Dearest first: measured (forma --game-bench), and each hardly missed while walking.
void GameWindow::ease(RenderStyle& s) const {
    if (eased_ >= 1) s.lightRays = 0;
    if (eased_ >= 2) s.cinematic = false;
    if (eased_ >= 4) s.ambientOcclusion = false;
    if (eased_ >= 5) s.antialiasing = false;
}

void GameWindow::setEased(int step) {
    eased_ = step, slow_ = 0, quiet_ = 4;
    const QSettings set;
    const bool probes = set.value(QStringLiteral("view/reflections"), true).toBool(), gi = set.value(QStringLiteral("view/globalIllumination"), true).toBool();
    renderer().setReflections(probes ? (step >= 3 ? 64 : 128) : 0);
    renderer().setGlobalIllumination(gi && step < 3 ? 32 : 0);
    renderer().setMirrors(step >= 3 ? 1 : 3);   // (each is the world drawn once more)
}

void GameWindow::drawFrame() {
    // A stall (a window drag, a slow frame) is not simulated as one long step of falling.
    QElapsedTimer part;
    part.start();
    const double since = clock_.isValid() ? clock_.nsecsElapsed() / 1e6 : 0.0;
    clock_.restart();
    simulate(std::min(since / 1000.0, 0.25));
    const double simulated = part.nsecsElapsed() / 1e6;

    QPainter hud;
    camera_.setViewport(width(), height());
    camera_.eye = walker_.eye();
    // The target's distance sets the near plane: 25 m gives 5 cm, closer than
    // the capsule's radius, with good depth precision for the distance.
    camera_.target = camera_.eye + walker_.lookDirection() * 25.0;
    camera_.up = Vec3(0, 0, 1);
    part.restart();
    const RenderStyle asked = doc_.style;
    if (smooth_) ease(doc_.style);
    renderer().render(doc_, camera_, Preview(), devicePixelRatioF());
    doc_.style = asked;
    const double drawn = part.nsecsElapsed() / 1e6;
    part.restart();

    QImage& overlay = overlayImage();   // (the HUD: painted by Qt, drawn over the frame)
    hud.begin(&overlay);
    hud.setRenderHint(QPainter::Antialiasing, true);
    const QPoint c = rect().center();
    hud.setPen(QPen(QColor(255, 255, 255, 200), 1.5));
    hud.drawEllipse(c, 2, 2);
    const QString text = captured_
        ? QStringLiteral("WASD walk   E press   Shift run   Space jump   R back to start   Tab edges   F3 frame times   F5 cinematic lighting %1   F6 keep it smooth %2   F11 full screen   Esc free the mouse")
              .arg(!doc_.style.cinematic ? QStringLiteral("off") : smooth_ && eased_ >= 2 ? QStringLiteral("eased off") : QStringLiteral("on"),
                   smooth_ ? QStringLiteral("on") : QStringLiteral("off"))
        : QStringLiteral("Click to look around with the mouse   Esc again to leave");
    QFont f = hud.font();
    f.setPointSizeF(9.5);
    hud.setFont(f);
    QRect box = hud.fontMetrics().boundingRect(text).adjusted(-8, -4, 8, 4);
    box.moveTopLeft(QPoint(10, 10));
    hud.fillRect(box, QColor(0, 0, 0, 120));
    hud.setPen(Qt::white);
    hud.drawText(box, Qt::AlignCenter, text);
    if (entities_) {
        const int aimed = aimedEntity();
        if (aimed >= 0 && entities_->usable(aimed)) {
            const QString hint = QStringLiteral("E  press");
            QRect hb = hud.fontMetrics().boundingRect(hint).adjusted(-8, -4, 8, 4);
            hb.moveCenter(c + QPoint(0, 34));
            hud.fillRect(hb, QColor(0, 0, 0, 140));
            hud.drawText(hb, Qt::AlignCenter, hint);
        }
        // Script errors stay in sight, a broken door should not be a mystery.
        int y = box.bottom() + 8;
        for (const QString& err : entities_->errors()) {
            QRect eb = hud.fontMetrics().boundingRect(err).adjusted(-8, -3, 8, 3);
            eb.moveTopLeft(QPoint(10, y));
            hud.fillRect(eb, QColor(150, 20, 20, 190));
            hud.drawText(eb, Qt::AlignCenter, err);
            y = eb.bottom() + 3;
        }
    }
    if (showTimes_ && !times_.isEmpty()) {
        QRect tb = hud.fontMetrics().boundingRect(times_).adjusted(-8, -4, 8, 4);
        tb.moveTopRight(QPoint(width() - 10, 10));
        hud.fillRect(tb, QColor(0, 0, 0, 120));
        hud.setPen(Qt::white);
        hud.drawText(tb, Qt::AlignCenter, times_);
    }
    hud.end();
    showOverlay();
    // what a frame takes, over half a second (F3; FORMA_GAME_TIMES=1: printed too)
    const double hudMs = part.nsecsElapsed() / 1e6;
    ++timed_.frames, timed_.all += since, timed_.simulate += simulated, timed_.draw += drawn, timed_.hud += hudMs;
    timed_.worst = std::max(timed_.worst, since);
    if (timed_.all >= 500) {
        const double n = timed_.frames;
        times_ = QStringLiteral("%1 fps   %2 ms, worst %3   physics %4   drawing %5   HUD %6   eased %7")
                     .arg(1000 * n / timed_.all, 0, 'f', 0).arg(timed_.all / n, 0, 'f', 1).arg(timed_.worst, 0, 'f', 1)
                     .arg(timed_.simulate / n, 0, 'f', 2).arg(timed_.draw / n, 0, 'f', 2).arg(timed_.hud / n, 0, 'f', 2).arg(smooth_ ? eased_ : 0);
        static const bool print = qEnvironmentVariableIsSet("FORMA_GAME_TIMES");
        if (print) std::printf("game: %s\n", qPrintable(times_)), std::fflush(stdout);
        // Keep it smooth: under 55 a second for a second and a half, the next dearest thing goes. (Not at the start,
        // while the probes and the shaders are made, nor for a stall: a window dragged or hidden. One after another is no
        // stall: every frame is that slow.)
        const bool stalled = timed_.worst > 250 && !std::exchange(stalled_, timed_.worst > 250);
        if (timed_.worst <= 250) stalled_ = false;
        if (stalled) quiet_ = std::max(quiet_, 2);
        else if (quiet_ > 0) --quiet_;
        else slow_ = 1000 * n / timed_.all < 55 ? slow_ + 1 : 0;
        // (and not where it is the physics that is slow: a poorer picture would not help)
        const bool drawing = timed_.simulate < timed_.all * 0.5;
        if (smooth_ && drawing && slow_ >= 3 && eased_ < kEaseSteps) setEased(eased_ + 1);
        timed_ = {};
    }
}

int GameWindow::actionOf(const QKeyEvent* e) {
    // By physical position first, so WASD also works on non-Latin keyboard layouts
    // (X keycodes, which Qt on Wayland reports the same).
    switch (e->nativeScanCode()) {
    case 25: return Forward; // W
    case 38: return Left;    // A
    case 39: return Back;    // S
    case 40: return Right;   // D
    default: break;
    }
    switch (e->key()) {
    case Qt::Key_W: return Forward;
    case Qt::Key_S: return Back;
    case Qt::Key_A: return Left;
    case Qt::Key_D: return Right;
    case Qt::Key_Shift: return Run;
    case Qt::Key_Space: return Jump;
    case Qt::Key_Left: return LookLeft;
    case Qt::Key_Right: return LookRight;
    case Qt::Key_Up: return LookUp;
    case Qt::Key_Down: return LookDown;
    default: return -1;
    }
}

void GameWindow::keyPressEvent(QKeyEvent* e) {
    if (e->isAutoRepeat()) return;
    if (e->nativeScanCode() == 26) { // E by position, for non-Latin layouts
        useAimed();
        return;
    }
    switch (e->key()) {
    case Qt::Key_Escape:
        if (captured_) setCaptured(false);
        else close();
        return;
    case Qt::Key_R:
        walker_.spawn(spawn_);
        walker_.setYaw(spawnYaw_);
        return;
    case Qt::Key_Tab:
        doc_.style.edges = !doc_.style.edges;
        return;
    case Qt::Key_E:
        useAimed();
        return;
    case Qt::Key_F3:
        showTimes_ = !showTimes_;
        return;
    case Qt::Key_F6:
        smooth_ = !smooth_;
        QSettings().setValue(QStringLiteral("game/keepSmooth"), smooth_);
        setEased(0);
        return;
    case Qt::Key_F11:
        setWindowState(windowState() ^ Qt::WindowFullScreen);
        return;
    case Qt::Key_F5:
        // Ray traced shadows from the sun and the lights, light rays.
        doc_.style.cinematic = !doc_.style.cinematic;
        setEased(0);   // (asked for: tried again)
        update();
        return;
    default: break;
    }
    const int a = actionOf(e);
    if (a >= 0) held_.insert(a);
}

void GameWindow::keyReleaseEvent(QKeyEvent* e) {
    if (e->isAutoRepeat()) return;
    const int a = actionOf(e);
    if (a >= 0) held_.erase(a);
}

QPoint GameWindow::centre() const { return rect().center(); }

void GameWindow::setCaptured(bool on) {
    if (on == captured_) return;
    captured_ = on;
    if (on) {
        setCursor(Qt::BlankCursor);
        grabMouse();
        setFocus();
        skipMotion_ = true;
        if (canWarp_) QCursor::setPos(mapToGlobal(centre()));
    } else {
        releaseMouse();
        unsetCursor();
    }
}

void GameWindow::mousePressEvent(QMouseEvent*) {
    if (captured_) useAimed();
    setCaptured(true);
}

void GameWindow::mouseMoveEvent(QMouseEvent* e) {
    if (!captured_) return;
    const QPoint now = e->position().toPoint();
    if (skipMotion_) {
        // The first report may still predate the warp to the centre.
        skipMotion_ = false;
        lastPos_ = now;
        if (canWarp_) QCursor::setPos(mapToGlobal(centre()));
        return;
    }
    const QPoint delta = now - (canWarp_ ? centre() : lastPos_);
    lastPos_ = now;
    if (delta.isNull()) return;
    const double kSensitivity = 0.0025 * player_.mouseSensitivity; // radians per pixel
    walker_.look(-delta.x() * kSensitivity, -delta.y() * kSensitivity);
    if (canWarp_) QCursor::setPos(mapToGlobal(centre()));
}

void GameWindow::focusOutEvent(QFocusEvent* e) {
    held_.clear();
    setCaptured(false);
    GpuWidget::focusOutEvent(e);
}

int runGameWindow(const QString& path, const Vec3& feet, double yaw) {
    // (a big world takes seconds to read and to build, and more to draw the first time: a window says so meanwhile)
    BusyWindow busy(nullptr, QStringLiteral("Game Mode"), false);
    busy.say(QStringLiteral("Opening the world…"));
    GameWindow w;
    QString error;
    if (!w.load(path, feet, yaw, &error, &busy)) {
        busy.close();
        QMessageBox::critical(nullptr, QStringLiteral("Game Mode"), QStringLiteral("Could not load the model: %1").arg(error));
        return 1;
    }
    busy.say(QStringLiteral("Drawing the world…"));
    w.show();
    QObject::connect(&w, &GpuWidget::frameSwapped, &w, [&busy] { busy.close(); }, Qt::SingleShotConnection);
    QTimer::singleShot(30000, &w, [&busy] { busy.close(); });   // (no frame shown by then: it goes anyway)
    return QApplication::exec();
}

} // namespace forma
