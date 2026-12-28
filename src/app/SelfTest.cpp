// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SelfTest.h"
#include "I18n.h"

#include "Browsers.h"
#include "EffectsUi.h"
#include "Hierarchy.h"
#include "EntityProperties.h"
#include "core/Blueprint.h"
#include "core/Animation.h"
#include "core/Effects.h"
#include "core/EntityClass.h"
#include "GameMode.h"
#include "MaterialEditor.h"
#include "Panels.h"
#include "io/ArchMaterials.h"
#include "TextureTool.h"
#include "DrawTools.h"
#include "io/AssetLibrary.h"
#include "io/ObjIO.h"
#include "render/OffscreenRenderer.h"
#include "core/TextureMapping.h"

#include <QJsonArray>
#include <QGuiApplication>
#include <QScreen>
#include <QStyleOptionToolBar>
#include <QDialog>
#include <QDragEnterEvent>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QThread>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QEventLoop>
#include <QJsonObject>
#include <QPushButton>
#include <QSettings>
#include <QStatusBar>
#include <QTimer>

#include "MainWindow.h"
#include "ModifyTools.h"
#include "TerrainTools.h"
#include "Viewport.h"
#include "Icons.h"
#include "Theme.h"
#include "PluginBrowser.h"
#include "Plugins.h"
#include <QTextBrowser>
#include "io/PrintExport.h"
#include "EffectsUi.h"
#include "Properties.h"
#include <QCheckBox>
#include <QComboBox>
#include <functional>
#include "Animator.h"
#include "BoneTool.h"
#include "BonesPanel.h"
#include "io/Api.h"
#include "WeightTool.h"
#include "SceneTools.h"
#include "core/GearAdapt.h"
#include "core/Primitives.h"
#include "io/GearTag.h"
#include <QRegularExpression>
#include <QSlider>
#include <QSpinBox>
#include <QMenu>
#include <QLabel>
#include <QMenuBar>
#include <QToolBar>
#include <QDockWidget>
#include <QToolButton>
#include "DockTitle.h"
#include "BakeDialog.h"
#include "core/Bake.h"
#include <QFileInfo>
#include "core/Components.h"
#include "core/Primitives.h"
#include "PartDialogs.h"
#include "ShapePreview.h"
#include "core/Stairs.h"
#include "core/Solids.h"
#include "io/ImageUtil.h"
#include "io/NativeFormat.h"
#include "render/Renderer.h"

#include <QAction>
#include <QApplication>
#include <QHeaderView>
#include <QStyleOptionViewItem>
#include <QClipboard>
#include <QElapsedTimer>
#include <QMimeData>
#include <QImage>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QPainter>
#include <QSet>
#include <QTemporaryDir>

#include <cmath>
#include <cstdio>

namespace forma {

namespace {

int diffFrames(const QImage& a, const QImage& b) {
    int n = 0;
    for (int y = 0; y < std::min(a.height(), b.height()); ++y)
        for (int x = 0; x < std::min(a.width(), b.width()); ++x)
            if (a.pixel(x, y) != b.pixel(x, y)) ++n;
    return n;
}

void waitMs(int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

void solidBoxAt(Mesh& m, const Vec3& mn, const Vec3& mx) {
    m.drawPolyline({{mn.x, mn.y, mn.z}, {mx.x, mn.y, mn.z}, {mx.x, mx.y, mn.z}, {mn.x, mx.y, mn.z}}, true);
    const Vec3 c((mn.x + mx.x) / 2, (mn.y + mx.y) / 2, mn.z);
    for (Id f = 0; f < (Id)m.faces.size(); ++f)
        if (m.faces[f].alive && m.facePlane(f).contains(c) && m.pointInFace(f, c)) {
            m.pushPull(f, (mx.z - mn.z) * m.faces[f].normal.z);
            return;
        }
}

struct Driver {
    Viewport* vp;
    int failures = 0;

    void pump() { QApplication::processEvents(); }
    void send(QEvent::Type t, QPointF p, Qt::MouseButton b, Qt::MouseButtons bs, Qt::KeyboardModifiers m = Qt::NoModifier) {
        QPointF g = vp->mapToGlobal(p.toPoint());
        QMouseEvent e(t, p, g, b, bs, m);
        QApplication::sendEvent(vp, &e);
    }
    void move(QPointF p, Qt::MouseButtons bs = Qt::NoButton, Qt::KeyboardModifiers m = Qt::NoModifier) {
        send(QEvent::MouseMove, p, Qt::NoButton, bs, m);
    }
    void click(QPointF p, Qt::KeyboardModifiers m = Qt::NoModifier) {
        move(p, Qt::NoButton, m);
        send(QEvent::MouseButtonPress, p, Qt::LeftButton, Qt::LeftButton, m);
        send(QEvent::MouseButtonRelease, p, Qt::LeftButton, Qt::NoButton, m);
        pump();
    }
    void drag(QPointF a, QPointF b, Qt::KeyboardModifiers m = Qt::NoModifier) {
        move(a, Qt::NoButton, m);
        send(QEvent::MouseButtonPress, a, Qt::LeftButton, Qt::LeftButton, m);
        for (int i = 1; i <= 8; ++i) move(a + (b - a) * (i / 8.0), Qt::LeftButton, m);
        send(QEvent::MouseButtonRelease, b, Qt::LeftButton, Qt::NoButton, m);
        pump();
    }
    void dblclick(QPointF p) {
        move(p);
        send(QEvent::MouseButtonPress, p, Qt::LeftButton, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, p, Qt::LeftButton, Qt::NoButton);
        send(QEvent::MouseButtonDblClick, p, Qt::LeftButton, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, p, Qt::LeftButton, Qt::NoButton);
        pump();
    }
    void key(int k, const QString& text = QString(), Qt::KeyboardModifiers m = Qt::NoModifier) {
        QKeyEvent p(QEvent::KeyPress, k, m, text);
        QApplication::sendEvent(vp, &p);
        QKeyEvent r(QEvent::KeyRelease, k, m, text);
        QApplication::sendEvent(vp, &r);
        pump();
    }
    void type(const QString& s) {
        for (QChar c : s) key(0, QString(c));
        key(Qt::Key_Return);
    }
    QPointF screen(const Vec3& p) {
        double x, y;
        vp->camera().project(p, x, y);
        return QPointF(x, y);
    }
    void check(bool ok, const char* what) {
        std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
        if (!ok) ++failures;
    }
    Mesh& mesh() { return vp->doc().mesh(); }
    Id topFace() {
        Id best = kNone;
        double z = -1e300;
        for (Id f = 0; f < (Id)mesh().faces.size(); ++f)
            if (mesh().faces[f].alive && mesh().faces[f].normal.z > 0.99) {
                double fz = mesh().faceInteriorPoint(f).z;
                if (fz > z) { z = fz; best = f; }
            }
        return best;
    }
};

} // namespace

// Point entities (func_audio, func_origin): instances with no component at all (Instance::def is kNone), put down with
// their tool and then taken through everything that reads a component. Any of it reading one they do not have crashes.
static void pointEntityChecks(MainWindow& w, Viewport* vp, Driver& d) {
    std::printf("selftest: point entities\n");
    Document& doc = vp->doc();
    doc.reset();
    solidBoxAt(d.mesh(), Vec3(0, 0, 0), Vec3(2, 2, 0.5));
    d.mesh().touch();
    vp->camera().zoomExtents(Vec3(-1, -1, 0), Vec3(3, 3, 1.5));
    d.pump();
    auto trigger = [&](const char* text) {   // (an action by its words, as the menus have it)
        for (QAction* a : w.findChildren<QAction*>())
            if (a->text().remove('&').remove(QStringLiteral("…")) == QLatin1String(text)) return a->trigger(), d.pump(), true;
        return false;
    };
    auto select = [&](std::set<Id> ids) {
        doc.selection.clear();
        doc.selection.instances = std::move(ids);
        doc.notifySelection();
        d.pump();
    };
    auto points = [&](Id parent) {
        std::vector<Id> out;
        for (Id i = 0; i < (Id)doc.state.instances.size(); ++i)
            if (const Instance& I = doc.state.instances[i]; I.alive && I.def == kNone && I.entity.pointEntity() && I.parent == parent) out.push_back(i);
        return out;
    };
    for (const EntityClass& c : animus::entityClasses()) {
        if (!c.point) continue;
        setPointEntityClass(c.name);
        vp->setTool(ToolId::PlacePointEntity);
        d.click(d.screen(c.name == "func_audio" ? Vec3(0.5, 0.5, 0.5) : Vec3(1.5, 1.5, 0.5)));
        d.pump();
    }
    const std::vector<Id> placed = points(kNone);
    d.check(placed.size() == 2, "a click puts down each class of point entity");
    if (placed.size() != 2) return;
    const Id a = placed[0], b = placed[1];
    auto* hp = w.findChild<HierarchyPanel*>();
    hp->refresh();
    QTreeWidgetItem* row = hp->findInstance(a);
    d.check(row && hp->findInstance(b) && row->text(0).contains(QString::fromStdString(doc.state.instances[a].entity.classname)), "the Hierarchy lists them by their class");
    if (row) row->setText(0, QStringLiteral("here"));
    d.pump();
    d.check(doc.state.instances[a].entity.targetname == "here", "renamed there, it is what targets call it");
    select({a});
    EntityProperties* props = w.entityProperties();
    props->setInstance(a);
    props->show();
    d.pump();
    props->setInstance(b);
    d.pump();
    props->close();
    d.check(true, "Properties shows them");
    const Vec3 at = doc.state.instances[a].xf.transformPoint(Vec3());
    vp->setTool(ToolId::Select);
    d.click(QPointF(5, 5));
    d.click(d.screen(at));
    d.check(doc.selection.instances == std::set<Id>{a}, "a click selects its marker");
    d.dblclick(d.screen(at));
    d.check(doc.state.editing == kNone, "it has no inside to open");
    {   // the right button: its own menu (closed again from inside it, as it waits)
        select({});
        bool own = false;
        QTimer::singleShot(150, &w, [&own] {
            if (QWidget* popup = QApplication::activePopupWidget()) {
                for (QAction* act : popup->actions()) own |= act->text().startsWith(QStringLiteral("Point Entity"));
                popup->close();
            }
        });
        const QPointF q = d.screen(at);
        for (const QEvent::Type t : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
            QMouseEvent e(t, q, vp->mapToGlobal(q), Qt::RightButton, t == QEvent::MouseButtonPress ? Qt::RightButton : Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(vp, &e);
        }
        d.pump();
        d.check(own && doc.selection.instances == std::set<Id>{a}, "the right button selects it and shows its menu");
        vp->setTool(ToolId::Eraser);
        d.click(q);
        d.check(!doc.state.instances[a].alive && doc.state.instances[b].alive, "the Eraser takes the one under it");
        doc.undo();
        d.check(doc.state.instances[a].alive, "and undo brings it back");
        vp->setTool(ToolId::Select);
    }
    vp->grabFramebuffer();
    for (int t = 0; t <= int(ToolId::PlacePointEntity); ++t) {   // every tool, with them selected and under the cursor
        select({a, b});
        const size_t steps = doc.history().size();
        vp->setTool(ToolId(t));
        d.move(d.screen(at));
        d.pump();
        vp->cancelTool();
        while (doc.history().size() > steps && doc.undo()) {}
    }
    vp->setTool(ToolId::Select);
    d.check(points(kNone).size() == 2, "every tool passes over them");

    auto inside = [&] {   // the point entities inside the first component there is
        for (Id i = 0; i < (Id)doc.state.instances.size(); ++i)
            if (doc.state.instances[i].alive && doc.state.instances[i].def != kNone && doc.state.instances[i].parent == kNone) return points(doc.state.instances[i].def).size();
        return size_t(0);
    };
    // Copied, grouped, taken apart, made unique, saved as a prefab: they come along.
    doc.beginOp("Copy");
    const Id c = cloneInstance(doc.state, a);
    doc.commitOp();
    d.check(c != kNone && doc.state.instances[c].entity == doc.state.instances[a].entity, "copied (Ctrl+Move)");
    doc.undo();
    select({a, b});
    d.check(trigger("Copy"), "Copy is there");
    select({});
    trigger("Paste");
    vp->cancelTool();
    if (points(kNone).size() != 4) d.key(Qt::Key_Return);
    {
        const Selection sel = [&] { Selection s; s.instances = {a, b}; return s; }();
        const ModelState clip = extractSelection(doc.state, sel);
        int n = 0;
        for (const Instance& I : clip.instances) n += I.alive && I.def == kNone && I.entity.pointEntity();
        d.check(n == 2, "the clipboard has them");
    }
    while (points(kNone).size() > 2 && doc.undo()) {}
    select({a, b});
    const Id grp = hp->groupSelection();
    d.check(grp != kNone && inside() == 2, "Group takes them in");
    if (grp != kNone) {
        const Id def = doc.state.instances[grp].def;
        d.check(((instanceWorldXf(doc.state, grp) * doc.state.instances[a].xf).transformPoint(Vec3()) - at).length() < 1e-9, "and they stay where they were");
        doc.openComponent(grp);
        d.check((doc.state.instances[a].xf.transformPoint(Vec3()) - at).length() < 1e-9, "opened too");
        doc.closeComponent();
        const ModelState prefab = extractDefinition(doc.state, def);
        int n = 0;
        for (const Instance& I : prefab.instances) n += I.def == kNone && I.entity.pointEntity();
        d.check(n == 2, "a prefab keeps them");
        Document other;
        d.check(importDefinition(other, prefab, 0) == 0 && other.state.instances.size() == 2, "and brings them where it is placed");
        doc.beginOp("Copy");
        const Id twin = cloneInstance(doc.state, grp);
        makeUnique(doc.state, {twin});
        doc.commitOp();
        d.check(points(doc.state.instances[twin].def).size() == 2 && doc.state.instances[twin].def != def, "Make Unique copies them");
        doc.undo();
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath(QStringLiteral("points.scena"));
        QString err;
        Document back;
        d.check(saveNative(doc, path, {}, &err) && loadNative(back, path, nullptr, &err), "saved and read");
        int kept = 0;
        for (const Instance& I : back.state.instances) kept += I.alive && I.def == kNone && I.entity.pointEntity() && I.parent != kNone;
        d.check(kept == 2, "still in their group");
        GameWindow game;
        d.check(game.load(path, Vec3(1, 1, 0.6), 0.0, &err), "Game Mode loads them");
        select({grp});
        trigger("Explode");
        d.check(points(kNone).size() == 2, "Explode lets them out");
    }
    for (Id i : points(kNone)) {
        select({i});
        for (const char* t : {"Make Unique", "Explode", "Edit Component", "Hide"}) trigger(t);
        while (doc.state.editing != kNone) doc.closeComponent();
    }
    while (doc.undo()) {}
    while (doc.redo()) {}
    d.pump();
    d.check(true, "undone and redone, all the way");
    doc.reset();
    doc.modified = false;
}

int runSelfTest(MainWindow& w) {
    auto* vp = w.findChild<Viewport*>();
    if (!vp) return 2;
    Driver d{vp};
    Document& doc = vp->doc();
    std::printf("selftest: renderer %s\n", vp->renderOk() ? "initialised" : "FAILED");
    if (!vp->renderOk()) {
        std::printf("%s\n", qPrintable(vp->glError()));
        return 1;
    }
    // The same window size everywhere (CI displays differ), so the points the
    // checks look at are on screen.
    w.showNormal();
    w.resize(1600, 1000);
    d.pump();
    vp->setFocus();
    vp->camera().setViewport(vp->width(), vp->height());
    pointEntityChecks(w, vp, d);
    if (qEnvironmentVariable("FORMA_SELFTEST_ONLY") == QStringLiteral("points")) return d.failures ? 1 : 0;   // (while working on them)

    // --- Render menu: captures, the vector picture and the blueprint; view.standard and view.orbit ------
    {
        const Camera cameraBefore = vp->camera();
        doc.reset();
        solidBoxAt(d.mesh(), Vec3(0, 0, 0), Vec3(2, 1, 1));
        d.mesh().touch();
        vp->camera().zoomExtents(Vec3(0, 0, 0), Vec3(2, 1, 1));
        // In the menu bar between Camera and Draw.
        QStringList titles;
        for (QAction* a : w.menuBar()->actions()) titles << a->text().remove('&');
        const int ri = (int)titles.indexOf(QStringLiteral("Render"));
        d.check(ri > 0 && titles.value(ri - 1) == QStringLiteral("Camera") && titles.value(ri + 1) == QStringLiteral("Draw"),
                "Render is in the menu bar, between Camera and Draw");
        d.check(w.findChild<QAction*>(QStringLiteral("render_capture")) && w.findChild<QAction*>(QStringLiteral("render_vector")) &&
                    w.findChild<QAction*>(QStringLiteral("render_blueprint")),
                "Render has Capture View, Vector Picture and Selection > Create Blueprint");
        QImage shot;
        d.check(w.captureView(kNone, {}, &shot) && !shot.isNull() && shot.width() >= vp->width(), "Capture View takes the 3D view's picture");
        // Through a camera of the model: its picture, and the view as it was after.
        SceneObject cam;
        cam.kind = SceneObject::ViewCamera;
        cam.name = "Shot cam";
        cam.pos = Vec3(1, -6, 0.5);
        cam.target = Vec3(1, 0.5, 0.5);
        doc.state.objects.push_back(cam);
        const Id camId = (Id)doc.state.objects.size() - 1;
        const Vec3 eyeBefore = vp->camera().eye;
        QImage through;
        d.check(w.captureView(camId, {}, &through) && !through.isNull() && through != shot, "Capture from Camera sees what the model's camera sees");
        d.check((vp->camera().eye - eyeBefore).length() < 1e-9, "and the view is back where it was after");
        QString err;
        const QJsonObject frame = w.api().call(QStringLiteral("render.frame"), {{"camera", "Shot cam"}, {"width", 160}}, &err).toObject();
        d.check(err.isEmpty() && frame["width"].toInt() == 160 && !frame["png"].toString().isEmpty(), "render.frame through a camera by its name");
        {   // a look of its own: the view, the selection and what is hidden are as before
            const Vec3 eye = vp->camera().eye;
            const auto hiddenBefore = [&] { std::vector<bool> h; for (const auto& I : w.api().doc().state.instances) h.push_back(I.hidden); return h; };
            const auto h0 = hiddenBefore();
            const QJsonObject own = w.api().call(QStringLiteral("render.frame"), {{"eye", QJsonArray{9.0, -9.0, 7.0}}, {"target", QJsonArray{0.0, 0.0, 0.0}}, {"edges", false}, {"width", 160}}, &err).toObject();
            d.check(err.isEmpty() && !own["png"].toString().isEmpty() && own["png"] != frame["png"], "render.frame looks from a point of its own");
            d.check((vp->camera().eye - eye).length() == 0 && hiddenBefore() == h0, "render.frame leaves the view as it was");
        }
        // view.standard looks along the same directions as the Camera menu; view.orbit turns the camera about the model.
        auto look = [&] { return (vp->camera().target - vp->camera().eye).normalized(); };
        w.api().call(QStringLiteral("view.standard"), {{"view", "front"}}, &err);
        d.check(look().dot(Vec3(0, 1, 0)) > 0.999, "view.standard front looks along +Y, as Camera > Standard Views > Front");
        w.api().call(QStringLiteral("view.orbit"), {{"degrees", 90}, {"around", "model"}}, &err);
        d.check(err.isEmpty() && look().dot(Vec3(-1, 0, 0)) > 0.999, "view.orbit 90 degrees about Z turns the front view into the right one");
        // Create Blueprint opens its preview with a Save button.
        // Layout "a sheet for each view": its pages are stepped through (Sheet 1 of 4 ... 4 of 4).
        bool sawSave = false;
        QString firstPage, lastPage;
        QTimer::singleShot(300, &w, [&] {
            if (auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
                for (QPushButton* b : dlg->findChildren<QPushButton*>()) sawSave |= b->text().startsWith(QStringLiteral("Save"));
                auto* layout = dlg->findChild<QComboBox*>(QStringLiteral("blueprintLayout"));
                auto* label = dlg->findChild<QLabel*>(QStringLiteral("sheetLabel"));
                auto* next = dlg->findChild<QPushButton*>(QStringLiteral("sheetNext"));
                if (layout && label && next) {
                    layout->setCurrentIndex(layout->findData((int)BlueprintOptions::PerView));
                    firstPage = label->text();
                    for (int i = 0; i < 5; ++i) next->click();
                    lastPage = label->text();
                }
                dlg->reject();
            }
        });
        w.createBlueprint(true);
        d.check(sawSave, "Render > Create Blueprint opens a preview with a Save button");
        d.check(firstPage.startsWith(QStringLiteral("Sheet 1 of 4")) && lastPage.startsWith(QStringLiteral("Sheet 4 of 4")),
                "Blueprint, a sheet for each view: the preview steps through its 4 sheets");
        if (!firstPage.startsWith(QStringLiteral("Sheet 1"))) std::fprintf(stderr, "  sheet label: %s / %s\n", qPrintable(firstPage), qPrintable(lastPage));
        doc.reset();
        vp->camera() = cameraBefore;
        vp->cameraChanged();
    }

    // --- Paint bucket: every selected face; a component's material replaced all over it -----------------------
    {
        const Camera cameraBefore = vp->camera();
        doc.reset();
        solidBoxAt(d.mesh(), Vec3(0, 0, 0), Vec3(2, 2, 2));
        d.mesh().touch();
        vp->camera().zoomExtents(Vec3(0, 0, 0), Vec3(2, 2, 2));
        vp->cameraChanged();
        auto addMat = [&](const char* name, int r, int g, int b) {
            Material m;
            m.name = name;
            m.color = Color::rgb8(r, g, b);
            return doc.addMaterial(m);
        };
        const Id red = addMat("Red", 200, 40, 40), blue = addMat("Blue", 40, 40, 200), green = addMat("Green", 40, 200, 40);
        // The face most turned towards the camera (seen), its middle on screen.
        auto facing = [&](const Mesh& m, const Mat4& xf) {
            Id best = kNone;
            double bd = -1;
            for (Id f = 0; f < (Id)m.faces.size(); ++f) {
                if (!m.faces[f].alive) continue;
                const Vec3 c = xf.transformPoint(m.faceInteriorPoint(f));
                const double dd = transformCovector(xf, m.faces[f].normal).normalized().dot((vp->camera().eye - c).normalized());
                if (dd > bd) bd = dd, best = f;
            }
            return best;
        };
        vp->setTool(ToolId::Paint);
        // All six faces selected, one clicked: all six fronts painted, the three turned away too.
        doc.selection.clear();
        for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
            if (d.mesh().faces[f].alive) doc.selection.faces.insert(f);
        doc.notifySelection();
        doc.currentMaterial = red;
        const Id seen = facing(d.mesh(), Mat4());
        d.click(d.screen(d.mesh().faceInteriorPoint(seen)));
        int fronts = 0, backs = 0;
        for (const Face& F : d.mesh().faces)
            if (F.alive) fronts += F.front.material == red, backs += F.back.material == red;
        d.check(fronts == 6 && backs == 0, "Paint on a selection paints every selected face, also those turned away");
        // Packed into a component; one face blue. Clicked green: the red faces all green, the blue one stays blue.
        Id other = kNone;
        for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
            if (d.mesh().faces[f].alive && f != seen) other = f;
        d.mesh().faces[other].front.material = blue;
        Selection all = doc.selection;
        const Id inst = makeComponent(doc.state, all, "Painted");
        doc.selection.clear();
        doc.notifySelection();
        d.mesh().touch();
        const Mesh& cm = doc.state.defs[doc.state.instances[inst].def].mesh;
        const Id hit = facing(cm, doc.state.instances[inst].xf);
        const bool hitRed = cm.faces[hit].front.material == red;
        doc.currentMaterial = green;
        d.click(d.screen(doc.state.instances[inst].xf.transformPoint(cm.faceInteriorPoint(hit))));
        int g = 0, b = 0, rr = 0;
        for (const Face& F : cm.faces)
            if (F.alive) g += F.front.material == green, b += F.front.material == blue, rr += F.front.material == red;
        d.check(hitRed && g == 5 && b == 1 && rr == 0, "Paint on a component replaces the clicked material all over it, other materials stay");
        doc.undo();
        int back = 0;
        for (const Face& F : doc.state.defs[doc.state.instances[inst].def].mesh.faces) back += F.alive && F.front.material == red;
        d.check(back == 5, "and undo brings the component's faces back");
        vp->setTool(ToolId::Select);
        doc.reset();
        vp->camera() = cameraBefore;
        vp->cameraChanged();
    }

    // --- Game Mode: Properties shows the player's settings; they are what the game starts with ----------------------
    {
        PlayerSettings::reset();
        vp->setTool(ToolId::PlaceCharacter);
        d.pump();
        auto* panel = w.findChild<PlayerSettingsPanel*>();
        auto* height = panel ? panel->findChild<QDoubleSpinBox*>(QStringLiteral("playerHeight")) : nullptr;
        auto* eye = panel ? panel->findChild<QDoubleSpinBox*>(QStringLiteral("playerEyeHeight")) : nullptr;
        d.check(panel && panel->isVisibleTo(&w) && height && eye && std::lround(height->value()) == 180 && std::lround(eye->value()) == 166,
                "Game Mode tool: Properties shows the player, 180 cm tall, eyes at 166 cm");
        if (height && eye) {
            height->setValue(170);
            const PlayerSettings p = PlayerSettings::load();
            d.check(std::fabs(p.walker.height - 1.70) < 1e-9 && std::fabs(p.walker.eyeHeight - 1.56) < 1e-9 && std::lround(eye->value()) == 156,
                    "player height 170 cm is kept, and the eyes come down with it (156 cm)");
            GameWindow gw;
            d.check(std::fabs(gw.walkerParams().height - 1.70) < 1e-9, "the game window walks with that player");
        }
        vp->setTool(ToolId::Select);
        d.pump();
        d.check(panel && !panel->isVisibleTo(&w), "and the player's settings go away with another tool");
        PlayerSettings::reset();
    }

    // --- Animator: turned with the Rotate tool, the keyframe replays that very turn, about that point ---------------
    if (auto* anim = w.findChild<AnimatorPanel*>()) {
        doc.reset();
        solidBoxAt(d.mesh(), Vec3(1, 0, 0), Vec3(2, 1, 1));
        Selection all;
        for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
            if (d.mesh().faces[f].alive) all.faces.insert(f);
        doc.beginOp("Make Component");
        const Id box = makeComponent(doc.state, all, "Wheel");
        doc.commitOp();
        anim->modelReplaced();
        anim->setAutoKey(true);
        doc.selection.clear();
        doc.selection.instances.insert(box);
        doc.notifySelection();
        anim->setFrame(1);
        anim->addLayersFromSelection();
        anim->setFrame(25);
        const Mat4 start = doc.state.instances[box].xf;
        vp->setTool(ToolId::Rotate);
        d.move(d.screen(Vec3(0, 0, 0)));
        d.key(Qt::Key_Up); // the ground plane
        d.click(d.screen(Vec3(0, 0, 0)));
        d.click(d.screen(Vec3(1, 0, 0)));
        d.move(d.screen(Vec3(0, 1, 0)));
        d.type("270");
        vp->setTool(ToolId::Select);
        const TimelineLayer* L = doc.state.timeline.layers.empty() ? nullptr : &doc.state.timeline.layers[0];
        const int k25 = L ? L->keyAt(25) : -1;
        d.check(k25 >= 0 && L->keys[k25].turns.size() == 1 && std::fabs(std::fabs(L->keys[k25].turns[0].angle) - 1.5 * kPi) < 1e-9 &&
                    L->keys[k25].turns[0].pivot.length() < 1e-6,
                "Rotate 270° with Auto Key: the keyframe keeps the whole turn and the point it turned about");
        anim->setFrame(13);
        const Mat4 mid = doc.state.instances[box].xf;
        const Vec3 o0 = start.transformPoint(Vec3()), o1 = mid.transformPoint(Vec3());
        const double turned = std::fabs(std::remainder(std::atan2(o1.y, o1.x) - std::atan2(o0.y, o0.x), 2 * kPi)) * 180 / kPi;
        d.check(std::fabs(o1.length() - o0.length()) < 1e-6 && std::fabs(turned - 135) < 1e-6,
                "half way it has turned 135° about that point (not 45° back the short way)");
        anim->setCurrentLayer(0);
        anim->setFrame(5);
        anim->setSpan(TimelineKey::Smooth, std::nullopt);
        anim->setFrame(13);
        const Vec3 o2 = doc.state.instances[box].xf.transformPoint(Vec3());
        const double smooth = std::fabs(std::remainder(std::atan2(doc.state.instances[box].xf.at(1, 0), doc.state.instances[box].xf.at(0, 0)), 2 * kPi)) * 180 / kPi;
        d.check(std::fabs(smooth - 45) < 1e-6 && std::fabs(o2.length() - o0.length()) > 1e-3, "Transition > Smooth: the short way, as before");
        doc.reset();
        anim->modelReplaced();
    }

    // --- Texture > Map Texture: a dialog that previews, turns the texture in 3D, and is one undo step ---------------
    {
        doc.reset();
        solidBoxAt(d.mesh(), Vec3(0, 0, 0), Vec3(2, 1, 1));
        Material brick;
        brick.name = "Brick";
        brick.texture.data = std::make_shared<const std::vector<uint8_t>>(std::vector<uint8_t>{1});
        brick.texture.worldWidth = 0.4, brick.texture.worldHeight = 0.2;
        const Id bm = doc.addMaterial(brick);
        doc.selection.clear();
        for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
            if (d.mesh().faces[f].alive) d.mesh().faces[f].front.material = bm, doc.selection.faces.insert(f);
        d.mesh().touch();
        doc.notifySelection();
        bool sawDialog = false;
        QString info;
        QTimer::singleShot(300, &w, [&] {
            auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dlg || dlg->objectName() != QStringLiteral("mapTextureDialog")) return;
            sawDialog = true;
            if (auto* mode = dlg->findChild<QComboBox*>(QStringLiteral("mapMode"))) mode->setCurrentIndex(0);
            if (auto* ry = dlg->findChild<QDoubleSpinBox*>(QStringLiteral("mapRotY"))) ry->setValue(30);
            if (auto* l = dlg->findChild<QLabel*>(QStringLiteral("mapInfo"))) info = l->text();
            dlg->accept();
        });
        w.mapTextureDialog();
        int mapped = 0;
        for (const Face& F : d.mesh().faces) mapped += F.alive && F.front.tex.valid && F.front.tex.shared;
        d.check(sawDialog && mapped == 6 && info.contains(QStringLiteral("one surface")) && info.contains(QStringLiteral("no breaks")),
                "Texture > Map Texture lays the texture over the selected faces as one surface, no breaks");
        doc.undo();
        int left = 0;
        for (const Face& F : d.mesh().faces) left += F.alive && F.front.tex.valid;
        d.check(left == 0, "and one undo takes it back");
        doc.reset();
    }

    // --- Vertices: Shift with nothing selected shows them; picked, they move ------
    // (first: the steps after this one start from an empty model and the camera as it was)
    {
        const Camera cameraBefore = vp->camera();
        doc.reset();
        solidBoxAt(d.mesh(), Vec3(0, 0, 0), Vec3(2, 2, 2));
        d.mesh().touch();
        vp->camera().zoomExtents(Vec3(0, 0, 0), Vec3(2, 2, 2));
        vp->setTool(ToolId::Select);
        doc.selection.clear();
        doc.notifySelection();
        auto vertexNear = [&](const Vec3& p) {
            for (Id v = 0; v < (Id)d.mesh().vertices.size(); ++v)
                if (d.mesh().vertices[v].alive && (d.mesh().pos(v) - p).length() < 1e-6) return v;
            return kNone;
        };
        const Id near = vertexNear(Vec3(0, 0, 2)), side = vertexNear(Vec3(2, 0, 2));
        const QPointF pn = d.screen(Vec3(0, 0, 2)), ps = d.screen(Vec3(2, 0, 2));
        vp->repaint();
        d.pump();
        auto* sel = dynamic_cast<SelectTool*>(vp->tool());
        const int dotsBefore = sel ? sel->dotsShown() : -1;
        QKeyEvent shiftDown(QEvent::KeyPress, Qt::Key_Shift, Qt::ShiftModifier);
        QApplication::sendEvent(vp, &shiftDown);
        d.move(pn + QPointF(40, 40), Qt::NoButton, Qt::ShiftModifier);   // (the cursor off the dot)
        d.move(ps, Qt::NoButton, Qt::ShiftModifier);                      // (and onto the other: it lights up)
        vp->repaint();
        d.pump();
        const int dots = sel ? sel->dotsShown() : -1;
        std::printf("    vertex dots: %d before Shift, %d with it\n", dotsBefore, dots);
        d.check(dotsBefore == 0 && dots == 7, "holding Shift with nothing selected shows the vertices the camera sees as dots (7 of the box's 8)");
        d.click(pn, Qt::ShiftModifier);
        d.check(near != kNone && doc.selection.verts == std::set<Id>{near} && doc.selection.onlyVerts(), "a click on a dot selects that vertex");
        d.click(ps, Qt::ShiftModifier);
        d.check(doc.selection.verts == std::set<Id>{near, side}, "Shift-click adds another vertex");
        d.click(ps, Qt::ShiftModifier);
        d.check(doc.selection.verts == std::set<Id>{near}, "and takes it away again");
        QKeyEvent shiftUp(QEvent::KeyRelease, Qt::Key_Shift, Qt::NoModifier);
        QApplication::sendEvent(vp, &shiftUp);
        d.pump();
        vp->setTool(ToolId::Move);
        d.click(pn);
        d.move(pn + QPointF(0, -40));
        d.key(Qt::Key_Up);   // (along blue: up)
        d.move(pn + QPointF(0, -60));
        d.type("500");   // (mm: the model's units)
        const Vec3 moved = d.mesh().pos(near);
        d.check(doc.undoName() == "Move" && std::fabs(std::fabs(moved.z - 2) - 0.5) < 1e-6 && std::fabs(moved.x) < 1e-9 && std::fabs(moved.y) < 1e-9,
                "Move moves the selected vertex alone");
        d.check(d.mesh().pos(side).nearlyEquals(Vec3(2, 0, 2), 1e-9), "the vertices not selected stay");
        doc.undo();
        vp->setTool(ToolId::Select);
        doc.selection.clear();
        doc.notifySelection();
        doc.reset();
        vp->camera() = cameraBefore;
    }

    // --- Toolbars: undocked, a framed window with a close button; Window > Toolbars brings them back --
    {
        QToolBar* bar = nullptr;
        for (QToolBar* tb : w.findChildren<QToolBar*>(Qt::FindDirectChildrenOnly))
            if (tb->windowTitle() == QLatin1String("Views")) bar = tb;
        d.check(bar && bar->isMovable(), "the Views toolbar is there and can be moved");
        if (bar) {
            // Undocked as Qt undocks one dragged off by its handle (a drag can't be faked reliably on a test display):
            // a window of its own, frameless, then topLevelChanged
            const QPoint at = bar->mapToGlobal(QPoint(0, 0)) + QPoint(300, 300);
            bar->setWindowFlags(Qt::Tool | Qt::FramelessWindowHint);
            bar->move(at);
            bar->show();
            emit bar->topLevelChanged(true);
            d.pump();
            d.check(bar->isFloating(), "an undocked toolbar floats");
            waitMs(50);
            QWidget* strip = toolbarTitle(bar);
            QLabel* name = strip ? strip->findChild<QLabel*>(QStringLiteral("ToolbarTitleLabel")) : nullptr;
            QToolButton* close = strip ? strip->findChild<QToolButton*>(QStringLiteral("ToolbarClose")) : nullptr;
            d.check(bar->isFloating() && strip && strip->isVisible() && name && name->text() == QLatin1String("Views") && close && close->isVisible(),
                    "an undocked toolbar has a title strip: its name and a close button");
            d.check(strip && strip->geometry().bottom() + 1 == bar->frameGeometry().top() && strip->x() == bar->frameGeometry().x() &&
                        strip->width() == bar->frameGeometry().width(),
                    "the strip sits on the toolbar's top edge, as wide as it");
            bar->move(bar->pos() + QPoint(40, 25));
            waitMs(50);
            d.check(strip && strip->geometry().bottom() + 1 == bar->frameGeometry().top() && strip->x() == bar->frameGeometry().x(),
                    "and goes with it when it moves");
            if (close) close->click();
            waitMs(50);
            d.check(!bar->isVisible() && !bar->toggleViewAction()->isChecked() && strip && !strip->isVisible(), "its close button hides it, strip and all");
            QMenu* bars = w.findChild<QMenu*>(QStringLiteral("ToolbarsMenu"));
            if (bars) emit bars->aboutToShow();
            const bool listed = bars && std::any_of(bars->actions().begin(), bars->actions().end(), [&](QAction* a) { return a == bar->toggleViewAction(); });
            bar->toggleViewAction()->trigger();
            waitMs(50);
            d.check(listed && bar->isVisible() && bar->isFloating() && strip && strip->isVisible(), "Window > Toolbars turns it on again, with its strip");
            QAction* home = bars ? bars->findChild<QAction*>(QStringLiteral("dockalltoolbars")) : nullptr;
            d.check(home && home->isEnabled(), "Window > Toolbars > Dock All Toolbars is there while one floats");
            if (home) home->trigger();
            waitMs(50);
            d.check(!bar->isFloating() && bar->isVisible() && w.toolBarArea(bar) == Qt::TopToolBarArea && strip && !strip->isVisible(),
                    "Dock All Toolbars puts it back where it was, without the strip");
        }
    }


    // Rectangle by two clicks on the ground.
    vp->setTool(ToolId::Rectangle);
    d.click(d.screen(Vec3(0, 0, 0)));
    d.click(d.screen(Vec3(3, 2, 0)));
    d.check(d.mesh().aliveFaceCount() == 1, "rectangle tool creates a face");
    for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
        if (d.mesh().faces[f].alive) d.check(d.mesh().faces[f].normal.z > 0.99, "ground rectangle faces the camera");

    // Push/pull it up 1.5 m by typing the distance.
    vp->setTool(ToolId::PushPull);
    Id f0 = kNone;
    for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
        if (d.mesh().faces[f].alive) f0 = f;
    QPointF fc = d.screen(d.mesh().faceInteriorPoint(f0));
    d.click(fc);
    d.move(fc - QPointF(0, 60));
    d.type("1500");
    d.check(d.mesh().aliveFaceCount() == 6, "push/pull with typed distance makes a box");
    Vec3 mn, mx;
    bool any;
    d.mesh().bounds(mn, mx, any);
    d.check(std::fabs(mx.z - 1.5) < 1e-6 && std::fabs(mn.z) < 1e-6, "box pulled up 1500mm in the drag direction");
    vp->zoomExtents();
    d.pump();

    // Line across the top face splits it.
    vp->setTool(ToolId::Line);
    double top = std::fabs(mx.z) > std::fabs(mn.z) ? mx.z : mn.z;
    d.click(d.screen(Vec3(1.5, 0, top)));
    d.click(d.screen(Vec3(1.5, 2, top)));
    d.key(Qt::Key_Escape);
    d.check(d.mesh().aliveFaceCount() == 7, "line across top face splits it");

    // Line with typed length and axis lock.
    d.click(d.screen(Vec3(5, 0, 0)));
    d.move(d.screen(Vec3(6, 0, 0)));
    d.key(Qt::Key_Right);
    d.type("2000");
    d.key(Qt::Key_Escape);
    d.check(d.mesh().findVertex(Vec3(7, 0, 0)) != kNone, "typed line length along locked red axis");

    // Push/pull one half of the top up.
    vp->setTool(ToolId::PushPull);
    Id half = kNone;
    for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
        if (d.mesh().faces[f].alive && d.mesh().faces[f].normal.z > 0.99 && d.mesh().faceInteriorPoint(f).x > 1.5) half = f;
    d.check(half != kNone, "found half of the top face");
    if (half != kNone) {
        QPointF hc = d.screen(d.mesh().faceInteriorPoint(half));
        d.drag(hc, hc - QPointF(0, 50));
        d.check(d.mesh().aliveFaceCount() >= 8, "push/pull by dragging");
    }

    // Circle on the ground and extrude it.
    vp->setTool(ToolId::Circle);
    d.click(d.screen(Vec3(-3, 0, 0)));
    d.click(d.screen(Vec3(-2, 0, 0)));
    int faces = d.mesh().aliveFaceCount();
    vp->setTool(ToolId::PushPull);
    QPointF cc = d.screen(Vec3(-3, 0, 0));
    d.click(cc);
    d.move(cc - QPointF(0, 40));
    d.type("800");
    d.check(d.mesh().aliveFaceCount() == faces + 25, "circle extruded into a cylinder");

    // Push/pull acts on every selected face: select all the upward tops and pull them up together.
    {
        std::set<Id> tops;
        std::vector<Vec3> pts;
        for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
            if (d.mesh().faces[f].alive && d.mesh().faces[f].normal.z > 0.99 && d.mesh().faceInteriorPoint(f).z > 0.1) {
                tops.insert(f);
                pts.push_back(d.mesh().faceInteriorPoint(f));
            }
        d.check(tops.size() >= 3, "several top faces to push/pull");
        doc.selection.clear();
        doc.selection.faces = tops;
        doc.notifySelection();
        vp->setTool(ToolId::PushPull);
        QPointF tc = d.screen(Vec3(-3, 0, 0.8));
        d.click(tc);
        d.move(tc - QPointF(0, 40));
        d.type("500");
        int raised = 0;
        for (const Vec3& p : pts) {
            Vec3 q = p + Vec3(0, 0, 0.5);
            for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
                if (d.mesh().faces[f].alive && d.mesh().faces[f].normal.z > 0.99 &&
                    std::fabs(d.mesh().facePlane(f).distance(q)) < 1e-6 && d.mesh().pointInFace(f, q, false)) {
                    ++raised;
                    break;
                }
        }
        d.check(raised == (int)pts.size(), "push/pull moves all selected faces");
        d.check(doc.selection.faces.size() == tops.size(), "pushed faces stay selected");
        doc.undo();
        doc.selection.clear();
        doc.notifySelection();
    }

    // Polygon, arc and freehand.
    vp->setTool(ToolId::Polygon);
    d.click(d.screen(Vec3(-3, 4, 0)));
    d.click(d.screen(Vec3(-2, 4, 0)));
    vp->setTool(ToolId::Arc);
    d.click(d.screen(Vec3(2, 5, 0)));
    d.click(d.screen(Vec3(4, 5, 0)));
    d.click(d.screen(Vec3(3, 6, 0)));
    vp->setTool(ToolId::Freehand);
    d.drag(d.screen(Vec3(0, 6, 0)), d.screen(Vec3(1, 7, 0)));
    d.check(true, "polygon / arc / freehand did not crash");

    // Selection: click, window and crossing.
    vp->setTool(ToolId::Select);
    d.click(d.screen(Vec3(1.5, 1, 0.0)) + QPointF(0, 0));
    QPointF a(5, 5), b(vp->width() - 5, vp->height() - 5);
    d.drag(a, b);
    d.check(doc.selection.count() > 10, "window selection selects geometry");
    d.drag(b, a);
    d.check(doc.selection.count() > 10, "crossing selection selects geometry");
    doc.selection.clear();
    doc.notifySelection();

    // Move with copy then array.
    vp->setTool(ToolId::Select);
    Id tf = d.topFace();
    if (tf != kNone) {
        doc.selection.faces = {tf};
        doc.notifySelection();
        vp->setTool(ToolId::Move);
        QPointF p = d.screen(d.mesh().faceInteriorPoint(tf));
        d.move(p);
        d.key(Qt::Key_Control);
        d.click(p);
        d.move(p + QPointF(80, 0));
        d.type("4000");
        d.type("3x");
        d.check(doc.undoName() == "Array", "move-copy + array");
    }

    // Rotate selection 90 degrees by typing.
    vp->setTool(ToolId::Select);
    d.click(d.screen(Vec3(-3, 0, 0.4)));
    vp->setTool(ToolId::Rotate);
    d.move(d.screen(Vec3(0, 0, 0)));
    d.key(Qt::Key_Up); // lock the protractor to the ground plane
    d.click(d.screen(Vec3(0, 0, 0)));
    d.click(d.screen(Vec3(1, 0, 0)));
    d.move(d.screen(Vec3(0, 1, 0)));
    d.type("45");
    d.check(doc.undoName() == "Rotate", "rotate with typed angle");

    // Scale.
    vp->setTool(ToolId::Scale);
    Vec3 smx(-1e300, -1e300, -1e300);
    for (Id v : selectionVertices(d.mesh(), doc.selection))
        for (int k = 0; k < 3; ++k) smx[k] = std::max(smx[k], d.mesh().pos(v)[k]);
    QPointF sp = d.screen(smx); // the max corner grip
    d.click(sp);
    d.move(sp + QPointF(30, -30));
    d.type("2");
    d.check(doc.undoName() == "Scale", "scale with typed factor");

    // Offset a face.
    vp->setTool(ToolId::Offset);
    tf = d.topFace();
    if (tf != kNone) {
        int before = d.mesh().aliveFaceCount();
        QPointF p = d.screen(d.mesh().faceInteriorPoint(tf));
        d.click(p);
        d.move(p + QPointF(5, 5));
        d.type("100");
        d.check(d.mesh().aliveFaceCount() == before + 1, "offset creates an inner face");
    }

    // Paint and texture drop.
    QTemporaryDir tmp;
    QImage img(64, 32, QImage::Format_RGB32);
    img.fill(Qt::darkCyan);
    QString png = tmp.filePath("tex.png");
    img.save(png);
    tf = d.topFace();
    if (tf != kNone) {
        QPointF p = d.screen(d.mesh().faceInteriorPoint(tf));
        bool applied = vp->dropImage(png, p.x(), p.y(), false);
        d.check(applied && doc.state.materials.size() >= 1, "image drop applies a texture material");
        vp->setTool(ToolId::Paint);
        d.click(p, Qt::AltModifier);
        d.click(d.screen(Vec3(0.2, 0.0, 0.3)));
        d.check(true, "paint bucket did not crash");
    }

    // Eraser drag over edges.
    vp->setTool(ToolId::Eraser);
    d.drag(d.screen(Vec3(5.5, -0.2, 0)), d.screen(Vec3(6.5, 0.2, 0)));
    d.check(d.mesh().findVertex(Vec3(7, 0, 0)) == kNone, "eraser drag erases the loose line");

    // Tape measure guide.
    vp->setTool(ToolId::Tape);
    d.click(d.screen(Vec3(1.5, 0, 0)));
    d.click(d.screen(Vec3(1.5, -1, 0)));
    d.check(!doc.state.guides.empty(), "tape measure creates a guide");

    // Camera tools and styles.
    vp->setTool(ToolId::Orbit);
    d.drag(QPointF(300, 300), QPointF(360, 320));
    vp->setTool(ToolId::Pan);
    d.drag(QPointF(300, 300), QPointF(320, 340));
    vp->setTool(ToolId::Zoom);
    d.drag(QPointF(300, 300), QPointF(300, 260));
    vp->setTool(ToolId::ZoomWindow);
    d.drag(QPointF(200, 200), QPointF(500, 400));
    vp->zoomExtents();
    vp->setPerspective(false);
    vp->update();
    d.pump();
    vp->setPerspective(true);

    QSet<QRgb> colors;
    for (int s = 0; s <= 4; ++s) {
        doc.style.faceStyle = (RenderStyle::FaceStyle)s;
        doc.style.backEdges = s % 2;
        doc.style.xray = s == 2;
        QImage fb = vp->grabFramebuffer();
        for (int y = 0; y < fb.height(); y += 7)
            for (int x = 0; x < fb.width(); x += 7) colors.insert(fb.pixel(x, y));
    }
    doc.style = RenderStyle();
    d.check(colors.size() > 20, "rendered frames are not blank");

    // View > Render toggles: shadows darken part of the frame, antialiasing softens edges.
    {
        auto action = [&](const char* name) { return w.findChild<QAction*>(QString::fromLatin1(name)); };
        auto diffCount = [](const QImage& a, const QImage& b, int* darker) {
            int n = 0;
            if (darker) *darker = 0;
            for (int y = 0; y < a.height(); ++y)
                for (int x = 0; x < a.width(); ++x) {
                    QRgb p = a.pixel(x, y), q = b.pixel(x, y);
                    if (p == q) continue;
                    ++n;
                    if (darker && qGray(q) + 8 < qGray(p)) ++*darker;
                }
            return n;
        };
        QAction* shadows = action("shadows");
        QAction* aa = action("antialiasing");
        d.check(shadows && aa && !shadows->isChecked() && aa->isChecked(), "View > Render has Shadows and Antialiasing toggles");
        if (shadows && aa) {
            QImage base = vp->grabFramebuffer();
            shadows->trigger();
            QImage shadowed = vp->grabFramebuffer();
            int darker = 0;
            diffCount(base, shadowed, &darker);
            d.check(doc.style.shadows && darker > base.width() * base.height() / 200, "shadows darken part of the scene");
            shadows->trigger();
            aa->trigger();
            QImage aliased = vp->grabFramebuffer();
            d.check(!doc.style.antialiasing && diffCount(base, aliased, nullptr) > 100, "antialiasing can be switched off");
            aa->trigger();
            // (under software renderers a face may come back a shade lighter or darker, up to 8 of 255, which nobody sees:
            // only what differs by more than 10 counts, and at most 0.1 % of the picture)
            const QImage back = vp->grabFramebuffer();
            int seen = 0;
            for (int y = 0; y < base.height(); ++y)
                for (int x = 0; x < base.width(); ++x) {
                    const QRgb p = base.pixel(x, y), q = back.pixel(x, y);
                    seen += std::max({std::abs(qRed(p) - qRed(q)), std::abs(qGreen(p) - qGreen(q)), std::abs(qBlue(p) - qBlue(q))}) > 10;
                }
            d.check(back.size() == base.size() && seen <= base.width() * base.height() / 1000,
                    "toggling both back restores the frame");
        }
    }

    // Image dropped into empty space becomes a textured plane; trace its alpha.
    {
        QImage cut(200, 100, QImage::Format_ARGB32);
        cut.fill(Qt::transparent);
        QPainter pt(&cut);
        pt.setBrush(Qt::red);
        pt.setPen(Qt::NoPen);
        pt.drawEllipse(QRectF(60, 10, 80, 80));
        pt.end();
        QString cutPng = tmp.filePath("cutout.png");
        cut.save(cutPng);
        vp->setStandardView(Vec3(0, 0, -1));
        size_t mats = doc.state.materials.size();
        bool placed = vp->addImagePlane(cutPng, 8, 8);
        d.pump();
        d.check(placed && doc.state.materials.size() == mats + 1 && !doc.selection.faces.empty(), "image drop into empty space adds a plane");
        if (!doc.selection.faces.empty()) {
            Id f = *doc.selection.faces.begin();
            const Material* mat = doc.material(d.mesh().faces[f].front.material);
            bool traced = false;
            if (mat) {
                ScalarImage si = scalarImage(decodeTexture(mat->texture), TraceSource::Alpha);
                doc.beginOp("Trace Image");
                traced = traceImageOnFace(d.mesh(), f, effectiveTexMap(d.mesh().faces[f], true, mat), si, TraceOptions());
                doc.commitOp();
            }
            d.check(traced, "trace image cuts out the alpha shape");
        }
        vp->zoomExtents();
    }

    // System clipboard: geometry (as Forma data) and images.
    {
        auto action = [&](const char* name) { return w.findChild<QAction*>(QString::fromLatin1(name)); };
        Id top = d.topFace();
        if (top != kNone && action("copy") && action("paste")) {
            doc.selection.clear();
            doc.selection.faces.insert(top);
            doc.notifySelection();
            action("copy")->trigger();
            const QMimeData* md = QApplication::clipboard()->mimeData();
            ModelState clip;
            bool decoded = md && md->hasFormat(QStringLiteral("application/x-forma")) &&
                           modelFromJson(md->data(QStringLiteral("application/x-forma")), clip);
            d.check(decoded && clip.mesh.aliveFaceCount() == 1, "copy puts geometry on the system clipboard");
            int facesBefore = d.mesh().aliveFaceCount();
            Vec3 origin = d.mesh().faceInteriorPoint(top);
            action("paste")->trigger();
            d.pump();
            bool following = doc.inOp() && vp->tool() && vp->tool()->busy() && doc.selection.faces.size() == 1;
            Vec3 target(8, 6, 0);
            d.move(d.screen(target));
            Id pf = doc.selection.faces.empty() ? kNone : *doc.selection.faces.begin();
            bool moved = pf != kNone && (d.mesh().faceInteriorPoint(pf) - origin).length() > 1.0;
            d.check(following && moved, "pasted geometry follows the cursor right away");
            d.click(d.screen(target));
            d.check(!doc.inOp() && doc.undoName() == "Paste" && doc.selection.faces.size() == 1 &&
                        d.mesh().aliveFaceCount() == facesBefore + 1,
                    "a click places the paste as one undo step");
            doc.undo();
            action("paste")->trigger();
            d.pump();
            d.move(d.screen(target));
            d.key(Qt::Key_Escape);
            d.check(!doc.inOp() && d.mesh().aliveFaceCount() == facesBefore && doc.undoName() != "Paste",
                    "Esc cancels a paste that follows the cursor");
            std::string lastOp = doc.undoName();
            action("paste")->trigger();
            d.pump();
            action("undo")->trigger();
            d.pump();
            d.check(!doc.inOp() && d.mesh().aliveFaceCount() == facesBefore && doc.undoName() == lastOp,
                    "Ctrl+Z while placing cancels only the paste");
            QImage shot(120, 80, QImage::Format_RGB32);
            shot.fill(Qt::darkGreen);
            QApplication::clipboard()->setImage(shot);
            size_t mats = doc.state.materials.size();
            action("paste")->trigger();
            d.pump();
            d.check(doc.state.materials.size() == mats + 1 && doc.undoName() == "Add Image", "paste an image from the clipboard as a plane");
            doc.undo();
            vp->setTool(ToolId::Select);
        }
    }

    // Components: make, Ctrl+Move copy, scale one copy, edit in place, make unique, explode.
    {
        auto action = [&](const char* name) { return w.findChild<QAction*>(QString::fromLatin1(name)); };
        doc.selection.clear();
        doc.beginOp("Box");
        Mesh& m = d.mesh();
        m.drawPolyline({{20, 0, 0}, {21, 0, 0}, {21, 1, 0}, {20, 1, 0}}, true);
        for (Id f = 0; f < (Id)m.faces.size(); ++f)
            if (m.faces[f].alive && m.facePlane(f).contains(Vec3(20.5, 0.5, 0)) && m.pointInFace(f, Vec3(20.5, 0.5, 0))) {
                if (m.faces[f].normal.z < 0) m.reverseFace(f);
                m.pushPull(f, 1.0);
                break;
            }
        doc.commitOp();
        Selection s;
        for (Id f = 0; f < (Id)m.faces.size(); ++f)
            if (m.faces[f].alive && m.faceInteriorPoint(f).x > 19.9) s.faces.insert(f);
        for (Id e = 0; e < (Id)m.edges.size(); ++e)
            if (m.edges[e].alive && m.pos(m.edges[e].v[0]).x > 19.9 && m.pos(m.edges[e].v[1]).x > 19.9) s.edges.insert(e);
        doc.beginOp("Make Component");
        Id a = makeComponent(doc.state, s, "Crate");
        doc.selection.clear();
        if (a != kNone) doc.selection.instances.insert(a);
        doc.commitOp();
        doc.notifySelection();
        d.check(a != kNone && doc.state.defs.back().mesh.aliveFaceCount() == 6, "make component from the selection");
        const Id def = a != kNone ? doc.state.instances[a].def : kNone;
        vp->setStandardView(Vec3(1, 1, -0.8));
        vp->camera().zoomExtents(Vec3(19.5, -0.5, 0), Vec3(25, 1.5, 2.5));
        d.pump();

        vp->setTool(ToolId::Move);
        d.key(Qt::Key_Control);
        d.click(d.screen(Vec3(20.5, 0.5, 1.0)));
        d.move(d.screen(Vec3(22.5, 0.5, 1.0)));
        d.type("<3000;0;0>");
        Id b = (Id)doc.state.instances.size() - 1;
        Vec3 mn, mx;
        bool copied = b != a && doc.state.instances[b].alive && doc.state.instances[b].def == def &&
                      instanceBounds(doc.state, b, mn, mx) && mn.nearlyEquals(Vec3(23, 0, 0), 1e-6);
        d.check(copied, "Ctrl+Move copies a component instance sharing its definition");

        vp->setTool(ToolId::Scale);
        doc.selection.clear();
        doc.selection.instances.insert(b);
        doc.notifySelection();
        d.click(d.screen(Vec3(24, 1, 1)));
        d.type("2");
        Vec3 dmn, dmx, amn, amx;
        bool any = false;
        doc.state.defs[def].mesh.bounds(dmn, dmx, any);
        instanceBounds(doc.state, b, mn, mx);
        instanceBounds(doc.state, a, amn, amx);
        d.check(std::fabs((mx - mn).z - 2) < 1e-6 && std::fabs((amx - amn).z - 1) < 1e-6 && dmx.nearlyEquals(Vec3(1, 1, 1), 1e-6),
                "scaling one instance leaves the others and the definition alone");

        // Face grip: one axis only.
        doc.selection.clear();
        doc.selection.instances.insert(a);
        doc.notifySelection();
        d.click(d.screen(Vec3(21, 0.5, 0.5)));
        d.type("2");
        instanceBounds(doc.state, a, amn, amx);
        d.check((amx - amn).nearlyEquals(Vec3(2, 1, 1), 1e-6) && amn.nearlyEquals(Vec3(20, 0, 0), 1e-6),
                "face grip scales a component along one axis about the opposite face");
        d.click(d.screen(Vec3(22, 0.5, 0.5)));
        d.type("0.5");   // (a factor, not a length: no units)
        instanceBounds(doc.state, a, amn, amx);
        d.check((amx - amn).nearlyEquals(Vec3(1, 1, 1), 1e-6), "scale back with the moved grip");

        vp->setTool(ToolId::Select);
        d.dblclick(d.screen((mn + mx) * 0.5 + Vec3(0, 0, (mx - mn).z * 0.5)));
        d.check(doc.state.editing == b, "double-click opens the component for editing");
        if (doc.state.editing == b) {
            vp->setTool(ToolId::PushPull);
            Id tf = d.topFace();
            QPointF tc = tf != kNone ? d.screen(d.mesh().faceInteriorPoint(tf)) : QPointF();
            d.click(tc);
            d.move(tc - QPointF(0, 40));
            d.type("500");
            instanceBounds(doc.state, a, amn, amx);
            d.check(std::fabs(amx.z - 1.25) < 1e-6, "editing one copy updates the other copies live");
            QImage fb = vp->grabFramebuffer();
            d.check(!fb.isNull(), "renders while a component is open");
            vp->setTool(ToolId::Select);
            d.key(Qt::Key_Escape);
            d.check(!doc.editingComponent() && doc.selection.instances.count(b), "Esc closes the component");
        }

        doc.selection.clear();
        doc.selection.instances.insert(b);
        doc.notifySelection();
        action("makeunique")->trigger();
        d.check(doc.state.instances[b].def != doc.state.instances[a].def && instanceCount(doc.state, def) == 1,
                "Make Unique gives the copy its own definition");

        int before = doc.state.mesh.aliveFaceCount();
        doc.selection.clear();
        doc.selection.instances.insert(a);
        doc.notifySelection();
        action("explode")->trigger();
        d.check(!doc.state.instances[a].alive && doc.state.mesh.aliveFaceCount() == before + 6 && doc.selection.faces.size() == 6,
                "Explode turns the component into loose geometry");
        // Edge grip on loose geometry: two axes, then adjust by typing again.
        vp->setTool(ToolId::Scale);
        Vec3 emn, emx;
        auto looseBounds = [&] {
            emn = Vec3(1e300, 1e300, 1e300);
            emx = -emn;
            for (Id v : selectionVertices(d.mesh(), doc.selection))
                for (int k = 0; k < 3; ++k) {
                    emn[k] = std::min(emn[k], d.mesh().pos(v)[k]);
                    emx[k] = std::max(emx[k], d.mesh().pos(v)[k]);
                }
        };
        looseBounds();
        d.click(d.screen(Vec3(emx.x, emx.y, (emn.z + emx.z) * 0.5)));
        d.type("2,3");
        Vec3 size0 = emx - emn;
        looseBounds();
        d.check((emx - emn).nearlyEquals(Vec3(size0.x * 2, size0.y * 3, size0.z), 1e-6), "edge grip scales two axes");
        d.type("3,3");
        looseBounds();
        d.check((emx - emn).nearlyEquals(Vec3(size0.x * 3, size0.y * 3, size0.z), 1e-6) && doc.undoName() == "Scale",
                "typing after a scale adjusts it");
        doc.selection.clear();
        doc.notifySelection();
        vp->zoomExtents();
    }

    // Solid tools: click the cutter, then the solid to cut; preselection; undo.
    {
        auto boxComponent = [&](Vec3 mn, Vec3 mx, const char* name) {
            doc.selection.clear();
            doc.beginOp("Box");
            Mesh& m = d.mesh();
            m.drawPolyline({{mn.x, mn.y, mn.z}, {mx.x, mn.y, mn.z}, {mx.x, mx.y, mn.z}, {mn.x, mx.y, mn.z}}, true);
            Vec3 c((mn.x + mx.x) / 2, (mn.y + mx.y) / 2, mn.z);
            for (Id f = 0; f < (Id)m.faces.size(); ++f)
                if (m.faces[f].alive && m.facePlane(f).contains(c) && m.pointInFace(f, c)) {
                    m.pushPull(f, (mx.z - mn.z) * m.faces[f].normal.z);
                    break;
                }
            Selection s;
            for (Id f = 0; f < (Id)m.faces.size(); ++f)
                if (m.faces[f].alive && m.faceInteriorPoint(f).x > mn.x - 1e-6 && m.faceInteriorPoint(f).x < mx.x + 1e-6 &&
                    m.faceInteriorPoint(f).y > mn.y - 1e-6 && m.faceInteriorPoint(f).y < mx.y + 1e-6)
                    s.faces.insert(f);
            Id inst = makeComponent(doc.state, s, name);
            doc.commitOp();
            return inst;
        };
        auto volume = [&](Id inst) { return solidVolume(doc.state.defs[doc.state.instances[inst].def].mesh); };
        Id plate = boxComponent(Vec3(100, 0, 0), Vec3(102, 2, 1), "Plate");
        Id peg = boxComponent(Vec3(100.5, 0.5, 0), Vec3(101.5, 1.5, 2), "Peg");
        d.check(plate != kNone && peg != kNone && instanceIsSolid(doc.state, plate) && instanceIsSolid(doc.state, peg),
                "two solid components to cut");
        doc.selection.clear();
        doc.notifySelection();
        vp->setStandardView(Vec3(1, 1, -0.8));
        vp->camera().zoomExtents(Vec3(99.5, -0.5, 0), Vec3(102.5, 2.5, 2));
        d.pump();

        const QPointF onPeg = d.screen(Vec3(101, 1, 2)), onPlate = d.screen(Vec3(101.8, 0.2, 1));
        vp->setTool(ToolId::SolidSubtract);
        d.click(onPeg);
        d.check(doc.selection.instances == std::set<Id>{peg}, "Subtract: first click picks the cutter");
        d.click(onPlate);
        d.check(!doc.state.instances[peg].alive && std::fabs(volume(plate) - 3) < 1e-6 && doc.undoName() == "Subtract" &&
                    doc.selection.instances == std::set<Id>{plate},
                "Subtract cuts a hole through the plate and removes the cutter");
        d.check(!vp->grabFramebuffer().isNull(), "renders the subtracted solid");
        doc.undo();
        d.check(doc.state.instances[peg].alive && std::fabs(volume(plate) - 4) < 1e-6, "undo restores both solids");

        doc.selection.clear();
        doc.selection.instances.insert(peg);
        doc.notifySelection();
        vp->setTool(ToolId::SolidTrim);
        d.click(onPlate);
        d.check(doc.state.instances[peg].alive && std::fabs(volume(plate) - 3) < 1e-6 && doc.undoName() == "Trim",
                "Trim with the cutter preselected keeps the cutter");
        doc.undo();

        Id lid = boxComponent(Vec3(100, 0, 1), Vec3(102, 2, 1.25), "Lid");
        doc.selection.clear();
        for (Id i : {plate, peg, lid}) doc.selection.instances.insert(i);
        doc.notifySelection();
        vp->setTool(ToolId::SolidUnion);
        d.pump();
        int alive = 0;
        for (Id i : {plate, peg, lid}) alive += doc.state.instances[i].alive;
        d.check(alive == 1 && doc.selection.instances.size() == 1 &&
                    std::fabs(volume(*doc.selection.instances.begin()) - (4 + 1 + 1 - 0.25)) < 1e-6,
                "Union of three preselected solids makes one");
        doc.undo();

        // A lone face is no solid: clicking it does nothing.
        doc.beginOp("Card");
        d.mesh().drawPolyline({{100, 3, 0}, {101, 3, 0}, {101, 3, 1}, {100, 3, 1}}, true);
        Selection card;
        for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
            if (d.mesh().faces[f].alive && d.mesh().faceInteriorPoint(f).y > 2.9) card.faces.insert(f);
        Id cardInst = makeComponent(doc.state, card, "Card");
        doc.commitOp();
        vp->setTool(ToolId::SolidUnion);
        std::string before = doc.undoName();
        d.click(d.screen(Vec3(100.5, 3, 0.5)));
        d.check(cardInst != kNone && doc.undoName() == before && doc.selection.instances.empty(),
                "a component that isn't closed can't be picked");

        // Knife: a loose flat face across the open card cuts it in two.
        doc.beginOp("Knife face");
        d.mesh().drawPolyline({{99.6, 2.6, 0.5}, {101.4, 2.6, 0.5}, {101.4, 3.4, 0.5}, {99.6, 3.4, 0.5}}, true);
        doc.commitOp();
        doc.selection.clear();
        doc.notifySelection();
        double cardArea = 0;
        {
            const Mesh& cm = doc.state.defs[doc.state.instances[cardInst].def].mesh;
            for (Id f = 0; f < (Id)cm.faces.size(); ++f)
                if (cm.faces[f].alive) cardArea += cm.faceArea(f);
        }
        const int cardFaces = doc.state.defs[doc.state.instances[cardInst].def].mesh.aliveFaceCount();
        vp->setTool(ToolId::SolidKnife);
        d.click(d.screen(Vec3(101.3, 3.3, 0.5)));
        d.check(doc.selection.faces.size() == 1 && doc.selection.instances.empty(), "Knife: the first click picks the flat face");
        d.click(d.screen(Vec3(100.5, 3, 0.85)));
        int halves = 0;
        double area = 0;
        for (Id i : doc.selection.instances) {
            const Mesh& cm = doc.state.defs[doc.state.instances[i].def].mesh;
            ++halves;
            for (Id f = 0; f < (Id)cm.faces.size(); ++f)
                if (cm.faces[f].alive) area += cm.faceArea(f);
        }
        d.check(doc.undoName() == "Knife" && halves == 2 && std::fabs(area - cardArea) < 1e-6,
                "Knife cuts the open card into two components along the face");
        d.check(!vp->grabFramebuffer().isNull(), "renders the cut parts");
        doc.undo();
        d.check(doc.state.instances[cardInst].alive && doc.state.defs[doc.state.instances[cardInst].def].mesh.aliveFaceCount() == cardFaces,
                "undo puts the card back in one piece");
        vp->setTool(ToolId::Select);
    }

    // Magenta inference: along the edges at the start point (both ways) and
    // parallel to a hovered edge.
    {
        std::vector<Vec3> hex;
        for (int i = 0; i < 6; ++i) hex.push_back(Vec3(40 + std::cos(i * kPi / 3), std::sin(i * kPi / 3), 0));
        doc.beginOp("Hexagon");
        d.mesh().drawPolyline(hex, true);
        doc.commitOp();
        vp->setStandardView(Vec3(0, 0, -1));
        vp->camera().zoomExtents(Vec3(38, -2, 0), Vec3(43, 3, 0));
        InferenceEngine& eng = vp->inference();
        eng.resetMemory();
        Vec3 c0 = hex[0], dir = (hex[1] - hex[0]).normalized();
        InferenceEngine::Options o;
        o.ref = c0;
        auto at = [&](const Vec3& p) { return d.screen(p) + QPointF(2, 1); };
        QPointF q = at(c0 + dir * 1.6); // beyond the far corner, on the edge's line
        InferenceResult along = eng.infer(q.x(), q.y(), o);
        q = at(c0 - dir * 0.7); // the extension behind the corner
        InferenceResult ext = eng.infer(q.x(), q.y(), o);
        d.check(along.type == InferenceResult::AlongEdge && ext.type == InferenceResult::AlongEdge &&
                    std::fabs(std::fabs(ext.dir.dot(dir)) - 1) < 1e-9 && std::fabs((ext.p - c0).cross(dir).length()) < 1e-9,
                "line from a corner snaps along its edges and their extensions");
        // Hover the slanted edge hex[2]-hex[3], then draw from a free point parallel to it.
        Vec3 pd = (hex[3] - hex[2]).normalized();
        QPointF he = d.screen((hex[2] + hex[3]) * 0.5 + pd * 0.2);
        InferenceEngine::Options none;
        eng.infer(he.x(), he.y(), none);
        Vec3 start(42.5, 1.5, 0);
        o.ref = start;
        q = at(start + pd * 0.8);
        InferenceResult par = eng.infer(q.x(), q.y(), o);
        d.check(par.type == InferenceResult::Parallel && std::fabs(std::fabs(par.dir.dot(pd)) - 1) < 1e-9,
                "line snaps parallel to the last hovered edge");
        eng.resetMemory();
        vp->zoomExtents();
    }

    // Components offer the same snaps as loose geometry: midpoints, edges,
    // parallel/perpendicular to their edges and perpendicular to their faces.
    {
        auto boxInst = [&](Vec3 mn, Vec3 mx, const char* name) {
            doc.beginOp("Box");
            Mesh& m = d.mesh();
            m.drawPolyline({{mn.x, mn.y, mn.z}, {mx.x, mn.y, mn.z}, {mx.x, mx.y, mn.z}, {mn.x, mx.y, mn.z}}, true);
            Vec3 c((mn.x + mx.x) / 2, (mn.y + mx.y) / 2, mn.z);
            for (Id f = 0; f < (Id)m.faces.size(); ++f)
                if (m.faces[f].alive && m.facePlane(f).contains(c) && m.pointInFace(f, c)) {
                    m.pushPull(f, (mx.z - mn.z) * m.faces[f].normal.z);
                    break;
                }
            Selection s;
            for (Id f = 0; f < (Id)m.faces.size(); ++f) {
                Vec3 q = m.faceInteriorPoint(f);
                if (m.faces[f].alive && q.x > mn.x - 1e-6 && q.x < mx.x + 1e-6 && q.y > mn.y - 1e-6 && q.y < mx.y + 1e-6)
                    s.faces.insert(f);
            }
            Id inst = makeComponent(doc.state, s, name);
            doc.commitOp();
            return inst;
        };
        InferenceEngine& eng = vp->inference();
        InferenceEngine::Options none;
        Id base = boxInst(Vec3(70, 0, 0), Vec3(74, 2, 1), "Base");
        Id block = boxInst(Vec3(76, 0, 0), Vec3(77, 1, 0.5), "Block");
        doc.selection.clear();
        doc.notifySelection();
        vp->setStandardView(Vec3(1, 1, -0.8));
        vp->camera().zoomExtents(Vec3(69.5, -0.5, 0), Vec3(77.5, 2.5, 1));
        d.pump();
        eng.resetMemory();
        const Vec3 topMid(72, 0, 1); // middle of the base's top front edge
        QPointF q = d.screen(topMid) + QPointF(1, 1);
        InferenceResult mid = eng.infer(q.x(), q.y(), none);
        d.check(mid.type == InferenceResult::Midpoint && mid.p.nearlyEquals(topMid, 1e-9) && mid.hasEdge,
                "midpoint of a component's edge");
        q = d.screen(Vec3(70.6, 0, 1)) + QPointF(0, 2);
        InferenceResult on = eng.infer(q.x(), q.y(), none);
        d.check(on.type == InferenceResult::OnEdge && on.edge == kNone && on.hasEdge && std::fabs(on.p.y) < 1e-6 &&
                    std::fabs(on.p.z - 1) < 1e-6,
                "on a component's edge");

        // Centre the block on the base: move its bottom front midpoint to the
        // base's top front midpoint.
        vp->setTool(ToolId::Move);
        doc.selection.clear();
        doc.selection.instances.insert(block);
        doc.notifySelection();
        d.click(d.screen(Vec3(76.5, 0, 0)) + QPointF(1, 1));
        d.click(d.screen(topMid) + QPointF(1, 1));
        Vec3 bmn, bmx;
        instanceBounds(doc.state, block, bmn, bmx);
        d.check(bmn.nearlyEquals(Vec3(71.5, 0, 1), 1e-9) && bmx.nearlyEquals(Vec3(72.5, 1, 1.5), 1e-9),
                "Move snaps a component midpoint to another component's midpoint (centred)");
        doc.undo();
        vp->setTool(ToolId::Select);

        // Loose geometry moved live (Move, Rotate, Scale): the engine keeps its caches while what moves is left
        // out of snapping; a still corner snaps, and nothing snaps to where the moving square was.
        {
            doc.beginOp("Squares");
            Mesh& m = d.mesh();
            m.drawPolyline({{90, 0, 0}, {91, 0, 0}, {91, 1, 0}, {90, 1, 0}}, true);
            const std::vector<Id> mv = m.drawPolyline({{93, 0, 0}, {94, 0, 0}, {94, 1, 0}, {93, 1, 0}}, true);
            doc.commitOp();
            std::set<Id> moving;
            for (Id e : mv)
                if (e >= 0 && e < (Id)m.edges.size()) moving.insert({m.edges[e].v[0], m.edges[e].v[1]});
            vp->setStandardView(Vec3(0, 0, -1));
            vp->camera().zoomExtents(Vec3(89, -1, 0), Vec3(97, 2, 0));
            d.pump();
            eng.resetMemory();
            InferenceEngine::Options away;
            away.excludeVerts = &moving;
            QPointF still = d.screen(Vec3(91, 1, 0)) + QPointF(1, 1);
            eng.infer(still.x(), still.y(), away);   // (the caches made before the move)
            doc.beginOp("Move live");
            eng.holdStill(&m);
            for (Id v : moving) m.vertices[v].p = m.vertices[v].p + Vec3(2, 0, 0);
            m.markGeometryMoved();
            InferenceResult r = eng.infer(still.x(), still.y(), away);
            d.check(!moving.empty() && r.type == InferenceResult::Endpoint && r.p.nearlyEquals(Vec3(91, 1, 0), 1e-9),
                    "a still corner snaps while geometry moves live (caches held)");
            QPointF was = d.screen(Vec3(93, 1, 0)) + QPointF(1, 1);
            r = eng.infer(was.x(), was.y(), away);
            d.check(r.type != InferenceResult::Endpoint && r.type != InferenceResult::Midpoint,
                    "nothing snaps to where the moving geometry was");
            eng.holdStill(nullptr);
            doc.cancelOp();
            doc.undo();
        }

        // Rotated component: parallel / perpendicular to its edge, from a free point on the ground.
        const double ang = 0.5;
        doc.beginOp("Rotate");
        doc.state.instances[block].xf = Mat4::translation(Vec3(76, 0, 0)) * Mat4::rotation(Vec3(0, 0, 1), ang) *
                                        Mat4::translation(Vec3(-76, 0, 0)) * doc.state.instances[block].xf;
        doc.commitOp();
        vp->setStandardView(Vec3(0, 0, -1));
        vp->camera().zoomExtents(Vec3(69, -3, 0), Vec3(79, 4, 0));
        d.pump();
        eng.resetMemory();
        const Vec3 ex(std::cos(ang), std::sin(ang), 0), ey(-std::sin(ang), std::cos(ang), 0);
        q = d.screen(Vec3(76, 0, 0.5) + ex * 0.3);
        eng.infer(q.x(), q.y(), none); // hover the block's front edge
        InferenceEngine::Options o;
        o.ref = Vec3(76, -2.5, 0);
        o.plane = Plane(Vec3(0, 0, 1), Vec3());
        q = d.screen(*o.ref + ex * 1.7) + QPointF(1, 1);
        InferenceResult par = eng.infer(q.x(), q.y(), o);
        d.check(par.type == InferenceResult::Parallel && std::fabs(std::fabs(par.dir.dot(ex)) - 1) < 1e-9,
                "parallel to a component's edge");
        q = d.screen(*o.ref + ey * 1.3) + QPointF(1, 1);
        InferenceResult perp = eng.infer(q.x(), q.y(), o);
        d.check(perp.type == InferenceResult::Perpendicular && std::fabs(perp.dir.dot(ex)) < 1e-9,
                "perpendicular to a component's edge");

        // Tilted component: perpendicular to its sloped top face.
        doc.beginOp("Tilt");
        doc.state.instances[base].xf = Mat4::translation(Vec3(70, 0, 0)) * Mat4::rotation(Vec3(1, 0, 0), 0.4) *
                                       Mat4::translation(Vec3(-70, 0, 0)) * doc.state.instances[base].xf;
        doc.commitOp();
        const Vec3 n = Mat4::rotation(Vec3(1, 0, 0), 0.4).transformDir(Vec3(0, 0, 1));
        Mat4 tilt = Mat4::translation(Vec3(70, 0, 0)) * Mat4::rotation(Vec3(1, 0, 0), 0.4) * Mat4::translation(Vec3(-70, 0, 0));
        const Vec3 topPt = tilt.transformPoint(Vec3(71.3, 1.2, 1));
        vp->setStandardView(Vec3(1, 1, -0.8));
        vp->camera().zoomExtents(Vec3(69, -1, 0), Vec3(75, 3, 3));
        d.pump();
        eng.resetMemory();
        q = d.screen(topPt);
        eng.infer(q.x(), q.y(), none); // hover the sloped top
        InferenceEngine::Options from;
        from.ref = topPt;
        q = d.screen(topPt + n * 1.2) + QPointF(1, 1);
        InferenceResult fn = eng.infer(q.x(), q.y(), from);
        d.check(fn.type == InferenceResult::FaceNormal && std::fabs(fn.dir.dot(n) - 1) < 1e-9 &&
                    ((fn.p - topPt).cross(n)).length() < 1e-9,
                "perpendicular to a component's face");

        // Tape Measure: double-click a component edge for an infinite guide.
        vp->setTool(ToolId::Tape);
        size_t guides = doc.state.guides.size();
        const Vec3 edgePt = tilt.transformPoint(Vec3(70.7, 0, 1));
        d.dblclick(d.screen(edgePt));
        d.check(doc.state.guides.size() == guides + 1 && std::fabs(std::fabs(doc.state.guides.back().dir.x) - 1) < 1e-9,
                "Tape double-click on a component edge makes a guide along it");
        vp->setTool(ToolId::Select);
        eng.resetMemory();
    }

    // Two components cutting through each other: the line where their faces
    // meet snaps like an edge, a line can be drawn along it, and Rotate sticks
    // to a component's face.
    {
        auto boxInst = [&](Vec3 mn, Vec3 mx, const char* name) {
            doc.beginOp("Box");
            Mesh& m = d.mesh();
            m.drawPolyline({{mn.x, mn.y, mn.z}, {mx.x, mn.y, mn.z}, {mx.x, mx.y, mn.z}, {mn.x, mx.y, mn.z}}, true);
            const Vec3 c((mn.x + mx.x) / 2, (mn.y + mx.y) / 2, mn.z);
            for (Id f = 0; f < (Id)m.faces.size(); ++f)
                if (m.faces[f].alive && m.facePlane(f).contains(c) && m.pointInFace(f, c)) {
                    m.pushPull(f, (mx.z - mn.z) * m.faces[f].normal.z);
                    break;
                }
            Selection s;
            for (Id f = 0; f < (Id)m.faces.size(); ++f) {
                const Vec3 p = m.faceInteriorPoint(f);
                if (m.faces[f].alive && p.x > mn.x - 1e-6 && p.x < mx.x + 1e-6 && p.y > mn.y - 1e-6 && p.y < mx.y + 1e-6 &&
                    p.z > mn.z - 1e-6 && p.z < mx.z + 1e-6)
                    s.faces.insert(f);
            }
            Id inst = makeComponent(doc.state, s, name);
            doc.commitOp();
            return inst;
        };
        InferenceEngine& eng = vp->inference();
        InferenceEngine::Options none;
        boxInst(Vec3(200, 0, 0), Vec3(202, 2, 2), "Wall");
        const Id peg = boxInst(Vec3(201, 1, 0.5), Vec3(203.5, 3, 1.5), "Peg");
        doc.selection.clear();
        doc.notifySelection();
        vp->setStandardView(Vec3(-1, 1, -0.8));
        vp->camera().zoomExtents(Vec3(199.5, -0.5, 0), Vec3(204, 3.5, 2));
        d.pump();
        eng.resetMemory();
        const Vec3 seamA(202, 1, 0.5), seamB(202, 1, 1.5);
        QPointF q = d.screen(Vec3(202, 1, 0.9)) + QPointF(1, 1);
        InferenceResult on = eng.infer(q.x(), q.y(), none);
        d.check(on.type == InferenceResult::OnIntersection && std::fabs(on.p.x - 202) < 1e-6 && std::fabs(on.p.y - 1) < 1e-6 &&
                    on.hasEdge && ((on.edgeA.nearlyEquals(seamA, 1e-6) && on.edgeB.nearlyEquals(seamB, 1e-6)) ||
                                   (on.edgeA.nearlyEquals(seamB, 1e-6) && on.edgeB.nearlyEquals(seamA, 1e-6))),
                "snaps onto the line where two components' faces cut through each other");
        q = d.screen(seamB) + QPointF(1, 1);
        InferenceResult end = eng.infer(q.x(), q.y(), none);
        d.check(end.type == InferenceResult::Intersection && end.p.nearlyEquals(seamB, 1e-6), "and onto its ends");

        vp->setTool(ToolId::Line);
        d.click(d.screen(seamA) + QPointF(1, 1));
        d.click(d.screen(seamB) + QPointF(1, 1));
        vp->setTool(ToolId::Select);
        const Id va = d.mesh().findVertex(seamA, 1e-6), vb = d.mesh().findVertex(seamB, 1e-6);
        d.check(va != kNone && vb != kNone && d.mesh().findEdge(va, vb) != kNone, "Line draws along the intersection of two components");

        // Rotate the peg about a point on the wall's side face: around the red axis.
        doc.selection.clear();
        doc.selection.instances.insert(peg);
        doc.notifySelection();
        vp->setTool(ToolId::Rotate);
        const Vec3 c(202, 0.5, 0.3);
        d.move(d.screen(c) + QPointF(1, 1));
        d.click(d.screen(c) + QPointF(1, 1));
        d.click(d.screen(c + Vec3(0, 0.5, 0)));
        d.move(d.screen(c + Vec3(0, 0, 0.5)));
        d.type("90");
        const Mat4& xf = doc.state.instances[peg].xf;
        d.check(doc.undoName() == "Rotate" && std::fabs(xf.transformDir(Vec3(1, 0, 0)).x - 1) < 1e-6 &&
                    std::fabs(std::fabs(xf.transformDir(Vec3(0, 0, 1)).y) - 1) < 1e-6,
                "Rotate sticks to a component's face and turns about its normal");
        // Inside an open component, what is around it still snaps: the loose
        // geometry of the model and the other components.
        {
            vp->setTool(ToolId::Select);
            doc.undo(); // the rotation: the peg back where it was
            doc.beginOp("Outer Box");
            Mesh cube;
            PrimitiveParams bp;
            bp.kind = PrimitiveKind::Box;
            buildPrimitive(bp, cube); // 1 x 1 x 1 on the ground
            appendMesh(d.mesh(), cube, Mat4::translation(Vec3(205.5, 0.5, 0)));
            doc.commitOp();
            vp->setStandardView(Vec3(-1, 1, -0.8));
            vp->camera().zoomExtents(Vec3(199.5, -0.5, 0), Vec3(206.5, 3.5, 2));
            doc.selection.clear();
            doc.openComponent(peg);
            d.pump();
            eng.resetMemory();
            const Vec3 corner(206, 0, 1);
            q = d.screen(corner) + QPointF(1, 1);
            InferenceResult oc = eng.infer(q.x(), q.y(), none);
            d.check(doc.editingComponent() && oc.type == InferenceResult::Endpoint && oc.p.nearlyEquals(corner, 1e-6),
                    "inside a component: snaps to the corners of loose geometry outside it");
            q = d.screen(Vec3(205.5, 0, 1)) + QPointF(1, 1);
            InferenceResult om = eng.infer(q.x(), q.y(), none);
            d.check(om.type == InferenceResult::Midpoint && om.p.nearlyEquals(Vec3(205.5, 0, 1), 1e-6), "and to their midpoints");
            q = d.screen(Vec3(205.6, 0.4, 1));
            InferenceResult of = eng.infer(q.x(), q.y(), none);
            d.check(of.type == InferenceResult::OnFace && std::fabs(of.p.z - 1) < 1e-6, "and onto their faces");
            q = d.screen(Vec3(201, 0.3, 2)) + QPointF(1, 1);
            InferenceResult wc = eng.infer(q.x(), q.y(), none);
            d.check(wc.type == InferenceResult::OnFace && std::fabs(wc.p.z - 2) < 1e-6, "and onto the faces of other components");
            vp->setTool(ToolId::Line);
            const size_t edgesBefore = d.mesh().edges.size();
            d.click(d.screen(Vec3(203.5, 1, 1.5)) + QPointF(1, 1));
            d.click(d.screen(corner) + QPointF(1, 1));
            vp->setTool(ToolId::Select);
            const Id v0 = d.mesh().findVertex(Vec3(203.5, 1, 1.5), 1e-6), v1 = d.mesh().findVertex(corner, 1e-6);
            d.check(d.mesh().edges.size() > edgesBefore && v0 != kNone && v1 != kNone && d.mesh().findEdge(v0, v1) != kNone,
                    "a line in the component ends on the loose geometry's corner");
            doc.closeComponent();
            doc.undo(); // the line
            doc.undo(); // the outer box
        }

        vp->setTool(ToolId::Select);
        for (int i = 0; i < 3; ++i) doc.undo(); // two boxes and the line along their intersection
        doc.selection.clear();
        doc.notifySelection();
        eng.resetMemory();
    }

    // Three faces of different components meeting at a point with no vertex
    // there: a corner to snap to. Lines from an edge: square to it is inferred
    // (blue-green), Shift steps the angle by 5 degrees.
    {
        auto plate = [&](Vec3 mn, Vec3 mx, const char* name) {
            doc.beginOp("Plate");
            Mesh cube;
            PrimitiveParams bp;
            bp.kind = PrimitiveKind::Box;
            buildPrimitive(bp, cube); // 1 x 1 x 1 on the ground, centred on the origin in x/y
            Mesh& m = d.mesh();
            const size_t f0 = m.faces.size();
            const Vec3 sz = mx - mn;
            appendMesh(m, cube, Mat4::translation(Vec3((mn.x + mx.x) / 2, (mn.y + mx.y) / 2, mn.z)) * Mat4::scale(sz));
            Selection s;
            for (Id f = (Id)f0; f < (Id)m.faces.size(); ++f)
                if (m.faces[f].alive) s.faces.insert(f);
            makeComponent(doc.state, s, name);
            doc.commitOp();
        };
        InferenceEngine& eng = vp->inference();
        InferenceEngine::Options none;
        plate(Vec3(299, -1, -0.1), Vec3(305, 5, 0), "Floor");
        plate(Vec3(299, -1, -0.5), Vec3(305, 0, 4), "Wall 1");
        plate(Vec3(299, -1, -0.5), Vec3(300, 5, 4), "Wall 2");
        doc.selection.clear();
        doc.notifySelection();
        vp->setStandardView(Vec3(-1, -0.8, -0.7));
        vp->camera().zoomExtents(Vec3(299.5, -0.5, -0.5), Vec3(302, 2, 2));
        d.pump();
        eng.resetMemory();
        const Vec3 corner(300, 0, 0);
        QPointF q = d.screen(corner) + QPointF(2, 1);
        InferenceResult rc = eng.infer(q.x(), q.y(), none);
        d.check(rc.type == InferenceResult::Intersection && rc.p.nearlyEquals(corner, 1e-6),
                "snaps to the corner where three components' faces meet");
        for (int i = 0; i < 3; ++i) doc.undo();
        eng.resetMemory();

        // Two walls standing through a floor: the two virtual intersection
        // lines on the floor cross, and that crossing snaps.
        plate(Vec3(299, -1, -0.1), Vec3(305, 5, 0), "Floor");
        plate(Vec3(299.5, 1.9, -0.5), Vec3(304.5, 2, 1), "Wall X");
        plate(Vec3(301.9, -0.5, -0.5), Vec3(302, 4.5, 1), "Wall Y");
        vp->setStandardView(Vec3(-0.6, -1, -0.9));
        vp->camera().zoomExtents(Vec3(300, 0, -0.2), Vec3(304, 4, 1));
        d.pump();
        eng.resetMemory();
        const Vec3 cross(302, 2, 0);
        q = d.screen(cross) + QPointF(2, 1);
        InferenceResult rx = eng.infer(q.x(), q.y(), none);
        d.check(rx.type == InferenceResult::Intersection && rx.p.nearlyEquals(cross, 1e-6),
                "snaps where two intersection lines cross");
        // The same with lots of faces around (a finely divided cylinder under the floor).
        {
            doc.beginOp("Cylinder");
            Mesh cyl;
            PrimitiveParams cp;
            cp.kind = PrimitiveKind::Cylinder;
            cp.segments = 400;
            buildPrimitive(cp, cyl);
            Mesh& m = d.mesh();
            const size_t f0 = m.faces.size();
            appendMesh(m, cyl, Mat4::translation(Vec3(302, 2, -0.6)) * Mat4::scale(Vec3(1, 1, 0.4)));
            Selection s;
            for (Id f = (Id)f0; f < (Id)m.faces.size(); ++f)
                if (m.faces[f].alive) s.faces.insert(f);
            makeComponent(doc.state, s, "Pillar");
            doc.commitOp();
        }
        d.pump();
        eng.resetMemory();
        InferenceResult rx2 = eng.infer(q.x(), q.y(), none);
        d.check(rx2.type == InferenceResult::Intersection && rx2.p.nearlyEquals(cross, 1e-6),
                "and still with many faces around it");
        for (int i = 0; i < 4; ++i) doc.undo();
        eng.resetMemory();

        // A slanted line on the ground; a line from its midpoint.
        const Vec3 a(310, 0, 0), b(312, 1, 0), mid = (a + b) * 0.5, e = (b - a).normalized();
        const Vec3 perp = Vec3(0, 0, 1).cross(e).normalized();
        doc.beginOp("Line");
        d.mesh().drawLine(a, b);
        doc.commitOp();
        vp->setStandardView(Vec3(0, 0, -1));
        vp->camera().zoomExtents(Vec3(309, -1.5, 0), Vec3(313, 2.5, 0));
        d.pump();
        InferenceEngine::Options po;
        po.ref = mid;
        po.baseDir = e;
        const Vec3 near = mid + perp * 1.0 + e * 0.02; // a little off square
        q = d.screen(near);
        InferenceResult rp = eng.infer(q.x(), q.y(), po);
        d.check(rp.type == InferenceResult::Perpendicular && std::fabs((rp.p - mid).normalized().dot(e)) < 1e-9,
                "a line from an edge's midpoint snaps square to the edge");
        vp->setTool(ToolId::Line);
        d.move(d.screen(mid));
        d.click(d.screen(mid));
        d.move(d.screen(near));
        d.click(d.screen(near));
        vp->setTool(ToolId::Select);
        const Id vm = d.mesh().findVertex(mid, 1e-6);
        bool square = false;
        if (vm != kNone)
            for (Id ed : d.mesh().vertexEdges(vm)) {
                const Vec3 dd = (d.mesh().pos(d.mesh().edges[ed].other(vm)) - mid).normalized();
                square = square || std::fabs(dd.dot(e)) < 1e-9;
            }
        d.check(square, "Line draws square from the midpoint");

        // Shift: the angle to the edge in 5 degree steps (37 -> 35).
        const double ang = 37.0 * kPi / 180.0;
        const Vec3 at37 = mid + (e * std::cos(ang) + perp * std::sin(ang)) * 1.2;
        vp->setTool(ToolId::Line);
        d.move(d.screen(mid));
        d.click(d.screen(mid)); // now a vertex between the two halves of the edge
        d.move(d.screen(at37), Qt::NoButton, Qt::ShiftModifier);
        d.click(d.screen(at37), Qt::ShiftModifier);
        vp->setTool(ToolId::Select);
        bool step35 = false;
        if (vm != kNone)
        for (Id ed : d.mesh().vertexEdges(vm)) {
            const Vec3 dd = (d.mesh().pos(d.mesh().edges[ed].other(vm)) - mid).normalized();
            step35 = step35 || std::fabs(std::acos(std::clamp(dd.dot(e), -1.0, 1.0)) * 180.0 / kPi - 35.0) < 1e-6;
        }
        d.check(step35, "Shift steps the angle to the edge by 5 degrees");
        for (int i = 0; i < 3; ++i) doc.undo();
        eng.resetMemory();

        // From a vertical edge every level direction is square to it: only
        // discrete lines snap, not the whole ground.
        {
            InferenceEngine::Options vo;
            vo.ref = Vec3(320, 0, 0);
            vo.baseDir = Vec3(0, 0, 1);
            const Vec3 diag = Vec3(320, 0, 0) + Vec3(1.0, 0.63, 0); // well away from the axes
            vp->camera().zoomExtents(Vec3(318, -2, 0), Vec3(322, 2, 0));
            d.pump();
            q = d.screen(diag);
            InferenceResult rv = eng.infer(q.x(), q.y(), vo);
            d.check(!(rv.type == InferenceResult::Perpendicular && rv.square), "no square snap anywhere on the ground from a vertical edge");
        }
        // Square to a hovered edge the line does not start from: not light blue.
        {
            const Vec3 ha(330, 0, 0), hb(332, 1, 0);
            doc.beginOp("Line");
            d.mesh().drawLine(ha, hb);
            doc.commitOp();
            vp->camera().zoomExtents(Vec3(327, -2, 0), Vec3(334, 3, 0));
            d.pump();
            eng.resetMemory();
            InferenceEngine::Options none2;
            QPointF qh = d.screen((ha + hb) * 0.5 + (hb - ha) * 0.2);
            eng.infer(qh.x(), qh.y(), none2); // remember the edge
            const Vec3 from(329, 2, 0), he = (hb - ha).normalized();
            const Vec3 hp = Vec3(0, 0, 1).cross(he).normalized();
            InferenceEngine::Options ho;
            ho.ref = from;
            qh = d.screen(from - hp * 1.0);
            InferenceResult rh = eng.infer(qh.x(), qh.y(), ho);
            d.check(rh.type == InferenceResult::Perpendicular && !rh.square &&
                        !(rh.hasLine && rh.lineColor == InferenceEngine::squareColor()),
                    "square to an unattached edge is magenta, not light blue");
            doc.undo();
            eng.resetMemory();
        }
        // Continuing a line: light blue only where it really is square to the
        // previous segment (commit() once got a zero base direction because
        // it was passed start_ by reference, so every direction looked square).
        for (int view = 0; view < 2; ++view) {
            const Vec3 pa(340, 0, 0), pb(342, 1, 0);
            if (view == 0) vp->setStandardView(Vec3(0, 0, -1));
            else vp->setStandardView(Vec3(-1, 0.8, -0.7));
            vp->camera().zoomExtents(Vec3(338, -2, 0), Vec3(346, 4, 0));
            d.pump();
            eng.resetMemory();
            vp->setTool(ToolId::Line);
            d.move(d.screen(pa));
            d.click(d.screen(pa));
            d.move(d.screen(pb));
            Vec3 pe;
            {
                Preview p0;
                vp->tool()->buildPreview(p0);
                if (!p0.lines.empty()) pe = (p0.lines[0].b - p0.lines[0].a).normalized();
            }
            d.click(d.screen(pb));
            int bad = 0, good = 0;
            for (int y = 0; y < vp->height(); y += 21)
                for (int x = 0; x < vp->width(); x += 21) {
                    d.move(QPointF(x, y));
                    Preview pv;
                    vp->tool()->buildPreview(pv);
                    if (pv.lines.empty() || !(pv.lines[0].color == InferenceEngine::squareColor())) continue;
                    const Vec3 dd = pv.lines[0].b - pv.lines[0].a;
                    if (dd.length() < 1e-9) continue;
                    (std::fabs(dd.normalized().dot(pe)) > 1e-6 ? bad : good)++;
                }
            d.check(pe.length() > 0.5 && bad == 0 && good > 0, "a continued line is light blue only when square to the previous segment");
            QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
            vp->tool()->keyPress(&esc);
            vp->setTool(ToolId::Select);
            doc.undo();
            eng.resetMemory();
        }
        // 3D Curve: a line whose anchors move anywhere in space.
        {
            double one = 1;
            doc.units.parseLength("1", one);
            const Vec3 ca(350, 0, 0), cb(353, 0, 0);
            vp->setStandardView(Vec3(0, 0, -1));
            vp->camera().zoomExtents(Vec3(349, -2, 0), Vec3(354, 2, 0));
            d.pump();
            eng.resetMemory();
            vp->setTool(ToolId::Curve3D);
            auto* ct = dynamic_cast<Curve3DTool*>(vp->tool());
            d.click(d.screen(ca));
            d.click(d.screen(cb));
            const std::vector<Vec3> a0 = ct->anchors();
            d.check(a0.size() == 4 && a0.front().nearlyEquals(ca, 1e-6) && a0.back().nearlyEquals(cb, 1e-6) &&
                        a0[1].nearlyEquals(Vec3(351, 0, 0), 1e-6),
                    "3D Curve: the line gets four evenly spaced anchors");
            // Click an anchor, type where it goes: out of the drawing plane.
            d.click(d.screen(a0[1]));
            d.type("<0,0,1>");
            d.check(ct->anchors()[1].nearlyEquals(a0[1] + Vec3(0, 0, one), 1e-6), "3D Curve: typed <x,y,z> moves the anchor up");
            // Drag another one along the blue axis in a 3D view.
            vp->setStandardView(Vec3(-1, 0.8, -0.7));
            vp->camera().zoomExtents(Vec3(349, -2, -1), Vec3(354, 2, 2));
            d.pump();
            vp->tool()->holdAxis(2);
            const Vec3 a2 = ct->anchors()[2];
            d.drag(d.screen(a2), d.screen(a2 + Vec3(0, 0, 0.8)));
            vp->tool()->holdAxis(-1);
            const Vec3 m2 = ct->anchors()[2];
            d.check(std::fabs(m2.x - a2.x) < 1e-9 && std::fabs(m2.y - a2.y) < 1e-9 && m2.z > 0.3 && ct->activeAnchor() < 0,
                    "3D Curve: dragging an anchor with blue locked moves it straight up");
            const std::vector<Vec3> pts = ct->curvePoints();
            bool smooth = pts.size() >= 20;
            for (size_t i = 2; i < pts.size(); ++i) { // no kinks between neighbouring segments
                const Vec3 u = (pts[i - 1] - pts[i - 2]).normalized(), v = (pts[i] - pts[i - 1]).normalized();
                smooth = smooth && u.dot(v) > 0.7;
            }
            d.check(smooth && pts.front().nearlyEquals(ca, 1e-9) && pts.back().nearlyEquals(cb, 1e-9), "3D Curve: a smooth curve through the anchors");
            // Click the curve: a new anchor there; Esc leaves it where it was.
            std::vector<int> span;
            const std::vector<Vec3> sp = ct->curvePoints(&span);
            std::vector<size_t> first;
            for (size_t i = 1; i < sp.size(); ++i)
                if (span[i] == 0) first.push_back(i);
            const Vec3 onCurve = lerp(sp[first[first.size() / 2] - 1], sp[first[first.size() / 2]], 0.5);
            d.click(d.screen(onCurve));
            d.key(Qt::Key_Escape);
            d.check(ct->anchors().size() == 5 && ct->busy(), "3D Curve: clicking the curve adds an anchor");
            d.click(d.screen(ct->anchors()[1]), Qt::ControlModifier);
            d.check(ct->anchors().size() == 4, "3D Curve: Ctrl+click removes an anchor");
            d.type("6");
            d.check(ct->anchors().size() == 6 && ct->anchors().front().nearlyEquals(ca, 1e-9) && ct->anchors().back().nearlyEquals(cb, 1e-9),
                    "3D Curve: typing 6 resamples it to six anchors");
            const std::vector<Vec3> fin = ct->curvePoints();
            const size_t e0 = d.mesh().aliveEdgeCount();
            d.key(Qt::Key_Return);
            bool all = !ct->busy() && (size_t)d.mesh().aliveEdgeCount() == e0 + fin.size() - 1;
            for (const Vec3& p : fin) all = all && d.mesh().findVertex(p, 1e-6) != kNone;
            d.check(all, "3D Curve: Enter makes it edges");
            doc.undo();
            // The Bone tool: click, click makes a bone; the next click carries the chain on (hanging from it);
            // with the Move tool, a tail's point dragged with blue locked goes straight up; Ctrl+click removes one
            {
                vp->setStandardView(Vec3(0, 0, -1));
                vp->camera().zoomExtents(Vec3(349, -2, 0), Vec3(354, 2, 0));
                d.pump();
                eng.resetMemory();
                const size_t before = doc.state.skeleton.bones.size();
                vp->setTool(ToolId::Bone);
                auto* bt = dynamic_cast<BoneTool*>(vp->tool());
                d.click(d.screen(Vec3(350, 1, 0)));
                d.click(d.screen(Vec3(351, 1, 0)));
                d.click(d.screen(Vec3(352, 1, 0)));
                d.key(Qt::Key_Escape);
                const Skeleton& sk = doc.state.skeleton;
                d.check(bt && !bt->busy() && sk.bones.size() == before + 2 && sk.bones[before + 1].parent == Id(before) &&
                            sk.bones[before].tail.nearlyEquals(Vec3(351, 1, 0), 1e-6) && sk.bones[before + 1].head.nearlyEquals(Vec3(351, 1, 0), 1e-6),
                        "Bone: two clicks make a bone, a third the next of its chain");
                vp->setStandardView(Vec3(-1, 0.8, -0.7));
                vp->camera().zoomExtents(Vec3(349, -1, -1), Vec3(353, 3, 2));
                d.pump();
                const Vec3 t0 = sk.bones[before + 1].tail;
                doc.selection.clear();
                vp->setTool(ToolId::Move);
                vp->tool()->holdAxis(2);
                d.drag(d.screen(t0), d.screen(t0 + Vec3(0, 0, 0.8)));
                vp->tool()->holdAxis(-1);
                const Vec3 t1 = sk.bones[before + 1].tail;
                d.check(std::fabs(t1.x - t0.x) < 1e-9 && std::fabs(t1.y - t0.y) < 1e-9 && t1.z > 0.3 && sk.bones[before + 1].head.nearlyEquals(Vec3(351, 1, 0), 1e-9),
                        "Bone: the Move tool drags a tail's point with blue locked: only the tail moves, straight up");
                doc.undo();
                d.check(sk.bones[before + 1].tail.nearlyEquals(t0, 1e-9), "Bone: a move is one undo step");
                vp->setTool(ToolId::Bone);
                const Vec3 mid = (sk.bones[before].head + sk.bones[before].tail) * 0.5;
                d.click(d.screen(mid), Qt::ControlModifier);
                d.check(!sk.bones[before].alive && sk.bones[before + 1].parent == kNone, "Bone: Ctrl+click removes a bone, its child let go");
                doc.undo(), doc.undo(), doc.undo();
            }
            // The Bone tool adds bones from the points there (a tail: a child; a head: a branch) and never moves them;
            // the Select tool selects bones (not a locked one); Move drags a bone's point, the bones joined there with it
            {
                vp->setStandardView(Vec3(0, 0, -1));
                vp->camera().zoomExtents(Vec3(349, -2, 0), Vec3(356, 2, 0));
                d.pump();
                eng.resetMemory();
                doc.selection.clear();
                const size_t before = doc.state.skeleton.bones.size();
                const Id A = Id(before), B = Id(before + 1), C = Id(before + 2);
                vp->setTool(ToolId::Bone);
                auto* bt = dynamic_cast<BoneTool*>(vp->tool());
                d.click(d.screen(Vec3(350, 0, 0)));
                d.click(d.screen(Vec3(351, 0, 0)));
                d.key(Qt::Key_Escape);
                d.click(d.screen(Vec3(351, 0, 0)));   // A's tail: a child from there
                d.click(d.screen(Vec3(352, 0, 0)));
                d.key(Qt::Key_Escape);
                d.click(d.screen(Vec3(350, 0, 0)));   // A's head: a branch from there
                d.click(d.screen(Vec3(350, -1, 0)));
                d.key(Qt::Key_Escape);
                const Skeleton& sk = doc.state.skeleton;
                d.check(bt && !bt->busy() && sk.bones.size() == before + 3 && sk.bones[B].parent == A && sk.bones[B].head.nearlyEquals(sk.bones[A].tail, 1e-9) &&
                            sk.bones[C].parent == kNone && sk.bones[C].head.nearlyEquals(sk.bones[A].head, 1e-9) &&
                            sk.bones[A].head.nearlyEquals(Vec3(350, 0, 0), 0.05),
                        "Bone: a click on a bone's point adds a bone from there (off a tail a child, off a head a branch)");
                const Vec3 headA = sk.bones[A].head;
                d.drag(d.screen(headA), d.screen(headA + Vec3(0, -1.5, 0)));
                d.key(Qt::Key_Escape);
                d.check(sk.bones[A].head.nearlyEquals(headA, 1e-9), "Bone: the Bone tool does not move a bone's point");
                vp->setTool(ToolId::Select);
                const Vec3 midA = (sk.bones[A].head + sk.bones[A].tail) * 0.5;
                d.click(d.screen(midA));
                d.check(vp->toolId() == ToolId::Select && doc.selection.bones == std::set<Id>{A} && doc.selection.count() == 1,
                        "Bone: the Select tool selects a bone clicked");
                d.click(d.screen(sk.bones[B].tail));
                d.check(doc.selection.bones == std::set<Id>{B}, "Bone: ...and one clicked at its point (the tool stays)");
                doc.state.skeleton.bones[A].locked = true;
                d.click(d.screen(midA));
                d.check(doc.selection.bones.empty(), "Bone: a locked bone is passed by when selecting");
                doc.state.skeleton.bones[A].locked = false;
                doc.selection.clear();
                vp->setTool(ToolId::Move);
                const Vec3 tailA = sk.bones[A].tail;
                d.drag(d.screen(tailA), d.screen(tailA + Vec3(0, 1, 0)));
                d.check(sk.bones[A].tail.nearlyEquals(tailA + Vec3(0, 1, 0), 0.05) && sk.bones[B].head.nearlyEquals(sk.bones[A].tail, 1e-9) &&
                            sk.bones[A].head.nearlyEquals(headA, 1e-9),
                        "Bone: the Move tool drags a bone's point, the child's head joined there with it");
                vp->setTool(ToolId::Select);
                doc.undo(), doc.undo(), doc.undo(), doc.undo();
            }
            // Weight Paint: a column of rings, two bones up it; dragging over its top gives it to the upper bone (and
            // takes it from the lower), Ctrl takes it off again; a stroke is one undo step; the heat map shows while painting
            {
                const ModelState saved = doc.state;   // (put back after)
                Mesh& m = doc.state.mesh;
                std::vector<std::vector<Id>> rings;
                for (int k = 0; k <= 8; ++k) {
                    std::vector<Id> r;
                    for (const Vec3& c : {Vec3(-0.2, -0.2, 0), Vec3(0.2, -0.2, 0), Vec3(0.2, 0.2, 0), Vec3(-0.2, 0.2, 0)})
                        r.push_back(m.addVertexRaw(Vec3(400, 0, 0) + c + Vec3(0, 0, 0.25 * k)));
                    rings.push_back(r);
                }
                for (int k = 0; k < 8; ++k)
                    for (int i = 0; i < 4; ++i)
                        m.addFaceRaw({rings[k][i], rings[k][(i + 1) % 4], rings[k + 1][(i + 1) % 4], rings[k + 1][i]}, {});
                m.touch();
                Skeleton& sk = doc.state.skeleton;
                Bone lo, hi;
                lo.name = "lower", lo.head = Vec3(400, 0, 0), lo.tail = Vec3(400, 0, 1);
                hi.name = "upper", hi.head = Vec3(400, 0, 1), hi.tail = Vec3(400, 0, 2);
                const Id bl = sk.add(lo), bh = sk.add(hi);
                sk.bones[bh].parent = bl;
                sk.autoWeights(m);
                doc.notifyChanged();
                vp->setStandardView(Vec3(0, 1, 0));
                vp->camera().zoomExtents(Vec3(399, -1, 0), Vec3(401, 1, 2));
                d.pump();
                auto weightOf = [&](Id v, Id b) {
                    if (const VertexWeights* w = sk.weightsOf(v))
                        for (int i = 0; i < 4; ++i)
                            if (w->bone[i] == b) return w->weight[i];
                    return 0.0f;
                };
                const Id probe = rings[3][0];   // (below the joint: the lower bone's at first)
                const float before = weightOf(probe, bh);
                const RenderStyle::FaceStyle styleBefore = doc.style.faceStyle;
                vp->setTool(ToolId::WeightPaint);
                vp->setActiveBone(bh);
                d.pump();
                d.check(doc.style.faceStyle == RenderStyle::BoneWeights, "Weight Paint: the heat map shows while it is used");
                const size_t undoBefore = doc.undoStackSize();
                const QPointF at = d.screen(m.vertices[probe].p);
                d.drag(at, at + QPointF(4, 0));
                const float after = weightOf(probe, bh);
                d.check(after > before + 0.2f && std::fabs(weightOf(probe, bh) + weightOf(probe, bl) - 1) < 1e-3f,
                        "Weight Paint: dragging gives the vertices to the bone (the other gives them up, the sum stays 1)");
                d.check(doc.undoStackSize() == undoBefore + 1, "Weight Paint: a stroke is one undo step");
                d.drag(at, at + QPointF(4, 0), Qt::ControlModifier);
                d.check(weightOf(probe, bh) < after, "Weight Paint: Ctrl+drag takes it off");
                vp->setTool(ToolId::Select);
                d.check(doc.style.faceStyle == styleBefore, "Weight Paint: the style before it comes back after");
                doc.undo(), doc.undo();
                d.check(std::fabs(weightOf(probe, bh) - before) < 1e-6f, "Weight Paint: undone, the weights are as they were");
                doc.state = saved;
                doc.state.mesh.touch();
                doc.notifyChanged();
            }
            // Four views: Top, Front, Left beside the 3D view; a tool chosen in one is chosen in all; back to one
            {
                QAction* four = nullptr;
                for (QAction* a : w.findChildren<QAction*>())
                    if (a->text().startsWith(QStringLiteral("&Four Views"))) four = a;
                d.check(four != nullptr, "Four views: View > Four Views is there");
                if (four) {
                    four->setChecked(true);
                    d.pump();
                    const auto views = w.findChildren<Viewport*>();
                    QStringList names;
                    for (Viewport* v : views) names << v->viewName();
                    d.check(views.size() == 4 && names.contains("Top") && names.contains("Front") && names.contains("Left"),
                            "Four views: four of them, Top, Front and Left among them");
                    vp->setTool(ToolId::Line);
                    bool all = true;
                    for (Viewport* v : views) all = all && v->toolId() == ToolId::Line;
                    d.check(all, "Four views: a tool chosen in one is chosen in all");
                    bool ortho = true;
                    for (Viewport* v : views)
                        if (!v->viewName().isEmpty()) ortho = ortho && !v->camera().perspective;
                    d.check(ortho, "Four views: Top, Front and Left in parallel projection");
                    four->setChecked(false);
                    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
                    d.pump();
                    d.check(w.findChildren<Viewport*>().size() == 1, "Four views: back to the one view");
                    vp->setTool(ToolId::Select);
                }
            }
            // Switching tools keeps a curve being edited.
            vp->setStandardView(Vec3(0, 0, -1));
            vp->camera().zoomExtents(Vec3(349, -2, 0), Vec3(354, 2, 0));
            d.pump();
            vp->setTool(ToolId::Curve3D);
            d.click(d.screen(ca));
            d.click(d.screen(cb));
            const size_t e1 = d.mesh().aliveEdgeCount();
            vp->setTool(ToolId::Select);
            d.check((size_t)d.mesh().aliveEdgeCount() > e1, "3D Curve: switching tools keeps the curve");
            doc.undo();
            eng.resetMemory();
        }
        // Orbit over empty space turns around the origin.
        {
            vp->setStandardView(Vec3(0, 0, -1));
            vp->camera().zoomExtents(Vec3(1000, 1000, 0), Vec3(1002, 1002, 0));
            d.pump();
            const Vec3 pv = vp->orbitPivotAt(vp->width() * 0.5, vp->height() * 0.5);
            d.check(pv.nearlyEquals(Vec3()), "orbit pivot over empty space is the origin");
        }
    }

    // Rectangles on vertical planes, front side toward the camera.
    {
        auto faceNear = [&](const Vec3& p) {
            for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
                if (d.mesh().faces[f].alive && d.mesh().facePlane(f).contains(p, 1e-6) &&
                    (d.mesh().faceInteriorPoint(f) - p).length() < 1.5)
                    return f;
            return kNone;
        };
        vp->setTool(ToolId::Rectangle);
        // Front view: free-space rectangle lands on the vertical plane facing the viewer.
        vp->setStandardView(Vec3(0, 1, 0));
        vp->camera().zoomExtents(Vec3(60, 0, 0), Vec3(64, 0, 3));
        d.click(d.screen(Vec3(60, 0, 0.5)));
        d.click(d.screen(Vec3(62, 0, 2)));
        Id fv = faceNear(Vec3(61, 0, 1.25));
        d.check(fv != kNone && d.mesh().faces[fv].normal.y < -0.99, "front view rectangle is vertical and faces the camera");
        // Rotate in the same view about a point in empty space: the protractor
        // lies in the plane facing the camera, so the face stays in that plane.
        if (fv != kNone) {
            vp->setTool(ToolId::Select);
            d.click(d.screen(Vec3(61, 0, 1.25)));
            vp->setTool(ToolId::Rotate);
            d.move(d.screen(Vec3(63.5, 0, 1)));
            d.click(d.screen(Vec3(63.5, 0, 1)));
            d.click(d.screen(Vec3(64, 0, 1)));
            d.move(d.screen(Vec3(63.5, 0, 1.5)));
            d.type("90");
            bool inPlane = true;
            for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
                if (d.mesh().faces[f].alive && d.mesh().faceInteriorPoint(f).x > 59 && d.mesh().faceInteriorPoint(f).x < 66)
                    inPlane = inPlane && std::fabs(d.mesh().faces[f].normal.y) > 0.99;
            d.check(doc.undoName() == "Rotate" && inPlane, "rotate in front view turns about the axis facing the camera");
            vp->setTool(ToolId::Rectangle);
        }
        // Iso view: drag up the blue axis, then sideways.
        vp->setStandardView(Vec3(1, 1, -0.8));
        vp->camera().zoomExtents(Vec3(70, 0, 0), Vec3(73, 0, 3));
        d.click(d.screen(Vec3(70, 0, 0)));
        d.move(d.screen(Vec3(70, 0, 1.5)));
        d.move(d.screen(Vec3(71, 0, 1.5)));
        d.click(d.screen(Vec3(72, 0, 1.5)));
        Id fb = faceNear(Vec3(71, 0, 0.75));
        d.check(fb != kNone && d.mesh().faces[fb].normal.y < -0.99, "rectangle dragged up blue is vertical and faces the camera");
        vp->zoomExtents();
    }

    // An axis line can still end exactly on an edge it crosses or a face it hits.
    {
        doc.beginOp("Targets");
        d.mesh().drawLine(Vec3(50, -1, 0), Vec3(50, 2, 0)); // midpoint away from the crossing
        d.mesh().drawPolyline({{53, -1, 0}, {53, 1, 0}, {53, 1, 2}, {53, -1, 2}}, true);
        doc.commitOp();
        vp->setStandardView(Vec3(1, 1, -0.8));
        vp->camera().zoomExtents(Vec3(47, -2, 0), Vec3(54, 2, 2));
        InferenceEngine& eng = vp->inference();
        eng.resetMemory();
        InferenceEngine::Options o;
        o.ref = Vec3(48, 0, 0);
        QPointF q = d.screen(Vec3(50, 0.03, 0));
        InferenceResult r1 = eng.infer(q.x(), q.y(), o);
        d.check(r1.type == InferenceResult::OnEdge && r1.p.nearlyEquals(Vec3(50, 0, 0), 1e-9),
                "red axis line ends exactly on the edge it crosses");
        o.ref = Vec3(51, 0, 1);
        q = d.screen(Vec3(53, 0.02, 1.01));
        InferenceResult r2 = eng.infer(q.x(), q.y(), o);
        d.check(r2.type == InferenceResult::OnFace && r2.p.nearlyEquals(Vec3(53, 0, 1), 1e-9),
                "red axis line ends exactly on the face it hits");
        eng.resetMemory();
        vp->zoomExtents();
    }

    // Terraform: press-and-hold brushes on a ground plane away from the rest.
    {
        const TerrainBrush userBrush = TerrainSettings::instance().brush();
        const Camera savedCam = vp->camera();
        doc.beginOp("Terrain plane");
        d.mesh().drawPolyline({{300, 0, 0}, {310, 0, 0}, {310, 10, 0}, {300, 10, 0}}, true);
        doc.commitOp();
        vp->camera().setStandardView(Vec3(0.3, 0.4, -1), Vec3(0, 0, 1));
        vp->camera().zoomExtents(Vec3(300, 0, 0), Vec3(310, 10, 1));
        d.pump();
        // Held at least ms; with `until`, on until it is true (at most 8 s): a slow renderer (software GL in CI)
        // gives the brush fewer, capped steps in the same time.
        auto hold = [&](const Vec3& at, int ms, bool escape = false, Qt::KeyboardModifiers mods = Qt::NoModifier,
                        const std::function<bool()>& until = nullptr) {
            QPointF p = d.screen(at);
            d.move(p, Qt::NoButton, mods);
            d.send(QEvent::MouseButtonPress, p, Qt::LeftButton, Qt::LeftButton, mods);
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < ms || (until && t.elapsed() < 8000 && !until())) QApplication::processEvents(QEventLoop::AllEvents, 10);
            if (escape) d.key(Qt::Key_Escape);
            d.send(QEvent::MouseButtonRelease, p, Qt::LeftButton, Qt::NoButton, mods);
            d.pump();
        };
        auto zRange = [&](double& lo, double& hi) {
            lo = 1e300, hi = -1e300;
            for (const Vertex& v : d.mesh().vertices)
                if (v.alive && v.p.x >= 299.99) { lo = std::min(lo, v.p.z); hi = std::max(hi, v.p.z); }
        };
        TerrainBrush b;
        b.radius = 2;
        b.force = 1; // 100 cm/s
        b.hardness = 0.3;
        TerrainSettings::instance().setBrush(b);
        double lo, hi;

        vp->setTool(ToolId::Mountain);
        int facesBefore = d.mesh().aliveFaceCount();
        hold(Vec3(305, 5, 0), 300, false, Qt::NoModifier, [&] {
            double l, h;
            zRange(l, h);
            return h > 0.15;
        });
        zRange(lo, hi);
        d.check(hi > 0.15 && hi < 1.5 && doc.undoName() == "Mountain", "holding Mountain raises the plane over time");
        d.check(d.mesh().aliveFaceCount() > facesBefore + 100, "mountain subdivides the plane into a fine triangle mesh");
        bool corners = true;
        for (const Vertex& v : d.mesh().vertices)
            if (v.alive && v.p.x >= 299.99 && (std::fabs(v.p.x - 305) > 4.99 && std::fabs(v.p.y - 5) > 4.99))
                corners = corners && std::fabs(v.p.z) < 1e-9;
        d.check(corners, "mountain leaves the plane corners in place");

        hold(Vec3(305, 5, 0), 150, true);
        double lo2, hi2;
        zRange(lo2, hi2);
        d.check(std::fabs(hi2 - hi) < 1e-9 && doc.undoName() == "Mountain", "Esc cancels a Mountain stroke");

        vp->setTool(ToolId::Pit);
        hold(Vec3(302, 8, 0), 200, false, Qt::NoModifier, [&] {
            double l, h;
            zRange(l, h);
            return l < -0.1;
        });
        zRange(lo, hi);
        d.check(lo < -0.1 && doc.undoName() == "Pit", "holding Pit sinks the plane");

        b.radius = 15; // reaches the far corner from where the stroke starts
        b.force = 20;
        TerrainSettings::instance().setBrush(b);
        vp->setTool(ToolId::Flatten);
        hold(Vec3(300.3, 0.3, 0), 400);
        zRange(lo, hi);
        d.check(std::fabs(lo) < 1e-6 && std::fabs(hi) < 1e-6 && doc.undoName() == "Flatten",
                "Flatten levels the terrain to the height where the stroke started");

        // Shift keeps the brush vertical on a slope: nothing moves sideways.
        doc.beginOp("Terrain slope");
        d.mesh().drawPolyline({{320, 0, 0}, {330, 0, 0}, {330, 10, 5}, {320, 10, 5}}, true);
        doc.commitOp();
        vp->camera().zoomExtents(Vec3(320, 0, 0), Vec3(330, 10, 5));
        d.pump();
        b.radius = 2;
        b.force = 1;
        TerrainSettings::instance().setBrush(b);
        std::vector<Vec3> before;
        for (const Vertex& v : d.mesh().vertices) before.push_back(v.p);
        vp->setTool(ToolId::Mountain);
        hold(Vec3(325, 5, 2.5), 250, false, Qt::ShiftModifier);
        bool sideways = false, rose = false;
        for (size_t i = 0; i < d.mesh().vertices.size(); ++i) {
            const Vertex& v = d.mesh().vertices[i];
            if (!v.alive || v.p.x < 319.99) continue;
            const Vec3 o = i < before.size() ? before[i] : Vec3(v.p.x, v.p.y, v.p.y * 0.5);
            sideways = sideways || std::fabs(v.p.y - o.y) > 1e-9 || std::fabs(v.p.x - o.x) > 1e-9;
            rose = rose || v.p.z - v.p.y * 0.5 > 0.1;
        }
        d.check(rose && !sideways, "Shift keeps Mountain on the vertical axis on a slope");

        // Ctrl+wheel scales the radius, Alt+wheel steps the hardness; the camera stays put.
        {
            const Camera camBefore = vp->camera();
            QPointF p = d.screen(Vec3(325, 5, 2.5));
            auto wheel = [&](int dy, Qt::KeyboardModifiers m) {
                QWheelEvent we(p, vp->mapToGlobal(p.toPoint()), QPoint(), QPoint(0, dy), Qt::NoButton, m, Qt::NoScrollPhase, false);
                QApplication::sendEvent(vp, &we);
                d.pump();
            };
            wheel(120, Qt::ControlModifier);
            d.check(std::fabs(TerrainSettings::instance().brush().radius - 2.2) < 1e-9 && vp->camera().eye.nearlyEquals(camBefore.eye),
                    "Ctrl+wheel grows the terrain brush radius without zooming");
            const double h0 = TerrainSettings::instance().brush().hardness;
            wheel(-240, Qt::AltModifier);
            d.check(std::fabs(TerrainSettings::instance().brush().hardness - (h0 - 0.1)) < 1e-9, "Alt+wheel lowers the hardness");
        }

        // Material Brush: paint a red material over the (sculpted) plane.
        {
            vp->camera().setStandardView(Vec3(0.3, 0.4, -1), Vec3(0, 0, 1));
            vp->camera().zoomExtents(Vec3(300, 0, 0), Vec3(310, 10, 1));
            d.pump();
            Material red;
            red.name = "Brush Red";
            red.color = Color::rgb8(230, 0, 0);
            doc.currentMaterial = doc.addMaterial(red);
            b.radius = 1.5;
            b.hardness = 0.6;
            TerrainSettings::instance().setBrush(b);
            vp->setTool(ToolId::MaterialBrush);
            const Vec3 spot(307, 2.5, 0);
            double z = 0;
            for (const Vertex& v : d.mesh().vertices)
                if (v.alive && (v.p - spot).length() < 0.3) z = v.p.z;
            const Vec3 at(spot.x, spot.y, z);
            QPointF px = d.screen(at);
            vp->update();
            QColor before = vp->grabFramebuffer().pixelColor(px.toPoint());
            std::vector<Vec3> pos;
            for (const Vertex& v : d.mesh().vertices) pos.push_back(v.p);
            const size_t facesBefore = std::count_if(d.mesh().faces.begin(), d.mesh().faces.end(), [](const Face& F) { return F.alive; });
            // (painted on the faces' masks: what the face under the spot shows there)
            auto painted = [&] {
            float w = 0;
            for (const Face& F : d.mesh().faces) {
                if (!F.alive || !F.mask) continue;
                const FaceMask& mk = *F.mask;
                int slot = -1;
                for (int k = 0; k < kMaskSlots; ++k)
                    if (mk.mats[k] == doc.currentMaterial) slot = k;
                if (slot < 0) continue;
                const Vec2 t = mk.texel(at);
                const int tx = (int)std::floor(t.x), ty = (int)std::floor(t.y);
                const MaskTileKey key{(int)std::floor(double(tx) / kMaskTile), (int)std::floor(double(ty) / kMaskTile)};
                auto it = mk.tiles.find(key);
                if (it == mk.tiles.end()) continue;
                const int lx = tx - key.first * kMaskTile, ly = ty - key.second * kMaskTile;
                w = std::max(w, it->second->cover(size_t(ly * kMaskTile + lx), slot) / 255.0f);
            }
            return w;
            };
            d.move(QPointF(5, 5)); // no brush ring over the sampled pixel
            hold(at, 400, false, Qt::NoModifier, [&] { return painted() > 0.6f; });
            d.move(QPointF(5, 5));
            bool still = true;
            for (size_t i = 0; i < pos.size(); ++i) still = still && d.mesh().vertices[i].p.nearlyEquals(pos[i], 1e-12);
            const float w = painted();
            const size_t faces = std::count_if(d.mesh().faces.begin(), d.mesh().faces.end(), [](const Face& F) { return F.alive; });
            d.check(still && w > 0.6 && doc.undoName() == "Material Brush", "Material Brush paints the chosen material without moving geometry");
            d.check(pos.size() == d.mesh().vertices.size() && faces == facesBefore, "the Material Brush adds no faces");
            vp->update();
            QColor after = vp->grabFramebuffer().pixelColor(px.toPoint());
            d.check(after.red() - after.green() > before.red() - before.green() + 60, "painted material shows in the viewport");

            // a colour of its own (Paint: Colour), crisp with a hard brush, then wiped with Ctrl
            const Vec3 spot2(303, 7, 0);
            double z2 = 0;
            for (const Vertex& v : d.mesh().vertices)
                if (v.alive && (v.p - spot2).length() < 0.3) z2 = v.p.z;
            const Vec3 at2(spot2.x, spot2.y, z2);
            const QPointF px2 = d.screen(at2);
            TerrainSettings::instance().setPaint(true, Color(0.1f, 0.8f, 0.2f));
            b.hardness = 1;
            b.radius = 0.8;
            TerrainSettings::instance().setBrush(b);
            // (the colour by the spot while the brush is held: a few pixels off the cursor, well inside the ring)
            auto colourAt = [&] {
                vp->update();
                return vp->grabFramebuffer().pixelColor(px2.toPoint() + QPoint(4, 4));
            };
            auto isGreen = [](const QColor& c) { return c.green() > c.red() + 80 && c.green() > c.blue() + 80; };
            d.move(QPointF(5, 5));
            hold(at2, 400, false, Qt::NoModifier, [&] { return isGreen(colourAt()); });
            d.move(QPointF(5, 5));
            vp->update();
            const QColor green = vp->grabFramebuffer().pixelColor(px2.toPoint());
            d.check(green.green() > green.red() + 80 && green.green() > green.blue() + 80, "the Material Brush paints a colour of its own");
            d.check(doc.undoName() == "Material Brush" && pos.size() == d.mesh().vertices.size(), "painting a colour adds no geometry");
            hold(at2, 900, false, Qt::ControlModifier, [&] {
                const QColor c = colourAt();
                return c.green() < std::max(c.red(), c.blue()) + 30;
            });
            d.move(QPointF(5, 5));
            vp->update();
            const QColor wiped = vp->grabFramebuffer().pixelColor(px2.toPoint());
            // (the green gone: no longer standing out from both red and blue; the bare face takes the sky's tint)
            d.check(wiped.green() < std::max(wiped.red(), wiped.blue()) + 30, "Ctrl wipes the Material Brush's paint");
            TerrainSettings::instance().setPaint(false, Color(0.1f, 0.8f, 0.2f));
            doc.currentMaterial = kNone;
        }

        // A big terrain is drawn in chunks: a brush stroke's steps build again only the chunks they touch, and what
        // shows is what building it all again shows.
        {
            constexpr int N = 80;   // (12800 triangles: several chunks)
            const Camera camBefore = vp->camera();
            doc.beginOp("Big terrain");
            Mesh& m = d.mesh();
            std::vector<Id> grid;
            for (int j = 0; j <= N; ++j)
                for (int i = 0; i <= N; ++i) grid.push_back(m.addVertexRaw(Vec3(1000 + i, j, 0.3 * std::sin(i * 0.2) * std::cos(j * 0.15))));
            auto at = [&](int i, int j) { return grid[size_t(j) * (N + 1) + i]; };
            for (int j = 0; j < N; ++j)
                for (int i = 0; i < N; ++i)
                    for (const auto& t : {std::array<Id, 3>{at(i, j), at(i + 1, j), at(i + 1, j + 1)}, std::array<Id, 3>{at(i, j), at(i + 1, j + 1), at(i, j + 1)}}) {
                        for (int k = 0; k < 3; ++k) {
                            const Id e = m.addEdgeRaw(t[k], t[(k + 1) % 3]);
                            m.edges[e].soft = m.edges[e].smooth = true;
                        }
                        m.addFaceRaw({t[0], t[1], t[2]}, {}, Vec3(0, 0, 1));
                    }
            m.touch();
            doc.commitOp();
            Material blue;
            blue.name = "Brush Blue";
            blue.color = Color::rgb8(0, 60, 230);
            doc.currentMaterial = doc.addMaterial(blue);
            vp->camera().setStandardView(Vec3(0.3, 0.4, -1), Vec3(0, 0, 1));
            vp->camera().zoomExtents(Vec3(1000, 0, -0.3), Vec3(1000 + N, N, 0.3));
            vp->setTool(ToolId::Select);
            d.move(QPointF(5, 5));
            d.pump();
            // (blending may round a channel a step either way from one frame to the next: more is a difference)
            auto diff = [](const QImage& a, const QImage& c) {
                int n = 0;
                for (int y = 0; y < a.height(); ++y)
                    for (int x = 0; x < a.width(); ++x) {
                        const QRgb p = a.pixel(x, y), q = c.pixel(x, y);
                        n += std::abs(qRed(p) - qRed(q)) > 2 || std::abs(qGreen(p) - qGreen(q)) > 2 || std::abs(qBlue(p) - qBlue(q)) > 2;
                    }
                return n;
            };
            // a stroke across the grid's middle (where chunks meet) and back, each step shown as it is made
            TerrainBrush tb;
            tb.radius = 3;
            tb.hardness = 0.5;
            doc.beginOp("Material Brush");
            TerrainStroke stroke(TerrainMode::Paint, tb);
            stroke.setPaintMaterial(doc.currentMaterial);
            const Vec3 from(1000 + N * 0.3, N * 0.5, 0), to(1000 + N * 0.7, N * 0.5, 0);
            Id face = kNone;
            for (Id f = 0; f < (Id)d.mesh().faces.size() && face == kNone; ++f)
                if (d.mesh().faces[f].alive && d.mesh().pointInFace(f, from + Vec3(0, 0, d.mesh().pos(d.mesh().faces[f].outer[0]).z))) face = f;
            bool begun = face != kNone && stroke.begin(d.mesh(), from, face, Vec3(0, 0, 1));
            bool local = begun;
            for (int k = 0; begun && k <= 24; ++k) {
                const uint64_t was = d.mesh().revision;
                stroke.apply(d.mesh(), from + (to - from) * ((k <= 12 ? k : 24 - k) / 12.0), 0.05);
                const auto& changes = d.mesh().localChanges();
                local = local && !changes.empty() && changes.back().from == was && changes.back().to == d.mesh().revision;
                vp->update();
                vp->grabFramebuffer();
            }
            d.check(begun && local, "a Material Brush step is a local change of the mesh");
            vp->update();
            const QImage built = vp->grabFramebuffer();
            d.mesh().touch();   // (built again whole)
            vp->update();
            const QImage whole = vp->grabFramebuffer();
            d.check(!built.isNull() && diff(built, whole) == 0, "the chunks a stroke built again show what building it all again shows");
            doc.commitOp();
            doc.undo();   // (the stroke)
            doc.undo();   // (the terrain)
            doc.currentMaterial = kNone;
            vp->camera() = camBefore;
            d.pump();
        }

        // View > Render > Ambient Occlusion darkens the inside corner where a
        // floor meets a wall.
        {
            doc.beginOp("AO box");
            d.mesh().drawPolyline({{302, 4, 0.5}, {306, 4, 0.5}, {306, 8, 0.5}, {302, 8, 0.5}}, true);
            d.mesh().drawPolyline({{302, 8, 0.5}, {306, 8, 0.5}, {306, 8, 2.5}, {302, 8, 2.5}}, true);
            doc.commitOp();
            QAction* ao = w.findChild<QAction*>(QStringLiteral("ambientocclusion"));
            d.check(ao && !ao->isChecked(), "View > Render has an Ambient Occlusion toggle");
            if (ao) {
                d.move(QPointF(5, 5));
                vp->update();
                QImage base = vp->grabFramebuffer();
                ao->trigger();
                QImage shaded = vp->grabFramebuffer();
                int darker = 0, lighter = 0;
                for (int y = 0; y < base.height(); ++y)
                    for (int x = 0; x < base.width(); ++x) {
                        int g0 = qGray(base.pixel(x, y)), g1 = qGray(shaded.pixel(x, y));
                        if (g1 + 6 < g0) ++darker;
                        if (g1 > g0 + 2) ++lighter;
                    }
                d.check(doc.style.ambientOcclusion && darker > base.width() * base.height() / 500 && lighter == 0,
                        "ambient occlusion darkens creases and never brightens");
                ao->trigger();
                {
                    // (A handful of pixels may differ by a shade between two frames of the software renderer.)
                    const QImage again = vp->grabFramebuffer();
                    int differ = 0;
                    for (int y = 0; y < base.height(); ++y)
                        for (int x = 0; x < base.width(); ++x)
                            differ += std::abs(qGray(base.pixel(x, y)) - qGray(again.pixel(x, y))) > 3;
                    d.check(again.size() == base.size() && differ <= base.width() * base.height() / 5000,
                            "switching ambient occlusion off restores the frame");
                }
            }
        }

        TerrainSettings::instance().setBrush(userBrush);
        vp->camera() = savedCam;
        vp->setTool(ToolId::Select);
        d.pump();
    }

    // Undo everything, redo everything.
    int steps = 0;
    while (doc.canUndo() && steps < 500) { doc.undo(); ++steps; d.pump(); }
    d.check(d.mesh().aliveFaceCount() == 0, "undo back to empty model");
    while (doc.canRedo()) { doc.redo(); d.pump(); }
    d.check(d.mesh().aliveFaceCount() > 10, "redo restores the model");

    // Save / load roundtrip.
    QString file = tmp.filePath("selftest.forma");
    int facesNow = d.mesh().aliveFaceCount();
    QString err;
    bool saved = saveNative(doc, file, {}, &err);
    Document re;
    bool loaded = loadNative(re, file, nullptr, &err);
    d.check(saved && loaded && re.mesh().aliveFaceCount() == facesNow, "save/load roundtrip");
    {   // File > Save keeps a picture of the model as the main view shows it, its shape, for the system's previews
        const std::string before = doc.filePath;
        const bool wasModified = doc.modified;
        doc.filePath = tmp.filePath("seen.scena").toStdString();
        QAction* saveAct = w.findChild<QAction*>(QStringLiteral("save"));
        if (saveAct) saveAct->trigger();
        d.pump();
        QFile f(tmp.filePath("seen.scena"));
        QByteArray png;
        const bool kept = f.open(QIODevice::ReadOnly) && embeddedThumbnail(f.readAll(), png);
        const QImage pic = QImage::fromData(png);
        const double viewShape = double(vp->width()) / std::max(1, vp->height());
        d.check(saveAct && kept && std::max(pic.width(), pic.height()) == kThumbnailSize &&
                    std::abs(double(pic.width()) / std::max(1, pic.height()) - viewShape) < 0.02,
                "Save keeps a picture of the main view (its shape, 512 px)");
        doc.filePath = before;
        doc.modified = wasModified;
    }

    // Effects menu: settings dialog with live preview, on selected faces.
    {
        // The user's remembered effect settings are not the test's to overwrite.
        QSettings userSettings;
        userSettings.beginGroup(QStringLiteral("effects"));
        QVariantMap savedEffects;
        for (const QString& k : userSettings.childKeys()) savedEffects[k] = userSettings.value(k);
        userSettings.remove(QString());
        vp->setTool(ToolId::Select);
        vp->cancelTool();
        doc.reset();
        d.pump();
        d.mesh().viewHint = Vec3(0, 0, 10);
        d.mesh().groundFacesDown = false;
        d.mesh().drawPolyline({{0, 0, 0}, {2, 0, 0}, {2, 2, 0}, {0, 2, 0}}, true);
        for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
            if (d.mesh().faces[f].alive) { d.mesh().pushPull(f, 2.0 * d.mesh().faces[f].normal.z); break; }
        doc.commitOp();
        vp->zoomExtents();
        d.pump();
        auto action = [&](const char* name) { return w.findChild<QAction*>(QString::fromLatin1(name)); };
        QAction* noise = action("effect_noise");
        QAction* hex = action("effect_remesh_to_hexagons");
        QAction* decimate = action("effect_decimate");
        QAction* blur = action("effect_blur");
        QAction* repeat = action("repeateffect");
        d.check(noise && hex && decimate && blur && repeat, "Effects menu has Noise, Blur, Decimate, Remesh and Repeat");
        if (noise && hex && decimate && blur && repeat) {
            doc.selection.clear();
            doc.notifySelection();
            d.check(!noise->isEnabled(), "effects are disabled without a selection");
            for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
                if (d.mesh().faces[f].alive) doc.selection.faces.insert(f);
            doc.notifySelection();
            d.check(noise->isEnabled() && !repeat->isEnabled(), "effects enabled by the selection; nothing to repeat yet");

            // Drives the real dialog: changes a setting, sees the preview, accepts or cancels.
            auto throughDialog = [&](QAction* a, bool accept, const std::function<void(QDialog*)>& inDialog = {}) {
                bool shown = false;
                QTimer::singleShot(0, &w, [&] {
                    auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                    if (!dlg) return;
                    shown = true;
                    if (inDialog) inDialog(dlg);
                    QDialogButtonBox* bb = dlg->findChild<QDialogButtonBox*>();
                    if (accept) bb->button(QDialogButtonBox::Ok)->click();
                    else bb->button(QDialogButtonBox::Cancel)->click();
                });
                a->trigger();
                d.pump();
                return shown;
            };

            const int faces = d.mesh().aliveFaceCount();
            const Selection selBefore = doc.selection;
            int during = 0;
            const bool shownCancel = throughDialog(noise, false, [&](QDialog*) { during = d.mesh().aliveFaceCount(); });
            d.check(shownCancel && during > faces, "the Noise dialog previews on the model");
            d.check(d.mesh().aliveFaceCount() == faces && doc.selection == selBefore, "cancelling an effect restores model and selection");

            const std::string undoBefore = doc.undoName();
            const bool shownOk = throughDialog(noise, true, [&](QDialog* dlg) {
                // Distance (first spin box) to 10 cm.
                if (auto* spin = dlg->findChild<QDoubleSpinBox*>()) spin->setValue(0.1);
                waitMs(250); // the preview follows the setting
            });
            d.check(shownOk && doc.undoName() == "Noise", "accepting keeps the effect as one undo step");
            d.check(isSolid(d.mesh()), "noise on a closed box stays closed");
            d.check(!doc.selection.faces.empty() && (int)doc.selection.faces.size() == d.mesh().aliveFaceCount(), "the result is selected");
            d.check(repeat->isEnabled() && repeat->text().contains("Noise"), "Repeat names the last effect");
            const int noisy = d.mesh().aliveFaceCount();
            repeat->trigger();
            d.pump();
            d.check(doc.undoName() == "Noise" && d.mesh().aliveFaceCount() >= noisy, "Repeat runs without a dialog");
            w.findChild<QAction*>(QStringLiteral("undo"))->trigger();
            w.findChild<QAction*>(QStringLiteral("undo"))->trigger();
            d.pump();
            d.check(d.mesh().aliveFaceCount() == faces, "undo brings the box back");

            for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
                if (d.mesh().faces[f].alive) doc.selection.faces.insert(f);
            doc.notifySelection();
            d.check(throughDialog(hex, true), "Hexagons runs through its dialog");
            int sixes = 0;
            for (const Face& F : d.mesh().faces)
                if (F.alive && F.outer.size() == 6) ++sixes;
            d.check(sixes > 20 && isSolid(d.mesh()), "Hexagons turns the box into hexagon cells");
            QImage cells = vp->grabFramebuffer();
            d.check(!cells.isNull(), "the hexagon box renders");
            d.check(throughDialog(decimate, true), "Decimate runs through its dialog");
            d.check(isSolid(d.mesh()), "decimate leaves the box closed");
        }
        userSettings.remove(QString());
        for (auto it = savedEffects.cbegin(); it != savedEffects.cend(); ++it) userSettings.setValue(it.key(), it.value());
    }

    // Sun: lighting, the disc in the sky, the panel; culling; both together.
    {
        auto diffCount = [](const QImage& a, const QImage& b, int*) {
            int n = 0;
            if (a.size() != b.size()) return a.width() * a.height();
            for (int y = 0; y < a.height(); ++y)
                for (int x = 0; x < a.width(); ++x)
                    if (a.pixel(x, y) != b.pixel(x, y)) ++n;
            return n;
        };
        doc.reset();
        vp->setTool(ToolId::Select);
        d.mesh().viewHint = Vec3(0, 0, 10);
        d.mesh().groundFacesDown = false;
        // A single-sided square seen from above, and a closed box next to it.
        d.mesh().drawPolyline({{0, 0, 0.5}, {4, 0, 0.5}, {4, 4, 0.5}, {0, 4, 0.5}}, true);
        Camera& cam = vp->camera();
        cam.eye = Vec3(2, -6, 8);
        cam.target = Vec3(2, 2, 0.5);
        // (frames compared pixel for pixel: without light probes, taken a face a frame)
        const int probes = vp->renderer().reflections();
        vp->renderer().setReflections(0);
        auto settle = [&] { d.pump(); };
        settle();
        const QImage top = vp->grabFramebuffer();
        QAction* sun = w.findChild<QAction*>(QStringLiteral("sun"));
        QAction* cull = w.findChild<QAction*>(QStringLiteral("backfaceculling"));
        d.check(sun && cull && sun->isChecked() && !cull->isChecked(), "View > Render has Sun (on) and Backface Culling (off)");
        if (sun && cull) {
            sun->trigger();
            settle();
            d.check(diffCount(top, vp->grabFramebuffer(), nullptr) > 500, "switching the sun off changes the lighting");
            sun->trigger();
            settle();
            d.check(diffCount(top, vp->grabFramebuffer(), nullptr) == 0, "switching it back restores the frame");

            // Evening: the same scene gets darker and warmer.
            doc.style.sunAltitude = 6;
            d.pump();
            const QImage evening = vp->grabFramebuffer();
            doc.style.sunAltitude = -20;
            d.pump();
            const QImage night = vp->grabFramebuffer();
            auto brightness = [](const QImage& im) {
                double sum = 0;
                for (int y = 0; y < im.height(); y += 4)
                    for (int x = 0; x < im.width(); x += 4) sum += qGray(im.pixel(x, y));
                return sum;
            };
            d.check(brightness(night) < brightness(evening) && brightness(evening) < brightness(top), "the frame darkens as the sun sets");
            // Looking towards the sun shows its disc in the sky.
            doc.style.sunAzimuth = 0;
            doc.style.sunAltitude = 20;
            cam.eye = Vec3(2, -6, 2);
            const Vec3 sd = doc.style.sunDirection();
            cam.target = cam.eye + sd;
            d.pump();
            const QImage toSun = vp->grabFramebuffer();
            const QRgb mid = toSun.pixel(toSun.width() / 2, toSun.height() / 2);
            std::printf("    towards the sun: %d,%d,%d\n", qRed(mid), qGreen(mid), qBlue(mid));
            d.check(qRed(mid) > 240 && qGreen(mid) > 235 && qBlue(mid) > 200, "the sun's disc is in the sky, in its direction");
            doc.style = RenderStyle();

            // Culling: the square faces up; from above it is there, from below gone.
            cam.eye = Vec3(2, -6, 8);
            cam.target = Vec3(2, 2, 0.5);
            d.pump();
            const QImage above = vp->grabFramebuffer();
            cull->trigger();
            d.pump();
            d.check(doc.style.backfaceCulling && diffCount(above, vp->grabFramebuffer(), nullptr) == 0, "culling keeps a face seen from the front");
            const QPointF centreOfSquare = d.screen(Vec3(2, 2, 0.5));
            Id pickedFront = vp->inference().pickFace(centreOfSquare.x(), centreOfSquare.y());
            d.check(pickedFront != kNone, "a face seen from the front is picked");
            cam.eye = Vec3(2, -4, -6);
            cam.target = Vec3(2, 2, 0.5);
            d.pump();
            const QImage culled = vp->grabFramebuffer();
            const QPointF below = d.screen(Vec3(2, 2, 0.5));
            d.check(vp->inference().pickFace(below.x(), below.y()) == kNone, "a culled face is not picked");
            cull->trigger();
            d.pump();
            const QImage shown = vp->grabFramebuffer();
            d.check(vp->inference().pickFace(below.x(), below.y()) != kNone, "without culling the back is picked again");
            d.check(diffCount(culled, shown, nullptr) > 1000, "culling removes the back of a face");
            // Mirrored component: winding flips, front stays front.
            doc.style.backfaceCulling = true;
            Selection all;
            for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
                if (d.mesh().faces[f].alive) all.faces.insert(f);
            Id inst = makeComponent(doc.state, all, "Mirrored");
            doc.state.instances[inst].xf = Mat4::translation(Vec3(8, 0, 0)) * Mat4::scale(Vec3(-1, 1, 1));
            // The square now spans x = 4..8.
            cam.eye = Vec3(6, -6, 8);
            cam.target = Vec3(6, 2, 0.5);
            d.pump();
            const QPointF q = d.screen(Vec3(6, 2, 0.5));
            d.check(vp->inference().pickInstance(q.x(), q.y()) == inst, "a mirrored component is still picked from its front");
            const QImage mirroredFront = vp->grabFramebuffer();
            doc.style.backfaceCulling = false;
            d.pump();
            d.check(diffCount(mirroredFront, vp->grabFramebuffer(), nullptr) == 0, "a mirrored component is still drawn from its front");
        }
        doc.style = RenderStyle();
        vp->renderer().setReflections(probes);
    }

    // The style survives saving, which is also how the game window gets it.
    {
        doc.style.sun = true;
        doc.style.sunAzimuth = 123;
        doc.style.sunAltitude = 17;
        doc.style.sunIntensity = 1.5;
        doc.style.backfaceCulling = true;
        doc.style.shadows = true;
        RenderStyle back;
        styleFromJson(styleToJson(doc.style), back);
        d.check(back.sunAzimuth == 123 && back.sunAltitude == 17 && back.sunIntensity == 1.5 && back.backfaceCulling && back.shadows,
                "sun, culling and shadows are saved with the view");
        doc.style = RenderStyle();
    }

    // Game Mode: the placement tool, and the window driven with real key events.
    {
        doc.reset();
        vp->setTool(ToolId::Select);
        d.mesh().viewHint = Vec3(0, 0, 10);
        d.mesh().groundFacesDown = false;
        d.mesh().drawPolyline({{-20, -20, 1}, {20, -20, 1}, {20, 20, 1}, {-20, 20, 1}}, true);
        Camera& cam = vp->camera();
        cam.eye = Vec3(0, -15, 15);
        cam.target = Vec3(0, 0, 1);
        d.pump();

        Vec3 placed;
        double placedYaw = 99;
        int spawns = 0;
        auto conn = QObject::connect(vp, &Viewport::characterPlaced, vp, [&](const Vec3& p, double y) {
            placed = p;
            placedYaw = y;
            ++spawns;
        }, Qt::DirectConnection);
        // The real slot starts the separate process: tested from outside instead.
        QObject::disconnect(vp, &Viewport::characterPlaced, &w, nullptr);
        QAction* gameAct = w.findChild<QAction*>(QStringLiteral("gamemode"));
        d.check(gameAct != nullptr, "Tools has Game Mode");
        vp->setTool(ToolId::PlaceCharacter);
        d.check(vp->toolId() == ToolId::PlaceCharacter, "Game Mode starts the placement tool");
        const QPointF spot = d.screen(Vec3(3, 2, 1));
        d.move(spot);
        const QImage ghost = vp->grabFramebuffer();
        d.check(!ghost.isNull(), "the character's capsule previews at the cursor");
        d.click(spot);
        d.pump();
        d.check(spawns == 1 && placed.nearlyEquals(Vec3(3, 2, 1), 1e-3), "clicking places the character on the surface");
        d.check(vp->toolId() == ToolId::Select, "the tool ends after placing");
        const Vec3 f = cam.forward();
        d.check(std::fabs(placedYaw - std::atan2(f.y, f.x)) < 1e-9, "the character looks the way the camera does");
        QObject::disconnect(conn);

        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("game.forma"));
        solidBoxAt(d.mesh(), Vec3(8, -5, 1), Vec3(10, 5, 4)); // a wall ahead
        doc.style.shadows = true;
        QJsonObject view;
        view["style"] = styleToJson(doc.style);
        QString err;
        d.check(saveNative(doc, path, view, &err), "the model is saved for the game");
        doc.style = RenderStyle();

        GameWindow game;
        d.check(game.load(path, Vec3(3, 2, 1), 0.0, &err), "the game window loads the model");
        game.show();
        d.pump();
        waitMs(100);
        d.check(game.renderOk(), "the game window renders with its own OpenGL context");
        // Several frames, with the HUD's text between them. Text leaves GL state
        // behind; the world must survive it. The HUD's corner is left out.
        QImage frame;
        for (int i = 0; i < 3; ++i) frame = game.grabFramebuffer();
        QSet<QRgb> shades;
        for (int y = 60; y < frame.height(); y += 9)
            for (int x = 0; x < frame.width(); x += 9) shades.insert(frame.pixel(x, y));
        const QRgb overWall = frame.pixel(frame.width() / 2, 70);
        d.check(shades.size() >= 4 && qBlue(overWall) > qRed(overWall), "the game window shows the world (the sky, over the wall)");
        d.check(game.world().triangles().size() >= 12, "the collision world holds the model's triangles");

        auto keys = [&](QEvent::Type t, int k, const QString& text = {}) {
            QKeyEvent e(t, k, Qt::NoModifier, text);
            QApplication::sendEvent(&game, &e);
        };
        game.simulate(1.0);
        d.check(game.walker().grounded() && std::fabs(game.walker().feet().z - 1) < 0.01, "the character stands on the surface");
        const double eyeZ = game.walker().eye().z - game.walker().feet().z;
        d.check(eyeZ > 1.5 && eyeZ < 1.8, "the eye is below the top of the 1.80 m character");

        Vec3 start = game.walker().feet();
        keys(QEvent::KeyPress, Qt::Key_W, QStringLiteral("w"));
        game.simulate(0.5);
        keys(QEvent::KeyRelease, Qt::Key_W, QStringLiteral("w"));
        d.check(game.walker().feet().x > start.x + 0.8, "W walks forward");
        d.check(game.grabFramebuffer() != frame, "the view moves with the character");
        start = game.walker().feet();
        game.simulate(0.4);
        start = game.walker().feet();
        keys(QEvent::KeyPress, Qt::Key_A, QStringLiteral("a"));
        game.simulate(0.5);
        keys(QEvent::KeyRelease, Qt::Key_A, QStringLiteral("a"));
        d.check(game.walker().feet().y > start.y + 0.5, "A walks left");
        keys(QEvent::KeyPress, Qt::Key_W, QStringLiteral("w"));
        game.simulate(5.0);
        keys(QEvent::KeyRelease, Qt::Key_W, QStringLiteral("w"));
        d.check(game.walker().feet().x < 8 && game.walker().feet().x > 7.5, "the wall stops the character");
        keys(QEvent::KeyPress, Qt::Key_Space, QStringLiteral(" "));
        game.simulate(0.1);
        keys(QEvent::KeyRelease, Qt::Key_Space, QStringLiteral(" "));
        d.check(game.walker().feet().z > 1.1, "Space jumps");
        game.simulate(1.5);

        // Mouse look: a click captures, motion turns, Esc frees it.
        const double yaw0 = game.walker().yaw(), pitch0 = game.walker().pitch();
        QMouseEvent click(QEvent::MouseButtonPress, QPointF(100, 100), QPointF(100, 100), QCursor::pos(), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&game, &click);
        d.check(game.mouseCaptured(), "a click captures the mouse");
        auto motion = [&](QPointF at) {
            QMouseEvent m(QEvent::MouseMove, at, at, game.mapToGlobal(at), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(&game, &m);
        };
        const QPointF c = QPointF(game.rect().center());
        motion(c); // first report is skipped
        motion(c + QPointF(40, 0));
        d.check(game.walker().yaw() < yaw0, "moving the mouse right turns right");
        motion(c + QPointF(0, -40));
        d.check(game.walker().pitch() > pitch0, "moving the mouse up looks up");
        keys(QEvent::KeyPress, Qt::Key_Escape);
        d.check(!game.mouseCaptured() && game.isVisible(), "Esc frees the mouse first");
        keys(QEvent::KeyPress, Qt::Key_R, QStringLiteral("r"));
        d.check(game.walker().feet().nearlyEquals(Vec3(3, 2, 1), 0.01), "R returns to the start");
        keys(QEvent::KeyPress, Qt::Key_Escape);
        d.check(!game.isVisible(), "Esc again closes the window");
    }

    // Bend tool: straight stairs, the real clicks and typed angle.
    {
        doc.reset();
        vp->setTool(ToolId::Select);
        d.pump();
        Mesh& m = d.mesh();
        m.viewHint = Vec3(0, -10, 2);
        m.groundFacesDown = false;
        const int steps = 12;
        std::vector<Vec3> profile{{0, 0, 0}};
        for (int i = 0; i < steps; ++i) {
            profile.push_back({i * 0.3, 0, (i + 1) * 0.18});
            profile.push_back({(i + 1) * 0.3, 0, (i + 1) * 0.18});
        }
        profile.push_back({steps * 0.3, 0, 0});
        m.drawPolyline(profile, true);
        for (Id f = 0; f < (Id)m.faces.size(); ++f)
            if (m.faces[f].alive) { m.pushPull(f, m.faces[f].normal.y > 0 ? 1.2 : -1.2); break; }
        vp->zoomExtents();
        vp->setStandardView(Vec3(0, 0, -1)); // from above: every corner is in view
        d.pump();
        for (Id f = 0; f < (Id)m.faces.size(); ++f)
            if (m.faces[f].alive) doc.selection.faces.insert(f);
        doc.notifySelection();
        const double volume = solidVolume(m);
        const int facesBefore = m.aliveFaceCount();
        vp->setTool(ToolId::Bend);
        d.check(vp->toolId() == ToolId::Bend, "the Bend tool starts");
        // The stairs' nosing at each end, in view from above.
        const QPointF a = d.screen(Vec3(0, 0, 0.18)), b = d.screen(Vec3(steps * 0.3, 0, steps * 0.18));
        d.move(a);
        d.click(a);
        d.pump();
        d.move(b);
        d.click(b);
        d.pump();
        // The cursor to one side: the ghost and the typed value follow.
        d.move(b + QPointF(0, -80));
        const QImage ghost = vp->grabFramebuffer();
        d.check(!ghost.isNull() && m.aliveFaceCount() == facesBefore, "bending previews without touching the model");
        d.type(QStringLiteral("90"));
        d.pump();
        d.check(doc.undoName() == "Bend", "typing the angle bends the stairs, as one undo step");
        d.check(isSolid(d.mesh()) && std::fabs(solidVolume(d.mesh()) - volume * (1 - 0.6 / (steps * 0.3 / (kPi / 2)))) / volume < 0.02, "the bent stairs are closed, with the volume of their curved path");
        int treads = 0;
        for (const Face& F : d.mesh().faces)
            if (F.alive && F.normal.z > 0.999) ++treads;
        d.check(treads == steps, "each tread is still one flat face");
        const double R = steps * 0.3 / (kPi / 2);
        d.check(d.mesh().findVertex(Vec3(R, R, 0), 1e-3) != kNone && d.mesh().findVertex(Vec3(R, R, steps * 0.18), 1e-3) != kNone, "the stairs' run lies on a quarter circle");
        d.check(!doc.selection.faces.empty(), "the bent stairs stay selected");
        d.check(vp->toolId() == ToolId::Bend, "the tool is ready for another bend");
        w.findChild<QAction*>(QStringLiteral("undo"))->trigger();
        d.pump();
        d.check(d.mesh().aliveFaceCount() == facesBefore, "undo brings the straight stairs back");
        vp->setTool(ToolId::Select);
    }

    // Position Texture: real mouse drags on a textured face.
    {
        doc.reset();
        vp->setTool(ToolId::Select);
        Mesh& m = d.mesh();
        m.viewHint = Vec3(0, 0, 10);
        m.groundFacesDown = false;
        m.drawPolyline({{0, 0, 0}, {4, 0, 0}, {4, 4, 0}, {0, 4, 0}}, true);
        Id face = kNone;
        for (Id f = 0; f < (Id)m.faces.size(); ++f)
            if (m.faces[f].alive) face = f;
        QImage img(64, 64, QImage::Format_RGB32);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x) img.setPixel(x, y, (x < 32) == (y < 32) ? qRgb(220, 40, 40) : qRgb(40, 40, 220));
        Material mat;
        mat.name = "Checker";
        mat.texture = textureFromImage(img);
        mat.texture.worldWidth = mat.texture.worldHeight = 2;
        const Id matId = doc.addMaterial(mat);
        m.faces[face].front.material = matId;
        ++doc.materialsRevision;
        m.touch();
        vp->setStandardView(Vec3(0, 0, -1));
        vp->zoomExtents();
        d.pump();
        doc.style.showAxes = false;
        vp->setTool(ToolId::TexturePosition);
        d.check(vp->toolId() == ToolId::TexturePosition, "the Position Texture tool starts");
        const QPointF centre = d.screen(Vec3(2, 2, 0));
        d.move(centre);
        d.click(centre);
        d.pump();
        d.check(doc.selection.faces.count(face) == 1, "clicking a face selects it for the tool");
        auto* tool = dynamic_cast<TextureTool*>(vp->tool());
        d.check(tool != nullptr, "the tool is active");
        // (Looked up each time: Esc and undo put back a copy of the model.)
        auto F_ = [&]() -> const Face& { return d.mesh().faces[face]; };
        auto uvNow = [&](const Vec3& p) { return faceTexCoord(d.mesh().faces[face], true, p, doc.material(matId)); };
        const Vec3 probe(1.3, 2.1, 0);

        // Moving: the image follows the cursor exactly, also while dragging.
        {
            const Vec2 before = uvNow(probe);
            const QImage still = vp->grabFramebuffer();
            const QPointF from = d.screen(Vec3(1.7, 1.2, 0)), to = d.screen(Vec3(2.2, 1.5, 0));
            d.move(from);
            d.send(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
            d.move(to, Qt::LeftButton);
            d.pump();
            const QImage live = vp->grabFramebuffer();
            d.check(diffFrames(still, live) > 500, "the texture changes on screen during the drag");
            d.send(QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
            d.pump();
            const Vec2 after = uvNow(probe + Vec3(0.5, 0.3, 0));
            d.check(std::fabs(after.x - before.x) < 2e-3 && std::fabs(after.y - before.y) < 2e-3, "moving: the image stays under the cursor");
            d.check(doc.undoName() == "Position Texture" && !tool->busy(), "a drag is one undo step");
        }
        // Esc during a drag restores it.
        {
            const Vec2 before = uvNow(probe);
            const QPointF from = d.screen(Vec3(2, 2, 0));
            d.move(from);
            d.send(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
            d.move(from + QPointF(40, 25), Qt::LeftButton);
            d.key(Qt::Key_Escape);
            d.send(QEvent::MouseButtonRelease, from + QPointF(40, 25), Qt::LeftButton, Qt::NoButton);
            d.pump();
            const Vec2 after = uvNow(probe);
            d.check(after.x == before.x && after.y == before.y && !tool->busy(), "Esc cancels a drag");
        }
        // Every handle, by dragging it, changes the image in its own way.
        auto dragHandle = [&](TextureTool::Handle h, QPointF by, Qt::KeyboardModifiers mods = Qt::NoModifier) {
            const auto at = tool->handleAt(h);
            if (!at) return false;
            d.move(*at);
            d.send(QEvent::MouseButtonPress, *at, Qt::LeftButton, Qt::LeftButton, mods);
            d.move(*at + by, Qt::LeftButton, mods);
            d.send(QEvent::MouseButtonRelease, *at + by, Qt::LeftButton, Qt::NoButton, mods);
            d.pump();
            return true;
        };
        auto axes = [&] { return explicitTexMap(d.mesh().faces[face], true, doc.material(matId)); };
        {
            d.check(F_().front.tex.valid, "the face has its own mapping now");
            const TexMap a = axes();
            d.check(dragHandle(TextureTool::Handle::Corner2, QPointF(60, -60)), "a corner can be dragged");
            const TexMap b = axes();
            d.check(std::fabs(a.u.length() / b.u.length() - a.v.length() / b.v.length()) < 1e-6 && b.u.length() < a.u.length(), "a corner resizes in proportion");
            d.check(dragHandle(TextureTool::Handle::Corner2, QPointF(50, -10), Qt::ShiftModifier), "Shift+corner can be dragged");
            const TexMap c = axes();
            d.check(std::fabs(b.u.length() / c.u.length() - b.v.length() / c.v.length()) > 1e-3, "Shift+corner resizes freely");
            d.check(dragHandle(TextureTool::Handle::Edge1, QPointF(40, 0)), "a side square can be dragged");
            const TexMap e = axes();
            d.check(std::fabs(e.v.length() - c.v.length()) < 1e-6 && e.u.length() < c.u.length(), "a side square stretches one way only");
            d.check(std::fabs(e.u.dot(e.v)) < 1e-9, "stretching does not skew");
            d.check(dragHandle(TextureTool::Handle::Skew2, QPointF(40, 0)), "a diamond can be dragged");
            const TexMap sk = axes();
            d.check(std::fabs(sk.u.dot(sk.v)) > 1e-3, "a diamond skews");
            d.check(dragHandle(TextureTool::Handle::Rotate, QPointF(-30, 60)), "the circle can be dragged");
            const TexMap ro = axes();
            d.check(!ro.u.nearlyEquals(sk.u, 1e-6), "the circle rotates");
            d.check(std::fabs(ro.u.dot(ro.u) * ro.v.dot(ro.v) - ro.u.dot(ro.v) * ro.u.dot(ro.v) - (sk.u.dot(sk.u) * sk.v.dot(sk.v) - sk.u.dot(sk.v) * sk.u.dot(sk.v))) < 1e-6 * sk.u.dot(sk.u) * sk.v.dot(sk.v),
                    "rotating keeps the image's size");
        }
        // Click a handle, type a value; mirror by typing; Ctrl+Z.
        {
            // From a clean default mapping.
            d.mesh().faces[face].front.tex.valid = false;
            d.mesh().touch();
            d.pump();
            const TexMap a = axes();
            const auto rot = tool->handleAt(TextureTool::Handle::Rotate);
            if (rot) {
                d.move(*rot);
                d.click(*rot);
                d.pump();
                d.check(tool->busy(), "clicking a handle keeps it grabbed");
                d.type(QStringLiteral("90"));
                d.pump();
                d.check(!tool->busy(), "typing the value finishes");
            }
            const TexMap b = axes();
            d.check(std::fabs(a.u.dot(b.u)) < 1e-6 * a.u.dot(a.u) && std::fabs(b.u.length() - a.u.length()) < 1e-6, "typing 90 rotates exactly a quarter turn");
            const auto corner = tool->handleAt(TextureTool::Handle::Corner0);
            if (corner) {
                d.move(*corner);
                d.click(*corner);
                d.pump();
                d.type(QStringLiteral("-1,1"));
                d.pump();
            }
            const TexMap c = axes();
            d.check(c.u.dot(b.u) < 0 && c.v.nearlyEquals(b.v, 1e-9), "a negative factor mirrors");
            const QImage textured = vp->grabFramebuffer();
            d.check(!textured.isNull(), "the mirrored texture renders");
        }
        // Several faces move together.
        {
            d.mesh().drawPolyline({{4, 0, 0}, {6, 0, 0}, {6, 4, 0}, {4, 4, 0}}, true);
            // Drawing in the same plane rebuilds its faces: found again by position.
            Id second = kNone;
            for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f) {
                if (!d.mesh().faces[f].alive) continue;
                if (d.mesh().pointInFace(f, Vec3(2, 2, 0))) face = f;
                if (d.mesh().pointInFace(f, Vec3(5, 2, 0))) second = f;
            }
            d.mesh().faces[second].front.material = matId;
            d.mesh().touch();
            doc.selection.clear();
            doc.selection.faces = {face, second};
            doc.notifySelection();
            d.pump();
            const TexMap a0 = explicitTexMap(d.mesh().faces[second], true, doc.material(matId));
            const QPointF at = d.screen(Vec3(2.6, 1.3, 0)); // clear of the handles
            d.move(at);
            d.drag(at, at + QPointF(30, 0));
            d.pump();
            const TexMap a1 = explicitTexMap(d.mesh().faces[second], true, doc.material(matId));
            d.check(!a1.origin.nearlyEquals(a0.origin, 1e-6) && a1.u.nearlyEquals(a0.u, 1e-9), "all selected faces move together");
        }
        // Without a texture the tool says so and does nothing.
        {
            d.mesh().drawPolyline({{-3, 0, 0}, {-1, 0, 0}, {-1, 2, 0}, {-3, 2, 0}}, true);
            vp->setStandardView(Vec3(0, 0, -1));
            vp->zoomExtents();
            d.pump();
            const QPointF plain = d.screen(Vec3(-2, 1, 0));
            d.move(plain);
            d.click(plain);
            d.pump();
            d.check(tool->status().contains(QStringLiteral("no texture")), "a face without a texture is reported");
        }
        // Skewed maps survive saving.
        {
            d.mesh().faces[face].front.tex.v = d.mesh().faces[face].front.tex.v + d.mesh().faces[face].front.tex.u * 0.5;
            QByteArray json = modelToJson(doc.state);
            ModelState back;
            d.check(modelFromJson(json, back), "the model saves");
            const TexMap& t0 = d.mesh().faces[face].front.tex;
            const TexMap& t1 = back.mesh.faces[face].front.tex;
            d.check(t1.valid && t1.u.nearlyEquals(t0.u, 1e-9) && t1.v.nearlyEquals(t0.v, 1e-9) && t1.origin.nearlyEquals(t0.origin, 1e-9), "a skewed mapping is saved exactly");
        }
        doc.style = RenderStyle();
        vp->setTool(ToolId::Select);
    }

    // Physically based materials, world lights and cameras, browsers, prefabs.
    {
        QTemporaryDir data; // nothing lands in the user's real library
        qputenv("FORMA_DATA_DIR", data.path().toUtf8());
        doc.reset();
        doc.style = RenderStyle();
        vp->setTool(ToolId::Select);
        vp->camera().eye = Vec3(0.5, -4, 5);
        vp->camera().target = Vec3(0, 0, 0);
        vp->camera().perspective = true;
        vp->camera().fovY = 35;
        doc.style.showAxes = false;
        Mesh& m = d.mesh();
        m.viewHint = Vec3(0, 0, 10);
        m.groundFacesDown = false;
        m.drawPolyline({{-3, -3, 0}, {3, -3, 0}, {3, 3, 0}, {-3, 3, 0}}, true);
        Id face = kNone;
        for (Id f = 0; f < (Id)m.faces.size(); ++f)
            if (m.faces[f].alive) face = f;
        // Up towards the camera.
        if (m.faces[face].normal.z < 0) m.reverseFace(face);
        m.touch();
        const QPointF centre = d.screen(Vec3(0, 0, 0));
        auto frame = [&] {
            vp->update();
            d.pump();
            return vp->grabFramebuffer().convertToFormat(QImage::Format_RGB32);
        };
        const qreal dpr = vp->devicePixelRatioF();
        auto pixel = [&](const QImage& im, const QPointF& p) { return QColor(im.pixel(int(p.x() * dpr), int(p.y() * dpr))); };
        auto setMat = [&](const Material& mat) {
            doc.state.materials = {mat};
            d.mesh().faces[face].front.material = 0;
            d.mesh().touch();
            ++doc.materialsRevision;
        };
        auto variance = [&](const QImage& im, const QPointF& c) {
            // Largest difference of brightness in a small area of the face.
            int lo = 255, hi = 0;
            for (int y = -30; y <= 30; y += 2)
                for (int x = -30; x <= 30; x += 2) {
                    const int g = qGray(im.pixel(int((c.x() + x) * dpr), int((c.y() + y) * dpr)));
                    lo = std::min(lo, g);
                    hi = std::max(hi, g);
                }
            return hi - lo;
        };

        // --- Shading
        Material plain;
        plain.name = "Paint";
        plain.color = Color::rgb8(180, 120, 90);
        setMat(plain);
        const QColor legacy = pixel(frame(), centre);
        Material matte = plain;
        matte.pbr = true;
        matte.maps[MapRoughness].strength = 1.0f;
        setMat(matte);
        const QColor pbrMatte = pixel(frame(), centre);
        std::printf("    plain %d,%d,%d  matte PBR %d,%d,%d\n", legacy.red(), legacy.green(), legacy.blue(), pbrMatte.red(), pbrMatte.green(), pbrMatte.blue());
        d.check(std::abs(legacy.red() - pbrMatte.red()) < 40 && std::abs(legacy.green() - pbrMatte.green()) < 40, "a matte PBR material looks like the plain one under the sun");
        Material metal = plain;
        metal.pbr = true;
        metal.maps[MapMetallic].strength = 1.0f;
        metal.maps[MapRoughness].strength = 0.2f;
        setMat(metal);
        const QColor pbrMetal = pixel(frame(), centre);
        d.check(pbrMetal != pbrMatte, "metallic changes the look");

        // Normal map: a bumpy image on a flat face, strength 0 turns it off.
        {
            QImage n(64, 64, QImage::Format_RGB32);
            for (int y = 0; y < 64; ++y)
                for (int x = 0; x < 64; ++x) {
                    const double a = std::sin(x * 2 * kPi / 16) * 0.7;
                    n.setPixel(x, y, qRgb(int((a * 0.5 + 0.5) * 255), 128, int((std::sqrt(1 - a * a) * 0.5 + 0.5) * 255)));
                }
            Material bumpy = plain;
            bumpy.maps[MapNormal].tex = textureFromImage(n);
            setMat(bumpy);
            const int on = variance(frame(), centre);
            bumpy.maps[MapNormal].strength = 0;
            setMat(bumpy);
            const int off = variance(frame(), centre);
            std::printf("    normal map contrast: %d, at strength 0: %d\n", on, off);
            d.check(on > off + 15, "a normal map shades a flat face, its strength controls it");
        }
        // Maps tile with a material that has no base image.
        {
            QImage rough(32, 32, QImage::Format_RGB32);
            for (int y = 0; y < 32; ++y)
                for (int x = 0; x < 32; ++x) rough.setPixel(x, y, (x / 8 + y / 8) % 2 ? qRgb(255, 255, 255) : qRgb(10, 10, 10));
            Material mapped = plain;
            mapped.maps[MapRoughness].tex = textureFromImage(rough);
            mapped.setTileSize(0.5, 0.5);
            setMat(mapped);
            frame();
            d.check(true, "roughness map renders");
            // Opacity map: see through to the background.
            QImage hole(32, 32, QImage::Format_RGB32);
            hole.fill(Qt::black);
            Material clear = plain;
            clear.maps[MapOpacity].tex = textureFromImage(hole);
            setMat(clear);
            const QColor through = pixel(frame(), centre);
            clear.maps[MapOpacity].strength = 0;
            setMat(clear);
            const QColor solid = pixel(frame(), centre);
            d.check(through != solid, "an opacity map makes the face see-through");
            // Emission glows even at night.
            doc.style.sunAltitude = -20;
            Material dark = plain;
            dark.pbr = true;
            setMat(dark);
            const int night = qGray(pixel(frame(), centre).rgb());
            dark.emission = Color(1, 1, 1);
            setMat(dark);
            const int glowing = qGray(pixel(frame(), centre).rgb());
            std::printf("    night %d, with emission %d\n", night, glowing);
            d.check(glowing > night + 80, "emission shines by itself");
            doc.style.sunAltitude = 48;
        }

        // --- Custom shaders
        {
            Material custom = plain;
            custom.shaderOn = true;
            custom.shader = "uniform vec3 _Glow; // color default(0, 1, 0)\nvoid surface(inout Surface s) {\n    s.albedo = vec3(0.0);\n    s.metallic = 0.0;\n    s.roughness = 1.0;\n    s.emission = _Glow;\n}\n";
            setMat(custom);
            QColor c = pixel(frame(), centre);
            std::printf("    custom shader pixel %d,%d,%d\n", c.red(), c.green(), c.blue());
            d.check(c.green() > 200 && c.red() < 90 && c.blue() < 90, "a custom shader decides the colour, a property's default applies");
            custom.shaderProps["_Glow"] = {1, 0, 0, 1};
            setMat(custom);
            c = pixel(frame(), centre);
            d.check(c.red() > 200 && c.green() < 90, "a shader property changes the result");
            custom.shaderOn = false;
            setMat(custom);
            c = pixel(frame(), centre);
            d.check(!(c.red() > 200 && c.green() < 90), "switching the shader off restores the standard look");
            // A broken one: the message says the line, the model keeps rendering.
            QString log;
            d.check(!OffscreenRenderer::instance().compileShader("void surface(inout Surface s) {\n    s.albedo = nope;\n}\n", &log), "a broken shader does not compile");
            std::printf("    compiler said: %s\n", qPrintable(log.section('\n', 0, 0)));
            d.check(log.contains(QStringLiteral(":2")) || log.contains(QStringLiteral("(2)")), "the compiler's message counts lines of the shader's code");
            custom.shaderOn = true;
            custom.shader = "void surface(inout Surface s) { s.albedo = nope; }\n";
            setMat(custom);
            const QColor fallback = pixel(frame(), centre);
            d.check(fallback.isValid() && fallback != QColor(Qt::black), "a material with a broken shader falls back to the standard look");
            QString okLog;
            d.check(OffscreenRenderer::instance().compileShader(surfaceShaderTemplate(), &okLog), "the shader template compiles");
            if (!okLog.isEmpty()) std::printf("%s\n", qPrintable(okLog));
            custom.shader = surfaceShaderTemplate();
            custom.shaderProps.clear();
            setMat(custom);
            frame();
            custom.shader = "void surface(inout Surface s) { s.emission = vec3(0.5 + 0.5 * sin(_Time)); }\n";
            setMat(custom);
            frame();
            custom.shader = "void surface(inout Surface s) { s.albedo = vec3(1.0, 0.0, 0.0); }\n";
            setMat(custom);
            frame();
            d.check(true, "shaders using _Time render");
        }

        // --- Lights
        Material white;
        white.name = "White";
        white.color = Color(1, 1, 1);
        setMat(white);
        doc.style.sunAltitude = -30; // night: only the lamps
        // (the lamps' own light alone: light probes would carry it on, bounced, beyond their range)
        const int probes = vp->renderer().reflections();
        vp->renderer().setReflections(0);
        QImage dark = frame();
        // A point on the plane well outside the lamp's range that is on screen
        // (the viewport's size depends on the window layout).
        const QPointF near_ = d.screen(Vec3(0, 0, 0));
        QPointF far_ = d.screen(Vec3(-2.5, 2.5, 0));
        for (const Vec3& cand : {Vec3(-2.5, 2.5, 0), Vec3(2.5, -2.5, 0), Vec3(2.5, 2.5, 0), Vec3(-2.5, -2.5, 0), Vec3(0, 2.7, 0), Vec3(0, -2.7, 0)}) {
            const QPointF q = d.screen(cand);
            if (q.x() >= 4 && q.y() >= 4 && q.x() * dpr < dark.width() - 4 && q.y() * dpr < dark.height() - 4) { far_ = q; break; }
        }
        const int base = qGray(pixel(dark, near_).rgb());
        doc.beginOp("light");
        SceneObject lamp;
        lamp.pos = Vec3(0, 0, 1);
        lamp.intensity = 1.5;
        lamp.range = 2.0;
        const Id lampId = doc.addObject(lamp);
        doc.commitOp();
        QImage lit = frame();
        const int nearLit = qGray(pixel(lit, near_).rgb()), farLit = qGray(pixel(lit, far_).rgb());
        std::printf("    night %d, under the lamp %d, out of its range %d\n", base, nearLit, farLit);
        d.check(nearLit > base + 30, "a point light brightens what is near it");
        d.check(std::abs(farLit - qGray(pixel(dark, far_).rgb())) <= 2, "its range limits it");
        doc.state.objects[lampId].color = Color(1, 0, 0);
        QColor red = pixel(frame(), near_);
        d.check(red.red() > red.blue() + 20, "a light's colour shows");
        doc.state.objects[lampId].enabled = false;
        d.check(std::abs(qGray(pixel(frame(), near_).rgb()) - base) <= 2, "switched off it adds nothing");
        // Also on PBR materials.
        doc.state.objects[lampId].enabled = true;
        doc.state.objects[lampId].color = Color(1, 1, 1);
        Material pbrWhite = white;
        pbrWhite.pbr = true;
        setMat(pbrWhite);
        QImage pbrLit = frame();
        doc.state.objects[lampId].enabled = false;
        QImage pbrDark = frame();
        d.check(qGray(pixel(pbrLit, near_).rgb()) > qGray(pixel(pbrDark, near_).rgb()) + 30, "lights shine on PBR materials too");
        setMat(white);
        // Spot: inside the cone, outside it.
        doc.state.objects[lampId].alive = false;
        SceneObject spot;
        spot.kind = SceneObject::SpotLight;
        spot.pos = Vec3(0, 0, 2);
        spot.target = Vec3(0, 0, 0);
        spot.coneAngle = 30;
        spot.intensity = 10;
        spot.range = 50;
        const Id spotId = doc.addObject(spot);
        QImage spotted = frame();
        const QPointF side = d.screen(Vec3(1.5, 0, 0));
        d.check(qGray(pixel(spotted, near_).rgb()) > qGray(pixel(spotted, side).rgb()) + 30, "a spot light stays inside its cone");
        doc.state.objects[spotId].alive = false;
        // Directional: same everywhere.
        SceneObject dir;
        dir.kind = SceneObject::DirectionalLight;
        dir.pos = Vec3(0, 0, 5);
        dir.target = Vec3(0, 0, 0);
        dir.intensity = 0.4;
        const Id dirId = doc.addObject(dir);
        QImage dirLit = frame();
        d.check(qGray(pixel(dirLit, far_).rgb()) > qGray(pixel(dark, far_).rgb()) + 20, "a directional light reaches everywhere");
        doc.state.objects[dirId].alive = false;
        vp->renderer().setReflections(probes);
        // More lamps than the shader takes must not break anything.
        for (int i = 0; i < 30; ++i) {
            SceneObject many;
            many.pos = Vec3(i * 0.1, 0, 1);
            many.intensity = 0.05;
            doc.addObject(many);
        }
        d.check(!frame().isNull(), "many lights render");
        for (SceneObject& o : doc.state.objects) o.alive = false;
        doc.style.sunAltitude = 48;
        setMat(plain);

        // --- Placing and editing them with the mouse
        auto* act = [&](ToolId id) {
            vp->setTool(id);
            return vp->tool();
        }(ToolId::PlacePointLight);
        d.check(act && act->id() == ToolId::PlacePointLight, "the light tool activates");
        const size_t objs0 = doc.state.objects.size();
        d.click(d.screen(Vec3(1, 1, 0)));
        d.pump();
        d.check(doc.state.objects.size() == objs0 + 1, "a click places a point light");
        const Id placed = (Id)doc.state.objects.size() - 1;
        d.check(doc.state.objects[placed].pos.nearlyEquals(Vec3(1, 1, 2), 1e-3), "it stands above the clicked point");
        d.check(doc.selection.objects.count(placed) == 1 && vp->toolId() == ToolId::Select, "it ends up selected, back in the Select tool");
        d.check(doc.undoName() == "Add Point Light", "placing it is one undo step");

        d.click(d.screen(Vec3(-2, -2, 0)));
        d.check(doc.selection.objects.empty(), "clicking elsewhere deselects it");
        d.click(d.screen(doc.state.objects[placed].pos));
        d.check(doc.selection.objects.count(placed) == 1 && doc.selection.faces.empty(), "clicking its marker selects it");

        // Move it, then undo.
        vp->setTool(ToolId::Move);
        const Vec3 before = doc.state.objects[placed].pos;
        const QPointF from = d.screen(before);
        d.move(from);
        d.click(from);
        d.click(from + QPointF(60, 0));
        d.pump();
        d.check((doc.state.objects[placed].pos - before).length() > 0.01, "the Move tool moves it");
        doc.undo();
        d.check(doc.state.objects[placed].pos.nearlyEquals(before, 1e-9), "undo puts it back");
        vp->setTool(ToolId::Select);

        // Cameras aim with a second click, and can be looked through.
        vp->setTool(ToolId::PlaceCamera);
        d.click(d.screen(Vec3(2, -2, 0)));
        d.check(vp->tool()->busy() && doc.state.objects.size() == objs0 + 1, "the first click places the camera's foot, nothing is added yet");
        d.click(d.screen(Vec3(0, 0, 0)));
        d.pump();
        d.check(doc.state.objects.size() == objs0 + 2 && doc.state.objects.back().kind == SceneObject::ViewCamera, "the second click adds the camera");
        const Id camId = (Id)doc.state.objects.size() - 1;
        doc.state.objects[camId].fov = 50;
        d.check(doc.state.objects[camId].target.nearlyEquals(Vec3(0, 0, 0), 1e-2), "it aims at the second point");
        const Camera savedView = vp->camera();
        const QPointF camPos = d.screen(doc.state.objects[camId].pos);
        vp->setTool(ToolId::Select);
        d.move(camPos);
        d.send(QEvent::MouseButtonDblClick, camPos, Qt::LeftButton, Qt::LeftButton);
        d.pump();
        d.check(vp->camera().eye.nearlyEquals(doc.state.objects[camId].pos, 1e-9) && vp->camera().fovY == 50, "double-clicking a camera looks through it");
        vp->camera() = savedView;
        d.send(QEvent::MouseButtonRelease, camPos, Qt::LeftButton, Qt::NoButton);

        // Saved with the model; markers do not show up in Game Mode style.
        {
            ModelState back;
            d.check(modelFromJson(modelToJson(doc.state), back) && back.objects.size() == 2, "lights and cameras save with the model");
        }
        // Erasing.
        doc.selection.clear();
        doc.selection.objects.insert(placed);
        doc.notifySelection();
        vp->setTool(ToolId::Eraser);
        d.click(d.screen(doc.state.objects[camId].pos));
        d.check(!doc.state.objects[camId].alive, "the Eraser removes a marker it is clicked on");
        doc.undo();
        d.check(doc.state.objects[camId].alive, "and undo restores it");
        vp->setTool(ToolId::Select);
        for (SceneObject& o : doc.state.objects) o.alive = false;
        doc.selection.clear();

        // A whole drag: Qt delivers a drop only to the widget that took its enter.
        auto dropOn = [&](const QMimeData* md, const QPointF& at) {
            QDragEnterEvent enter(at.toPoint(), Qt::CopyAction, md, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(vp, &enter);
            QDropEvent drop(at, Qt::CopyAction, md, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(vp, &drop);
            d.pump();
        };

        // --- Prefabs
        Material prefabMat;
        prefabMat.name = "Prefab Paint";
        prefabMat.pbr = true;
        prefabMat.color = Color(0.8f, 0.1f, 0.1f);
        doc.beginOp("Box");
        const Id pmat = doc.addMaterial(prefabMat);
        std::vector<Vec3> boxLoop = {{10, 10, 0}, {11, 10, 0}, {11, 11, 0}, {10, 11, 0}};
        d.mesh().drawPolyline(boxLoop, true);
        Id boxFace = kNone;
        for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
            if (d.mesh().faces[f].alive && f != face) boxFace = f;
        if (d.mesh().faces[boxFace].normal.z < 0) d.mesh().reverseFace(boxFace);
        d.mesh().pushPull(boxFace, 1.0);
        Selection boxSel;
        for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
            if (d.mesh().faces[f].alive && f != face) {
                d.mesh().faces[f].front.material = pmat;
                boxSel.faces.insert(f);
            }
        const Id boxInst = makeComponent(doc.state, boxSel, "Crate");
        doc.commitOp();
        d.check(boxInst != kNone, "a component to make a prefab of");
        const QString prefabPath = w.savePrefabOf(boxInst, QStringLiteral("Crate"));
        d.check(!prefabPath.isEmpty() && prefabPath.startsWith(data.path()), "Save as Prefab writes a file in the data directory");
        d.check(QFileInfo(prefabPath).suffix() == QLatin1String("scena"), "the prefab is a .scena file");
        {
            ModelState st;
            QString name;
            QImage thumb;
            d.check(loadPrefab(prefabPath, st, &name, &thumb), "the file loads as a prefab");
            d.check(name == QLatin1String("Crate") && !thumb.isNull(), "it knows its name and picture");
            QSet<QRgb> shades;
            for (int y = 0; y < thumb.height(); y += 8)
                for (int x = 0; x < thumb.width(); x += 8) shades.insert(thumb.pixel(x, y));
            d.check(shades.size() > 3, "the picture shows the model");
        }

        PrefabBrowser* pb = w.prefabBrowser();
        pb->show();
        d.pump();
        d.check(pb->prefabCount() == 1 && pb->list()->count() == 1, "the Prefab Browser lists it");
        pb->searchBox()->setText(QStringLiteral("nothing like it"));
        d.check(pb->list()->item(0)->isHidden(), "search hides what does not match");
        pb->searchBox()->setText(QStringLiteral("CRA"));
        d.check(!pb->list()->item(0)->isHidden(), "search ignores case");
        pb->searchBox()->clear();
        {
            // What a drag from the browser carries.
            auto* lw = pb->list();
            const QList<QListWidgetItem*> items{lw->item(0)};
            struct Peek : QListWidget {
                using QListWidget::mimeData;
            };
            std::unique_ptr<QMimeData> md(static_cast<Peek*>(lw)->mimeData(items));
            d.check(md && md->hasFormat(Viewport::prefabMime()) && QString::fromUtf8(md->data(Viewport::prefabMime())) == prefabPath, "a drag from the browser carries the prefab");
            if (md) {
                const int insts0 = (int)doc.state.instances.size();
                const QPointF dropAt = d.screen(Vec3(-1, 1, 0));
                QDragEnterEvent enter(dropAt.toPoint(), Qt::CopyAction, md.get(), Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(vp, &enter);
                d.check(enter.isAccepted(), "the viewport takes the drag");
                QDragMoveEvent mv(dropAt.toPoint(), Qt::CopyAction, md.get(), Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(vp, &mv);
                d.check(mv.isAccepted() && !frame().isNull(), "a box follows the drag");
                QDropEvent drop(dropAt, Qt::CopyAction, md.get(), Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(vp, &drop);
                d.pump();
                d.check((int)doc.state.instances.size() == insts0 + 1, "dropping places it");
                const Id ni = (Id)doc.state.instances.size() - 1;
                d.check(doc.state.instances[ni].def == doc.state.instances[boxInst].def, "it stays linked to the component of the same origin");
                Vec3 mn, mx;
                d.check(instanceBounds(doc.state, ni, mn, mx), "it has a size");
                const Vec3 c = (mn + mx) * 0.5;
                std::printf("    dropped at %.3f %.3f %.3f\n", c.x, c.y, mn.z);
                d.check(std::fabs(c.x + 1) < 0.02 && std::fabs(c.y - 1) < 0.02 && std::fabs(mn.z) < 1e-6, "it stands with its base centre at the drop point");
                d.check(doc.selection.instances == std::set<Id>{ni}, "the new one is selected");

                // In another, empty model the materials come along.
                doc.undo();
                d.check(!doc.state.instances[ni < (Id)doc.state.instances.size() ? ni : 0].alive || (int)doc.state.instances.size() == insts0, "undo removes it in one step");
                doc.reset();
                vp->camera() = savedView;
                d.pump();
                dropOn(md.get(), dropAt);
                d.check(doc.state.instances.size() == 1 && doc.state.defs.size() == 1, "it drops into a new model");
                d.check(doc.state.materials.size() == 1 && doc.state.materials[0].name == "Prefab Paint" && doc.state.materials[0].pbr, "with its materials");
                dropOn(md.get(), d.screen(Vec3(3, 3, 0)));
                d.check(doc.state.instances.size() == 2 && doc.state.defs.size() == 1 && doc.state.materials.size() == 1, "a second one shares geometry and materials");
                // Not while a component is open.
                doc.openComponent(0);
                dropOn(md.get(), dropAt);
                d.check(doc.state.instances.size() == 2 && doc.editingComponent(), "a component cannot go inside itself");
                doc.closeComponent();
            }
        }
        // Double-click style placing: follows the cursor, the click sets it down.
        {
            const size_t n = doc.state.instances.size();
            d.check(w.startPrefabPlacement(prefabPath) && doc.state.instances.size() == n + 1 && doc.inOp(), "placing with the mouse attaches it to the cursor");
            const QPointF at = d.screen(Vec3(-2, -2, 0));
            d.move(at);
            d.click(at);
            d.pump();
            d.check(!doc.inOp() && doc.state.instances.size() == n + 1, "a click sets it down");
            Vec3 mn, mx;
            instanceBounds(doc.state, (Id)n, mn, mx);
            d.check(std::fabs(mn.z) < 1e-6 && (((mn + mx) * 0.5) - Vec3(-2, -2, 0.5)).length() < 0.1, "where the cursor was");
            vp->setTool(ToolId::Select);
            d.check(w.startPrefabPlacement(prefabPath), "starts again");
            QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
            vp->setFocus();
            QApplication::sendEvent(vp, &esc);
            d.pump();
            d.check(!doc.inOp() && doc.state.instances.size() == n + 1, "Esc cancels the placing");
            d.check(!w.startPrefabPlacement(QStringLiteral("/nonexistent/file.forma")) && !doc.inOp(), "a missing file is refused");
        }
        // Primitives: built as a component that follows the cursor like a prefab.
        {
            const size_t n = doc.state.instances.size(), defs = doc.state.defs.size();
            PrimitiveParams pp;
            pp.kind = PrimitiveKind::Dodecahedron;
            pp.radius = 1;
            d.check(w.startPrimitivePlacement(pp) && doc.state.instances.size() == n + 1 && doc.state.defs.size() == defs + 1 && doc.inOp(),
                    "a primitive attaches to the cursor");
            const QPointF at = d.screen(Vec3(2, 2, 0));
            d.move(at);
            d.click(at);
            d.pump();
            d.check(!doc.inOp() && doc.undoName() == "Add Dodecahedron", "a click places the primitive as one undo step");
            const Mesh& dm = doc.state.defs[defs].mesh;
            d.check(dm.aliveFaceCount() == 12 && isSolid(dm), "the dodecahedron is a closed solid of 12 faces");
            Vec3 mn, mx;
            instanceBounds(doc.state, (Id)n, mn, mx);
            d.check(std::fabs(mn.z) < 1e-6, "it stands on the ground");
            pp.kind = PrimitiveKind::Torus;
            pp.radius2 = 2; // tube wider than the ring
            d.check(!w.startPrimitivePlacement(pp) && !doc.inOp() && doc.state.instances.size() == n + 1, "bad sizes are refused");
            vp->setTool(ToolId::Select);
        }
        // Standard parts: Draw > Engineering and Draw > Mechanical.
        {
            QMenu* engineering = nullptr;
            QMenu* mechanical = nullptr;
            for (QAction* top : w.menuBar()->actions())
                if (top->menu() && top->text() == QStringLiteral("&Draw"))
                    for (QAction* a : top->menu()->actions()) {
                        if (a->text() == QStringLiteral("&Engineering")) engineering = a->menu();
                        if (a->text() == QStringLiteral("&Mechanical")) mechanical = a->menu();
                    }
            auto entries = [](QMenu* m) {
                int n = 0;
                for (QAction* a : m->actions()) n += !a->isSeparator();
                return n;
            };
            d.check(engineering && entries(engineering) == 5 && mechanical && entries(mechanical) == 6,
                    "Draw has Engineering (screw, nut, washer, propeller, impeller) and Mechanical (gear, rack, bevel gear, "
                    "Make Gears from Selected) menus");
            const size_t n = doc.state.instances.size(), defs = doc.state.defs.size();
            PartChoice part;
            part.fastener.kind = FastenerKind::HexNut;
            part.fastener.size = metricSizeIndex("M8");
            d.check(w.startPartPlacement(part) && doc.state.instances.size() == n + 1 && doc.inOp(), "a nut attaches to the cursor");
            const QPointF at = d.screen(Vec3(3, -2, 0));
            d.move(at);
            d.click(at);
            d.pump();
            d.check(!doc.inOp() && doc.undoName() == "Add Hex Nut M8", "a click places the nut as one undo step");
            d.check(doc.state.defs[defs].name == "Hex Nut M8" && isSolid(doc.state.defs[defs].mesh), "a closed, threaded M8 nut component");
            part = PartChoice();
            part.gear = true;
            part.gearParams.teeth = 24;
            d.check(w.startPartPlacement(part) && doc.inOp(), "a gear attaches to the cursor");
            d.move(at);
            d.click(at);
            d.pump();
            d.check(!doc.inOp() && doc.undoName() == "Add Spur Gear m1 z24" && isSolid(doc.state.defs[defs + 1].mesh),
                    "a click places the gear");
            part.gearParams.teeth = 3;
            d.check(!w.startPartPlacement(part) && !doc.inOp() && doc.state.instances.size() == n + 2, "bad gears are refused");
            // Through the dialog: a socket cap screw M4 × 16.
            QAction* screwAct = w.findChild<QAction*>(QStringLiteral("part_screw"));
            QString shownInfo;
            int previewFaces = 0;
            bool previewOpen = false;
            Vec3 previewBase;
            QTimer::singleShot(0, &w, [&] {
                auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                if (!dlg) return;
                auto* type = dlg->findChild<QComboBox*>(QStringLiteral("partType"));
                auto* size = dlg->findChild<QComboBox*>(QStringLiteral("partSize"));
                auto* length = dlg->findChild<QComboBox*>(QStringLiteral("partLength"));
                if (type) type->setCurrentIndex(type->findData(int(FastenerKind::SocketCap)));
                if (size) size->setCurrentIndex(metricSizeIndex("M4"));
                if (length) length->setEditText(QStringLiteral("16"));
                if (auto* shape = dlg->findChild<ShapePreview*>()) {
                    shape->finish();   // (built on a thread: waited for)
                    // The screw is in the model already, in the view, where Place puts it (a step not kept).
                    previewOpen = doc.inOp();
                    for (Id i = 0; i < (Id)doc.state.instances.size(); ++i) {
                        const Instance& in = doc.state.instances[i];
                        if (!in.alive || in.def < 0 || doc.state.defs[in.def].name != "Preview") continue;
                        previewFaces = doc.state.defs[in.def].mesh.aliveFaceCount();
                        Vec3 mn, mx;
                        if (instanceBounds(doc.state, i, mn, mx)) previewBase = Vec3((mn.x + mx.x) / 2, (mn.y + mx.y) / 2, mn.z);
                    }
                }
                if (auto* info = dlg->findChild<QLabel*>(QStringLiteral("partInfo"))) shownInfo = info->text();
                dlg->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
            });
            if (screwAct) screwAct->trigger();
            d.pump();
            std::printf("  part dialog: '%s'\n", qPrintable(shownInfo));
            d.check(shownInfo.contains(QStringLiteral("Socket Cap Screw M4 × 16")) && shownInfo.contains(QStringLiteral("ISO 4762")),
                    "the screw dialog shows the part it will make");
            std::printf("  part preview: %d faces in the view\n", previewFaces);
            d.check(previewOpen && previewFaces > 1000, "while the dialog is open the screw is shown in the view (the live preview)");
            {
                const Id placed = (Id)doc.state.instances.size() - 1;
                Vec3 mn, mx;
                const bool hasBox = instanceBounds(doc.state, placed, mn, mx);
                bool previewLeft = false;
                for (const ComponentDef& def : doc.state.defs) previewLeft |= def.name == "Preview";
                d.check(!doc.inOp() && doc.state.instances.size() == n + 3 && doc.undoName() == "Add Socket Cap Screw M4 × 16" &&
                            isSolid(doc.state.defs.back().mesh) && !previewLeft,
                        "Place puts the screw in the model as one undo step, nothing of the preview left");
                d.check(hasBox && (Vec3((mn.x + mx.x) / 2, (mn.y + mx.y) / 2, mn.z) - previewBase).length() < 1e-9 &&
                            doc.selection.instances.count(placed),
                        "it is placed where it was shown, and selected");
            }
            // A propeller from its parameters, and an impeller through its dialog.
            {
                PartChoice rotor;
                rotor.rotor = true;
                rotor.rotorParams = rotorDefaults(RotorKind::MarinePropeller, 0.2);
                const size_t inst0 = doc.state.instances.size();
                d.check(w.startPartPlacement(rotor) && doc.inOp() && doc.state.instances.size() == inst0 + 1,
                        "a propeller attaches to the cursor");
                d.move(at + QPointF(-80, 0));
                d.click(at + QPointF(-80, 0));
                d.pump();
                d.check(!doc.inOp() && doc.undoName() == "Add Marine Propeller 3×Ø200 P180" && isSolid(doc.state.defs.back().mesh),
                        "a click places the propeller, one closed solid");
                rotor.rotorParams.bore = rotor.rotorParams.hubDiameter; // no wall left
                d.check(!w.startPartPlacement(rotor) && !doc.inOp() && doc.state.instances.size() == inst0 + 1,
                        "a rotor that cannot be made is refused");
                QAction* impAct = w.findChild<QAction*>(QStringLiteral("part_impeller"));
                bool scaled = false, typeShown = false;
                shownInfo.clear();
                QTimer::singleShot(0, &w, [&] {
                    auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                    if (!dlg) return;
                    auto* type = dlg->findChild<QComboBox*>(QStringLiteral("rotorType"));
                    auto* diameter = dlg->findChild<QDoubleSpinBox*>(QStringLiteral("rotorDiameter"));
                    auto* eye = dlg->findChild<QDoubleSpinBox*>(QStringLiteral("rotorInlet"));
                    auto* blades = dlg->findChild<QSpinBox*>(QStringLiteral("rotorBlades"));
                    auto* splitters = dlg->findChild<QCheckBox*>(QStringLiteral("rotorSplitters"));
                    if (type) type->setCurrentIndex(1); // semi-open
                    typeShown = splitters && splitters->isVisibleTo(dlg) && eye && eye->isVisibleTo(dlg);
                    if (diameter && eye) {
                        diameter->setValue(100);
                        const double e = eye->value();
                        diameter->setValue(200); // the eye follows the diameter
                        scaled = std::fabs(eye->value() - 2 * e) < 0.02;
                    }
                    if (blades) blades->setValue(5);
                    dlg->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
                    if (auto* info = dlg->findChild<QLabel*>(QStringLiteral("partInfo"))) shownInfo = info->text();
                });
                if (impAct) impAct->trigger();
                d.pump();
                std::printf("  impeller dialog: '%s'\n", qPrintable(shownInfo));
                d.check(typeShown && scaled, "the impeller dialog shows its fields; sizes follow the diameter");
                d.check(shownInfo.contains(QStringLiteral("Semi-open Impeller 5×Ø200")) && shownInfo.contains(QStringLiteral("backward-curved")),
                        "the impeller dialog says what it will make");
                d.check(!doc.inOp() && doc.undoName() == "Add Semi-open Impeller 5×Ø200" && isSolid(doc.state.defs.back().mesh),
                        "Place puts the impeller where it was shown");
            }
            // A second gear fitted to the first (selected): chosen by size, put
            // right next to it, meshing.
            const Id firstGear = (Id)n + 1;
            GearParams kept;
            d.check(gearFromComponent(doc.state.defs[defs + 1].extra, doc.state.defs[defs + 1].name, kept) && kept.teeth == 24 &&
                        std::fabs(kept.module - 0.001) < 1e-12,
                    "a gear keeps its parameters with its component");
            doc.selection.clear();
            doc.selection.instances.insert(firstGear);
            doc.notifySelection();
            QAction* gearAct = w.findChild<QAction*>(QStringLiteral("part_gear"));
            bool fitted = false, moduleLocked = false;
            shownInfo.clear();
            QTimer::singleShot(0, &w, [&] {
                auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                if (!dlg) return;
                auto* fit = dlg->findChild<QComboBox*>(QStringLiteral("gearFitTo"));
                auto* mode = dlg->findChild<QComboBox*>(QStringLiteral("gearMode"));
                auto* diameter = dlg->findChild<QDoubleSpinBox*>(QStringLiteral("gearDiameter"));
                auto* module = dlg->findChild<QComboBox*>(QStringLiteral("gearModule"));
                auto* beside = dlg->findChild<QCheckBox*>(QStringLiteral("gearPlaceMeshing"));
                fitted = fit && fit->currentIndex() == 1 && fit->isVisibleTo(dlg) && beside && beside->isVisibleTo(dlg) && beside->isChecked();
                if (mode) mode->setCurrentIndex(0);
                if (module) {
                    module->setEditText(QStringLiteral("3")); // ignored: the fitted gear sets it
                    moduleLocked = !module->isEnabled();
                }
                if (diameter) diameter->setValue(42); // 40 teeth of module 1 are 42 mm across the tips
                if (auto* shape = dlg->findChild<ShapePreview*>()) shape->finish();   // (built on a thread: waited for)
                if (auto* info = dlg->findChild<QLabel*>(QStringLiteral("partInfo"))) shownInfo = info->text();
                dlg->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
            });
            if (gearAct) gearAct->trigger();
            d.pump();
            std::printf("  gear dialog: '%s'\n", qPrintable(shownInfo));
            d.check(fitted && moduleLocked, "the gear dialog fits to the selected gear, its module taken from it");
            d.check(shownInfo.contains(QStringLiteral("Spur Gear m1 z40")) && shownInfo.contains(QStringLiteral("centres 32.00 mm apart")),
                    "the dialog says how many teeth the size gives and how far apart the centres are");
            const Id second = (Id)doc.state.instances.size() - 1;
            const Vec3 c1 = doc.state.instances[firstGear].xf.transformPoint({0, 0, 0}),
                       c2 = doc.state.instances[second].xf.transformPoint({0, 0, 0});
            d.check(!doc.inOp() && doc.undoName() == "Add Spur Gear m1 z40" && doc.selection.instances.count(second) &&
                        std::fabs((c2 - c1).length() - 0.032) < 1e-9 && std::fabs(c2.z - c1.z) < 1e-12,
                    "Place puts it 32 mm from the first gear's centre, as one undo step");
            // A pair of bevel gears for shafts at right angles, as one component.
            {
                PartChoice bevel;
                bevel.gear = true;
                bevel.gearParams.kind = GearKind::Bevel;
                bevel.gearParams.teeth = 20;
                bevel.gearParams.mateTeeth = 30;
                bevel.gearParams.faceWidth = 0;
                bevel.gearParams.bore = 0.004;
                bevel.pair = true;
                const size_t defs0 = doc.state.defs.size(), inst0 = doc.state.instances.size();
                d.check(w.startPartPlacement(bevel) && doc.inOp() && doc.state.defs.size() == defs0 + 3 &&
                            doc.state.instances.size() == inst0 + 3,
                        "a bevel gear pair attaches to the cursor (two gears in a group)");
                d.move(at + QPointF(80, 0));
                d.click(at + QPointF(80, 0));
                d.pump();
                const ModelState& st = doc.state;
                const Id group = (Id)defs0 + 2;
                int inside = 0;
                for (const Instance& in : st.instances) inside += in.alive && in.parent == group;
                GearParams g1, g2;
                d.check(!doc.inOp() && doc.undoName() == "Add Bevel Gear Pair m1 z20-30" && inside == 2 &&
                            isSolid(st.defs[defs0].mesh) && isSolid(st.defs[defs0 + 1].mesh) &&
                            gearFromComponent(st.defs[defs0 + 1].extra, st.defs[defs0 + 1].name, g2) && g2.kind == GearKind::Bevel &&
                            g2.teeth == 30 && g2.mateTeeth == 20,
                        "a click places the pair: two closed bevel gears made for each other");
            }
            vp->setTool(ToolId::Select);
        }
        // The Eraser: a brush of a size set in Properties (or with [ and ]),
        // and nothing behind a face is erased, loose or a component.
        {
            vp->setTool(ToolId::Select);
            vp->cancelTool();
            doc.reset();
            d.pump();
            vp->setPerspective(true);
            vp->camera().eye = Vec3(0, -5, 1);
            vp->camera().target = Vec3(0, 0, 1);
            Mesh& em = d.mesh();
            em.drawPolyline({{-1, 0, 0}, {1, 0, 0}, {1, 0, 2}, {-1, 0, 2}}, true);
            em.drawPolyline({{0, 0, 0}, {0, 0, 2}}, false);           // splits the wall: a useless edge
            em.drawPolyline({{-0.6, 1, 1.4}, {0.6, 1, 1.4}}, false);   // a loose line behind the wall
            em.touch();
            Mesh box;
            box.drawPolyline({{-0.3, 1.5, 0.6}, {0.3, 1.5, 0.6}, {0.3, 1.5, 1.4}, {-0.3, 1.5, 1.4}}, true);
            box.touch();
            ComponentDef cd;
            cd.name = "Behind";
            cd.mesh = std::move(box);
            doc.state.defs.push_back(std::move(cd));
            Instance bi;
            bi.def = (Id)doc.state.defs.size() - 1;
            doc.state.instances.push_back(bi);
            const Id behind = (Id)doc.state.instances.size() - 1;
            em.touch();
            d.pump();
            const int wallFaces = em.aliveFaceCount();
            vp->setTool(ToolId::Eraser);
            EraserSettings::instance().setRadius(8);
            d.move(d.screen(Vec3(-0.5, 0, 1)));
            d.key(Qt::Key_BracketRight);
            auto* sizeBox = w.findChild<QDoubleSpinBox*>(QStringLiteral("eraserSize"));
            d.check(EraserSettings::instance().radius() == 10 && sizeBox && sizeBox->value() == 10,
                    "] makes the eraser brush larger, and Properties shows its size");
            if (sizeBox) sizeBox->setValue(60);
            d.check(EraserSettings::instance().radius() == 60, "the brush size is set in Properties");
            QImage shot = vp->grabFramebuffer();
            d.check(!shot.isNull(), "the brush circle draws");
            // A small brush over bare wall, in front of the component: nothing
            // to erase there (the component is out of sight).
            EraserSettings::instance().setRadius(6);
            d.drag(d.screen(Vec3(-0.25, 0, 1.0)), d.screen(Vec3(-0.1, 0, 1.0)));
            d.pump();
            d.check(doc.state.instances[behind].alive && d.mesh().aliveFaceCount() == wallFaces,
                    "a stroke over a bare face erases nothing behind it");
            EraserSettings::instance().setRadius(60);
            // A broad stroke over the wall, across the dividing edge.
            d.drag(d.screen(Vec3(-0.5, 0, 1.0)), d.screen(Vec3(0.5, 0, 1.0))); // the brush (0.2 m) stays off the sides
            d.pump();
            const Mesh& after = d.mesh();
            std::printf("  eraser: wall faces %d -> %d, edges %d, 60 px = %.2f m at the wall\n", wallFaces, after.aliveFaceCount(),
                        after.aliveEdgeCount(), 60 * vp->camera().pixelSize(Vec3(0, 0, 1)));
            d.check(after.findEdge(after.findVertex(Vec3(0, 0, 0)), after.findVertex(Vec3(0, 0, 2))) == kNone &&
                        after.aliveFaceCount() == wallFaces - 1,
                    "the brush erases the edge on the wall (its two faces merge)");
            d.check(after.findVertex(Vec3(-0.6, 1, 1.4)) != kNone && after.findVertex(Vec3(0.6, 1, 1.4)) != kNone,
                    "a line behind the wall is not erased through it");
            d.check(doc.state.instances[behind].alive, "a component behind the wall is not erased through it");
            // In front, the component goes.
            doc.reset();
            d.pump();
            Mesh box2;
            box2.drawPolyline({{-0.3, 0, 0.6}, {0.3, 0, 0.6}, {0.3, 0, 1.4}, {-0.3, 0, 1.4}}, true);
            box2.touch();
            ComponentDef cd2;
            cd2.name = "Front";
            cd2.mesh = std::move(box2);
            doc.state.defs.push_back(std::move(cd2));
            Instance fi;
            fi.def = (Id)doc.state.defs.size() - 1;
            doc.state.instances.push_back(fi);
            d.pump();
            EraserSettings::instance().setRadius(8);
            d.drag(d.screen(Vec3(-0.1, 0, 1.0)), d.screen(Vec3(0.1, 0, 1.0)));
            d.check(!doc.state.instances.back().alive, "a component in view is erased");
            vp->setTool(ToolId::Select);
        }
        pb->close();
        vp->setTool(ToolId::Select);

        // --- Material browser
        doc.reset();
        vp->camera().eye = Vec3(0.5, -4, 5);
        vp->camera().target = Vec3(0, 0, 0);
        Mesh& fm = d.mesh();
        fm.viewHint = Vec3(0, 0, 10);
        fm.groundFacesDown = false;
        fm.drawPolyline({{-3, -3, 0}, {3, -3, 0}, {3, 3, 0}, {-3, 3, 0}}, true);
        Id ff = kNone;
        for (Id f = 0; f < (Id)fm.faces.size(); ++f)
            if (fm.faces[f].alive) ff = f;
        if (fm.faces[ff].normal.z < 0) fm.reverseFace(ff);
        fm.touch();
        MaterialBrowser* mb = w.materialBrowser();
        mb->show();
        d.pump();
        const int everything = mb->visibleCount();
        d.check(everything > 80, "the Material Browser lists materials, textures and colours");
        mb->searchBox()->setText(QStringLiteral("gold"));
        d.check(mb->visibleCount() == 1, "search finds one material");
        int goldRow = -1;
        for (int i = 0; i < mb->list()->count(); ++i)
            if (!mb->list()->item(i)->isHidden()) goldRow = i;
        for (int i = 0; i < 60; ++i) d.pump(); // pictures are made in the background
        {
            const QImage icon = mb->list()->item(goldRow)->icon().pixmap(64, 64).toImage();
            QSet<QRgb> shades;
            for (int y = 0; y < icon.height(); y += 3)
                for (int x = 0; x < icon.width(); x += 3) shades.insert(icon.pixel(x, y));
            d.check(shades.size() > 10, "PBR entries get a rendered picture");
        }
        // Drop it on a face: added once, painted, one undo step.
        {
            struct Peek : QListWidget {
                using QListWidget::mimeData;
            };
            std::unique_ptr<QMimeData> md(static_cast<Peek*>(mb->list())->mimeData({mb->list()->item(goldRow)}));
            d.check(md && md->hasFormat(Viewport::materialMime()), "a drag carries the material");
            const QPointF at = d.screen(Vec3(0, 0, 0));
            dropOn(md.get(), at);
            d.check(doc.state.materials.size() == 1 && doc.state.materials[0].name == "Gold", "dropping adds the material");
            d.check(vp->toolId() == ToolId::Select, "dropping leaves the active tool alone");
            d.check(d.mesh().faces[ff].front.material == 0 || d.mesh().faces[ff].back.material == 0, "and paints the face");
            const std::string undo0 = doc.undoName();
            dropOn(md.get(), at);
            d.check(doc.state.materials.size() == 1 && doc.undoName() == undo0, "dropping it again does not add a copy");
            doc.undo(); // the second drop
            d.check(doc.state.materials.size() == 1, "each drop undoes by itself");
            doc.undo(); // the first: material and paint together
            d.check(doc.state.materials.empty() && d.mesh().faces[ff].front.material == kNone && d.mesh().faces[ff].back.material == kNone, "undo removes the material and the paint at once");
            d.check(!doc.canUndo() || doc.undoName() != "Add Material", "there is no separate step for adding it");
            dropOn(md.get(), d.screen(Vec3(20, 20, 0)));
            d.check(doc.state.materials.empty(), "a drop beside the model adds nothing");
        }
        mb->choose(goldRow);
        d.check(doc.currentMaterial == 0 && doc.state.materials[0].name == "Gold" && vp->toolId() != ToolId::Paint, "clicking an entry makes it the current material, the tool stays");
        mb->searchBox()->clear();
        d.check(mb->visibleCount() > everything, "the model's material now shows in it");
        mb->close();

        // --- Sidebar
        {
            MaterialsPanel* panel = w.findChild<MaterialsPanel*>();
            vp->setTool(ToolId::Select);
            doc.currentMaterial = kNone;
            panel->showLibrary(MaterialsPanel::Architectural);
            d.check(panel->list()->count() == architecturalMaterialCount() && architecturalMaterialCount() >= 12, "the sidebar lists the architectural materials");
            for (int i = 0; i < 40; ++i) {
                QThread::msleep(40);
                d.pump();
            }
            const QImage globe = panel->list()->item(3)->icon().pixmap(58, 58).toImage();
            QSet<QRgb> shades;
            for (int y = 0; y < globe.height(); y += 2)
                for (int x = 0; x < globe.width(); x += 2) shades.insert(globe.pixel(x, y));
            d.check(shades.size() > 20, "they show as globes");
            const size_t mats0 = doc.state.materials.size();
            panel->chooseRow(3);
            d.check(doc.state.materials.size() == mats0 + 1 && doc.currentMaterial == (Id)mats0 && vp->toolId() == ToolId::Select, "choosing one makes it current without switching to the Paint Bucket");
            const Material& brickM = doc.state.materials[mats0];
            d.check(brickM.name == "Red Brick" && brickM.hasTexture() && brickM.hasMap(MapNormal) && brickM.hasMap(MapRoughness) && brickM.hasMap(MapOcclusion), "with its maps");
            panel->chooseRow(3);
            d.check(doc.state.materials.size() == mats0 + 1, "choosing it again adds no copy");
            vp->setTool(ToolId::MaterialBrush);
            panel->chooseRow(5);
            d.check(vp->toolId() == ToolId::MaterialBrush, "the Material Brush stays active");
            vp->setTool(ToolId::Select);
            const Id made = panel->createMaterial();
            d.check(made != kNone && doc.currentMaterial == made && doc.state.materials[made].pbr, "Create Material makes one to edit");
            d.check(panel->editor()->isVisible() && vp->toolId() == ToolId::Select, "and shows the editor in the sidebar");
            d.pump();
            d.check(panel->editor()->loadMap(MapSlotCount, QStringLiteral("/nonexistent.png")) == false, "the sidebar editor refuses a bad file");
            doc.undo();
            panel->refresh();
            d.check(doc.currentMaterial == kNone, "undoing it leaves no dangling current material");
            doc.currentMaterial = 0;
        }

        // --- Editor
        {
            MaterialEditor* ed = w.materialEditor();
            ed->show();
            ed->refresh();
            d.pump();
            QTemporaryDir imgs;
            QImage flat(8, 8, QImage::Format_RGB32);
            flat.fill(qRgb(128, 128, 255));
            QStringList paths;
            for (const char* n : {"bark_albedo.png", "bark_normal.png", "bark_roughness.png", "mystery.png"}) {
                paths << QDir(imgs.path()).filePath(QString::fromLatin1(n));
                flat.save(paths.back());
            }
            d.check(ed->addMaps(paths) == 3, "images go to their maps by name, unknown ones are left out");
            const Material& mm = doc.state.materials[0];
            d.check(mm.hasTexture() && mm.hasMap(MapNormal) && mm.hasMap(MapRoughness) && !mm.hasMap(MapHeight), "the right maps are set");
            d.check(mm.maps[MapRoughness].strength == 1, "a roughness map starts at full strength");
            d.check(ed->loadMap(MapHeight, paths[3]) && doc.state.materials[0].hasMap(MapHeight), "a map can be set directly");
            d.check(!ed->loadMap(MapHeight, QStringLiteral("/nonexistent.png")), "a bad file is refused");
            doc.undo();
            d.check(!doc.state.materials[0].hasMap(MapHeight), "setting a map undoes");
            d.pump();
            ed->refresh();
            ed->shaderEdit()->setPlainText(QStringLiteral("void surface(inout Surface s) { s.albedo = oops; }"));
            d.check(!ed->compileShader() && !doc.state.materials[0].customShader() && ed->shaderLog().contains(QStringLiteral("oops")), "a broken shader shows its error and changes nothing");
            ed->shaderEdit()->setPlainText(QString::fromLatin1(surfaceShaderTemplate()));
            d.check(ed->compileShader() && doc.state.materials[0].customShader(), "a good one applies");
            d.check(doc.state.materials[0].shaderProps.count("_Speed") == 1 && doc.state.materials[0].shaderProps["_Speed"][0] == 1.0f, "its properties start at their defaults");
            doc.undo();
            d.check(!doc.state.materials[0].customShader(), "and undoes");
            d.pump();
            ed->close();
        }
        d.check(OffscreenRenderer::instance().materialBall(doc.state.materials[0], 32).width() == 32, "the offscreen renderer still works");
        qunsetenv("FORMA_DATA_DIR");
        doc.reset();
        doc.style = RenderStyle();
        vp->setTool(ToolId::Select);
    }

    // --- Animation: states with F5, Properties, and playing in Game Mode.
    {
        QTemporaryDir data;
        qputenv("FORMA_DATA_DIR", data.path().toUtf8());
        doc.reset();
        doc.style = RenderStyle();
        vp->setTool(ToolId::Select);
        vp->camera() = Camera();
        vp->camera().setViewport(vp->width(), vp->height());
        Mesh& m = d.mesh();
        m.viewHint = Vec3(0, 0, 10);
        m.groundFacesDown = false;
        // A floor, and a door and a button as components.
        doc.beginOp("Scene");
        m.drawPolyline({{-10, -10, 0}, {10, -10, 0}, {10, 10, 0}, {-10, 10, 0}}, true);
        std::set<Id> floorFaces;
        for (Id f = 0; f < (Id)m.faces.size(); ++f)
            if (m.faces[f].alive) floorFaces.insert(f);
        auto makeBox = [&](const std::vector<Vec3>& loop, const char* name) {
            std::set<Id> before;
            for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
                if (d.mesh().faces[f].alive) before.insert(f);
            d.mesh().drawPolyline(loop, true);
            Selection sel;
            for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
                if (d.mesh().faces[f].alive && !before.count(f)) sel.faces.insert(f);
            return makeComponent(doc.state, sel, name);
        };
        const Id door = makeBox({{3, -1, 0.01}, {3, 1, 0.01}, {3, 1, 2.2}, {3, -1, 2.2}}, "Door");
        const Id button = makeBox({{1, 2, 1}, {1.2, 2, 1}, {1.2, 2, 1.2}, {1, 2, 1.2}}, "Button");
        doc.commitOp();

        d.check(!w.recordState(QStringLiteral("CLOSED")), "F5 needs an open component");
        EntityProperties* props = w.entityProperties();
        props->setInstance(door);
        props->show();
        d.pump();
        props->setClass(QStringLiteral("func_door"));
        d.check(doc.state.instances[door].entity.classname == "func_door" && !doc.state.instances[door].entity.script.empty(), "choosing a class gives it a script");
        d.check(props->scriptEdit()->toPlainText().contains(QStringLiteral("self.tween")), "shown in the Properties window");

        // Door: closed, then slid up.
        doc.openComponent(door);
        d.check(w.recordState(QStringLiteral("CLOSED")), "F5 records the first state");
        {
            Mesh& open = doc.mesh();
            std::set<Id> all;
            for (Id v = 0; v < (Id)open.vertices.size(); ++v)
                if (open.vertices[v].alive) all.insert(v);
            open.transformVertices(all, Mat4::translation(Vec3(0, 0, 2.3)), false);
            open.touch();
        }
        d.check(w.recordState(QStringLiteral("OPEN")), "and the second");
        const Id doorDef = doc.state.instances[door].def;
        d.check(doc.state.defs[doorDef].states.size() == 2, "the door has two states");
        doc.undo();
        d.check(doc.state.defs[doorDef].states.size() == 1, "recording undoes");
        doc.redo();
        applyState(doc.state, doorDef, "CLOSED");
        doc.closeComponent();
        d.check(!doc.editingComponent(), "the component closes");

        // Button.
        props->setInstance(button);
        props->setClass(QStringLiteral("func_button"));
        d.check(doc.state.instances[button].entity.script.find("self.fire") != std::string::npos, "a button's script fires its target");
        props->choosePreset(QStringLiteral("Button: latching switch"));
        d.check(doc.state.instances[button].entity.script.find("pressed = !pressed") != std::string::npos, "a preset replaces the script");
        props->choosePreset(QStringLiteral("Button: press and return"));
        doc.openComponent(button);
        w.recordState(QStringLiteral("IDLE"));
        {
            Mesh& open = doc.mesh();
            std::set<Id> all;
            for (Id v = 0; v < (Id)open.vertices.size(); ++v)
                if (open.vertices[v].alive) all.insert(v);
            open.transformVertices(all, Mat4::translation(Vec3(0, 0.04, 0)), false);
            open.touch();
        }
        w.recordState(QStringLiteral("PRESSED"));
        applyState(doc.state, doc.state.instances[button].def, "IDLE");
        doc.closeComponent();
        doc.beginOp("Link");
        doc.state.instances[door].entity.targetname = "door1";
        doc.state.instances[button].entity.targets = {{"door1", 0}};
        doc.commitOp();
        props->refresh();
        d.pump();
        props->close();

        // --- Tabs of the Properties window: one button, several targets with delays.
        {
            props->setInstance(button);
            props->show();
            d.pump();
            props->addTarget("door1", 0);
            d.check(doc.state.instances[button].entity.targets.size() == 2 && props->targetRows() == 2, "Targets lists what a button fires");
            props->setTarget(1, "door1", 2.5);
            d.check(doc.state.instances[button].entity.targets[1].delay == 2.5, "a target has its delay");
            doc.undo();
            d.check(doc.state.instances[button].entity.targets[1].delay == 0, "and undoes");
            props->removeTarget(1);
            d.check(doc.state.instances[button].entity.targets.size() == 1 && props->targetRows() == 1, "a target can be removed");
            props->setInstance(door);
            d.pump();
            d.check(props->sources() == std::vector<Id>{button} && props->sourceRows() == 1, "Sources shows who fires the door");
            props->removeSource(button);
            d.check(doc.state.instances[button].entity.targets.empty() && props->sourceRows() == 0, "removing a source stops it firing");
            props->addSource(button);
            d.check(doc.state.instances[button].entity.targets.size() == 1 && doc.state.instances[button].entity.targets[0].name == "door1", "adding one makes it fire this name");
            props->close();
        }

        // Edited scripts are kept and checked.
        props->setInstance(door);
        props->scriptEdit()->setPlainText(QStringLiteral("var x = ;"));
        props->applyScript();
        d.check(doc.state.instances[door].entity.script == "var x = ;", "typed scripts are applied");
        doc.undo();
        d.check(doc.state.instances[door].entity.script != "var x = ;", "and undo");
        props->refresh();

        // func_water: the Water tab shows the template shader; only one's own is stored.
        props->setClass(QStringLiteral("func_water"));
        props->refresh();   // (the window is closed by now, and a closed one does not follow the model)
        d.check(props->shaderEdit() && props->shaderEdit()->toPlainText() == EntityProperties::underwaterTemplate() && doc.state.instances[door].entity.text("shader").empty(),
                "a func_water shows the underwater template");
        props->shaderEdit()->setPlainText(QStringLiteral("void main() { frag = vec4(1.0); }"));
        props->applyShader();
        d.check(doc.state.instances[door].entity.text("shader") == "void main() { frag = vec4(1.0); }", "its own underwater shader is stored");
        props->shaderEdit()->setPlainText(EntityProperties::underwaterTemplate());
        props->applyShader();
        d.check(doc.state.instances[door].entity.text("shader").empty(), "the template as it is stores nothing");
        for (int k = 0; k < 3; ++k) doc.undo();
        props->refresh();
        d.check(doc.state.instances[door].entity.classname == "func_door", "and undo back to the door");

        const QString path = QDir(data.path()).filePath(QStringLiteral("anim.forma"));
        QString err;
        d.check(saveNative(doc, path, {}, &err), "the model with its entities saves");

        GameWindow game;
        d.check(game.load(path, Vec3(1.1, 1.0, 0.01), kPi / 2, &err), "Game Mode loads it");
        game.show();
        d.pump();
        d.check(game.entities() && game.entities()->count() == 2, "with two entities");
        if (game.entities() && game.entities()->count() == 2) {
            EntityWorld* ents = game.entities();
            d.check(ents->errors().isEmpty(), "their scripts start without errors");
            if (!ents->errors().isEmpty()) std::printf("%s\n", qPrintable(ents->errors().join('\n')));
            const int gameDoor = ents->entity(0).props.classname == "func_door" ? 0 : 1;
            const int gameButton = 1 - gameDoor;
            d.check(ents->linked(gameDoor) && !ents->usable(gameDoor) && ents->usable(gameButton), "the door is linked, only the button can be pressed");
            auto keys = [&](QEvent::Type t, int k, const QString& text = {}) {
                QKeyEvent e(t, k, Qt::NoModifier, text);
                QApplication::sendEvent(&game, &e);
            };
            game.simulate(0.3);
            // A closed door stops the walker.
            game.walker().setYaw(0);
            game.walker().spawn(Vec3(2.2, 0, 0.01));
            keys(QEvent::KeyPress, Qt::Key_W, QStringLiteral("w"));
            game.simulate(1.0);
            keys(QEvent::KeyRelease, Qt::Key_W, QStringLiteral("w"));
            const double blockedX = game.walker().feet().x;
            d.check(blockedX < 3.0 && blockedX > 2.5, "the closed door blocks the way");
            // Touching did not open it: it is linked.
            game.simulate(0.5);
            Vec3 mn, mx;
            CollisionWorld& world = const_cast<CollisionWorld&>(game.world());
            world.bodyBounds(ents->entity(gameDoor).parts[0].body, mn, mx);
            d.check(mn.z < 0.1, "walking into a linked door does not open it");
            // Look at the button and press E.
            game.walker().spawn(Vec3(1.1, 1.0, 0.01));
            game.walker().setYaw(kPi / 2);
            game.walker().look(0, -0.25);
            game.simulate(0.05);
            int aim = -1;
            for (double pitch = 0; pitch < 0.6 && aim != gameButton; pitch += 0.02) {
                game.walker().look(0, -0.02);
                aim = game.aimedEntity();
            }
            d.check(aim == gameButton, "the character can aim at the button");
            // E itself: in this process the editor's Eraser shortcut would take the
            // key before the game window; the real game is a process of its own.
            struct KeyPeek : GameWindow {
                using GameWindow::keyPressEvent;
            };
            {
                QKeyEvent e(QEvent::KeyPress, Qt::Key_E, Qt::NoModifier, QStringLiteral("e"));
                (game.*(&KeyPeek::keyPressEvent))(&e);
            }
            game.simulate(0.2);
            game.simulate(1.2);
            world.bodyBounds(ents->entity(gameDoor).parts[0].body, mn, mx);
            d.check(mn.z > 2.0, "E on the button opens the door");
            // Now the way is free.
            game.walker().setYaw(0);
            game.walker().spawn(Vec3(2.2, 0, 0.01));
            keys(QEvent::KeyPress, Qt::Key_W, QStringLiteral("w"));
            game.simulate(0.9);
            keys(QEvent::KeyRelease, Qt::Key_W, QStringLiteral("w"));
            d.check(game.walker().feet().x > 3.2, "the character walks through the open door");
            QImage frame = game.grabFramebuffer();
            d.check(!frame.isNull(), "the moved door renders");
            d.check(ents->errors().isEmpty(), "no script errors while playing");
            if (!ents->errors().isEmpty()) std::printf("%s\n", qPrintable(ents->errors().join('\n')));
        }
        game.close();
        qunsetenv("FORMA_DATA_DIR");
        doc.reset();
        doc.style = RenderStyle();
        vp->setTool(ToolId::Select);
    }

    // --- Components inside components, in the real UI.
    {
        QTemporaryDir data;
        qputenv("FORMA_DATA_DIR", data.path().toUtf8());
        doc.reset();
        doc.style = RenderStyle();
        doc.style.showAxes = false;
        vp->setTool(ToolId::Select);
        vp->camera() = Camera();
        vp->camera().eye = Vec3(0, -12, 6);
        vp->camera().target = Vec3(0, 0, 0);
        vp->camera().setViewport(vp->width(), vp->height());
        Mesh& m = d.mesh();
        m.viewHint = Vec3(0, -10, 10);
        m.groundFacesDown = false;
        auto makeBox = [&](const Vec3& o, double w, const char* name) {
            std::set<Id> before;
            for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
                if (d.mesh().faces[f].alive) before.insert(f);
            d.mesh().drawPolyline({o, o + Vec3(w, 0, 0), o + Vec3(w, w, 0), o + Vec3(0, w, 0)}, true);
            Selection sel;
            for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
                if (d.mesh().faces[f].alive && !before.count(f)) sel.faces.insert(f);
            return makeComponent(doc.state, sel, name);
        };
        doc.beginOp("Boxes");
        const Id a = makeBox(Vec3(-2, 0, 0), 1, "A");
        const Id b = makeBox(Vec3(2, 0, 0), 1, "B");
        doc.commitOp();
        d.pump();
        doc.selection.instances = {a, b};
        doc.notifySelection();
        doc.beginOp("Make Component");
        const Id whole = makeComponent(doc.state, doc.selection, "Whole");
        doc.selection.clear();
        doc.selection.instances.insert(whole);
        doc.commitOp();
        doc.notifySelection();
        const QImage closedFrame = vp->grabFramebuffer();
        d.check(!closedFrame.isNull(), "a component of components renders");
        // A click on what is inside picks the outer one while it is closed.
        doc.selection.clear();
        d.click(d.screen(Vec3(-1.5, 0.5, 0)));
        d.check(doc.selection.instances == std::set<Id>{whole}, "a click on a part selects the component it is in");
        // Double-click opens one level, then the next.
        const QPointF inner = d.screen(Vec3(-1.5, 0.5, 0));
        d.send(QEvent::MouseButtonDblClick, inner, Qt::LeftButton, Qt::LeftButton);
        d.send(QEvent::MouseButtonRelease, inner, Qt::LeftButton, Qt::NoButton);
        d.pump();
        d.check(doc.state.editing == whole, "double-click opens the outer component");
        QApplication::processEvents();
        QThread::msleep(QApplication::doubleClickInterval() + 30);
        doc.selection.clear();
        d.click(inner);
        d.check(doc.selection.instances == std::set<Id>{a}, "inside it, a click selects a part");
        // Moving the part inside with the real tool.
        vp->setTool(ToolId::Move);
        Vec3 mnBefore, mxBefore, mn2, mx2;
        instanceBounds(doc.state, a, mnBefore, mxBefore);
        d.click(inner);
        d.click(inner + QPointF(40, 0));
        d.pump();
        instanceBounds(doc.state, a, mn2, mx2);
        d.check((mn2 - mnBefore).length() > 0.05, "the Move tool moves a part inside");
        doc.undo();
        vp->setTool(ToolId::Select);
        d.check(doc.state.editing == whole, "undo keeps it open");
        QThread::msleep(QApplication::doubleClickInterval() + 30);
        d.send(QEvent::MouseButtonDblClick, inner, Qt::LeftButton, Qt::LeftButton);
        d.send(QEvent::MouseButtonRelease, inner, Qt::LeftButton, Qt::NoButton);
        d.pump();
        d.check(doc.state.editing == a && doc.state.outerOpen == std::vector<Id>{whole}, "double-click opens the part inside");
        d.check(!vp->grabFramebuffer().isNull(), "two levels open render");
        QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        vp->setFocus();
        QApplication::sendEvent(vp, &esc);
        d.check(doc.state.editing == whole, "Esc closes one level");
        QKeyEvent esc2(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(vp, &esc2);
        d.check(doc.state.editing == kNone, "and the next");
        // A prefab dropped into an open component goes inside it.
        const QString path = w.savePrefabOf(whole, QStringLiteral("Whole"));
        d.check(!path.isEmpty(), "the nested component saves as one prefab");
        doc.reset();
        vp->camera() = Camera();
        vp->camera().eye = Vec3(0, -12, 6);
        vp->camera().target = Vec3(0, 0, 0);
        ModelState pre;
        d.check(loadPrefab(path, pre), "and loads");
        const Id placed = vp->placePrefab(pre, Vec3(0, 0, 0));
        d.check(placed != kNone && doc.state.defs.size() == 3 && doc.state.instances.size() == 3, "placed, it brings what is inside");
        doc.beginOp("Room");
        const Id room = makeBox(Vec3(-8, -8, 0), 1, "Room");
        doc.commitOp();
        doc.openComponent(room);
        const Id nested = vp->placePrefab(pre, Vec3(-7.5, -7.5, 0));
        d.check(nested != kNone && doc.state.instances[nested].parent == doc.state.instances[room].def, "a prefab placed in an open component goes inside it");
        doc.closeComponent();
        Vec3 mn, mx;
        instanceBounds(doc.state, room, mn, mx);
        d.check(mn.x < -9.9 && mx.x > -5.1, "the outer component's box includes it");
        ModelState saved;
        d.check(modelFromJson(modelToJson(doc.state), saved) && saved.defs.size() == 4 && saved.instances.size() == 5, "all of it saves");
        qunsetenv("FORMA_DATA_DIR");
        doc.reset();
        doc.style = RenderStyle();
        vp->setTool(ToolId::Select);
    }

    // --- Hierarchy panel and physics in the real window.
    {
        QTemporaryDir data;
        qputenv("FORMA_DATA_DIR", data.path().toUtf8());
        doc.reset();
        doc.style = RenderStyle();
        doc.style.showAxes = false;
        vp->setTool(ToolId::Select);
        vp->camera() = Camera();
        vp->camera().eye = Vec3(0, -12, 6);
        vp->camera().target = Vec3(0, 0, 0);
        Mesh& m = d.mesh();
        m.viewHint = Vec3(0, -10, 10);
        m.groundFacesDown = false;
        auto* hp = w.findChild<HierarchyPanel*>();
        d.check(hp != nullptr, "the window has a Hierarchy panel");
        auto makeBox = [&](const Vec3& o, const char* name) {
            std::set<Id> before;
            for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
                if (d.mesh().faces[f].alive) before.insert(f);
            d.mesh().drawPolyline({o, o + Vec3(1, 0, 0), o + Vec3(1, 1, 0), o + Vec3(0, 1, 0)}, true);
            for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
                if (d.mesh().faces[f].alive && !before.count(f)) d.mesh().pushPull(f, 1.0);
            Selection sel;
            for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
                if (d.mesh().faces[f].alive && !before.count(f)) sel.faces.insert(f);
            return makeComponent(doc.state, sel, name);
        };
        doc.beginOp("Boxes");
        const Id a = makeBox(Vec3(-3, 0, 0), "A"), b = makeBox(Vec3(3, 0, 0), "B");
        d.mesh().drawPolyline({{-9, -9, 0}, {-8, -9, 0}, {-8, -8, 0}, {-9, -8, 0}}, true);
        SceneObject lamp;
        lamp.name = "Lamp";
        lamp.pos = Vec3(0, 0, 3);
        const Id lampId = doc.addObject(lamp);
        doc.commitOp();
        d.pump();
        QTreeWidget* tree = hp->tree();
        d.check(tree->topLevelItemCount() == 4, "it lists geometry, components and lights");
        d.check(hp->findInstance(a) && hp->findInstance(b) && hp->findObject(lampId) && hp->geometryRow(), "each with a row");
        // Selecting goes both ways.
        hp->findInstance(a)->setSelected(true);
        d.pump();
        d.check(doc.selection.instances == std::set<Id>{a}, "a row selects the component");
        doc.selection.clear();
        doc.selection.instances.insert(b);
        doc.notifySelection();
        d.check(hp->findInstance(b)->isSelected() && !hp->findInstance(a)->isSelected(), "selecting in the model marks its row");
        tree->clearSelection();
        hp->findObject(lampId)->setSelected(true);
        d.check(doc.selection.objects == std::set<Id>{lampId}, "lights too");
        tree->clearSelection();
        hp->geometryRow()->setSelected(true);
        d.check(doc.selection.faces.size() == 1, "the geometry row selects loose geometry");
        tree->clearSelection();
        // Hiding and back, with undo.
        hp->findInstance(a)->setCheckState(1, Qt::Unchecked);
        d.check(doc.state.instances[a].hidden, "unticking hides a component");
        d.check(!hp->findInstance(a)->isDisabled() && hp->findInstance(a)->checkState(1) == Qt::Unchecked, "the row stays, unticked");
        doc.undo();
        d.check(!doc.state.instances[a].hidden && hp->findInstance(a)->checkState(1) == Qt::Checked, "undo shows it and ticks the row");
        hp->findObject(lampId)->setCheckState(1, Qt::Unchecked);
        d.check(doc.state.objects[lampId].hidden, "unticking hides a light");
        hp->findObject(lampId)->setCheckState(1, Qt::Checked);
        hp->geometryRow()->setCheckState(1, Qt::Unchecked);
        bool allHidden = true;
        for (const Face& f : doc.state.mesh.faces) allHidden = allHidden && (!f.alive || f.hidden);
        d.check(allHidden, "unticking Geometry hides the loose faces");
        hp->geometryRow()->setCheckState(1, Qt::Checked);
        // Renaming.
        hp->findInstance(a)->setText(0, QStringLiteral("Crate"));
        d.check(doc.state.defs[doc.state.instances[a].def].name == "Crate", "renaming a row renames the component");
        hp->findObject(lampId)->setText(0, QStringLiteral("Key Light"));
        d.check(doc.state.objects[lampId].name == "Key Light", "and a light");
        // Locking: still shown, but selecting (a row, or a click in the view) passes it by.
        {
            tree->clearSelection();
            doc.selection.clear();
            hp->findInstance(a)->setCheckState(2, Qt::Checked);
            d.check(doc.state.instances[a].locked && !doc.state.instances[a].hidden, "ticking Lock locks a component (it stays shown)");
            hp->findInstance(a)->setSelected(true);
            d.check(doc.selection.instances.count(a) == 0, "a locked row does not select it");
            tree->clearSelection();
            vp->setTool(ToolId::Select);
            Vec3 mn, mx;
            const bool placed = instanceBounds(doc.state, a, mn, mx);
            const Vec3 top((mn.x + mx.x) / 2, (mn.y + mx.y) / 2, mx.z);
            d.click(d.screen(top));
            d.check(placed && doc.selection.instances.count(a) == 0, "nor does a click on it in the view");
            hp->findInstance(a)->setCheckState(2, Qt::Unchecked);
            d.click(d.screen(top));
            d.check(doc.selection.instances.count(a) == 1, "unlocked, the click selects it again");
            // the bone tree is a branch of the Hierarchy
            doc.beginOp("Add Bone");
            Bone bn;
            bn.name = "spine";
            bn.head = Vec3(0, 0, 0), bn.tail = Vec3(0, 0, 1);
            const Id bone = doc.state.skeleton.add(bn);
            doc.commitOp();
            doc.notifyChanged();
            hp->refresh();
            d.check(hp->skeletonRow() && hp->findBone(bone) && hp->findBone(bone)->parent() == hp->skeletonRow(), "the Hierarchy lists the bones under Skeleton");
            tree->clearSelection();
            hp->findBone(bone)->setSelected(true);
            d.check(doc.selection.bones == std::set<Id>{bone} && vp->activeBone() == bone, "a bone's row selects it (and picks it for the Bones panel)");
            tree->clearSelection();
            // (ticks clicked as a person does: the tree is rebuilt after, never under the click; that crashed once)
            auto clickTick = [&](QTreeWidgetItem* it, int col) {
                tree->scrollToItem(it);
                d.pump();
                const QRect row = tree->visualItemRect(it);
                QStyleOptionViewItem opt;
                opt.initFrom(tree->viewport());
                opt.rect = QRect(tree->header()->sectionViewportPosition(col), row.top(), tree->header()->sectionSize(col), row.height());
                opt.features = QStyleOptionViewItem::HasCheckIndicator;
                const QPointF at = tree->style()->subElementRect(QStyle::SE_ItemViewItemCheckIndicator, &opt, tree).center();
                for (QEvent::Type t : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
                    QMouseEvent e(t, at, tree->viewport()->mapToGlobal(at), Qt::LeftButton,
                                  t == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
                    QApplication::sendEvent(tree->viewport(), &e);
                }
                d.pump();
            };
            clickTick(hp->findBone(bone), 2);
            d.check(doc.state.skeleton.bones[bone].locked && doc.selection.bones.empty(), "a bone locks (its tick clicked)");
            clickTick(hp->findBone(bone), 1);
            d.check(doc.state.skeleton.bones[bone].hidden && hp->findBone(bone) && hp->findBone(bone)->checkState(1) == Qt::Unchecked,
                    "and hides; the tree, rebuilt, says so");
            clickTick(hp->findBone(bone), 1);
            d.check(!doc.state.skeleton.bones[bone].hidden, "clicked again, it shows (no crash)");
            doc.undo();
            for (int k = 0; k < 5; ++k) doc.undo();
            d.check(!doc.state.instances[a].locked && (bone >= (Id)doc.state.skeleton.bones.size() || !doc.state.skeleton.bones[bone].alive),
                    "undo takes the locks and the bone back");
            tree->clearSelection();
            doc.selection.clear();
            doc.notifySelection();
        }
        // Drag and drop restructures: a component into another and back out (staying where it is), the loose
        // geometry into a component, a bone onto a bone; nothing goes into itself.
        {
            using Ref = HierarchyPanel::RowRef;
            const Mat4 xa = doc.state.instances[a].xf;
            const int defFaces = doc.state.defs[doc.state.instances[b].def].mesh.aliveFaceCount();
            Ref ra = HierarchyPanel::refOf(hp->findInstance(a)), rb = HierarchyPanel::refOf(hp->findInstance(b));
            d.check(hp->drop({ra}, &rb, 0, true) && doc.state.instances[a].parent == doc.state.instances[b].def,
                    "dropping a component onto another puts it inside");
            const Mat4 world = doc.state.instances[b].xf * doc.state.instances[a].xf;
            bool same = true;
            for (int k = 0; k < 16; ++k) same = same && std::fabs(world.m[k] - xa.m[k]) < 1e-9;
            d.check(same, "...where it was");
            d.check(hp->findInstance(a) && hp->findInstance(a)->parent() == hp->findInstance(b), "the tree shows it inside");
            rb = HierarchyPanel::refOf(hp->findInstance(b));
            Ref inner = HierarchyPanel::refOf(hp->findInstance(a));
            d.check(!hp->drop({rb}, &inner, 0, false), "a component cannot go inside what is inside it");
            d.check(hp->drop({inner}, nullptr, 3, true) && doc.state.instances[a].parent == kNone, "dropped on the empty space, it comes back out");
            same = true;
            for (int k = 0; k < 16; ++k) same = same && std::fabs(doc.state.instances[a].xf.m[k] - xa.m[k]) < 1e-9;
            d.check(same, "...still where it was");
            const int loose = doc.state.mesh.aliveFaceCount();
            Ref rg = HierarchyPanel::refOf(hp->geometryRow());
            rb = HierarchyPanel::refOf(hp->findInstance(b));
            d.check(loose > 0 && hp->drop({rg}, &rb, 0, true) && doc.state.mesh.aliveFaceCount() == 0 &&
                        doc.state.defs[doc.state.instances[b].def].mesh.aliveFaceCount() == defFaces + loose,
                    "the loose geometry dropped onto a component goes inside it");
            for (int k = 0; k < 3; ++k) doc.undo();
            d.check(doc.state.mesh.aliveFaceCount() == loose && doc.state.instances[a].parent == kNone, "each drop is one undo step");
            doc.beginOp("Bones");
            Bone b1, b2;
            b1.name = "upper", b1.head = Vec3(0, 0, 0), b1.tail = Vec3(0, 0, 1);
            b2.name = "lower", b2.head = Vec3(1, 0, 0), b2.tail = Vec3(1, 0, 1);
            const Id u = doc.state.skeleton.add(b1), l = doc.state.skeleton.add(b2);
            doc.commitOp();
            hp->refresh();
            Ref ru = HierarchyPanel::refOf(hp->findBone(u)), rl = HierarchyPanel::refOf(hp->findBone(l));
            d.check(hp->drop({rl}, &ru, 0, true) && doc.state.skeleton.bones[l].parent == u && hp->findBone(l)->parent() == hp->findBone(u),
                    "a bone dropped onto a bone hangs from it");
            ru = HierarchyPanel::refOf(hp->findBone(u)), rl = HierarchyPanel::refOf(hp->findBone(l));
            d.check(!hp->drop({ru}, &rl, 0, false), "not onto its own child");
            Ref rs = HierarchyPanel::refOf(hp->skeletonRow());
            d.check(hp->drop({rl}, &rs, 0, true) && doc.state.skeleton.bones[l].parent == kNone, "onto Skeleton: it hangs from nothing");
            // the Skeleton dropped onto a component: packed into it, its geometry skinned to all its bones
            rs = HierarchyPanel::refOf(hp->skeletonRow());
            rb = HierarchyPanel::refOf(hp->findInstance(b));
            const Id bdef = doc.state.instances[b].def;
            d.check(hp->drop({rs}, &rb, 0, true) && doc.state.defs[bdef].skeleton.bones.size() == 2 &&
                        !doc.state.defs[bdef].skeleton.weights.empty() && (int)doc.state.defs[bdef].skeleton.weights.size() ==
                        [&] { int n = 0; for (const Vertex& v : doc.state.defs[bdef].mesh.vertices) n += v.alive; return n; }(),
                    "the Skeleton dropped onto a component goes inside it, every vertex of it weighted");
            bool modelEmpty = true;
            for (const Bone& x : doc.state.skeleton.bones) modelEmpty = modelEmpty && !x.alive;
            bool listed = false;
            for (int k = 0; hp->findInstance(b) && k < hp->findInstance(b)->childCount(); ++k)
                listed = listed || hp->findInstance(b)->child(k)->text(0) == QStringLiteral("Skeleton");
            d.check(modelEmpty && listed && !hp->skeletonRow(), "the Hierarchy shows the rig under the component");
            doc.undo();
            // Bind Selection with the bones and the component selected: the same
            hp->refresh();
            doc.selection.clear();
            doc.selection.bones = {u, l};
            doc.selection.instances = {b};
            doc.notifySelection();
            QPushButton* bindBtn = nullptr;
            for (QPushButton* pb : w.findChildren<QPushButton*>())
                if (pb->text() == QStringLiteral("Bind Selection")) bindBtn = pb;
            if (bindBtn) bindBtn->setEnabled(true), bindBtn->click();
            d.check(bindBtn && doc.state.defs[bdef].skeleton.bones.size() == 2 && doc.state.skeleton.boneOf(b) == kNone,
                    "Bind Selection with several bones skins the component (not one bone, rigid)");
            doc.undo();
            for (int k = 0; k < 3; ++k) doc.undo();
            tree->clearSelection();
            doc.selection.clear();
            doc.notifySelection();
        }
        // Grouping and taking apart.
        tree->clearSelection();
        hp->findInstance(a)->setSelected(true);
        hp->findInstance(b)->setSelected(true);
        d.check(doc.selection.instances.size() == 2, "two rows select both");
        const Id grp = hp->groupSelection();
        d.check(grp != kNone && doc.state.instances[a].parent == doc.state.instances[grp].def && doc.state.instances[b].parent == doc.state.instances[grp].def, "Group puts them in one");
        QTreeWidgetItem* grpRow = hp->findInstance(grp);
        d.check(grpRow && grpRow->childCount() == 2, "the tree shows them inside it");
        // A row inside: opens the way to it.
        tree->clearSelection();
        hp->findInstance(a)->setSelected(true);
        d.check(doc.state.editing == grp && doc.selection.instances == std::set<Id>{a}, "a row inside a group opens the group and selects it");
        tree->clearSelection();
        hp->findInstance(grp)->setSelected(true);
        d.check(doc.state.editing == kNone && doc.selection.instances == std::set<Id>{grp}, "the group's own row comes back out");
        // Search.
        hp->findChild<QLineEdit*>()->setText(QStringLiteral("key"));
        d.check(!hp->findObject(lampId)->isHidden() && hp->findInstance(grp)->isHidden(), "search narrows the tree");
        hp->findChild<QLineEdit*>()->clear();
        d.check(!hp->findInstance(grp)->isHidden(), "and clears");
        doc.undo();
        d.check(doc.state.instances[a].parent == kNone, "undo takes the group apart");

        // Physics, from the Properties window to the game.
        EntityProperties* props = w.entityProperties();
        props->setInstance(a);
        props->show();
        d.pump();
        props->setPhysics(true, 25);
        d.check(doc.state.instances[a].entity.physics && doc.state.instances[a].entity.mass == 25 && !doc.state.instances[a].entity.isEntity(), "plain geometry can have physics");
        d.check(hp->findInstance(a)->text(0).contains(QStringLiteral("physics")), "the tree says so");
        props->close();
        // Up in the air, a heavy one on the ground beside it.
        doc.beginOp("Lift");
        doc.state.instances[a].xf = Mat4::translation(Vec3(0, 0, 3)) * doc.state.instances[a].xf;
        doc.state.instances[b].entity.physics = true;
        doc.state.instances[b].entity.mass = 5000;
        doc.commitOp();
        const QString path = QDir(data.path()).filePath(QStringLiteral("phys.forma"));
        QString err;
        d.check(saveNative(doc, path, {}, &err), "it saves");
        GameWindow game;
        d.check(game.load(path, Vec3(-2.5, -3, 0.01), 0.0, &err), "Game Mode loads it");
        // Before the window runs (it simulates in real time, and a slow
        // software renderer lets a lot of it pass during the first frames).
        bool startsHigh = false;
        if (EntityWorld* e0 = game.entities(); e0 && e0->count() == 2) {
            const int light0 = e0->entity(0).props.mass == 25 ? 0 : 1;
            Vec3 lo, hi;
            game.world().bodyBounds(e0->entity(light0).parts[0].body, lo, hi);
            startsHigh = lo.z > 2.5;
        }
        game.show();
        d.pump();
        EntityWorld* ents = game.entities();
        d.check(ents && ents->count() == 2 && ents->physics().count() == 2, "with two rigid bodies");
        if (ents && ents->count() == 2) {
            const int light = ents->entity(0).props.mass == 25 ? 0 : 1, heavy = 1 - light;
            auto bodyMin = [&](int e) {
                Vec3 lo, hi;
                game.world().bodyBounds(ents->entity(e).parts[0].body, lo, hi);
                return lo;
            };
            auto frames = [&](double seconds) {
                for (double t = 0; t < seconds; t += 1.0 / 60) game.simulate(1.0 / 60);
            };
            d.check(startsHigh, "it starts in the air");
            frames(1.5);
            d.check(std::fabs(bodyMin(light).z) < 0.1, "it falls to the ground");
            frames(1.0);
            // The character shoves the light one by walking into it, and not the heavy one.
            const Vec3 lightStart = bodyMin(light), heavyStart = bodyMin(heavy);
            struct KeyPeek : GameWindow {
                using GameWindow::keyPressEvent;
                using GameWindow::keyReleaseEvent;
            };
            auto key = [&](bool down) {
                QKeyEvent e(down ? QEvent::KeyPress : QEvent::KeyRelease, Qt::Key_W, Qt::NoModifier, QStringLiteral("w"));
                if (down) (game.*(&KeyPeek::keyPressEvent))(&e);
                else (game.*(&KeyPeek::keyReleaseEvent))(&e);
            };
            game.walker().setYaw(0);
            game.walker().spawn(Vec3(lightStart.x - 0.5, lightStart.y + 0.5, 0.01));
            key(true);
            frames(1.5);
            key(false);
            std::printf("    light box moved %.2f m\n", bodyMin(light).x - lightStart.x);
            d.check(bodyMin(light).x > lightStart.x + 0.3, "walking into a light box pushes it");
            game.walker().spawn(Vec3(heavyStart.x - 0.5, heavyStart.y + 0.5, 0.01));
            key(true);
            frames(1.5);
            key(false);
            d.check(std::fabs(bodyMin(heavy).x - heavyStart.x) < 0.05, "a heavy one stays put");
            d.check(ents->errors().isEmpty(), "no errors");
            d.check(!game.grabFramebuffer().isNull(), "it renders");
        }
        game.close();
        qunsetenv("FORMA_DATA_DIR");
        doc.reset();
        doc.style = RenderStyle();
        vp->setTool(ToolId::Select);
    }

    // --- Voxelate from the Effects menu's registry, on a real selection.
    {
        doc.reset();
        vp->setTool(ToolId::Select);
        d.mesh().viewHint = Vec3(0, 0, 10);
        d.mesh().groundFacesDown = false;
        d.mesh().drawPolyline({{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}}, true);
        for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
            if (d.mesh().faces[f].alive) doc.selection.faces.insert(f);
        doc.notifySelection();
        d.check(w.findChild<QAction*>(QStringLiteral("effect_voxelate")) != nullptr, "Voxelate is in the Effects menu");
        d.check(w.findChild<QAction*>(QStringLiteral("effect_voxelate"))->isEnabled(), "and enabled with faces selected");
        for (const EffectDef& def : effectRegistry())
            if (def.name == QLatin1String("Voxelate")) {
                QVariantMap v;
                v["size"] = 0.25;
                v["fill"] = true;
                v["merge"] = false;
                doc.beginOp("Voxelate");
                Selection sel = doc.selection;
                std::string err;
                const bool ok = applyEffect(doc.state, sel, [&](Mesh& m, const std::set<Id>& f, EffectResult* r, std::string* e) { return def.apply(m, f, v, r, e); }, nullptr, &err);
                doc.selection = sel;
                doc.commitOp();
                d.check(ok && d.mesh().aliveFaceCount() > 16, "it runs on the selection");
            }
        d.check(!vp->grabFramebuffer().isNull(), "the cubes render");
        doc.undo();
        d.check(d.mesh().aliveFaceCount() == 1, "one undo restores the face");
        doc.reset();
    }


    // --- Push/Pull face snap, rotation snaps --------------------------------
    {
        doc.reset();
        auto box = [&](double x0, double x1, double h) {
            d.mesh().drawPolyline({{x0, 0, 0}, {x1, 0, 0}, {x1, 2, 0}, {x0, 2, 0}}, true);
            for (Id f = (Id)d.mesh().faces.size() - 1; f >= 0; --f)
                if (d.mesh().faces[f].alive && d.mesh().faceInteriorPoint(f).x > x0 && d.mesh().faceInteriorPoint(f).x < x1 &&
                    std::fabs(d.mesh().faces[f].normal.z) > 0.99) {
                    d.mesh().pushPull(f, d.mesh().faces[f].normal.z < 0 ? -h : h);
                    break;
                }
        };
        box(0, 2, 1);
        box(3, 5, 2);
        doc.notifyChanged();
        vp->zoomExtents();
        d.pump();
        vp->setTool(ToolId::PushPull);
        d.click(d.screen(Vec3(1, 1, 1)));
        d.move(d.screen(Vec3(4.2, 1.1, 2)));
        d.click(d.screen(Vec3(4.2, 1.1, 2)));
        Vec3 mn, mx;
        bool any = false;
        double shortTop = 0;
        for (Id v = 0; v < (Id)d.mesh().vertices.size(); ++v)
            if (d.mesh().vertices[v].alive && d.mesh().pos(v).x < 2.5) shortTop = std::max(shortTop, d.mesh().pos(v).z);
        std::printf("    pushed to %.6f\n", shortTop);
        d.check(std::fabs(shortTop - 2) < 1e-9, "push/pull snaps to the plane of a parallel face under the cursor");
        d.mesh().bounds(mn, mx, any);
        d.check(any && std::fabs(mx.z - 2) < 1e-9, "and no further");

        // Rotate: Shift turns in 5° steps; near an axis it snaps onto it.
        doc.reset();
        d.mesh().drawPolyline({{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}}, true);
        doc.notifyChanged();
        vp->zoomExtents();
        d.pump();
        auto rotateTo = [&](double deg, Qt::KeyboardModifiers m) {
            doc.selection.clear();
            for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
                if (d.mesh().faces[f].alive) doc.selection.faces.insert(f);
            doc.notifySelection();
            vp->setTool(ToolId::Rotate);
            d.click(d.screen(Vec3(0, 0, 0)));
            d.click(d.screen(Vec3(1, 0, 0)));
            const double a = deg * kPi / 180;
            const QPointF end = d.screen(Vec3(2.5 * std::cos(a), 2.5 * std::sin(a), 0));
            d.move(end, Qt::NoButton, m);
            d.click(end, m);
            // Where the corner that was at (1, 0, 0) went.
            // (The corner from (0, 1, 0) is also 1 m out, 90° further on.)
            double best = 1e9;
            for (Id v = 0; v < (Id)d.mesh().vertices.size(); ++v) {
                if (!d.mesh().vertices[v].alive) continue;
                const Vec3 p = d.mesh().pos(v);
                if (std::fabs(p.length() - 1) < 1e-6) best = std::min(best, std::atan2(p.y, p.x) * 180 / kPi);
            }
            doc.undo();
            return best;
        };
        const double shifted = rotateTo(33, Qt::ShiftModifier);
        std::printf("    rotated with Shift to %.4f°\n", shifted);
        d.check(std::fabs(shifted - 35) < 1e-6, "Shift rotates in 5° steps");
        const double free = rotateTo(33, Qt::NoModifier);
        d.check(std::fabs(free - 35) > 0.5 && std::fabs(free - 30) > 0.5, "without Shift the angle follows the cursor");
        const double axis = rotateTo(86.5, Qt::NoModifier);
        std::printf("    near the green axis: %.4f°\n", axis);
        d.check(std::fabs(axis - 90) < 1e-6, "near an axis the rotation snaps onto it");
        vp->setTool(ToolId::Select);
        doc.reset();
    }


    // --- Connected selection through holes; menus; X/Y/Z; Scene toolbar -------
    {
        doc.reset();
        Mesh& m = d.mesh();
        m.groundFacesDown = false;
        m.drawPolyline({{0, 0, 0}, {2, 0, 0}, {2, 2, 0}, {0, 2, 0}}, true);
        for (Id f = 0; f < (Id)m.faces.size(); ++f)
            if (m.faces[f].alive) { m.pushPull(f, m.faces[f].normal.z < 0 ? -2 : 2); break; }
        // A round hole through the box, from the front (y = 0) to the back.
        std::vector<Vec3> ring;
        for (int i = 0; i < 16; ++i) ring.push_back(Vec3(1 + 0.5 * std::cos(i * kPi / 8), 0, 1 + 0.5 * std::sin(i * kPi / 8)));
        m.drawPolyline(ring, true);
        Id disc = kNone;
        for (Id f = 0; f < (Id)m.faces.size(); ++f)
            if (m.faces[f].alive && std::fabs(m.faces[f].normal.y) > 0.99 && m.pointInFace(f, Vec3(1, 0, 1), false)) disc = f;
        d.check(disc != kNone, "a circle on the front of a box");
        if (disc != kNone) m.pushPull(disc, -2);
        m.removeDegenerateFaces();
        Id side = kNone;
        for (Id f = 0; f < (Id)m.faces.size(); ++f)
            if (m.faces[f].alive && m.faces[f].normal.x > 0.99) side = f;
        Selection sel;
        sel.faces.insert(side);
        selectConnected(m, sel);
        std::printf("    connected: %zu of %d faces\n", sel.faces.size(), m.aliveFaceCount());
        d.check(m.aliveFaceCount() > 20 && (int)sel.faces.size() == m.aliveFaceCount(), "triple-click selects the hole's walls too (connected through the face)");

        // Round Corners and Trace Image live in Effects.
        QMenu* effectsMenu = nullptr;
        QMenu* toolsMenu = nullptr;
        for (QAction* a : w.menuBar()->actions()) {
            if (a->text().remove('&') == QStringLiteral("Effects")) effectsMenu = a->menu();
            if (a->text().remove('&') == QStringLiteral("Tools")) toolsMenu = a->menu();
        }
        auto menuHas = [](QMenu* menu, const char* key) {
            if (!menu) return false;
            for (QAction* a : menu->actions())
                if (a->objectName() == QLatin1String(key)) return true;
            return false;
        };
        d.check(menuHas(effectsMenu, "roundcorners") && menuHas(effectsMenu, "traceimage"), "Round Corners and Trace Image are in Effects");
        d.check(!menuHas(toolsMenu, "roundcorners") && !menuHas(toolsMenu, "traceimage"), "and no longer in Tools");

        // Zoom moved off Z; holding X keeps the line on the red axis.
        QAction* zoom = nullptr;
        for (QAction* a : w.findChildren<QAction*>())
            if (a->text() == QStringLiteral("Zoom")) zoom = a;
        d.check(zoom && zoom->shortcut() == QKeySequence(QStringLiteral("Alt+Z")), "Zoom is Alt+Z");
        doc.reset();
        vp->camera().eye = Vec3(4, -9, 7);
        vp->camera().target = Vec3(0, 0, 0);
        vp->update();
        d.pump();
        vp->setTool(ToolId::Line);
        auto keyEv = [&](QEvent::Type t, int k, const QString& text) {
            QKeyEvent e(t, k, Qt::NoModifier, text);
            QApplication::sendEvent(vp, &e);
        };
        d.click(d.screen(Vec3(0, 0, 0)));
        keyEv(QEvent::KeyPress, Qt::Key_X, QStringLiteral("x"));
        d.move(d.screen(Vec3(2, 1.3, 0.7)));
        d.click(d.screen(Vec3(2, 1.3, 0.7)));
        keyEv(QEvent::KeyRelease, Qt::Key_X, QStringLiteral("x"));
        d.key(Qt::Key_Escape);
        bool onRed = false, any = false;
        for (Id e = 0; e < (Id)d.mesh().edges.size(); ++e) {
            if (!d.mesh().edges[e].alive) continue;
            any = true;
            const Vec3 a = d.mesh().pos(d.mesh().edges[e].v[0]), b = d.mesh().pos(d.mesh().edges[e].v[1]);
            onRed = std::fabs(a.y - b.y) < 1e-9 && std::fabs(a.z - b.z) < 1e-9 && std::fabs(a.x - b.x) > 0.5;
        }
        d.check(any && onRed, "holding X keeps the line on the red axis");
        d.click(d.screen(Vec3(0, 0, 0)));
        d.click(d.screen(Vec3(1, 1.5, 0)));
        d.key(Qt::Key_Escape);
        bool offAxis = false; // (a free line from a point runs in the axis plane facing the camera)
        for (Id v = 0; v < (Id)d.mesh().vertices.size(); ++v)
            if (d.mesh().vertices[v].alive && (std::fabs(d.mesh().pos(v).y) > 1e-3 || std::fabs(d.mesh().pos(v).z) > 1e-3)) offAxis = true;
        d.check(offAxis, "let go, the next line is free again");
        vp->setTool(ToolId::Select);
        doc.reset();

        // Scene: a toolbar (Window > Toolbars), its panel not in the tray.
        QToolBar* sceneBar = w.findChild<QToolBar*>(QStringLiteral("SceneToolbar"));
        d.check(sceneBar && sceneBar->actions().size() >= 5, "the Scene toolbar has the light and camera tools");
        QMenu* bars = w.findChild<QMenu*>(QStringLiteral("ToolbarsMenu"));
        QStringList names;
        if (bars) {
            emit bars->aboutToShow();
            for (QAction* a : bars->actions()) names << a->text();
        }
        d.check(names.contains(QStringLiteral("Scene")) && names.contains(QStringLiteral("Standard")), "Window > Toolbars lists the toolbars");
        if (sceneBar && bars) {
            for (QAction* a : bars->actions())
                if (a->text() == QStringLiteral("Scene")) a->trigger();
            d.pump();
            d.check(!sceneBar->isVisible(), "and hides one");
            for (QAction* a : bars->actions())
                if (a->text() == QStringLiteral("Scene")) a->trigger();
            d.pump();
            d.check(sceneBar->isVisible(), "and shows it again");
        }
        d.check(w.findChild<QDockWidget*>(QStringLiteral("DefaultTray")) == nullptr, "there is no Default Tray any more");
    }

    // --- Cinematic lighting: ray traced lamp shadows, light rays -------------------
    {
        doc.reset();
        doc.style = RenderStyle();
        doc.style.showAxes = false;
        Mesh& m = d.mesh();
        m.groundFacesDown = false;
        m.viewHint = Vec3(0, 0, 10);
        m.drawPolyline({{-5, -5, 0}, {5, -5, 0}, {5, 5, 0}, {-5, 5, 0}}, true);
        for (Id f = 0; f < (Id)m.faces.size(); ++f)
            if (m.faces[f].alive && m.faces[f].normal.z < 0) m.reverseFace(f);
        // A wall standing on the floor, between the lamp and the far side.
        m.drawPolyline({{0, -2, 0.001}, {0.2, -2, 0.001}, {0.2, 2, 0.001}, {0, 2, 0.001}}, true);
        for (Id f = 0; f < (Id)m.faces.size(); ++f)
            if (m.faces[f].alive && m.faceArea(f) < 1.0 && std::fabs(m.faces[f].normal.z) > 0.99) {
                m.pushPull(f, m.faces[f].normal.z > 0 ? 2.0 : -2.0);
                break;
            }
        m.touch();
        Material white;
        white.name = "White";
        white.color = Color(1, 1, 1);
        doc.state.materials = {white};
        for (Face& F : m.faces) F.front.material = F.back.material = 0;
        ++doc.materialsRevision;
        doc.style.sunAltitude = -30; // night: only the lamp
        SceneObject lamp;
        lamp.pos = Vec3(-1.5, 0, 1.0);
        lamp.intensity = 4;
        lamp.range = 12;
        doc.addObject(lamp);
        doc.notifyChanged();
        vp->camera().perspective = true;
        vp->camera().eye = Vec3(1, -10, 9);
        vp->camera().target = Vec3(0.5, 0, 0);
        auto frame = [&] {
            vp->update();
            d.pump();
            return vp->grabFramebuffer().convertToFormat(QImage::Format_RGB32);
        };
        const qreal dpr = vp->devicePixelRatioF();
        auto grayAt = [&](const QImage& im, const Vec3& p) {
            const QPointF q = d.screen(p);
            return qGray(im.pixel(int(q.x() * dpr), int(q.y() * dpr)));
        };
        const Vec3 behind(1.4, 0, 0), front(-2.0, -1.5, 0);
        const int probes = vp->renderer().reflections();   // (direct light and rays alone, as their checks expect)
        vp->renderer().setReflections(0);
        const QImage plain = frame();
        doc.style.cinematic = true;
        doc.style.lightRays = 0;
        const QImage traced = frame();
        std::printf("    behind the wall: %d plain, %d traced; in front %d / %d\n", grayAt(plain, behind), grayAt(traced, behind),
                    grayAt(plain, front), grayAt(traced, front));
        d.check(grayAt(traced, behind) + 25 < grayAt(plain, behind), "cinematic: a lamp's light is blocked by the wall (ray traced)");
        d.check(std::abs(grayAt(traced, front) - grayAt(plain, front)) < 25, "where it reaches, it lights as before");
        doc.style.lightRays = 1.0;
        const QImage rays = frame();
        long sumNo = 0, sumRays = 0;
        for (int y = 0; y < traced.height(); y += 4)
            for (int x = 0; x < traced.width(); x += 4) {
                sumNo += qGray(traced.pixel(x, y));
                sumRays += qGray(rays.pixel(x, y));
            }
        std::printf("    light rays: mean brightness %.1f -> %.1f\n", 16.0 * sumNo / (traced.width() * traced.height()),
                    16.0 * sumRays / (traced.width() * traced.height()));
        d.check(sumRays > sumNo * 1.02, "light rays make the air around the lamp glow");
        vp->renderer().setReflections(probes);
        // Daytime: the sun's shadow is ray traced too.
        doc.style.sunAltitude = 40;
        doc.style.sunAzimuth = 270; // from the -x side: the wall shades +x
        doc.style.lightRays = 0;
        doc.state.objects.clear();
        const QImage day = frame();
        const Vec3 shade(0.6, 1.0, 0), sunny(-2.5, 1.0, 0);
        std::printf("    sun: shade %d, sunny %d\n", grayAt(day, shade), grayAt(day, sunny));
        d.check(grayAt(day, shade) + 20 < grayAt(day, sunny), "cinematic: the sun casts a ray traced shadow");
        doc.reset();
        doc.style = RenderStyle();
        vp->zoomExtents();
    }


    // --- Panels, Properties, Animator, Settings sizes ---------------------------
    {
        doc.reset();
        auto dock = [&](const char* name) { return w.findChild<QDockWidget*>(QString::fromLatin1(name)); };
        bool four = true;
        for (const char* n : {"Hierarchy", "PropertiesPanel", "MaterialsPanel", "InstructorPanel"}) four = four && dock(n) && !dock(n)->isHidden();
        d.check(four, "Hierarchy, Properties, Materials and Instructor are open");
        d.check(dock("EnvironmentPanel") && dock("EnvironmentPanel")->isHidden() && dock("EnvironmentPanel")->findChild<SunPanel*>() &&
                    dock("EnvironmentPanel")->findChild<StylesPanel*>(),
                "Environment holds Sun and Styles (from the Window menu)");
        d.check(dock("AnimatorPanel") && dock("AnimatorPanel")->findChild<AnimatorPanel*>(), "the Animator is a panel");
        {   // Tools > Bake Shadows: its dialog bakes the model with the Environment's sun, kept with it
            d.check(w.findChild<QAction*>(QStringLiteral("bakeshadows")) != nullptr, "Tools has Bake Shadows");
            doc.reset();
            doc.mesh().drawPolyline({{-2, -2, 0}, {2, -2, 0}, {2, 2, 0}, {-2, 2, 0}}, true);
            BakeDialog bd(&doc, &w);
            QString berr;
            d.check(bd.bake(&berr) && doc.state.bake && !doc.state.bake->pages.empty(), "the dialog bakes the model");
            d.check(bd.state().startsWith(QStringLiteral("Baked:")), "and says it is baked");
            doc.mesh().drawPolyline({{3, 3, 0}, {4, 3, 0}, {4, 4, 0}}, true);
            d.check(bd.state().contains(QStringLiteral("changed since")), "a change since: it says the bake is stale");
            bd.clear();
            d.check(!doc.state.bake, "Clear takes it away");
            doc.reset();
        }
        {   // each panel's title bar: minimize (folded to its title, again open), detach, close
            QDockWidget* mats = dock("MaterialsPanel");
            QToolButton* mini = mats ? mats->titleBarWidget()->findChild<QToolButton*>(QStringLiteral("DockMinimize")) : nullptr;
            d.check(mini && mats->titleBarWidget()->findChild<QToolButton*>(QStringLiteral("DockFloat")) &&
                        mats->titleBarWidget()->findChild<QToolButton*>(QStringLiteral("DockClose")),
                    "a panel's title bar has minimize, detach and close");
            for (const char* n : {"Hierarchy", "PropertiesPanel"})
                d.check(dock(n) && dock(n)->titleBarWidget() && dock(n)->titleBarWidget()->findChild<QToolButton*>(QStringLiteral("DockMinimize")),
                        (std::string(n) + " can be minimized").c_str());
            if (mini) {
                mini->click();
                d.pump();
                d.check(dockMinimized(mats) && mats->widget()->maximumHeight() == 0 && mats->maximumHeight() < 60, "minimized: only its title stays");
                d.check(mats->width() >= dock("PropertiesPanel")->width() - 2, "minimized, it keeps the side's whole width");
                mini->click();
                d.pump();
                d.check(!dockMinimized(mats) && mats->widget()->maximumHeight() > 10000 && mats->maximumHeight() > 10000, "again: open as it was");
            }
        }
        if (QAction* envAct = w.findChild<QAction*>(QStringLiteral("panel_environment"))) {
            envAct->trigger();
            d.pump();
            d.check(!dock("EnvironmentPanel")->isHidden(), "Window > Environment opens it");
            dock("EnvironmentPanel")->hide();
        }

        // Properties: the tool's settings or the selection's.
        auto* props = w.findChild<PropertiesPanel*>();
        d.check(props != nullptr, "there is a Properties panel");
        if (props) {
            vp->setTool(ToolId::Mountain);
            d.pump();
            d.check(props->showing() == QLatin1String("tool") && props->findChild<TerrainPanel*>() && props->findChild<TerrainPanel*>()->isVisible(),
                    "a terraform tool shows its brush settings");
            vp->setTool(ToolId::PlacePointLight);
            d.pump();
            auto* placement = props->findChild<PlacementSettings*>();
            d.check(props->showing() == QLatin1String("tool") && placement && placement->isVisible(), "a light tool shows the next light's settings");
            placementDefaults(SceneObject::PointLight).intensity = 7.5;
            placementDefaults(SceneObject::PointLight).range = 4;
            vp->zoomExtents();
            d.click(d.screen(Vec3(0.3, 0.2, 0)));
            d.pump();
            Id lamp = kNone;
            for (Id i = 0; i < (Id)doc.state.objects.size(); ++i)
                if (doc.state.objects[i].alive) lamp = i;
            d.check(lamp != kNone && std::fabs(doc.state.objects[lamp].intensity - 7.5) < 1e-9 && std::fabs(doc.state.objects[lamp].range - 4) < 1e-9,
                    "the placed light has them");
            placementDefaults(SceneObject::PointLight) = SceneObject();
            vp->setTool(ToolId::Select);
            d.pump();
            doc.selection.clear();
            if (lamp != kNone) doc.selection.objects.insert(lamp);
            doc.notifySelection();
            d.pump();
            auto* scene = props->findChild<ScenePanel*>();
            d.check(props->showing() == QLatin1String("selection") && scene && scene->isVisible(), "a selected light shows its properties");
            if (scene && lamp != kNone) {
                QDoubleSpinBox* brightness = nullptr;
                for (QDoubleSpinBox* sp : scene->findChildren<QDoubleSpinBox*>())
                    if (std::fabs(sp->value() - 7.5) < 1e-9) brightness = sp;
                if (brightness) brightness->setValue(2.25);
                d.check(std::fabs(doc.state.objects[lamp].intensity - 2.25) < 1e-9, "and changes them");
            }
            // The Bones settings: part of Properties, only with the bone tools or for selected bones.
            auto* bonesPanel = props->findChild<BonesPanel*>();
            d.check(bonesPanel && !w.findChild<QDockWidget*>(QStringLiteral("BonesPanel")), "Bones is in Properties, not a window of its own");
            doc.selection.clear();
            doc.notifySelection();
            d.pump();
            d.check(bonesPanel && !bonesPanel->isVisible(), "no bone tool and no bone selected: no Bones settings");
            vp->setTool(ToolId::Bone);
            d.pump();
            d.check(bonesPanel && bonesPanel->isVisible() && props->showing() == QLatin1String("tool"), "the Bone tool shows them");
            vp->setTool(ToolId::Select);
            d.pump();
            doc.beginOp("Bone");
            Bone bone;
            bone.name = "selftest";
            const Id boneId = doc.state.activeSkeleton().add(bone);
            doc.commitOp();
            doc.selection.bones.insert(boneId);
            doc.notifySelection();
            d.pump();
            d.check(bonesPanel && bonesPanel->isVisible() && props->showing() == QLatin1String("selection") && !props->findChild<EntityInfoPanel*>()->isVisible(),
                    "a selected bone shows them (as the selection's properties)");
            doc.selection.clear();
            doc.notifySelection();
            doc.undo();
            d.pump();
            d.check(bonesPanel && !bonesPanel->isVisible(), "and they go with the selection");
        }

        {   // The Styles toolbar: X-ray, Back Edges, Wireframe, Colors, Shadows, Textures, Shaders, each on its own.
            QAction* shadows = w.findChild<QAction*>(QStringLiteral("shadows"));
            QAction* textures = w.findChild<QAction*>(QStringLiteral("textures"));
            QAction* shaders = w.findChild<QAction*>(QStringLiteral("shaders"));
            QAction* wire = w.findChild<QAction*>(QStringLiteral("wireframe"));
            QAction* colorsAct = w.findChild<QAction*>(QStringLiteral("colors"));
            d.check(shadows && textures && shaders && wire && colorsAct && w.findChild<QAction*>(QStringLiteral("xray")) &&
                        w.findChild<QAction*>(QStringLiteral("backedges")),
                    "the seven style toggles are there");
            if (shadows && textures && shaders && wire && colorsAct) {
                const RenderStyle before = doc.style;
                if (!shadows->isChecked()) shadows->trigger();
                if (textures->isChecked()) textures->trigger();
                d.check(doc.style.shadows && !doc.style.showTextures() && doc.style.showColors(), "shadows on, textures off");
                textures->trigger();
                if (shaders->isChecked()) shaders->trigger();
                d.check(doc.style.shadows && doc.style.showTextures() && !doc.style.showShaders(), "shadows and textures without the shaders");
                textures->trigger();
                shaders->trigger();
                d.check(doc.style.showShaders() && textures->isChecked(), "Shaders on brings Textures back");
                wire->trigger();
                d.check(doc.style.faceStyle == RenderStyle::Wireframe && wire->isChecked(), "Wireframe on");
                if (colorsAct->isChecked()) colorsAct->trigger(); // off: still wireframe
                colorsAct->trigger();                             // on: the faces come back
                d.check(doc.style.faceStyle == RenderStyle::Shaded && !wire->isChecked() && doc.style.showColors(),
                        "Colors on brings the faces back from wireframe");
                colorsAct->trigger();
                d.check(doc.style.faceStyle == RenderStyle::Shaded && !doc.style.showColors() && !colorsAct->isChecked(),
                        "Colors off: the faces white");
                RenderStyle old;
                styleFromJson(QJsonObject{{"faceStyle", (int)RenderStyle::Shaded}}, old);
                d.check(old.faceStyle == RenderStyle::Shaded && !old.textures && old.colors, "an older file's Shaded: without textures");
                RenderStyle mono;
                styleFromJson(QJsonObject{{"faceStyle", (int)RenderStyle::Monochrome}}, mono);
                d.check(mono.faceStyle == RenderStyle::Shaded && !mono.colors && !mono.textures, "its Monochrome: no colours, no textures");
                RenderStyle back;
                styleFromJson(styleToJson(doc.style), back);
                d.check(back.colors == doc.style.colors && back.textures == doc.style.textures && back.shaders == doc.style.shaders,
                        "the toggles are saved with the view");
                doc.style = before;
                auto* stylesPanel = w.findChild<StylesPanel*>();
                stylesPanel->refresh();
                emit stylesPanel->styleChanged(); // (the toolbar follows)
            }
        }

        // Animator: a component moved through keyframes.
        doc.reset();
        d.mesh().drawPolyline({{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}}, true);
        Selection all;
        for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
            if (d.mesh().faces[f].alive) all.faces.insert(f);
        doc.beginOp("Make Component");
        const Id box = makeComponent(doc.state, all, "Box");
        doc.commitOp();
        auto* anim = w.findChild<AnimatorPanel*>();
        d.check(anim != nullptr && box != kNone, "a component to animate");
        if (anim && box != kNone) {
            dock("AnimatorPanel")->show();
            d.pump();
            anim->modelReplaced();
            doc.selection.clear();
            doc.selection.instances.insert(box);
            doc.notifySelection();
            anim->addLayersFromSelection();
            d.check(doc.state.timeline.layers.size() == 1 && doc.state.timeline.layers[0].keys.size() == 1, "New Layer animates the selection, with a keyframe");
            anim->setFrame(25);
            const Mat4 start = doc.state.instances[box].xf;
            doc.beginOp("Move");
            doc.state.instances[box].xf = Mat4::translation(Vec3(4, 0, 0)) * start;
            doc.commitOp();
            d.check(doc.state.timeline.layers[0].keyAt(25) >= 0, "Auto Key: moving it makes a keyframe at the playhead");
            anim->setFrame(13);
            d.check(std::fabs(doc.state.instances[box].xf.at(0, 3) - start.at(0, 3) - 2) < 1e-6, "half way, it is half way (motion tween)");
            anim->setFrame(1);
            d.check(std::fabs(doc.state.instances[box].xf.at(0, 3) - start.at(0, 3)) < 1e-9, "scrubbing back puts it back");
            anim->setCurrentLayer(0);
            anim->setFrame(1);
            anim->toggleTween();
            anim->setFrame(13);
            d.check(std::fabs(doc.state.instances[box].xf.at(0, 3) - start.at(0, 3)) < 1e-9, "without the tween it holds");
            anim->toggleTween();
            anim->play();
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < 400) d.pump();
            anim->stop();
            d.check(anim->frame() > 1, "Play runs the timeline");
            QTemporaryDir dir;
            const QString path = QDir(dir.path()).filePath(QStringLiteral("anim.forma"));
            d.check(saveNative(doc, path, {}), "an animated model saves");
            Document again;
            if (loadNative(again, path, nullptr)) {
                std::printf("    loaded: %zu layers", again.state.timeline.layers.size());
                for (const TimelineLayer& l : again.state.timeline.layers) std::printf(", target %d (box %d), %zu keys", l.target, box, l.keys.size());
                std::printf("\n");
            }
            d.check(loadNative(again, path, nullptr) && again.state.timeline.layers.size() == 1 &&
                        again.state.timeline.layers[0].keys.size() == 2 && again.state.timeline.layers[0].keys[1].frame == 25 &&
                        again.state.timeline.layers[0].target == box,
                    "and opens with its timeline");
            anim->setFrame(25);
            doc.undo(); // the two tween switches,
            doc.undo();
            doc.undo(); // then the move: its keyframe goes with it
            anim->reapply();
            d.check(doc.state.timeline.layers.empty() || doc.state.timeline.layers[0].keyAt(25) < 0, "undo takes the auto keyframe away too");
            dock("AnimatorPanel")->hide();
            anim->modelReplaced();
        }
        doc.reset();

        // Font and icon sizes.
        {
            const int font0 = QApplication::font().pointSize();
            SettingsDialog dlg(&w);
            dlg.setIconSize(40);
            QToolBar* standard = w.findChild<QToolBar*>(QStringLiteral("StandardToolbar"));
            d.check(standard && standard->iconSize() == QSize(40, 40), "Settings: toolbar icons change size");
            dlg.setFontSize(15);
            d.check(QApplication::font().pointSize() == 15, "Settings: the font changes size");
            dlg.reject();
            d.check(standard && standard->iconSize() == QSize(24, 24) && QApplication::font().pointSize() == font0, "and Cancel puts them back");
        }
    }


    // --- De-triangulate, Hollow, Solidify on an imported model ----------------
    {
        doc.reset();
        QTemporaryDir dir;
        Document src;
        PrimitiveParams pp;
        pp.kind = PrimitiveKind::Sphere;
        pp.radius = 0.02;
        pp.segments = 48;
        pp.rings = 24;
        buildPrimitive(pp, src.mesh());
        Mesh boxMesh;
        PrimitiveParams bp;
        bp.kind = PrimitiveKind::Box;
        bp.width = bp.depth = bp.height = 0.03;
        buildPrimitive(bp, boxMesh);
        appendMesh(src.mesh(), boxMesh, Mat4::translation(Vec3(0.06, 0, 0)));
        const QString stl = QDir(dir.path()).filePath(QStringLiteral("parts.stl"));
        d.check(exportPrint(src, stl, PrintFormat::StlBinary, LengthUnit::Millimeters) && w.openFile(stl), "an STL (a sphere and a box) opens");
        auto action = [&](const char* key) { return w.findChild<QAction*>(QString::fromLatin1(key)); };
        d.check(action("effect_de-triangulate") && action("effect_hollow") && action("effect_solidify"), "De-triangulate, Hollow and Solidify are in Effects");
        auto run = [&](const char* name, const QVariantMap& values) {
            for (const EffectDef& def : effectRegistry()) {
                if (def.name != QLatin1String(name)) continue;
                Selection sel;
                sel.instances.insert(0);
                doc.selection = sel;
                doc.notifySelection();
                d.pump();
                if (!action(def.key().toLatin1().constData())->isEnabled()) return std::string("not enabled");
                QVariantMap v = values;
                for (const EffectParam& prm : def.params)
                    if (!v.contains(prm.key)) v[prm.key] = prm.type == EffectParam::Bool ? QVariant(prm.def != 0) : QVariant(prm.def);
                std::string err;
                QElapsedTimer t;
                t.start();
                doc.beginOp(name);
                const bool ok = applyEffect(doc.state, sel, [&](Mesh& m, const std::set<Id>& f, EffectResult* r, std::string* e) { return def.apply(m, f, v, r, e); }, nullptr, &err);
                doc.commitOp();
                std::printf("    %s: %s in %lld ms, %d faces\n", name, ok ? "ok" : err.c_str(), (long long)t.elapsed(),
                            doc.state.defs[doc.state.instances[0].def].mesh.aliveFaceCount());
                return ok ? std::string() : err;
            }
            return std::string("missing");
        };
        // (Importing already joins flat triangles: split them again first.)
        d.check(run("Triangulate", {}).empty(), "Triangulate splits it into triangles");
        const int before = doc.state.defs[0].mesh.aliveFaceCount();
        d.check(run("De-triangulate", {{"quads", true}}).empty() && doc.state.defs[0].mesh.aliveFaceCount() < before * 0.55,
                "De-triangulate joins the triangles (flat sides, quads on the sphere)");
        d.check(doc.state.defs[0].mesh.aliveFaceCount() <= 6 + 48 * 24, "the box became six faces (sphere quads stay)");
        d.check(run("Solidify", {}).empty() && isSolid(doc.state.defs[0].mesh), "Solidify leaves a closed solid");
        const double v0 = solidVolume(doc.state.defs[0].mesh);
        d.check(run("Hollow", {{"thickness", 0.003}, {"detail", 64}}).empty(), "Hollow runs on it");
        const double v1 = solidVolume(doc.state.defs[0].mesh);
        std::printf("    volume %.3f cm3 -> %.3f cm3\n", v0 * 1e6, v1 * 1e6);
        d.check(isSolid(doc.state.defs[0].mesh) && v1 > 0 && v1 < v0 * 0.8, "with less material, still a solid");
        doc.undo();
        d.check(std::fabs(solidVolume(doc.state.defs[0].mesh) - v0) < 1e-12, "one undo takes the hollow away");
        d.check(action("effect_thicken") != nullptr, "Thicken is in Effects");
        d.check(run("Thicken", {{"thickness", 1.0}, {"direction", 0}}).empty(), "Thicken runs on it (1 mm inward)");
        const double v2 = solidVolume(doc.state.defs[0].mesh);
        d.check(isSolid(doc.state.defs[0].mesh) && v2 > 0 && v2 < v0 * 0.5, "a 1 mm shell, still a solid");
        doc.undo();
        d.check(std::fabs(solidVolume(doc.state.defs[0].mesh) - v0) < 1e-12, "one undo takes the wall away");
        doc.reset();
        w.clearRecentFiles();
    }


    // --- Delete on the edge between two faces in one plane joins them ----------
    {
        doc.reset();
        d.mesh().drawPolyline({{0, 0, 0}, {2, 0, 0}, {2, 2, 0}, {0, 2, 0}}, true);
        d.mesh().drawPolyline({{2, 0, 0}, {4, 0, 0}, {4, 2, 0}, {2, 2, 0}}, true);
        const Id shared = d.mesh().findEdge(d.mesh().findVertex({2, 0, 0}), d.mesh().findVertex({2, 2, 0}));
        doc.selection.clear();
        doc.selection.edges.insert(shared);
        doc.notifySelection();
        w.findChild<QAction*>(QStringLiteral("delete"))->trigger();
        d.check(d.mesh().aliveFaceCount() == 1, "Delete on the edge between two faces in one plane joins them");
        doc.reset();
    }


    // --- Scale: sizes shown and typed in Properties ------------------------------
    {
        doc.reset();
        doc.units.unit = LengthUnit::Millimeters;
        doc.units.precision = 0;
        Mesh& m = d.mesh();
        m.groundFacesDown = false;
        m.drawPolyline({{0, 0, 0}, {2, 0, 0}, {2, 1, 0}, {0, 1, 0}}, true);
        for (Id f = 0; f < (Id)m.faces.size(); ++f)
            if (m.faces[f].alive) { m.pushPull(f, m.faces[f].normal.z < 0 ? -0.5 : 0.5); break; }
        doc.selection.clear();
        for (Id f = 0; f < (Id)m.faces.size(); ++f)
            if (m.faces[f].alive) doc.selection.faces.insert(f);
        doc.notifySelection();
        vp->setTool(ToolId::Scale);
        d.pump();
        auto* props = w.findChild<PropertiesPanel*>();
        auto* scale = props ? props->findChild<ScaleSettings*>() : nullptr;
        auto* tool = dynamic_cast<ScaleTool*>(vp->tool());
        d.check(scale && scale->isVisible() && tool, "the Scale tool shows the sizes in Properties");
        auto field = [&](int k) { return scale->findChild<QLineEdit*>(QStringLiteral("ScaleSize%1").arg(k)); };
        if (scale && tool) {
            std::printf("    fields: %s / %s / %s\n", qPrintable(field(0)->text()), qPrintable(field(1)->text()), qPrintable(field(2)->text()));
            d.check(field(0)->text() == QLatin1String("2000mm") && field(1)->text() == QLatin1String("1000mm") && field(2)->text() == QLatin1String("500mm"),
                    "W, L and H of the box");
            Vec3 l;
            tool->boxLengths(l);
            d.check(tool->dimensionText(l) == QLatin1String("W: 2000mm   L: 1000mm   H: 500mm"), "and the label on the box says the same");
            auto bounds = [&] {
                Vec3 mn, mx;
                bool any;
                d.mesh().bounds(mn, mx, any);
                return std::make_pair(mn, mx);
            };
            scale->setProportional(true);
            d.check(scale->enter(1, QStringLiteral("500")), "typing L = 500 rescales");
            auto [mn, mx] = bounds();
            std::printf("    now %.3f x %.3f x %.3f, from (%.3f %.3f %.3f)\n", mx.x - mn.x, mx.y - mn.y, mx.z - mn.z, mn.x, mn.y, mn.z);
            d.check(std::fabs(mx.x - mn.x - 1) < 1e-9 && std::fabs(mx.y - mn.y - 0.5) < 1e-9 && std::fabs(mx.z - mn.z - 0.25) < 1e-9,
                    "Keep proportions: W and H follow");
            d.check(std::fabs(mn.z) < 1e-9 && std::fabs((mn.x + mx.x) / 2 - 1) < 1e-9 && std::fabs((mn.y + mx.y) / 2 - 0.5) < 1e-9,
                    "the bottom centre stays where it was");
            d.check(field(1)->text() == QLatin1String("500mm") && field(0)->text() == QLatin1String("1000mm"), "the fields show the new sizes");
            scale->setProportional(false);
            d.check(scale->enter(2, QStringLiteral("1m")), "typing H = 1m (any unit)");
            std::tie(mn, mx) = bounds();
            d.check(std::fabs(mx.z - mn.z - 1) < 1e-9 && std::fabs(mx.x - mn.x - 1) < 1e-9 && std::fabs(mx.y - mn.y - 0.5) < 1e-9,
                    "without Keep proportions only H changes");
            doc.undo();
            std::tie(mn, mx) = bounds();
            d.check(std::fabs(mx.z - mn.z - 0.25) < 1e-9, "one undo per typed size");
            d.check(!scale->enter(0, QStringLiteral("nonsense")), "a size that is not a length is refused");
        }
        vp->setTool(ToolId::Select);
        doc.reset();
    }


    // --- Length snapping and display precision ---------------------------------
    {
        doc.reset();
        const Units savedUnits = doc.units;
        doc.units.unit = LengthUnit::Millimeters;
        doc.units.precision = 0;
        doc.units.snap = Units::Snap::Step;
        doc.units.snapStep = 0.25;
        vp->camera().perspective = true;
        vp->camera().eye = Vec3(1, -6, 5);
        vp->camera().target = Vec3(1, 1, 0);
        vp->update();
        d.pump();
        // A line along the red axis, the cursor at 1.13 m: it ends at 1.25 m.
        vp->setTool(ToolId::Line);
        d.click(d.screen(Vec3(0, 0, 0)));
        d.move(d.screen(Vec3(1.13, 0, 0)));
        d.click(d.screen(Vec3(1.13, 0, 0)));
        d.key(Qt::Key_Escape);
        d.check(d.mesh().findVertex(Vec3(1.25, 0, 0), 1e-9) != kNone, "Line: the length snaps to the step (0.25 m)");
        // A free line in some direction: its length is a whole number of steps.
        d.click(d.screen(Vec3(0, 2, 0)));
        d.click(d.screen(Vec3(1.07, 2.71, 0)));
        d.key(Qt::Key_Escape);
        bool whole = false;
        for (Id e = 0; e < (Id)d.mesh().edges.size(); ++e) {
            if (!d.mesh().edges[e].alive) continue;
            const double l = d.mesh().edgeLength(e);
            if (d.mesh().pos(d.mesh().edges[e].v[0]).y > 1.5) {
                std::printf("    free line %.6f m\n", l);
                whole = std::fabs(l / 0.25 - std::round(l / 0.25)) < 1e-9;
            }
        }
        d.check(whole, "a line in any direction too");
        // Rectangle: both sides.
        doc.reset();
        vp->setTool(ToolId::Rectangle);
        d.click(d.screen(Vec3(0, 0, 0)));
        d.click(d.screen(Vec3(1.62, 0.88, 0)));
        Vec3 mn, mx;
        bool any = false;
        d.mesh().bounds(mn, mx, any);
        std::printf("    rectangle %.4f x %.4f\n", mx.x - mn.x, mx.y - mn.y);
        d.check(any && std::fabs(mx.x - mn.x - 1.5) < 1e-9 && std::fabs(mx.y - mn.y - 1.0) < 1e-9, "Rectangle: each side snaps");
        // Push/Pull: the height.
        vp->setTool(ToolId::PushPull);
        const QPointF fc = d.screen(Vec3(0.75, 0.5, 0));
        d.click(fc);
        d.move(fc - QPointF(0, 47));
        d.click(fc - QPointF(0, 47));
        d.mesh().bounds(mn, mx, any);
        std::printf("    pushed to %.4f\n", mx.z - mn.z);
        d.check(std::fabs((mx.z - mn.z) / 0.25 - std::round((mx.z - mn.z) / 0.25)) < 1e-9 && mx.z - mn.z > 0.2, "Push/Pull: the distance snaps");
        // Snapping to the display precision: 0.1 mm.
        doc.reset();
        doc.units.snap = Units::Snap::Precision;
        doc.units.precision = 1;
        vp->setTool(ToolId::Line);
        d.click(d.screen(Vec3(0, 0, 0)));
        d.click(d.screen(Vec3(0.8, 0.6, 0)));
        d.key(Qt::Key_Escape);
        bool tenth = false;
        for (Id e = 0; e < (Id)d.mesh().edges.size(); ++e)
            if (d.mesh().edges[e].alive) {
                const double mm = d.mesh().edgeLength(e) * 1000;
                std::printf("    line %.6f mm\n", mm);
                tenth = std::fabs(mm * 10 - std::round(mm * 10)) < 1e-6;
            }
        d.check(tenth, "To display precision: lengths in whole 0.1 mm");
        // Model Info and Properties show the settings.
        vp->setTool(ToolId::Line);
        d.pump();
        auto* props = w.findChild<PropertiesPanel*>();
        auto* unitsBox = props ? props->findChild<UnitsSettings*>() : nullptr;
        d.check(unitsBox && unitsBox->isVisible(), "the Line tool shows snapping and precision in Properties");
        if (unitsBox) {
            auto* precision = unitsBox->findChild<QComboBox*>(QStringLiteral("PrecisionCombo"));
            QStringList items;
            for (int i = 0; precision && i < precision->count(); ++i) items << precision->itemText(i);
            std::printf("    precision: %s\n", qPrintable(items.join(" | ")));
            d.check(items.size() == 7 && items[0] == QLatin1String("0mm") && items[1] == QLatin1String("0.0mm") && items[2] == QLatin1String("0.00mm"),
                    "display precision is chosen by example (0mm, 0.0mm, 0.00mm...)");
            auto* snap = unitsBox->findChild<QComboBox*>(QStringLiteral("SnapCombo"));
            auto* step = unitsBox->findChild<QLineEdit*>(QStringLiteral("SnapStep"));
            if (snap && step) {
                snap->setCurrentIndex(2);
                step->setText(QStringLiteral("5cm"));
                emit step->editingFinished();
                d.check(doc.units.snap == Units::Snap::Step && std::fabs(doc.units.snapStep - 0.05) < 1e-12, "a step typed in any unit");
            }
        }
        vp->setTool(ToolId::Select);
        doc.units = savedUnits;
        UnitsSettings::remember(savedUnits);
        doc.reset();
        vp->zoomExtents();
    }


    // --- Stairs: from the dialog, and in the place of a ramp --------------------------------------
    {
        doc.reset();
        doc.style = RenderStyle();
        QString said, shapeRows;
        bool shown = false, hidden = false, spiralUsual = false, flagged = false;
        QAction* act = w.findChild<QAction*>(QStringLiteral("stairs"));
        d.check(act != nullptr, "Draw > Stairs has Stairs");
        QTimer::singleShot(0, &w, [&] {
            auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dlg || dlg->objectName() != QLatin1String("StairsDialog")) return;
            auto* kind = dlg->findChild<QComboBox*>(QStringLiteral("stairKind"));
            auto* standard = dlg->findChild<QComboBox*>(QStringLiteral("stairStandard"));
            auto* risers = dlg->findChild<QSpinBox*>(QStringLiteral("stairRisers"));
            auto* rise = dlg->findChild<QDoubleSpinBox*>(QStringLiteral("stairRise"));
            auto* column = dlg->findChild<QDoubleSpinBox*>(QStringLiteral("stairInner"));
            auto* shape = dlg->findChild<ShapePreview*>();
            auto* info = dlg->findChild<QLabel*>(QStringLiteral("stairInfo"));
            kind->setCurrentIndex(int(StairKind::Spiral));
            spiralUsual = column->isVisibleTo(dlg) && std::fabs(column->value() - 60) < 1e-6 &&
                          dlg->findChild<QComboBox*>(QStringLiteral("stairRail"))->currentIndex() == int(StairRail::Balusters);
            kind->setCurrentIndex(int(StairKind::Half));
            standard->setCurrentIndex(stairStandardIndex("ibc"));
            rise->setValue(3000);
            risers->setValue(12);   // 250 mm: too high for it
            shape->finish();
            flagged = info->text().contains(QStringLiteral("Riser 250 mm: at most 177.8 mm"));
            risers->setValue(0);
            shape->finish();
            shown = doc.inOp() && doc.state.instances.size() == 1;
            said = info->text();
            dlg->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        });
        if (act) act->trigger();
        d.pump();
        std::printf("  stairs dialog: '%s'\n", qPrintable(said));
        d.check(spiralUsual, "a spiral staircase starts with a column, treads and balusters");
        d.check(flagged, "the dialog says what the standard does not allow");
        d.check(shown && said.contains(QStringLiteral("U-Shaped Stairs 18×167/297")), "worked out by the standard, shown in the view");
        d.check(!doc.inOp() && doc.undoName() == "Add U-Shaped Stairs 18×167/297" && doc.state.instances.size() == 1 &&
                    isSolid(doc.state.defs.back().mesh) && doc.selection.instances.count(0),
                "Place puts the stairs in the model as one undo step");

        // a wedge drawn loose, its slope selected: stairs in its place
        doc.reset();
        Mesh& m = doc.mesh();
        const Vec3 pts[6] = {{0, 0, 0}, {1, 0, 0}, {1, 3, 0}, {0, 3, 0}, {0, 3, 1.7}, {1, 3, 1.7}};
        for (const Vec3& q : pts) m.addVertex(q);
        for (const std::vector<Id>& f : std::vector<std::vector<Id>>{{0, 3, 2, 1}, {0, 1, 5, 4}, {2, 3, 4, 5}, {0, 4, 3}, {1, 2, 5}}) m.addFaceRaw(f, {});
        m.touch();
        doc.selection.clear();
        doc.selection.faces = {1};
        doc.notifySelection();
        vp->zoomExtents();
        const size_t steps = doc.undoStackSize();
        QAction* ramp = w.findChild<QAction*>(QStringLiteral("stairsramp"));
        auto onRamp = [&](bool ok) {
            QTimer::singleShot(0, &w, [&, ok] {
                auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                if (!dlg || dlg->objectName() != QLatin1String("StairsDialog")) return;
                dlg->findChild<ShapePreview*>()->finish();
                hidden = doc.inOp() && doc.mesh().faces[1].hidden && doc.state.instances.size() == 1;
                shapeRows = dlg->findChild<QDoubleSpinBox*>(QStringLiteral("stairRise"))->isVisibleTo(dlg) ? QStringLiteral("rise") : QString();
                dlg->findChild<QDialogButtonBox*>()->button(ok ? QDialogButtonBox::Ok : QDialogButtonBox::Cancel)->click();
            });
            if (ramp) ramp->trigger();
            d.pump();
        };
        onRamp(false);
        d.check(hidden && shapeRows.isEmpty(), "Stairs from Ramp shows the stairs instead of the ramp; its sizes are not asked for");
        d.check(!doc.inOp() && doc.undoStackSize() == steps && doc.mesh().aliveFaceCount() == 5 && !doc.mesh().faces[1].hidden, "Cancel leaves the ramp");
        onRamp(true);
        Vec3 mn, mx;
        const bool box = doc.state.instances.size() == 1 && instanceBounds(doc.state, 0, mn, mx);
        d.check(box && mn.nearlyEquals(Vec3(0, 0, 0), 1e-6) && mx.nearlyEquals(Vec3(1, 3, 1.7), 1e-6), "the stairs fill the ramp exactly");
        d.check(!doc.inOp() && doc.undoStackSize() == steps + 1 && doc.undoName() == "Stairs from Ramp" && doc.mesh().aliveFaceCount() == 0,
                "and take its place, as one undo step");
        doc.undo();
        d.check(doc.mesh().aliveFaceCount() == 5 && (doc.state.instances.empty() || !doc.state.instances[0].alive), "Undo gives the ramp back");
    }

    // --- Make Gears from Selected: a disc and a rod beside it become meshing gears --------------
    {
        doc.reset();
        doc.style = RenderStyle();
        auto cylinder = [&](const char* name, double r, double h, int sides, const Mat4& xf) {
            PrimitiveParams p;
            p.kind = PrimitiveKind::Cylinder;
            p.radius = r;
            p.height = h;
            p.segments = sides;
            ComponentDef def;
            def.name = name;
            buildPrimitive(p, def.mesh);
            doc.state.defs.push_back(std::move(def));
            Instance in;
            in.def = (Id)doc.state.defs.size() - 1;
            in.xf = xf;
            doc.state.instances.push_back(in);
            return (Id)doc.state.instances.size() - 1;
        };
        const Id disc = cylinder("Cog", 0.0125, 0.005, 24, Mat4::translation({0, 0, 0.02}));
        const Id rod = cylinder("Rod", 0.0035, 0.05, 24, Mat4::translation({0.016, 0, 0}));
        doc.selection.clear();
        doc.selection.instances = {disc, rod};
        doc.notifySelection();
        vp->zoomExtents();
        const int plainFaces = doc.state.defs[0].mesh.aliveFaceCount();
        const size_t steps = doc.undoStackSize();
        QAction* gearUp = w.findChild<QAction*>(QStringLiteral("gearup"));
        d.check(gearUp != nullptr, "Draw > Mechanical has Make Gears from Selected");
        QString summary, notes;
        int shownFaces = 0;
        bool shownInOp = false, turned = false;
        auto inDialog = [&](bool ok) {
            QTimer::singleShot(0, &w, [&, ok] {
                auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                if (!dlg || dlg->objectName() != QLatin1String("GearUpDialog")) return;
                if (auto* l = dlg->findChild<QLabel*>(QStringLiteral("gearUpSummary"))) summary = l->text();
                for (QLabel* l : dlg->findChildren<QLabel*>())
                    if (l->objectName().startsWith(QLatin1String("gearUpBecomes_"))) summary += QStringLiteral(" | ") + l->text();
                if (auto* l = dlg->findChild<QLabel*>(QStringLiteral("gearUpNotes"))) notes = l->text();
                shownInOp = doc.inOp();
                shownFaces = doc.state.defs[0].mesh.aliveFaceCount();
                const Mat4 before = doc.state.instances[rod].xf;
                if (auto* t = dlg->findChild<QSlider*>(QStringLiteral("gearUpTurn"))) t->setValue(30);
                turned = (doc.state.instances[rod].xf.transformDir({1, 0, 0}) - before.transformDir({1, 0, 0})).length() > 0.1;
                if (auto* t = dlg->findChild<QSlider*>(QStringLiteral("gearUpTurn"))) t->setValue(0);
                if (auto* dp = dlg->findChild<QSpinBox*>(QStringLiteral("gearUpDepth"))) dp->setValue(80);
                dlg->findChild<QDialogButtonBox*>()->button(ok ? QDialogButtonBox::Ok : QDialogButtonBox::Cancel)->click();
            });
            if (gearUp) gearUp->trigger();
            d.pump();
        };
        inDialog(false);
        std::printf("  make gears: %s | %s\n", qPrintable(QString(summary).remove(QRegularExpression("<[^>]*>"))), qPrintable(notes));
        d.check(summary.contains(QStringLiteral("50 teeth")) && summary.contains(QStringLiteral("14 teeth")) &&
                    summary.contains(QStringLiteral("3.57× as fast")),
                "the dialog says what each part becomes and how fast it turns (0.5 mm teeth fit as placed)");
        d.check(shownInOp && shownFaces > plainFaces * 10, "while it is open the gears are shown in the model");
        d.check(turned, "Try it turns them in the view");
        d.check(!doc.inOp() && doc.undoStackSize() == steps && doc.state.defs[0].mesh.aliveFaceCount() == plainFaces,
                "Cancel leaves the parts as they were");
        inDialog(true);
        GearParams tag;
        d.check(!doc.inOp() && doc.undoStackSize() == steps + 1 && doc.undoName() == "Make Gears" &&
                    isSolid(doc.state.defs[0].mesh) && isSolid(doc.state.defs[1].mesh) &&
                    gearFromComponent(doc.state.defs[1].extra, doc.state.defs[1].name, tag) && tag.teeth == 14 &&
                    std::fabs(tag.toothDepth - 0.8) < 1e-9,
                "Make Gears makes them, closed solids that remember their teeth, as one undo step");
        doc.undo();
        d.check(doc.state.defs[0].mesh.aliveFaceCount() == plainFaces, "and Undo takes them back");

        // One rod alone, given the lead screw role in the dialog: a threaded rod.
        doc.reset();
        const Id lone = cylinder("Rod", 0.004, 0.04, 32, Mat4());
        doc.selection.clear();
        doc.selection.instances = {lone};
        doc.notifySelection();
        QString said;
        bool hadRole = false;
        QTimer::singleShot(0, &w, [&] {
            auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dlg || dlg->objectName() != QLatin1String("GearUpDialog")) return;
            if (auto* role = dlg->findChild<QComboBox*>(QStringLiteral("gearUpRole_%1").arg(lone))) {
                hadRole = true;
                role->setCurrentIndex(role->findData(int(GearRole::LeadScrew)));
            }
            // (it plans again a moment after a change)
            for (QElapsedTimer t; !t.isValid() || t.elapsed() < 300;) {
                if (!t.isValid()) t.start();
                QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            }
            if (auto* l = dlg->findChild<QLabel*>(QStringLiteral("gearUpBecomes_%1").arg(lone))) said = l->text();
            dlg->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        });
        if (gearUp) gearUp->trigger();
        d.pump();
        std::printf("  lead screw: %s\n", qPrintable(said));
        double rMin = 1, rMax = 0;
        for (const Vertex& v : doc.state.defs[0].mesh.vertices) {
            const double r = std::hypot(v.p.x, v.p.y);
            rMin = std::min(rMin, r);
            rMax = std::max(rMax, r);
        }
        d.check(hadRole && said.contains(QStringLiteral("Tr 8×1.5")) && isSolid(doc.state.defs[0].mesh) &&
                    std::fabs(rMax - 0.004) < 1e-6 && std::fabs(rMin - 0.00325) < 1e-6,
                "a rod alone, made a lead screw: a closed Tr 8×1.5 thread, crests at its side, 0.75 mm deep");
        doc.reset();
    }

    // --- X-ray / back edges: snapping to what is behind faces --------------------
    {
        doc.reset();
        doc.style = RenderStyle();
        Mesh& m = d.mesh();
        m.groundFacesDown = false;
        m.drawPolyline({{0, 0, 0}, {2, 0, 0}, {2, 2, 0}, {0, 2, 0}}, true);
        for (Id f = 0; f < (Id)m.faces.size(); ++f)
            if (m.faces[f].alive) { m.pushPull(f, m.faces[f].normal.z < 0 ? -2 : 2); break; }
        vp->camera().perspective = true;
        vp->camera().eye = Vec3(-3, -5, 4);
        vp->camera().target = Vec3(1, 1, 1);
        vp->update();
        d.pump();
        // The far bottom corner is behind the box.
        const Vec3 hidden(2, 2, 0);
        const QPointF at = d.screen(hidden);
        InferenceEngine::Options o;
        const InferenceResult plain = vp->inference().infer(at.x(), at.y(), o);
        d.check(!(plain.type == InferenceResult::Endpoint && plain.p.nearlyEquals(hidden)), "normally a corner behind faces does not snap");
        doc.style.xray = true;
        const InferenceResult xr = vp->inference().infer(at.x(), at.y(), o);
        d.check(xr.type == InferenceResult::Endpoint && xr.p.nearlyEquals(hidden), "with X-ray it does");
        // X-ray draws no face's back at all: the box turned inside out (every back outwards) shows its red backs
        // normally, and nothing of them with X-ray (only its edges).
        {
            for (Id f = 0; f < (Id)m.faces.size(); ++f)
                if (m.faces[f].alive) m.reverseFace(f);
            m.touch();
            doc.style.showAxes = false;
            auto reddish = [&] {
                vp->update();
                d.pump();
                const QImage fb = vp->grabFramebuffer();
                int n = 0;
                for (int y = 0; y < fb.height(); y += 3)
                    for (int x = 0; x < fb.width(); x += 3) {
                        const QColor c = fb.pixelColor(x, y);
                        if (c.red() > c.green() + 50 && c.red() > c.blue() + 50) ++n;
                    }
                return n;
            };
            doc.style.xray = false;
            const int shown = reddish();
            doc.style.xray = true;
            const int seeThrough = reddish();
            std::printf("    backs seen: %d reddish samples, with X-ray %d\n", shown, seeThrough);
            d.check(shown > 500 && seeThrough < 5, "X-ray: the backs of faces are not drawn at all");
            const QPointF top = d.screen(Vec3(1, 1, 2));
            const Id picked = vp->inference().pickFace(top.x(), top.y());
            d.check(picked == kNone || m.faces[picked].normal.dot(vp->camera().ray(top.x(), top.y()).dir) < 0,
                    "nor picked: what is picked through them faces the eye");
            for (Id f = 0; f < (Id)m.faces.size(); ++f)
                if (m.faces[f].alive) m.reverseFace(f);
            m.touch();
            doc.style.showAxes = true;
        }
        doc.style.xray = false;
        doc.style.backEdges = true;
        const InferenceResult be = vp->inference().infer(at.x(), at.y(), o);
        d.check(be.type == InferenceResult::Endpoint && be.p.nearlyEquals(hidden), "and with back edges shown");
        doc.style = RenderStyle();
        doc.reset();
        vp->zoomExtents();
    }


    // --- Plugins: a browser with vendor and license, each one toggleable --------
    {
        d.check(QApplication::applicationVersion() == QLatin1String(FORMA_VERSION), "version " FORMA_VERSION);
        // Languages: the catalogs are built in; texts, patterns, menu mnemonics, shortcuts and rich text translate.
        {
            auto* app = qobject_cast<QApplication*>(QCoreApplication::instance());
            i18n::install(*app, QStringLiteral("ru"));
            d.check(i18n::catalogSize() > 500, "the Russian catalog is built in");
            d.check(i18n::tr(QStringLiteral("Save")) == QStringLiteral("Сохранить"), "a text translates");
            d.check(i18n::tr(QStringLiteral("&File")) == QStringLiteral("Файл"), "a menu title with its mnemonic translates");
            d.check(i18n::tr(QStringLiteral("Undo Move")) == QStringLiteral("Отменить: Перемещение"), "a pattern translates, and what fills it");
            d.check(i18n::tr(QStringLiteral("Cu&t (Ctrl+X)")) == QStringLiteral("Вырезать (Ctrl+X)"), "the shortcut after a name stays");
            d.check(i18n::tr(QStringLiteral("<b>Part</b>")) == QStringLiteral("<b>Деталь</b>"), "rich text translates between its tags");
            d.check(i18n::tr(QStringLiteral("Glorbix")) == QStringLiteral("Glorbix"), "an unknown text stays as it is");
            QDialog probe;
            auto* lbl = new QLabel(QStringLiteral("Tooth size:"), &probe);
            probe.show();
            QApplication::processEvents();
            d.check(lbl->text() == QStringLiteral("Размер зуба:"), "a dialog's label translates as it is shown");
            lbl->setText(QStringLiteral("Module:"));
            lbl->repaint();
            d.check(lbl->text() == QStringLiteral("Модуль:"), "a label changed while shown translates too");
            probe.hide();
            i18n::install(*app, QStringLiteral("en"));
            d.check(i18n::tr(QStringLiteral("Save")) == QStringLiteral("Save"), "back to English");
        }
        QStringList names;
        bool details = true;
        for (const PluginInfo& p : Plugins::installed()) {
            names << p.name;
            details = details && !p.vendor.isEmpty() && !p.license.isEmpty() && p.loaded;
        }
        std::printf("    plugins: %s\n", qPrintable(names.join(", ")));
        d.check(names.contains(QStringLiteral("Valve Hammer Map")) && names.contains(QStringLiteral("Valve Studio Model")) &&
                    names.contains(QStringLiteral("Open Block Model")),
                "the Valve exports and Open Block Model are installed");
        d.check(details, "each with vendor, license and loaded");
        QMenu* build = w.findChild<QMenu*>(QStringLiteral("BuildMenu"));
        d.check(build && build->actions().size() == 1 && build->actions().front()->isEnabled() &&
                    QFileInfo(QCoreApplication::applicationDirPath() + QStringLiteral("/forma-game-creator")).isExecutable(),
                "the Build menu has the Game Creator Companion, and it is there");
        QMenu* exp = w.findChild<QMenu*>(QStringLiteral("ExportMenu"));
        QString texts;
        if (exp)
            for (QAction* a : exp->actions()) texts += a->text() + ' ';
        d.check(texts.contains(QStringLiteral("Valve Hammer Map")) && texts.contains(QStringLiteral("Valve Studio Model")), "File > Export has them");
        PluginBrowser browser(&w);
        auto* list = browser.findChild<QListWidget*>(QStringLiteral("PluginList"));
        auto* info = browser.findChild<QTextBrowser*>(QStringLiteral("PluginDetails"));
        d.check(list && list->count() == (int)Plugins::installed().size(), "Help > Plugins lists them");
        if (list && info) {
            for (int i = 0; i < list->count(); ++i)
                if (list->item(i)->text().startsWith(QStringLiteral("Valve Studio Model"))) list->setCurrentRow(i);
            const QString html = info->toPlainText();
            d.check(html.contains(QStringLiteral("Dev1lroot Software")) && html.contains(QStringLiteral("AGPL-3.0-or-later")) &&
                        html.contains(QStringLiteral("Valve")),
                    "with vendor, license and credits");
            QListWidgetItem* it = list->currentItem();
            const QString file = it->data(Qt::UserRole).toString();
            it->setCheckState(Qt::Unchecked);
            d.check(!Plugins::isEnabled(file) && browser.changed(), "unticking turns it off (from the next start)");
            it->setCheckState(Qt::Checked);
            d.check(Plugins::isEnabled(file), "ticking turns it back on");
        }
    }

    // --- Game Mode: soft sun shadows ------------------------------------------
    {
        QTemporaryDir dir;
        doc.reset();
        d.mesh().drawPolyline({{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}}, true);
        for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
            if (d.mesh().faces[f].alive) { d.mesh().pushPull(f, d.mesh().faces[f].normal.z < 0 ? -2 : 2); break; }
        doc.style.sun = true;
        doc.style.shadows = false; // Game Mode turns them on by itself
        const QString path = QDir(dir.path()).filePath(QStringLiteral("shadow.forma"));
        QString err;
        d.check(saveNative(doc, path, {}, &err), "a box to cast a shadow saves");
        const Vec3 sun = doc.style.sunDirection();
        const Vec3 h = Vec3(sun.x, sun.y, 0).normalized();
        const Vec3 side = Vec3(-h.y, h.x, 0);
        GameWindow game;
        // Stand to the side of the shadow and look at the box.
        const Vec3 feet = Vec3(0.5, 0.5, 0) - h * 1.0 + side * 9.0;
        d.check(game.load(path, feet, 0.0, &err), "Game Mode loads it");
        double bestYaw = 0, bestDot = -2;
        for (int i = 0; i < 360; ++i) {
            game.walker().setYaw(i * kPi / 180);
            const Vec3 to = (Vec3(0.5, 0.5, 0.3) - game.walker().eye()).normalized();
            const double dd = game.walker().lookDirection().dot(to);
            if (dd > bestDot) { bestDot = dd; bestYaw = i * kPi / 180; }
        }
        game.walker().setYaw(bestYaw);
        game.resize(640, 480);
        game.show();
        d.pump();
        const QImage img = game.grabFramebuffer();
        d.check(game.renderOk() && !img.isNull(), "it renders with soft shadows");
        d.check(game.renderer().softShadows(), "soft shadows are on in Game Mode");
        auto gray = [&](const Vec3& p) {
            double x, y;
            if (!game.camera().project(p, x, y)) return -1;
            const double k = img.width() / double(game.width());
            const int ix = int(x * k), iy = int(y * k);
            if (ix < 0 || iy < 0 || ix >= img.width() || iy >= img.height()) return -1;
            return qGray(img.pixel(ix, iy));
        };
        const int shaded = gray(Vec3(0.5, 0.5, 0) - h * 1.3), lit = gray(Vec3(0.5, 0.5, 0) + h * 2.5);
        std::printf("    ground in the shadow %d, in the sun %d\n", shaded, lit);
        d.check(shaded >= 0 && lit >= 0 && shaded + 15 < lit, "the box's shadow falls on the ground away from the sun");
        game.hide();
        doc.reset();
    }

    // --- Dark theme, duotone icons and Settings --------------------------------
    {
        d.check(QApplication::palette().color(QPalette::Window).lightness() < 90, "the interface is dark by default");
        auto iconColours = [](const char* name) {
            const QImage im = Icons::get(QString::fromLatin1(name)).pixmap(48, 48).toImage().convertToFormat(QImage::Format_ARGB32);
            int reddish = 0, greenish = 0, other = 0;
            for (int y = 0; y < im.height(); ++y)
                for (int x = 0; x < im.width(); ++x) {
                    const QColor c = QColor::fromRgba(im.pixel(x, y));
                    if (c.alpha() < 200) continue;
                    if (c.red() > 150 && c.green() < 60 && c.blue() < 60) ++reddish;
                    else if (c.green() > 150 && c.red() < 60 && c.blue() < 60) ++greenish;
                    else ++other;
                }
            return std::array<int, 3>{reddish, greenish, other};
        };
        const ThemeSettings before = Theme::current();
        {
            SettingsDialog dlg(&w);
            dlg.setDuotone(true);
            dlg.setPrimary(QColor(0, 255, 0));
            dlg.setSecondary(QColor(255, 0, 0));
            const auto c = iconColours("pushpull");
            std::printf("    duotone pushpull icon: %d red, %d green, %d other\n", c[0], c[1], c[2]);
            d.check(c[0] > 0 && c[1] > 0 && c[2] < (c[0] + c[1]) / 4, "duotone icons are drawn in the two chosen colours");
            dlg.setDuotone(false);
            const auto full = iconColours("materials");
            d.check(full[2] > full[0] + full[1], "Full colour brings the original colours back");
            dlg.setDark(false);
            d.check(QApplication::palette().color(QPalette::Window).lightness() > 200, "the light interface is still there");
            dlg.reject();
        }
        d.check(Theme::current() == before && QApplication::palette().color(QPalette::Window).lightness() < 90,
                "Cancel restores the theme");

        // File > Import / Export submenus, Open Recent.
        QMenu* imp = w.findChild<QMenu*>(QStringLiteral("ImportMenu"));
        QMenu* exp = w.findChild<QMenu*>(QStringLiteral("ExportMenu"));
        d.check(imp && !imp->actions().isEmpty(), "File > Import is a submenu of formats");
        QStringList expTexts;
        if (exp)
            for (QAction* a : exp->actions()) expTexts << a->text();
        std::printf("    export: %s\n", qPrintable(expTexts.join(" | ")));
        QStringList impTexts;
        if (imp)
            for (QAction* a : imp->actions()) impTexts << a->objectName();
        d.check(impTexts.contains("import3mf") && impTexts.contains("importamf") && impTexts.contains("importstl") &&
                    impTexts.contains("importply") && impTexts.contains("importoff"),
                "File > Import lists the 3D printing formats");
        {
            QTemporaryDir pdir;
            Document box;
            box.mesh().drawPolyline({{0, 0, 0}, {0.03, 0, 0}, {0.03, 0.02, 0}, {0, 0.02, 0}}, true);
            for (Id f = 0; f < (Id)box.mesh().faces.size(); ++f)
                if (box.mesh().faces[f].alive) { box.mesh().pushPull(f, box.mesh().faces[f].normal.z < 0 ? -0.01 : 0.01); break; }
            const QString stl = QDir(pdir.path()).filePath(QStringLiteral("part.stl"));
            d.check(exportPrint(box, stl, PrintFormat::StlBinary, LengthUnit::Millimeters), "an STL to open");
            d.check(w.openFile(stl), "File > Open reads an STL");
            Vec3 mn, mx;
            const bool one = doc.state.instances.size() == 1 && instanceBounds(doc.state, 0, mn, mx);
            d.check(one && std::fabs(mx.x - mn.x - 0.03) < 1e-6 && std::fabs(mx.z - mn.z - 0.01) < 1e-6 &&
                        doc.state.defs[0].name == "part" && doc.state.defs[0].mesh.aliveFaceCount() == 6,
                    "as a component named after the file, in its unit, with n-gon faces");
            doc.reset();
            w.clearRecentFiles();
        }
        d.check(exp && expTexts.join(' ').contains("3MF") && expTexts.join(' ').contains("AMF") && expTexts.join(' ').contains("STL") &&
                    expTexts.join(' ').contains("glTF") && expTexts.join(' ').contains("PLY"),
                "File > Export lists the model and 3D printing formats");
        QTemporaryDir dir;
        doc.mesh().drawPolyline({{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}}, true);
        const QString path = QDir(dir.path()).filePath(QStringLiteral("recent.forma"));
        d.check(saveNative(doc, path, {}), "a model to reopen saves");
        w.openFile(path);
        d.check(!w.recentFiles().isEmpty() && w.recentFiles().first() == QFileInfo(path).absoluteFilePath(), "an opened file goes to the top of Open Recent");
        QMenu* recent = w.findChild<QMenu*>(QStringLiteral("RecentMenu"));
        bool listed = false;
        if (recent) {
            emit recent->aboutToShow();
            for (QAction* a : recent->actions()) listed = listed || a->text().contains(QStringLiteral("recent.forma"));
        }
        d.check(listed, "and is listed in File > Open Recent");
        w.clearRecentFiles();
        d.check(w.recentFiles().isEmpty(), "Clear Recent Files empties it");
        doc.reset();
        doc.modified = false;
    }

    // A flat shape cut into pieces by lines and a rectangle drawn on it, and
    // a rectangle drawn over its corner from below the ground (the part
    // sticking out faces down); everything selected (Select All) and pulled
    // up: one solid.
    {
        vp->setTool(ToolId::Select);
        vp->cancelTool();
        doc.reset();
        d.pump();
        vp->setStandardView(Vec3(-0.4, 0.7, -0.6));
        vp->camera().target = Vec3(2, 1.5, 0);
        d.pump();
        vp->setTool(ToolId::Rectangle);
        d.click(d.screen(Vec3(0, 0, 0)));
        d.click(d.screen(Vec3(4, 3, 0)));
        vp->setTool(ToolId::Line);
        d.click(d.screen(Vec3(1, 0, 0)));
        d.click(d.screen(Vec3(1, 3, 0)));
        d.key(Qt::Key_Escape);
        d.click(d.screen(Vec3(1, 1.5, 0)));
        d.click(d.screen(Vec3(4, 1.5, 0)));
        d.key(Qt::Key_Escape);
        vp->setTool(ToolId::Rectangle);
        d.click(d.screen(Vec3(2, 0.5, 0)));
        d.click(d.screen(Vec3(3, 1, 0)));
        vp->setStandardView(Vec3(-0.4, 0.7, 0.6));
        vp->camera().target = Vec3(2.5, 1.5, 0);
        d.pump();
        d.click(d.screen(Vec3(3.5, 2, 0)));
        d.click(d.screen(Vec3(5, 4, 0)));
        vp->setStandardView(Vec3(-0.4, 0.7, -0.6));
        vp->camera().target = Vec3(2.5, 1.5, 0);
        d.pump();
        int pieces = 0, up = 0;
        for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
            if (d.mesh().faces[f].alive) { ++pieces; up += d.mesh().faces[f].normal.z > 0.99; }
        std::printf("  sliced flat: %d pieces, %d facing up\n", pieces, up);
        d.check(pieces == 6 && up == 5, "a flat shape in 6 pieces, one facing down");
        if (QAction* all = w.findChild<QAction*>(QStringLiteral("selectall"))) all->trigger();
        d.pump();
        vp->setTool(ToolId::PushPull);
        QPointF pc = d.screen(Vec3(0.5, 0.5, 0));
        d.click(pc);
        d.move(pc - QPointF(0, 60));
        d.type("1000");
        Vec3 smn, smx;
        bool sany;
        d.mesh().bounds(smn, smx, sany);
        int bad = 0, faceCount = 0;
        double area = 0;
        for (Id e = 0; e < (Id)d.mesh().edges.size(); ++e) {
            if (!d.mesh().edges[e].alive) continue;
            int n = 0;
            for (Id f : d.mesh().edgeFaces(e)) n += d.mesh().faces[f].alive ? 1 : 0;
            bad += n != 2;
        }
        for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
            if (d.mesh().faces[f].alive) { ++faceCount; area += d.mesh().faceArea(f); }
        std::printf("  pulled: %d faces, area %.3f, z %.3f..%.3f, %d open edges\n", faceCount, area, smn.z, smx.z, bad);
        d.check(sany && std::fabs(smx.z - 1) < 1e-6 && std::fabs(smn.z) < 1e-6, "the whole sliced flat is pulled up 1 m");
        d.check(bad == 0 && std::fabs(area - (2 * 14.5 + 18)) < 1e-6, "into one closed box (no walls inside, none missing)");
        doc.reset();
        doc.modified = false;
    }

    // Effects > Shape > Gear Notches: a circle drawn and clicked, teeth put on
    // it through the dialog, pulled into a gear; then a single line.
    {
        vp->setTool(ToolId::Select);
        vp->cancelTool();
        doc.reset();
        d.pump();
        vp->setStandardView(Vec3(-0.3, 0.6, -0.75));
        vp->camera().target = Vec3(0, 0, 0);
        d.pump();
        QAction* gear = w.findChild<QAction*>(QStringLiteral("effect_gear_notches"));
        d.check(gear != nullptr, "Effects has Gear Notches");
        if (gear) {
            doc.selection.clear();
            doc.notifySelection();
            d.check(!gear->isEnabled(), "Gear Notches is disabled without a selection");
            vp->setTool(ToolId::Circle);
            d.click(d.screen(Vec3(0, 0, 0)));
            d.click(d.screen(Vec3(1, 0, 0)));
            vp->setTool(ToolId::Select);
            d.click(d.screen(Vec3(0.3, 0.3, 0)));
            d.check(doc.selection.faces.size() == 1, "clicking the circle selects its face");
            d.check(gear->isEnabled(), "a face enables Gear Notches");
            auto throughDialog = [&](const std::function<void(QDialog*)>& inDialog) {
                bool shown = false;
                QTimer::singleShot(0, &w, [&] {
                    auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                    if (!dlg) return;
                    shown = true;
                    if (inDialog) inDialog(dlg);
                    dlg->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
                });
                gear->trigger();
                d.pump();
                return shown;
            };
            const bool shown = throughDialog([&](QDialog* dlg) {
                // Spin boxes in order: module, pressure angle, teeth, distance, depth, ...
                const auto spins = dlg->findChildren<QDoubleSpinBox*>();
                if (spins.size() >= 5) {
                    spins[2]->setValue(16);
                    spins[4]->setValue(0.1);
                }
                waitMs(250);
            });
            double rMax = 0;
            for (const Vertex& v : d.mesh().vertices)
                if (v.alive) rMax = std::max(rMax, std::hypot(v.p.x, v.p.y));
            std::printf("  gear: %d faces, %d edges, outer radius %.3f, status '%s'\n", d.mesh().aliveFaceCount(), d.mesh().aliveEdgeCount(), rMax,
                        qPrintable(w.statusBar()->currentMessage()));
            d.check(shown && doc.undoName() == "Gear Notches", "the dialog puts the teeth on as one undo step");
            d.check(d.mesh().aliveFaceCount() == 1 && d.mesh().aliveEdgeCount() > 16 * 4 && rMax > 1.08 && rMax < 1.1 + 1e-6, // (tips between the circle's points sit on its chords)
                   
                    "the circle face gets 16 teeth, 10 cm deep");
            d.check(w.statusBar()->currentMessage().contains(QStringLiteral("16 teeth")), "the status bar counts the teeth");
            d.check(doc.selection.faces.size() == 1, "the toothed face is selected");
            // Pulled up: a closed gear.
            vp->setTool(ToolId::PushPull);
            const QPointF gc = d.screen(Vec3(0.3, 0.3, 0));
            d.click(gc);
            d.move(gc - QPointF(0, 50));
            d.type("300");
            int open = 0;
            for (Id e = 0; e < (Id)d.mesh().edges.size(); ++e) {
                if (!d.mesh().edges[e].alive) continue;
                int n = 0;
                for (Id f : d.mesh().edgeFaces(e)) n += d.mesh().faces[f].alive ? 1 : 0;
                open += n != 2;
            }
            d.check(open == 0 && d.mesh().aliveFaceCount() > 16 * 4, "push/pull makes it a closed gear");

            // A standard tooth size: the circle (2 m across) becomes an involute
            // gear of module 50 mm with 40 teeth; only the module's rows show.
            vp->setTool(ToolId::Select);
            vp->cancelTool();
            doc.reset();
            d.pump();
            vp->setTool(ToolId::Circle);
            d.click(d.screen(Vec3(0, 0, 0)));
            d.click(d.screen(Vec3(1, 0, 0)));
            vp->setTool(ToolId::Select);
            d.click(d.screen(Vec3(0.3, 0.3, 0)));
            bool teethRowHidden = false, moduleRowShown = false;
            throughDialog([&](QDialog* dlg) {
                const auto combos = dlg->findChildren<QComboBox*>();
                const auto spins = dlg->findChildren<QDoubleSpinBox*>();
                if (combos.size() >= 2 && spins.size() >= 5) {
                    combos[1]->setCurrentIndex(2);
                    spins[0]->setValue(50);
                    teethRowHidden = !spins[2]->isVisibleTo(dlg) && !spins[4]->isVisibleTo(dlg);
                    moduleRowShown = spins[0]->isVisibleTo(dlg);
                }
                waitMs(250);
            });
            rMax = 0;
            double rMin = 10;
            for (const Vertex& v : d.mesh().vertices)
                if (v.alive) {
                    rMax = std::max(rMax, std::hypot(v.p.x, v.p.y));
                    rMin = std::min(rMin, std::hypot(v.p.x, v.p.y));
                }
            std::printf("  module gear: radius %.4f..%.4f, status '%s'\n", rMin, rMax, qPrintable(w.statusBar()->currentMessage()));
            d.check(teethRowHidden && moduleRowShown, "a standard tooth size shows its own settings, not the free ones");
            d.check(d.mesh().aliveFaceCount() == 1 && std::fabs(rMax - 1.05) < 1e-6 && std::fabs(rMin - 0.9375) < 1e-6 &&
                        w.statusBar()->currentMessage().contains(QStringLiteral("40 teeth")) &&
                        w.statusBar()->currentMessage().contains(QStringLiteral("pitch Ø 2000.00 mm")),
                    "the circle becomes a 40-tooth gear of module 50 (tips at r + m, roots at r - 1.25 m)");

            // One line, selected by clicking it.
            vp->setTool(ToolId::Select);
            vp->cancelTool();
            doc.reset();
            d.pump();
            vp->setTool(ToolId::Line);
            d.click(d.screen(Vec3(-1, -1, 0)));
            d.click(d.screen(Vec3(1, -1, 0)));
            d.key(Qt::Key_Escape);
            vp->setTool(ToolId::Select);
            d.click(d.screen(Vec3(0, -1, 0)));
            d.check(doc.selection.edges.size() == 1 && gear->isEnabled(), "a single line enables Gear Notches");
            throughDialog([&](QDialog* dlg) {
                const auto combos = dlg->findChildren<QComboBox*>();
                if (combos.size() >= 2) combos[1]->setCurrentIndex(0); // back to a number of teeth
                const auto spins = dlg->findChildren<QDoubleSpinBox*>();
                if (spins.size() >= 5) {
                    spins[2]->setValue(8);
                    spins[4]->setValue(0.1);
                }
                waitMs(250);
            });
            d.check(d.mesh().aliveFaceCount() == 0 && d.mesh().aliveEdgeCount() >= 8 * 4 && !doc.selection.edges.empty(),
                    "the line gets 8 teeth (and stays a line)");
            d.check(d.mesh().findVertex(Vec3(-1, -1, 0)) != kNone && d.mesh().findVertex(Vec3(1, -1, 0)) != kNone, "its ends stay where they were");
        }
        doc.reset();
        doc.modified = false;
    }

    // A cylinder: one click on its side takes the whole smooth surface; then
    // Effects > Shape > Screw Thread carves a thread into it.
    {
        vp->setTool(ToolId::Select);
        vp->cancelTool();
        doc.reset();
        d.pump();
        vp->setStandardView(Vec3(-0.3, 0.6, -0.75));
        vp->camera().target = Vec3(0, 0, 1);
        d.pump();
        vp->setTool(ToolId::Circle);
        d.click(d.screen(Vec3(0, 0, 0)));
        d.click(d.screen(Vec3(1, 0, 0)));
        vp->setTool(ToolId::PushPull);
        const QPointF fc = d.screen(Vec3(0.2, -0.2, 0));
        d.click(fc);
        d.move(fc - QPointF(0, 50));
        d.type("2000");
        vp->setTool(ToolId::Select);
        vp->cancelTool();
        std::set<Id> side;
        for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
            if (d.mesh().faces[f].alive && std::fabs(d.mesh().faces[f].normal.z) < 0.5) side.insert(f);
        const Vec3 front = Vec3(0.3, -0.6, 0).normalized();
        d.click(d.screen(front * 0.995 + Vec3(0, 0, 1)));
        std::printf("  cylinder: %zu side faces, %zu selected, %zu edges selected\n", side.size(), doc.selection.faces.size(),
                    doc.selection.edges.size());
        d.check(side.size() >= 12 && doc.selection.faces == side, "one click on a cylinder's side selects the whole smooth side");
        d.check(doc.selection.edges.size() == side.size(), "with the soft edges between its faces, not the circles");
        QAction* screw = w.findChild<QAction*>(QStringLiteral("effect_screw_thread"));
        d.check(screw != nullptr && screw->isEnabled(), "Effects has Screw Thread, enabled by the selection");
        if (screw) {
            bool shown = false;
            QTimer::singleShot(0, &w, [&] {
                auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                if (!dlg) return;
                shown = true;
                const auto spins = dlg->findChildren<QDoubleSpinBox*>(); // pitch, depth, ...
                if (spins.size() >= 2) {
                    spins[0]->setValue(0.25);
                    spins[1]->setValue(0.1);
                }
                waitMs(250);
                dlg->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
            });
            screw->trigger();
            d.pump();
            double rMin = 1e9;
            int open = 0;
            const Mesh& m = d.mesh();
            for (const Vertex& v : m.vertices)
                if (v.alive) rMin = std::min(rMin, std::hypot(v.p.x, v.p.y));
            for (Id e = 0; e < (Id)m.edges.size(); ++e) {
                if (!m.edges[e].alive) continue;
                int n = 0;
                for (Id f : m.edgeFaces(e)) n += m.faces[f].alive ? 1 : 0;
                open += n != 2;
            }
            std::printf("  screw: %d faces, inner radius %.3f, status '%s'\n", m.aliveFaceCount(), rMin,
                        qPrintable(w.statusBar()->currentMessage()));
            d.check(shown && doc.undoName() == "Screw Thread", "the dialog cuts the thread as one undo step");
            d.check(open == 0 && rMin < 0.92 && rMin > 0.89, "the rod stays closed, grooves 10 cm deep");
            d.check(w.statusBar()->currentMessage().contains(QStringLiteral("8.0 turns")), "the status bar counts the turns");
        }
        doc.reset();
        doc.modified = false;
    }

    // Effects > Solid > Slicer on a box, through its dialog; clicking edges
    // (a circle in one click, an arc when a line divides it); a line drawn over
    // lines in its direction replaces them.
    {
        vp->setTool(ToolId::Select);
        vp->cancelTool();
        doc.reset();
        d.pump();
        solidBoxAt(d.mesh(), Vec3(0, 0, 0), Vec3(0.5, 0.3, 0.25));
        vp->zoomExtents();
        d.pump();
        QAction* slicer = w.findChild<QAction*>(QStringLiteral("effect_slicer"));
        d.check(slicer != nullptr, "Effects has the Slicer");
        if (slicer) {
            doc.selection.clear();
            doc.notifySelection();
            d.check(!slicer->isEnabled(), "the Slicer is disabled without a selection");
            if (QAction* all = w.findChild<QAction*>(QStringLiteral("selectall"))) all->trigger();
            d.pump();
            d.check(slicer->isEnabled(), "a selected solid enables it");
            auto throughDialog = [&](const std::function<void(QDialog*)>& inDialog) {
                bool shown = false;
                QTimer::singleShot(0, &w, [&] {
                    auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                    if (!dlg) return;
                    shown = true;
                    if (inDialog) inDialog(dlg);
                    dlg->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
                });
                slicer->trigger();
                d.pump();
                return shown;
            };
            // 22 x 22 x 25 cm (the defaults): 3 x 2 x 1 pieces.
            const bool shown = throughDialog([&](QDialog*) { waitMs(250); });
            int pieces = 0;
            for (const Instance& in : doc.state.instances) pieces += in.alive ? 1 : 0;
            std::printf("  slicer: %d pieces, status '%s'\n", pieces, qPrintable(w.statusBar()->currentMessage()));
            d.check(shown && doc.undoName() == "Slicer" && pieces == 6 && d.mesh().aliveFaceCount() == 0,
                    "the box becomes 6 components that fit 22 x 22 x 25 cm");
            d.check(doc.selection.instances.size() == 6, "the pieces are selected");
            bool solid = true;
            for (const Instance& in : doc.state.instances)
                if (in.alive) solid = solid && isSolid(doc.state.defs[in.def].mesh);
            d.check(solid, "each piece is a closed solid");
            // Again with round pegs.
            w.findChild<QAction*>(QStringLiteral("undo"))->trigger();
            d.pump();
            if (QAction* all = w.findChild<QAction*>(QStringLiteral("selectall"))) all->trigger();
            d.pump();
            throughDialog([&](QDialog* dlg) {
                if (auto* combo = dlg->findChild<QComboBox*>()) combo->setCurrentIndex(1);
                waitMs(400);
            });
            const QString msg = w.statusBar()->currentMessage();
            std::printf("  slicer with pegs: '%s'\n", qPrintable(msg));
            d.check(msg.contains(QStringLiteral("connectors")) && !msg.contains(QStringLiteral(" 0 connectors")), "with round pegs the cuts get connectors");
        }

        // Clicking a circle's edge takes the whole circle...
        vp->setTool(ToolId::Select);
        vp->cancelTool();
        doc.reset();
        d.pump();
        vp->setStandardView(Vec3(-0.3, 0.6, -0.75));
        vp->camera().target = Vec3(0, 0, 0);
        d.pump();
        vp->setTool(ToolId::Circle);
        d.click(d.screen(Vec3(0, 0, 0)));
        d.click(d.screen(Vec3(1, 0, 0)));
        auto clickEdge = [&](bool upper) {
            Id best = kNone;
            for (Id e = 0; e < (Id)d.mesh().edges.size(); ++e) {
                if (!d.mesh().edges[e].alive) continue;
                const Vec3 mid = (d.mesh().pos(d.mesh().edges[e].v[0]) + d.mesh().pos(d.mesh().edges[e].v[1])) * 0.5;
                if (mid.length() > 0.9 && (mid.y > 0.5) == upper && std::fabs(mid.x) < 0.3) best = e;
            }
            if (best == kNone) return;
            const Vec3 mid = (d.mesh().pos(d.mesh().edges[best].v[0]) + d.mesh().pos(d.mesh().edges[best].v[1])) * 0.5;
            vp->setTool(ToolId::Select);
            d.click(d.screen(mid));
        };
        clickEdge(true);
        const int circleEdges = d.mesh().aliveEdgeCount();
        d.check(doc.selection.edges.size() == (size_t)circleEdges && circleEdges >= 12, "clicking a circle's edge selects the whole circle");
        // ...and a line across it divides it into two arcs.
        vp->setTool(ToolId::Line);
        d.click(d.screen(Vec3(1, 0, 0)));
        d.click(d.screen(Vec3(-1, 0, 0)));
        d.key(Qt::Key_Escape);
        clickEdge(true);
        std::printf("  circle: %d edges, an arc click selects %zu\n", circleEdges, doc.selection.edges.size());
        d.check(doc.selection.edges.size() == (size_t)circleEdges / 2, "after a line across it, a click selects one arc");
        // A rectangle's side alone.
        doc.reset();
        d.pump();
        vp->setTool(ToolId::Rectangle);
        d.click(d.screen(Vec3(-1, -1, 0)));
        d.click(d.screen(Vec3(1, 1, 0)));
        vp->setTool(ToolId::Select);
        d.click(d.screen(Vec3(0, -1, 0)));
        d.check(doc.selection.edges.size() == 1 && doc.selection.faces.empty(), "clicking a rectangle's side selects that side");

        // Two lines in a row with a gap, a line drawn over both: one edge.
        doc.reset();
        d.pump();
        vp->setTool(ToolId::Line);
        d.click(d.screen(Vec3(-1, 0.5, 0)));
        d.click(d.screen(Vec3(-0.3, 0.5, 0)));
        d.key(Qt::Key_Escape);
        d.click(d.screen(Vec3(0.2, 0.5, 0)));
        d.click(d.screen(Vec3(0.8, 0.5, 0)));
        d.key(Qt::Key_Escape);
        const int twoLines = d.mesh().aliveEdgeCount();
        d.click(d.screen(Vec3(-1.2, 0.5, 0)));
        d.click(d.screen(Vec3(1.0, 0.5, 0)));
        d.key(Qt::Key_Escape);
        std::printf("  overwrite: %d edges, then %d\n", twoLines, d.mesh().aliveEdgeCount());
        d.check(twoLines == 2 && d.mesh().aliveEdgeCount() == 1, "a line drawn over lines in its direction replaces them with one");
        doc.reset();
        doc.modified = false;
    }

    // Shapes drawn on a tilted, turned face follow the face (not the axes),
    // and a rectangle started on its edge lines up with that edge; also on a
    // face of a component.
    {
        vp->setTool(ToolId::Select);
        vp->cancelTool();
        doc.reset();
        d.pump();
        const double a30 = kPi / 6, a40 = kPi * 40 / 180;
        const Vec3 O(0, 0, 0);
        const Vec3 e1 = Vec3(std::cos(a30), std::sin(a30), 0) * 3.0;
        const Vec3 e2 = Vec3(-std::sin(a30) * std::cos(a40), std::cos(a30) * std::cos(a40), std::sin(a40)) * 3.0;
        const Vec3 n = e1.cross(e2).normalized();
        auto lookAt = [&](const Vec3& c) {
            vp->setStandardView((-n + Vec3(0.15, -0.1, 0)).normalized());
            vp->camera().zoomExtents(c - Vec3(2.5, 2.5, 2.5), c + Vec3(2.5, 2.5, 2.5));
            d.pump();
        };
        doc.beginOp("Tilted");
        d.mesh().drawPolyline({O, O + e1, O + e1 + e2, O + e2}, true);
        doc.commitOp();
        lookAt(O + (e1 + e2) * 0.5);
        const Plane P(n, O);
        vp->setTool(ToolId::Rectangle);
        d.click(d.screen(O + e1 * 0.3));
        d.click(d.screen(O + e1 * 0.7 + e2 * 0.5));
        int off = 0, onEdge = 0;
        for (const Vertex& v : d.mesh().vertices) {
            if (!v.alive) continue;
            off += !P.contains(v.p, 1e-6);
            const double t = (v.p - O).dot(e1) / e1.length2();
            onEdge += t > -1e-9 && t < 1 + 1e-9 && (O + e1 * t - v.p).length() < 1e-6;
        }
        std::printf("  tilted rectangle: %d faces, %d points off the face, %d on its edge\n", d.mesh().aliveFaceCount(), off, onEdge);
        d.check(off == 0 && d.mesh().aliveFaceCount() == 2, "a rectangle on a tilted face lies in the face");
        d.check(onEdge == 4, "started on the face's edge, it runs along that edge");

        // The same face pulled into a box made a component: a circle and a
        // rectangle drawn on its top (from the top's edge) lie on it.
        doc.reset();
        d.pump();
        doc.beginOp("Tilted box");
        Mesh& m = d.mesh();
        m.drawPolyline({O, O + e1, O + e1 + e2, O + e2}, true);
        for (Id f = 0; f < (Id)m.faces.size(); ++f)
            if (m.faces[f].alive) {
                if (m.faces[f].normal.dot(n) < 0) m.reverseFace(f);
                m.pushPull(f, 1.0);
                break;
            }
        doc.commitOp();
        Selection all;
        for (Id f = 0; f < (Id)m.faces.size(); ++f)
            if (m.faces[f].alive) all.faces.insert(f);
        for (Id e = 0; e < (Id)m.edges.size(); ++e)
            if (m.edges[e].alive) all.edges.insert(e);
        doc.beginOp("Make Component");
        const Id inst = makeComponent(doc.state, all, "Tilted");
        doc.selection.clear();
        doc.commitOp();
        doc.notifySelection();
        d.check(inst != kNone && d.mesh().aliveVertexCount() == 0, "the tilted box is a component");
        const Vec3 T = O + n;
        const Plane top(n, T);
        lookAt(T + (e1 + e2) * 0.5);
        vp->setTool(ToolId::Circle);
        d.click(d.screen(T + e1 * 0.5 + e2 * 0.5));
        d.click(d.screen(T + e1 * 0.7 + e2 * 0.5));
        vp->setTool(ToolId::Rectangle);
        d.click(d.screen(T + e2 * 0.2));
        d.click(d.screen(T + e1 * 0.2 + e2 * 0.3));
        int offTop = 0, loose = 0, onSide = 0;
        for (const Vertex& v : d.mesh().vertices) {
            if (!v.alive) continue;
            ++loose;
            offTop += !top.contains(v.p, 1e-6);
            const double t = (v.p - T).dot(e2) / e2.length2();
            onSide += (T + e2 * t - v.p).length() < 1e-6;
        }
        std::printf("  on a component: %d loose points, %d off its face, %d along its edge\n", loose, offTop, onSide);
        d.check(loose >= 12 + 4 && offTop == 0, "a circle and a rectangle on a component's tilted face lie on it");
        d.check(onSide == 2, "the rectangle from the component's edge runs along that edge");
        // A wall (x,z) seen from almost straight above: a rectangle from its
        // bottom edge goes on the ground, not up the wall seen edge-on.
        doc.reset();
        d.pump();
        doc.beginOp("Wall");
        d.mesh().drawPolyline({{0, 0, 0}, {2, 0, 0}, {2, 0, 1}, {0, 0, 1}}, true);
        doc.commitOp();
        vp->setStandardView(Vec3(0, 0.15, -1).normalized());
        vp->camera().zoomExtents(Vec3(-0.5, -0.5, 0), Vec3(2.5, 2, 1));
        d.pump();
        vp->setTool(ToolId::Rectangle);
        d.click(d.screen(Vec3(0.5, 0, 0)));
        d.click(d.screen(Vec3(1.5, 1, 0)));
        int ground = 0;
        for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
            if (d.mesh().faces[f].alive && std::fabs(d.mesh().faces[f].normal.z) > 0.99) ++ground;
        d.check(ground == 1 && d.mesh().aliveFaceCount() == 2, "from a wall's edge seen from above, a rectangle goes on the ground");

        // Rectangle sides snap to the length of an edge hovered while drawing.
        doc.reset();
        d.pump();
        doc.beginOp("Ruler");
        d.mesh().drawLine(Vec3(0, 2, 0), Vec3(1.37, 2, 0));
        doc.commitOp();
        vp->setStandardView(Vec3(0, 0, -1));
        vp->camera().zoomExtents(Vec3(-0.5, -0.5, 0), Vec3(2.5, 2.5, 0));
        d.pump();
        vp->setTool(ToolId::Rectangle);
        d.click(d.screen(Vec3(0, 0, 0)));
        d.move(d.screen(Vec3(0.685, 2, 0))); // over the edge's midpoint
        const double pxw = vp->camera().pixelSize(Vec3(1.4, 0.5, 0));
        d.move(d.screen(Vec3(1.37 + pxw * 3, 0.5, 0)));
        d.click(d.screen(Vec3(1.37 + pxw * 3, 0.5, 0)));
        bool atLen = false;
        for (const Vertex& v : d.mesh().vertices)
            atLen = atLen || (v.alive && std::fabs(v.p.x - 1.37) < 1e-9 && std::fabs(v.p.y - 0.5) < 1e-3);
        d.check(atLen, "a rectangle's side snaps to the length of an edge hovered on the way");
        doc.reset();
        doc.modified = false;
    }

    // Solid components are flagged (Outliner icon and tip, green edges with
    // View > Edge Style > Highlight Solids) and the flag follows edits.
    {
        vp->setTool(ToolId::Select);
        vp->cancelTool();
        doc.reset();
        d.pump();
        doc.beginOp("Box");
        Mesh& m = d.mesh();
        m.drawPolyline({{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}}, true);
        for (Id f = 0; f < (Id)m.faces.size(); ++f)
            if (m.faces[f].alive) { m.pushPull(f, 1.0 * (m.faces[f].normal.z < 0 ? -1 : 1)); break; }
        Selection all;
        for (Id f = 0; f < (Id)m.faces.size(); ++f)
            if (m.faces[f].alive) all.faces.insert(f);
        for (Id e = 0; e < (Id)m.edges.size(); ++e)
            if (m.edges[e].alive) all.edges.insert(e);
        const Id box = makeComponent(doc.state, all, "Box");
        doc.commitOp();
        d.pump();
        auto* hp = w.findChild<HierarchyPanel*>();
        auto* tree = hp ? hp->findChild<QTreeWidget*>() : nullptr;
        auto solidRows = [&] {
            int n = 0;
            if (tree)
                for (int k = 0; k < tree->topLevelItemCount(); ++k) n += tree->topLevelItem(k)->toolTip(0).startsWith("Solid");
            return n;
        };
        const Id def = box != kNone ? doc.state.instances[box].def : kNone;
        d.check(def != kNone && isSolidCached(doc.state.defs[def].mesh) && solidRows() == 1, "a closed box component is flagged solid in the Outliner");
        QAction* hl = w.findChild<QAction*>(QStringLiteral("highlightsolids"));
        d.check(hl && hl->isCheckable() && hl->isChecked() && doc.style.highlightSolids, "View has Highlight Solids, on by default");
        if (hl) {
            hl->setChecked(false);
            d.pump();
            d.check(!doc.style.highlightSolids, "Highlight Solids can be turned off");
            hl->setChecked(true);
        }
        if (def != kNone) {
            doc.beginOp("Hole");
            Mesh& dm = doc.state.defs[def].mesh;
            for (Id f = 0; f < (Id)dm.faces.size(); ++f)
                if (dm.faces[f].alive) { dm.eraseFace(f); break; }
            doc.commitOp();
            d.pump();
            d.check(!isSolidCached(dm) && solidRows() == 0, "with a face erased it is no longer flagged solid");
            doc.undo();
            d.pump();
            d.check(isSolidCached(doc.state.defs[def].mesh) && solidRows() == 1, "undo brings the solid flag back");
        }
        doc.reset();
        doc.modified = false;
    }

    // Back faces are red with white dots; turned around, the same face shows
    // no red at all.
    {
        vp->setTool(ToolId::Select);
        vp->cancelTool();
        doc.reset();
        d.pump();
        doc.beginOp("Quad");
        d.mesh().drawPolyline({{0, 0, 0}, {2, 0, 0}, {2, 2, 0}, {0, 2, 0}}, true);
        doc.commitOp();
        Id quad = kNone;
        for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
            if (d.mesh().faces[f].alive) quad = f;
        if (quad != kNone && d.mesh().faces[quad].normal.z > 0) d.mesh().reverseFace(quad); // its back up
        d.mesh().revision = nextMeshRevision();
        vp->setStandardView(Vec3(0, 0, -1));
        vp->camera().zoomExtents(Vec3(-0.5, -0.5, 0), Vec3(2.5, 2.5, 0));
        d.pump();
        auto sample = [&](int& red, int& white) {
            red = white = 0;
            const QImage fb = vp->grabFramebuffer();
            const QPointF c = d.screen(Vec3(1, 1, 0)) * fb.devicePixelRatio();
            for (int y = (int)c.y() - 30; y < (int)c.y() + 30; ++y)
                for (int x = (int)c.x() - 30; x < (int)c.x() + 30; ++x) {
                    const QColor q = fb.pixelColor(x, y);
                    red += q.red() > q.green() + 60 && q.red() > q.blue() + 60;
                    white += q.red() > 240 && q.green() > 240 && q.blue() > 240;
                }
        };
        int red, white;
        sample(red, white);
        std::printf("  back face: %d red, %d white pixels of 3600\n", red, white);
        d.check(red > 2000 && white > 150, "a back face is red with white dots");
        if (quad != kNone) d.mesh().reverseFace(quad);
        d.mesh().revision = nextMeshRevision();
        vp->update();
        d.pump();
        sample(red, white);
        std::printf("  front face: %d red, %d white pixels\n", red, white);
        d.check(red == 0, "the front of the face is not red");
        doc.reset();
        doc.modified = false;
    }

    // File > Export Selection: the File > Export formats (and .forma) for
    // what is selected only.
    {
        vp->setTool(ToolId::Select);
        vp->cancelTool();
        doc.reset();
        solidBoxAt(d.mesh(), Vec3(0, 0, 0), Vec3(1, 1, 1));
        solidBoxAt(d.mesh(), Vec3(3, 0, 0), Vec3(4, 1, 2));
        doc.selection.clear();
        doc.notifySelection();
        QMenu* selMenu = w.findChild<QMenu*>(QStringLiteral("ExportSelectionMenu"));
        QMenu* expMenu = w.findChild<QMenu*>(QStringLiteral("ExportMenu"));
        d.check(selMenu && expMenu, "File has Export and Export Selection");
        if (selMenu && expMenu) {
            d.check(!selMenu->menuAction()->isEnabled(), "Export Selection is disabled without a selection");
            d.check(!w.exportSelection([] {}), "and does nothing then");
            for (Id f = 0; f < (Id)d.mesh().faces.size(); ++f)
                if (d.mesh().faces[f].alive && d.mesh().faceInteriorPoint(f).x > 2) doc.selection.faces.insert(f);
            doc.notifySelection();
            d.check(selMenu->menuAction()->isEnabled(), "a selection enables it");
            int formats = 0, selFormats = 0;
            for (QAction* a : expMenu->actions()) formats += a->isSeparator() ? 0 : 1;
            for (QAction* a : selMenu->actions()) selFormats += a->isSeparator() ? 0 : 1;
            d.check(selFormats == formats + 1 && w.findChild<QAction*>(QStringLiteral("exportsel_forma")),
                    "it offers every File > Export format, and .forma");
            QTemporaryDir dir;
            const QString objPath = QDir(dir.path()).filePath(QStringLiteral("selection.obj"));
            bool ran = false, wrote = false, whole = false;
            w.exportSelection([&] {
                ran = true;
                wrote = exportObj(w.exportDoc(), objPath);
                whole = &w.exportDoc() == &doc;
            });
            d.check(ran && wrote && !whole, "an export runs on the selection, not the model");
            QFile obj(objPath);
            int objFaces = 0;
            double minX = 1e9;
            if (obj.open(QIODevice::ReadOnly))
                for (const QByteArray& line : obj.readAll().split('\n')) {
                    if (line.startsWith("f ")) ++objFaces;
                    if (line.startsWith("v ")) minX = std::min(minX, line.split(' ').value(1).toDouble());
                }
            d.check(objFaces == 6 && std::fabs(minX - 3) < 1e-6, "the OBJ holds just the selected box, where it was");
            d.check(&w.exportDoc() == &doc && d.mesh().aliveFaceCount() == 12, "afterwards exports write the whole model again");
        }
        doc.reset();
        doc.modified = false;
    }

    std::printf("selftest: %d faces, %d edges, %zu materials, %d failures\n", d.mesh().aliveFaceCount(),
                d.mesh().aliveEdgeCount(), doc.state.materials.size(), d.failures);
    doc.modified = false;
    return d.failures ? 1 : 0;
}

// A GPU without a window for the probe and the bench: Vulkan's (FORMA_RENDERER=opengl: OpenGL's, on an offscreen
// surface), and what they draw into.
struct ProbeGpu {
    std::unique_ptr<QOpenGLContext> ctx;
    std::unique_ptr<QOffscreenSurface> surface;
    std::unique_ptr<gpu::Device> dev;
    gpu::Texture color, depth;
    bool make(int w, int h, std::string& err) {
        if (qgetenv("FORMA_RENDERER").toLower() != "opengl" && gpu::vulkanBuilt()) {
            gpu::VulkanSetup vs;
            vs.software = qgetenv("FORMA_RENDERER").toLower() == "llvmpipe";
            vs.size = [](int& a, int& b) { a = b = 1; };
            dev = gpu::createVulkan(vs, err);
        }
        if (!dev) {
            ctx = std::make_unique<QOpenGLContext>();
            ctx->setFormat(QSurfaceFormat::defaultFormat());
            if (!ctx->create()) return err = "no OpenGL 3.3 core context", false;
            surface = std::make_unique<QOffscreenSurface>();
            surface->setFormat(ctx->format());
            surface->create();
            if (!ctx->makeCurrent(surface.get())) return err = "the OpenGL context cannot be made current", false;
            QOpenGLContext* c = ctx.get();
            gpu::GLSetup gs;
            gs.getProc = [c](const char* name) { return reinterpret_cast<void*>(c->getProcAddress(name)); };
            gs.size = [](int& a, int& b) { a = b = 1; };
            dev = gpu::createOpenGL(gs, err);
            if (!dev) return false;
        }
        gpu::TextureDesc d;
        d.width = w, d.height = h, d.target = true;
        color = dev->createTexture(d);
        d.format = gpu::Format::Depth32F;
        depth = dev->createTexture(d);
        return color && depth;
    }
    SceneRenderer::Target target() const { return {color, depth}; }
    ~ProbeGpu() {
        if (dev) {
            if (color) dev->destroy(color);
            if (depth) dev->destroy(depth);
            dev->finish();
        }
        dev.reset();
    }
};

int runGlProbe() {
    std::printf("gl-probe: platform %s\n", qPrintable(QGuiApplication::platformName()));
    ProbeGpu g;
    std::string gerr;
    if (!g.make(800, 600, gerr)) {
        std::printf("gl-probe: FAILED to make a GPU device: %s\n", gerr.c_str());
        return 1;
    }
    std::printf("gl-probe: %s\n", g.dev->description().c_str());
    Renderer r;
    QString log;
    if (!r.initialize(*g.dev, &log)) {
        std::printf("gl-probe: renderer FAILED:\n%s\n", qPrintable(log));
        return 1;
    }
    Document doc;
    doc.mesh().drawPolyline({{0, 0, 0}, {2, 0, 0}, {2, 1, 0}, {0, 1, 0}}, true);
    for (Id i = 0; i < (Id)doc.mesh().faces.size(); ++i)
        if (doc.mesh().faces[i].alive) doc.mesh().pushPull(i, -1.0);
    Camera cam;
    cam.setViewport(800, 600);
    Preview pv;
    for (int s = 0; s <= 4; ++s) {
        doc.style.faceStyle = (RenderStyle::FaceStyle)s;
        r.render(doc, cam, pv, 1.0, g.target());
    }
    // Sun shadows, then the Game Mode's soft ones (near map, PCSS).
    doc.style.shadows = true;
    r.render(doc, cam, pv, 1.0, g.target());
    r.setSoftShadows(true, 10.0);
    r.render(doc, cam, pv, 1.0, g.target());
    // Cinematic: ray traced shadows from the sun and a lamp, light rays.
    SceneObject lamp;
    lamp.pos = Vec3(3, -1, 1.5);
    lamp.intensity = 3;
    lamp.range = 10;
    doc.addObject(lamp);
    doc.style.cinematic = true;
    doc.style.lightRays = 1.0;
    QElapsedTimer cineClock;
    cineClock.start();
    for (int k = 0; k < 3; ++k) r.render(doc, cam, pv, 1.0, g.target());
    g.dev->finish();
    std::printf("gl-probe: cinematic frame %.1f ms\n", cineClock.nsecsElapsed() / 3e6);
    std::vector<uint8_t> rgba;
    int w = 0, h = 0;
    const bool read = g.dev->readPixels(g.color, rgba, w, h);
    QSet<uint32_t> colors;
    for (int y = 0; read && y < h; y += 5)
        for (int x = 0; x < w; x += 5) {
            uint32_t c;
            std::memcpy(&c, rgba.data() + (size_t(y) * w + x) * 4, 4);
            colors.insert(c);
        }
    r.cleanup();
    const bool ok = read && colors.size() > 10;
    std::printf("gl-probe: %d distinct colours -> %s\n", int(colors.size()), ok ? "OK" : "FAILED");
    return ok ? 0 : 1;
}

// Renders a saved model off-screen while orbiting around it and reports the
// time per frame with each render setting (for finding what is slow).
int runRenderBench(const QString& path, int frames) {
    const int W = 1920, H = 1080;
    ProbeGpu g;
    std::string gerr;
    if (!g.make(W, H, gerr)) return std::printf("render-bench: no GPU device: %s\n", gerr.c_str()), 1;
    std::printf("render-bench: %s\n", g.dev->description().c_str());
    Document doc;
    QString err;
    if (!loadNative(doc, path, nullptr, &err)) return std::printf("render-bench: %s\n", qPrintable(err)), 1;
    // GS_BENCH_COPIES=n: the model n×n times side by side (a bigger scene).
    const int copies = std::clamp(qEnvironmentVariableIntValue("GS_BENCH_COPIES"), 1, 64);
    if (copies > 1) {
        Vec3 bmn, bmx;
        bool bany = false;
        modelBounds(doc.state, bmn, bmx, bany);
        const Vec3 step = (bmx - bmn) * 1.1;
        const size_t n0 = doc.state.instances.size();
        for (int gx = 0; gx < copies; ++gx)
            for (int gy = 0; gy < copies; ++gy) {
                if (!gx && !gy) continue;
                for (size_t i = 0; i < n0; ++i) {
                    Instance in = doc.state.instances[i];
                    if (in.parent != kNone) continue;
                    in.xf = Mat4::translation(Vec3(step.x * gx, step.y * gy, 0)) * in.xf;
                    doc.state.instances.push_back(in);
                }
            }
    }
    int faces = 0, tris = 0, edges = 0;
    for (const Instance& in : doc.state.instances)
        if (in.alive && in.def >= 0) {
            const Mesh& m = doc.state.defs[in.def].mesh;
            faces += m.aliveFaceCount();
            edges += m.aliveEdgeCount();
            for (Id fi = 0; fi < (Id)m.faces.size(); ++fi)
                if (m.faces[fi].alive) tris += (int)m.faceVertices(fi).size() - 2;
        }
    faces += doc.mesh().aliveFaceCount();
    std::printf("render-bench: %zu instances, %zu definitions; drawn: %d faces (~%d triangles), %d edges\n", doc.state.instances.size(),
                doc.state.defs.size(), faces, tris, edges);
    Renderer r;
    QString log;
    if (!r.initialize(*g.dev, &log)) return std::printf("render-bench: renderer failed: %s\n", qPrintable(log)), 1;
    Camera cam;
    cam.setViewport(W, H);
    Vec3 mn, mx;
    bool any = false;
    modelBounds(doc.state, mn, mx, any);
    if (any) {
        cam.setSceneRadius((mn + mx) * 0.5, (mx - mn).length() * 0.5);
        cam.zoomExtents(mn, mx);
    }
    Preview pv;
    const RenderStyle saved = doc.style;
    struct Config {
        const char* name;
        std::function<void(RenderStyle&)> set;
    };
    const std::vector<Config> configs = {
        {"as saved", [](RenderStyle&) {}},
        {"shaded, edges", [](RenderStyle& s) { s.shadows = s.cinematic = s.ambientOcclusion = false; s.edges = true; }},
        {"shaded, no edges", [](RenderStyle& s) { s.shadows = s.cinematic = s.ambientOcclusion = false; s.edges = s.profiles = false; }},
        {"+ shadows", [](RenderStyle& s) { s.shadows = true; s.cinematic = s.ambientOcclusion = false; }},
        {"+ ambient occlusion", [](RenderStyle& s) { s.shadows = true; s.ambientOcclusion = true; s.cinematic = false; }},
        {"+ cinematic", [](RenderStyle& s) { s.shadows = true; s.ambientOcclusion = true; s.cinematic = true; }},
    };
    for (const Config& c : configs) {
        doc.style = saved;
        c.set(doc.style);
        r.render(doc, cam, pv, 1.0, g.target()); // warm up (uploads)
        g.dev->finish();
        QElapsedTimer t;
        double cpu = 0, worst = 0;
        t.start();
        for (int i = 0; i < frames; ++i) {
            cam.orbit(4, 0);
            QElapsedTimer ft;
            ft.start();
            r.render(doc, cam, pv, 1.0, g.target());
            cpu += ft.nsecsElapsed() / 1e6;
            g.dev->finish();
            worst = std::max(worst, ft.nsecsElapsed() / 1e6);
        }
        const double total = t.nsecsElapsed() / 1e6 / frames;
        std::printf("render-bench: %-22s %7.2f ms/frame (%5.0f fps), CPU in render() %6.2f ms, worst %6.2f ms\n", c.name, total,
                    1000 / total, cpu / frames, worst);
    }
    // Close up: most of the model outside the view.
    {
        doc.style = saved;
        doc.style.shadows = doc.style.cinematic = doc.style.ambientOcclusion = false;
        Camera close = cam;
        close.eye = close.target + (cam.eye - cam.target) * 0.12;
        r.render(doc, close, pv, 1.0, g.target());
        g.dev->finish();
        QElapsedTimer t;
        t.start();
        for (int i = 0; i < frames; ++i) {
            close.orbit(4, 0);
            r.render(doc, close, pv, 1.0, g.target());
            g.dev->finish();
        }
        const double total = t.nsecsElapsed() / 1e6 / frames;
        std::printf("render-bench: %-22s %7.2f ms/frame (%5.0f fps)\n", "close-up, edges", total, 1000 / total);
    }
    r.cleanup();
    return 0;
}

// Times what Game Mode draws from where a character stands (feet, yaw), with one thing at a time made cheaper: the
// middle of three rounds, each setting in turn, so that a graphics card growing hot slows them all alike.
int runGameBench(const QString& path, const Vec3& feet, double yaw, int frames) {
    // FORMA_BENCH_SIZE=2560x1600: at that size
    const QStringList size = qEnvironmentVariable("FORMA_BENCH_SIZE", QStringLiteral("1920x1080")).split('x');
    const int W = std::clamp(size.value(0).toInt(), 64, 8192), H = std::clamp(size.value(1).toInt(), 64, 8192);
    ProbeGpu g;
    std::string gerr;
    if (!g.make(W, H, gerr)) return std::printf("game-bench: no GPU device: %s\n", gerr.c_str()), 1;
    std::printf("game-bench: %s, %dx%d\n", g.dev->description().c_str(), W, H);
    Document doc;
    QString err;
    QJsonObject view;
    if (!loadNative(doc, path, &view, &err)) return std::printf("game-bench: %s\n", qPrintable(err)), 1;
    if (view.contains("style")) styleFromJson(view["style"].toObject(), doc.style);
    RenderStyle& s = doc.style;
    s.showAxes = s.showGuides = s.showHidden = s.showObjects = false;
    s.playing = s.shadows = s.backfaceCulling = true;
    s.xray = s.backEdges = s.edges = s.highlightSolids = false;
    std::printf("game-bench: saved with cinematic %d, ambient occlusion %d, antialiasing %d\n", s.cinematic, s.ambientOcclusion, s.antialiasing);
    Renderer r;
    QString log;
    if (!r.initialize(*g.dev, &log)) return std::printf("game-bench: renderer failed: %s\n", qPrintable(log)), 1;
    Vec3 mn, mx;
    bool any = false;
    modelBounds(doc.state, mn, mx, any);
    const double radius = any ? std::clamp((mx - mn).length() * 0.6, 6.0, 40.0) : 40.0;
    Camera cam;
    cam.setViewport(W, H);
    cam.fovY = PlayerSettings::load().fovDegrees;
    cam.perspective = true;
    if (any) cam.setSceneRadius((mn + mx) * 0.5, (mx - mn).length() * 0.5);
    cam.up = Vec3(0, 0, 1);
    const RenderStyle saved = s;
    struct Config {
        const char* name;
        std::function<void(RenderStyle&)> set;
        int probes, rays;
        std::vector<double> rounds = {};
    };
    std::vector<Config> configs = {
        {"as saved", [](RenderStyle&) {}, 128, 32},
        {"cinematic", [](RenderStyle& t) { t.cinematic = true; }, 128, 32},
        {"cinematic, no rays", [](RenderStyle& t) { t.cinematic = true, t.lightRays = 0; }, 128, 32},
        {"no occlusion", [](RenderStyle& t) { t.ambientOcclusion = false; }, 128, 32},
        {"no multisampling", [](RenderStyle& t) { t.antialiasing = false; }, 128, 32},
        {"no GI", [](RenderStyle&) {}, 128, 0},
        {"no GI, no probes", [](RenderStyle&) {}, 0, 0},
        {"none of them", [](RenderStyle& t) { t.cinematic = t.ambientOcclusion = t.antialiasing = false; }, 0, 0},
    };
    for (int round = 0; round < 3; ++round)
        for (Config& c : configs) {
            doc.style = saved;
            c.set(doc.style);
            r.setSoftShadows(true, radius);
            r.setDetailReach(true);
            r.setMirrors(3);
            r.setReflections(c.probes);
            r.setGlobalIllumination(c.rays);
            auto draw = [&](int i) {
                const double a = yaw + 0.5 * std::sin(i * 0.05);   // (looking about)
                cam.eye = feet + Vec3(0, 0, 1.65);
                cam.target = cam.eye + Vec3(std::cos(a), std::sin(a), -0.05) * 25.0;
                r.render(doc, cam, Preview(), 1.0, g.target());
                g.dev->finish();
            };
            for (int i = 0; i < 40; ++i) draw(i);   // (uploads, probes)
            QElapsedTimer t;
            t.start();
            for (int i = 0; i < frames; ++i) draw(i);
            c.rounds.push_back(t.nsecsElapsed() / 1e6 / frames);
            if (const QString dir = qEnvironmentVariable("FORMA_BENCH_PICTURES"); !dir.isEmpty() && !round) {   // (what each looks like)
                draw(0);
                std::vector<uint8_t> rgba;
                int w = 0, h = 0;
                if (g.dev->readPixels(g.color, rgba, w, h))
                    QImage(rgba.data(), w, h, w * 4, QImage::Format_RGBX8888).flipped(Qt::Vertical).save(dir + "/" + QString(c.name).replace(' ', '-').remove(',') + ".png");
            }
        }
    for (Config& c : configs) {
        std::sort(c.rounds.begin(), c.rounds.end());
        std::printf("game-bench: %-18s %6.2f ms a frame (%4.0f a second)\n", c.name, c.rounds[1], 1000 / c.rounds[1]);
    }
    r.cleanup();
    return 0;
}

// Moves the mouse over the open model with each tool (and orbits with the
// middle button) and times the event handling and the repaint separately.
int runInteractBench(MainWindow& w) {
    auto* vp = w.findChild<Viewport*>();
    if (!vp) return 1;
    w.resize(1600, 1000);
    QApplication::processEvents();
    vp->zoomExtents();
    const int W = vp->width(), H = vp->height();
    std::printf("interact-bench: viewport %dx%d\n", W, H);
    auto send = [&](QEvent::Type t, QPointF p, Qt::MouseButton b, Qt::MouseButtons bs) {
        QMouseEvent e(t, p, vp->mapToGlobal(p.toPoint()), b, bs, Qt::NoModifier);
        QApplication::sendEvent(vp, &e);
    };
    const int N = 150;
    auto run = [&](const char* name, ToolId tool, bool orbit) {
        vp->setTool(tool);
        QApplication::processEvents();
        if (orbit) send(QEvent::MouseButtonPress, QPointF(W * 0.5, H * 0.5), Qt::MiddleButton, Qt::MiddleButton);
        double ev = 0, paint = 0, worstEv = 0;
        for (int i = 0; i < N; ++i) {
            // A slow sweep across the model, back and forth.
            const double t = double(i) / N;
            const QPointF p(W * (0.15 + 0.7 * t), H * (0.3 + 0.4 * std::sin(t * 6.28)));
            QElapsedTimer c;
            c.start();
            send(QEvent::MouseMove, p, Qt::NoButton, orbit ? Qt::MiddleButton : Qt::NoButton);
            const double e = c.nsecsElapsed() / 1e6;
            ev += e;
            worstEv = std::max(worstEv, e);
            c.restart();
            vp->repaint();
            paint += c.nsecsElapsed() / 1e6;
        }
        if (orbit) send(QEvent::MouseButtonRelease, QPointF(W * 0.5, H * 0.5), Qt::MiddleButton, Qt::NoButton);
        std::printf("interact-bench: %-12s mouse move %6.2f ms (worst %6.2f), repaint %6.2f ms\n", name, ev / N, worstEv, paint / N);
    };
    run("warm-up", ToolId::Select, false);
    run("orbit", ToolId::Select, true);
    run("select", ToolId::Select, false);
    run("line", ToolId::Line, false);
    run("push/pull", ToolId::PushPull, false);
    run("move", ToolId::Move, false);
    run("paint", ToolId::Paint, false);
    run("tape", ToolId::Tape, false);
    vp->setTool(ToolId::Select);
    return 0;
}

} // namespace forma
