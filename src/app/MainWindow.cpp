// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MainWindow.h"
#include "I18n.h"

#include "BusyWindow.h"
#include "GearUpDialog.h"
#include "MechanismDialog.h"
#include "StairsDialog.h"
#include "ShapePreview.h"
#include "core/TextureMapping.h"
#include "io/Checkpoints.h"
#include "io/Api.h"
#include "io/Session.h"
#include "HistoryPanel.h"
#include <algorithm>
#include <cstdlib>
#if __has_include(<malloc.h>)
#include <malloc.h>
#endif
#include <QLocale>
#include <QDateTime>

#include "Browsers.h"
#include "MaterialEditor.h"
#include "core/EntityClass.h"
#include "SceneTools.h"
#include "Hierarchy.h"
#include "BonesPanel.h"
#include "Log.h"
#include "EntityProperties.h"
#include "core/Animation.h"
#include "io/AssetLibrary.h"
#include "render/OffscreenRenderer.h"
#include <QBuffer>

#include "EffectsUi.h"
#include "Plugins.h"
#include "GameMode.h"
#include "Icons.h"
#include "ModifyTools.h"
#include "Panels.h"
#include "StyleToggles.h"
#include "TerrainTools.h"
#include "Viewport.h"
#include "core/Components.h"
#include "core/Primitives.h"
#include "core/RoundCorners.h"
#include "io/GltfExport.h"
#include "io/ImageUtil.h"
#include "io/NativeFormat.h"
#include "io/ObjIO.h"
#include "io/StlExport.h"
#include "io/PrintExport.h"
#include "io/PrintImport.h"
#include "Theme.h"
#include "PartDialogs.h"
#include "PluginBrowser.h"
#include "Properties.h"
#include "Animator.h"

#include <QAction>
#include <QIcon>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QOpenGLFunctions>
#include <QOpenGLContext>
#include <QSysInfo>
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QCheckBox>
#include <QCryptographicHash>
#include <QRandomGenerator>
#include <QClipboard>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QDockWidget>
#include "DockTitle.h"
#include "BakeDialog.h"
#include "render/MaterialBake.h"
#include "BakeMaterialsDialog.h"
#include "core/Bake.h"
#include <QInputDialog>
#include <QProgressDialog>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QProcess>
#include <QProgressDialog>
#include <QDirIterator>
#include <QPushButton>
#include <QScrollArea>
#include <QSaveFile>
#include <QSettings>
#include <QUrl>
#include <QDesktopServices>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QToolBar>
#include <QTimer>
#include <QThread>
#include <QStandardPaths>
#include <QToolButton>
#include <QEventLoop>

#include <thread>

namespace forma {

namespace {

// Solid Tools toolbar/menu order.
const ToolId kSolidTools[] = {ToolId::SolidIntersect, ToolId::SolidUnion, ToolId::SolidSubtract, ToolId::SolidTrim,
                              ToolId::SolidSplit, ToolId::SolidKnife};

QJsonArray vec(const Vec3& v) { return QJsonArray{v.x, v.y, v.z}; }
Vec3 vec(const QJsonValue& j, const Vec3& def) {
    QJsonArray a = j.toArray();
    return a.size() == 3 ? Vec3(a[0].toDouble(), a[1].toDouble(), a[2].toDouble()) : def;
}

const char* kFileFilter = "Forma Scene (*.scena)";

} // namespace

MainWindow::MainWindow() {
    setAcceptDrops(true);
    viewport_ = mainView_ = new Viewport(&doc_, this);
    viewArea_ = new QWidget(this);
    viewGrid_ = new QGridLayout(viewArea_);
    viewGrid_->setContentsMargins(0, 0, 0, 0);
    viewGrid_->setSpacing(2);
    viewGrid_->addWidget(viewport_, 0, 0);
    setCentralWidget(viewArea_);
    views_.push_back(viewport_);

    doc_.onChanged = [this] { onDocChanged(); };
    doc_.onSelectionChanged = [this] { onSelectionChanged(); };
    doc_.onHistory = [](const std::string& what) { qInfo("%s", what.c_str()); };
    doc_.onBegin = [](const std::string& name) { Log::doing(name.c_str()); };
    // (undo keeps at most a sixteenth of the computer's memory, 256 MB to 2 GB)
    if (const Log::Memory m = Log::memory(); m.total > 0) doc_.historyBudget = size_t(std::clamp(m.total / 16, 256L, 2048L)) << 20;
    // (a step that would have changed something locked: not kept, and why)
    doc_.onRefused = [this](const std::string& why) {
        qWarning("%s", why.c_str());
        say(QString::fromStdString(why), 6000);
    };

    buildActions();
    buildMenus();
    buildToolbars();
    buildTray();
    buildStatusBar();
    buildCollab();

    connect(viewport_, &Viewport::statusText, this, [this](const QString& t) { statusLabel_->setText(i18n::tr(t)); });
    connect(viewport_, &Viewport::vcbChanged, this, [this](const QString& label, const QString& value) {
        if (!label.isEmpty()) vcbLabel_->setText(i18n::tr(label));
        if (!vcbEdit_->hasFocus()) vcbEdit_->setText(value);
    });
    connect(viewport_, &Viewport::toolChanged, this, [this](ToolId id) {
        auto it = toolActions_.find(id);
        if (it != toolActions_.end()) it->second->setChecked(true);
        instructor_->showTool(id);
        properties_->setTool(id, it != toolActions_.end() ? it->second->text() : QString());
    });
    connect(viewport_, &Viewport::materialPicked, this, [this] { materials_->refresh(); entityInfo_->refresh(); });
    connect(viewport_, &Viewport::imageDropped, this, [this](const QString& p) { materials_->addImageMaterial(p); });
    connect(viewport_, &Viewport::filesDropped, this, [this](const QStringList& p) { QTimer::singleShot(0, this, [this, p] { importFiles(p); }); });
    connect(viewport_, &Viewport::contextMenuAt, this, [this](const QPoint& p, PickResult pr) { contextMenu(p, pr); });
    connect(viewport_, &Viewport::glFailed, this, [this](const QString& log) {
        QMessageBox::critical(this, QStringLiteral("OpenGL error"),
                              QStringLiteral("Forma needs OpenGL 3.3 (core profile).\n\n%1").arg(log));
    });
    connect(materials_, &MaterialsPanel::materialChosen, this, [this] { entityInfo_->refresh(); });
    connect(styles_, &StylesPanel::styleChanged, this, [this] { syncStyleActions(); });
    connect(sun_, &SunPanel::styleChanged, this, [this] { syncStyleActions(); });
    connect(materials_, &MaterialsPanel::browserRequested, this, [this] {
        materialBrowser()->show();
        materialBrowser()->raise();
    });
    connect(materials_, &MaterialsPanel::editorRequested, this, [this] {
        materialEditor()->show();
        materialEditor()->raise();
        materialEditor()->refresh();
    });
    connect(viewport_, &Viewport::characterPlaced, this, [this](const Vec3& feet, double yaw) { launchGame(feet, yaw); });
    wireView(viewport_);

    QSettings s;
    restoreGeometry(s.value("window/geometry").toByteArray());
    if (!restoreState(s.value("window/state").toByteArray())) resize(1400, 900);
    UnitsSettings::loadDefaults(doc_.units);
    if (s.value("camera/orbitPivot", 0).toInt() == (int)Viewport::OrbitPivot::CameraTarget)
        acts_["orbit_target"]->trigger();

    connect(Theme::notifier(), &ThemeNotifier::changed, this, [this] { applyUiSizes(); });
    applyUiSizes();
    autosaveTimer_ = new QTimer(this);
    autosaveTimer_->setInterval(5 * 60 * 1000);
    connect(autosaveTimer_, &QTimer::timeout, this, &MainWindow::autosave);
    autosaveTimer_->start();
    auto* memoryTimer = new QTimer(this);
    connect(memoryTimer, &QTimer::timeout, this, &MainWindow::watchMemory);
    memoryTimer->start(3000);
    viewport_->setTool(ToolId::Select);
    instructor_->showTool(ToolId::Select);
    updateTitle();
    updateUndoActions();
    syncStyleActions();
    onSelectionChanged();
}

MainWindow::~MainWindow() {
    waitForAutosave();
    if (thumbnailThread_) thumbnailThread_->wait();
    // The game window works on this window's temporary copy of the model.
    if (game_) {
        game_->disconnect(this);
        game_->kill();
        game_->waitForFinished(2000);
    }
    delete session_;   // (before the document hooks go: it wraps onHistory)
    session_ = nullptr;
    doc_.onChanged = nullptr;
    doc_.onSelectionChanged = nullptr;
}

// ---------------------------------------------------------------------------
// Actions / menus / toolbars
// ---------------------------------------------------------------------------

QAction* MainWindow::toolAction(ToolId id, const QString& text, const QString& shortcut) {
    auto* a = new QAction(Icons::get(Icons::toolIconName(id)), text, this);
    a->setCheckable(true);
    if (!shortcut.isEmpty()) a->setShortcut(QKeySequence(shortcut));
    a->setToolTip(shortcut.isEmpty() ? text : QStringLiteral("%1 (%2)").arg(text, shortcut));
    a->setStatusTip(text);
    toolGroup_->addAction(a);
    connect(a, &QAction::triggered, this, [this, id] { viewport_->setTool(id); });
    toolActions_[id] = a;
    return a;
}

void MainWindow::buildActions() {
    toolGroup_ = new QActionGroup(this);
    toolGroup_->setExclusive(true);
    toolAction(ToolId::Select, QStringLiteral("Select"), QStringLiteral("Space"));
    toolAction(ToolId::Eraser, QStringLiteral("Eraser"), QStringLiteral("E"));
    toolAction(ToolId::Paint, QStringLiteral("Paint Bucket"), QStringLiteral("B"));
    toolAction(ToolId::Line, QStringLiteral("Line"), QStringLiteral("L"));
    toolAction(ToolId::Freehand, QStringLiteral("Freehand"), QString());
    toolAction(ToolId::Rectangle, QStringLiteral("Rectangle"), QStringLiteral("R"));
    toolAction(ToolId::Circle, QStringLiteral("Circle"), QStringLiteral("C"));
    toolAction(ToolId::Polygon, QStringLiteral("Polygon"), QStringLiteral("G"));
    toolAction(ToolId::Arc, QStringLiteral("2 Point Arc"), QStringLiteral("A"));
    toolAction(ToolId::Curve3D, QStringLiteral("3D Curve"), QString());
    toolAction(ToolId::Bone, QStringLiteral("Bone"), QStringLiteral("J"));
    toolAction(ToolId::WeightPaint, QStringLiteral("Weight Paint"), QStringLiteral("K"));
    // Pose Mode: the model bent by its bones (Select picks bones, Rotate turns them, Move moves the hips); left by
    // turning it off, by any edit, undo, or saving (the model at rest is never lost)
    poseModeAct_ = new QAction(Icons::get("character"), QStringLiteral("Pose Mode"), this);
    poseModeAct_->setCheckable(true);
    poseModeAct_->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+P")));
    poseModeAct_->setToolTip(QStringLiteral("Pose Mode (Ctrl+Shift+P): select bones and turn them with Rotate; the painted model bends with them"));
    connect(poseModeAct_, &QAction::triggered, this, [this](bool on) {
        if (on && doc_.state.activeSkeleton().bones.empty()) {
            poseModeAct_->setChecked(false);
            statusLabel_->setText(QStringLiteral("No bones to pose: make some with the Bone tool, or Window > Bones > Avatar Bones."));
            return;
        }
        if (on) {
            doc_.enterPose();
            for (Viewport* v : views_) v->setTool(ToolId::Select);
        } else {
            doc_.exitPose();
        }
    });
    restPoseAct_ = new QAction(Icons::get("undo"), QStringLiteral("Rest Pose"), this);
    restPoseAct_->setToolTip(QStringLiteral("Every bone back as it was made (Pose Mode stays on)"));
    connect(restPoseAct_, &QAction::triggered, this, [this] {
        if (doc_.posing()) doc_.setPoseTurns({});
    });
    doc_.onPoseChanged = [this] {
        poseModeAct_->setChecked(doc_.posing());
        restPoseAct_->setEnabled(doc_.posing());
        for (Viewport* v : views_) v->update();
    };
    restPoseAct_->setEnabled(false);
    toolAction(ToolId::PushPull, QStringLiteral("Push/Pull"), QStringLiteral("P"));
    toolAction(ToolId::Move, QStringLiteral("Move"), QStringLiteral("M"));
    toolAction(ToolId::Rotate, QStringLiteral("Rotate"), QStringLiteral("Q"));
    toolAction(ToolId::Scale, QStringLiteral("Scale"), QStringLiteral("S"));
    toolAction(ToolId::Offset, QStringLiteral("Offset"), QStringLiteral("F"));
    toolAction(ToolId::FollowMe, QStringLiteral("Follow Me"), QString());
    toolAction(ToolId::Tape, QStringLiteral("Tape Measure"), QStringLiteral("T"));
    toolAction(ToolId::Orbit, QStringLiteral("Orbit"), QStringLiteral("O"));
    toolAction(ToolId::Pan, QStringLiteral("Pan"), QStringLiteral("H"));
    toolAction(ToolId::Zoom, QStringLiteral("Zoom"), QStringLiteral("Alt+Z")); // X/Y/Z held lock the axes
    toolAction(ToolId::ZoomWindow, QStringLiteral("Zoom Window"), QStringLiteral("Ctrl+Shift+W"));
    toolAction(ToolId::Mountain, QStringLiteral("Mountain"), QString());
    toolAction(ToolId::Pit, QStringLiteral("Pit"), QString());
    toolAction(ToolId::Flatten, QStringLiteral("Flatten"), QString());
    toolAction(ToolId::MaterialBrush, QStringLiteral("Material Brush"), QString());
    toolAction(ToolId::SurfacePainter, QStringLiteral("Surface Painter"), QString());
    toolAction(ToolId::WaterBrush, QStringLiteral("Water"), QString());
    toolAction(ToolId::SolidUnion, QStringLiteral("Union"), QString());
    toolAction(ToolId::SolidIntersect, QStringLiteral("Intersect"), QString());
    toolAction(ToolId::SolidSubtract, QStringLiteral("Subtract"), QString());
    toolAction(ToolId::SolidTrim, QStringLiteral("Trim"), QString());
    toolAction(ToolId::SolidSplit, QStringLiteral("Split"), QString());
    toolAction(ToolId::SolidKnife, QStringLiteral("Knife"), QString());
    toolAction(ToolId::Bend, QStringLiteral("Bend"), QStringLiteral("Ctrl+B"));
    toolAction(ToolId::TexturePosition, QStringLiteral("Position Texture"), QStringLiteral("Ctrl+U"));
    toolActions_[ToolId::TexturePosition]->setObjectName(QStringLiteral("textureposition"));
    toolAction(ToolId::PlacePointLight, QStringLiteral("Point Light"), QString());
    toolAction(ToolId::PlaceSpotLight, QStringLiteral("Spot Light"), QString());
    toolAction(ToolId::PlaceDirectionalLight, QStringLiteral("Directional Light"), QString());
    toolAction(ToolId::PlaceCamera, QStringLiteral("Place Camera"), QString());
    toolAction(ToolId::PlaceSpawn, QStringLiteral("Spawn Point"), QString());
    toolActions_[ToolId::PlaceSpawn]->setStatusTip(QStringLiteral("Mark where players come into this world in Spatia."));
    toolAction(ToolId::PlaceCharacter, QStringLiteral("Game Mode"), QStringLiteral("Ctrl+G"));
    toolActions_[ToolId::PlaceCharacter]->setObjectName(QStringLiteral("gamemode"));
    toolActions_[ToolId::PlaceCharacter]->setStatusTip(QStringLiteral("Place a character on the model and walk around it in a separate window."));

    auto act = [this](const QString& key, const QString& icon, const QString& text, const QKeySequence& sc,
                      std::function<void()> fn) {
        auto* a = new QAction(icon.isEmpty() ? QIcon() : Icons::get(icon), text, this);
        if (!sc.isEmpty()) a->setShortcut(sc);
        a->setToolTip(sc.isEmpty() ? text : QStringLiteral("%1 (%2)").arg(text, sc.toString(QKeySequence::NativeText)));
        connect(a, &QAction::triggered, this, std::move(fn));
        a->setObjectName(key);
        acts_[key] = a;
        return a;
    };
    act("new", "new", QStringLiteral("&New"), QKeySequence::New, [this] { newFile(); });
    act("open", "open", QStringLiteral("&Open…"), QKeySequence::Open, [this] { open(); });
    act("save", "save", QStringLiteral("&Save"), QKeySequence::Save, [this] { save(); });
    act("saveas", "", QStringLiteral("Save &As…"), QKeySequence::SaveAs, [this] { saveAs(); });
    act("importobj", "import", QStringLiteral("Wavefront OBJ (*.obj)…"), QKeySequence(), [this] { importObj(); });
    act("importfiles", "import", QStringLiteral("&Files…"), QKeySequence(Qt::CTRL | Qt::Key_I), [this] { importFilesDialog(); })
        ->setStatusTip(QStringLiteral("Import any number of 3D models, materials, bones and images at once. Several models each become a component, side by side."));
    act("exportobj", "export", QStringLiteral("Wavefront OBJ, n-gons (*.obj)…"), QKeySequence(), [this] { exportObj(); });
    act("roundcorners", "roundcorners", QStringLiteral("&Round Corners…"), QKeySequence(), [this] { roundCorners(); })
        ->setStatusTip(QStringLiteral("Round the selected edges or corners with a radius and number of segments."));
    act("primitive", "", QStringLiteral("&Primitive…"), QKeySequence(), [this] { insertPrimitive(); })
        ->setStatusTip(QStringLiteral("Make a sphere, cylinder, torus, dodecahedron or other solid and place it with a click."));
    act("part_screw", "part_screw", QStringLiteral("&Screw / Bolt…"), QKeySequence(), [this] { insertPart(PartFamily::Screw); })
        ->setStatusTip(QStringLiteral("An ISO metric hex bolt, socket cap or countersunk screw, or a threaded rod, M1 to M36, with a real thread."));
    act("part_nut", "part_nut", QStringLiteral("&Nut…"), QKeySequence(), [this] { insertPart(PartFamily::Nut); })
        ->setStatusTip(QStringLiteral("An ISO metric hexagonal or square nut, M1 to M36, threaded to fit the screws."));
    act("part_washer", "part_washer", QStringLiteral("&Washer…"), QKeySequence(), [this] { insertPart(PartFamily::Washer); })
        ->setStatusTip(QStringLiteral("A plain ISO 7089 washer, M1 to M36."));
    act("part_propeller", "part_propeller", QStringLiteral("&Propeller / Fan…"), QKeySequence(), [this] { insertPart(PartFamily::Propeller); })
        ->setStatusTip(QStringLiteral("A marine or aircraft propeller or an axial fan from its diameter, pitch, blades and sections."));
    act("part_impeller", "part_impeller", QStringLiteral("&Impeller…"), QKeySequence(), [this] { insertPart(PartFamily::Impeller); })
        ->setStatusTip(QStringLiteral("A centrifugal pump or blower impeller (open, semi-open, closed) or a mixer turbine, from its sizes and blade angles."));
    act("part_gear", "fx_gear", QStringLiteral("Spur &Gear…"), QKeySequence(), [this] { insertPart(PartFamily::SpurGear); })
        ->setStatusTip(QStringLiteral("An involute spur gear from a standard module, a tooth count and a pressure angle."));
    act("part_rack", "part_rack", QStringLiteral("Gear &Rack…"), QKeySequence(), [this] { insertPart(PartFamily::Rack); })
        ->setStatusTip(QStringLiteral("A straight gear rack that meshes with spur gears of the same module and pressure angle."));
    act("part_bevel", "part_bevel", QStringLiteral("&Bevel Gear…"), QKeySequence(), [this] { insertPart(PartFamily::BevelGear); })
        ->setStatusTip(QStringLiteral("A bevel gear for shafts at right angles (45° teeth for a 1:1 pair), alone or with its mate."));
    act("gearup", "fx_gear", QStringLiteral("Make Gears from &Selected…"), QKeySequence(), [this] { makeGearsFromSelected(); })
        ->setStatusTip(QStringLiteral("Select round parts that touch (discs, rods, tubes): they become gears that mesh, a worm and "
                                      "its wheel, or a lead screw. Choose the tooth size, and what each part becomes."));
    act("stairs", "stairs", QStringLiteral("&Stairs…"), QKeySequence(), [this] { insertStairs(); })
        ->setStatusTip(QStringLiteral("Straight, L- and U-shaped, spiral or curved stairs from floor to floor, by a building standard, with railings."));
    act("stairsramp", "stairs", QStringLiteral("Stairs from &Ramp…"), QKeySequence(), [this] { stairsFromRamp(); })
        ->setStatusTip(QStringLiteral("Select a ramp (a wedge, a sloping slab or face, a curved ramp) or an upright triangle: stairs take its place."));
    act("mechanism", "fx_gear", QStringLiteral("Simulate &Mechanism…"), QKeySequence(), [this] {
        viewport_->cancelTool();
        QString said;
        mechanismDialog(this, doc_, &said);
        if (!said.isEmpty()) {
            animator_->modelReplaced();
            say(said, 15000);
        }
    })->setStatusTip(QStringLiteral("Run gears, springs, latches and screwed joints with real masses, stiffness and friction: movements, forces, stresses."));
    act("ballistics", "", QStringLiteral("&Ballistics…"), QKeySequence(), [this] { ballisticsDialog(this); })
        ->setStatusTip(QStringLiteral("The path of a body thrown or launched through the air, with drag and wind."));
    act("traceimage", "traceimage", QStringLiteral("&Trace Image…"), QKeySequence(), [this] { traceImage(); })
        ->setStatusTip(QStringLiteral("Turn the alpha cutout or the dark/light shapes of a face's image into outline geometry."));
    act("exportgltf", "", QStringLiteral("glTF 2.0 (*.gltf)…"), QKeySequence(), [this] { exportGltf(); });
    act("export3mf", "", QStringLiteral("3MF (*.3mf)…"), QKeySequence(), [this] { exportForPrint((int)PrintFormat::ThreeMF); })
        ->setStatusTip(QStringLiteral("3D Manufacturing Format: keeps the unit and the colours; preferred by most slicers."));
    act("exportamf", "", QStringLiteral("AMF (*.amf)…"), QKeySequence(), [this] { exportForPrint((int)PrintFormat::Amf); })
        ->setStatusTip(QStringLiteral("Additive Manufacturing File: keeps the unit and the colours."));
    act("exportstl", "", QStringLiteral("STL, binary (*.stl)…"), QKeySequence(), [this] { exportStl(); })
        ->setStatusTip(QStringLiteral("STL has no units: it is written in the unit you choose (the model's by default)."));
    act("exportstlascii", "", QStringLiteral("STL, ASCII (*.stl)…"), QKeySequence(), [this] { exportForPrint((int)PrintFormat::StlAscii); });
    act("exportply", "", QStringLiteral("PLY (*.ply)…"), QKeySequence(), [this] { exportForPrint((int)PrintFormat::Ply); });
    act("exportoff", "", QStringLiteral("OFF (*.off)…"), QKeySequence(), [this] { exportForPrint((int)PrintFormat::Off); });
    act("settings", "", QStringLiteral("&Settings…"), QKeySequence::Preferences, [this] { showSettings(); });
    act("quit", "", QStringLiteral("E&xit"), QKeySequence::Quit, [this] { close(); });

    undoAct_ = act("undo", "undo", QStringLiteral("&Undo"), QKeySequence::Undo, [this] {
        // Undo during a live move/paste just cancels it.
        bool live = doc_.inOp();
        viewport_->cancelTool();
        if (!live && session_ && session_->mode() == Session::Joined) {
            session_->requestHistory(false);   // (nothing of ours to undo here: the host undoes the shared model)
            return;
        }
        if (!live) {
            animator_->setSuspended(true);
            doc_.undo();
            animator_->setSuspended(false);
            animator_->reapply();
        }
    });
    redoAct_ = act("redo", "redo", QStringLiteral("&Redo"), QKeySequence(QStringLiteral("Ctrl+Y")), [this] {
        viewport_->cancelTool();
        if (session_ && session_->mode() == Session::Joined) {
            session_->requestHistory(true);
            return;
        }
        animator_->setSuspended(true);
        doc_.redo();
        animator_->setSuspended(false);
        animator_->reapply();
    });
    acts_["redo"]->setShortcuts({QKeySequence(QStringLiteral("Ctrl+Y")), QKeySequence(QStringLiteral("Ctrl+Shift+Z"))});
    act("cut", "cut", QStringLiteral("Cu&t"), QKeySequence::Cut, [this] { copySelection(true); });
    act("copy", "copy", QStringLiteral("&Copy"), QKeySequence::Copy, [this] { copySelection(false); });
    act("paste", "paste", QStringLiteral("&Paste"), QKeySequence::Paste, [this] { paste(); });
    act("delete", "delete", QStringLiteral("&Delete"), QKeySequence::Delete, [this] { deleteSelection(); });
    act("deleteguides", "", QStringLiteral("Delete &Guides"), QKeySequence(), [this] { deleteGuides(); });
    act("selectall", "", QStringLiteral("Select &All"), QKeySequence::SelectAll, [this] { selectAll(); });
    act("selectnone", "", QStringLiteral("Select &None"), QKeySequence(QStringLiteral("Ctrl+T")), [this] {
        doc_.selection.clear();
        doc_.notifySelection();
        viewport_->update();
    });
    act("hide", "", QStringLiteral("&Hide"), QKeySequence(), [this] { hideSelection(); });
    act("unhide", "", QStringLiteral("&Unhide All"), QKeySequence(), [this] { unhideAll(); });
    act("reverse", "", QStringLiteral("&Reverse Faces"), QKeySequence(), [this] { reverseFaces(); });
    act("soften", "", QStringLiteral("&Soften/Smooth Edges"), QKeySequence(), [this] { softenSelection(true); });
    act("unsoften", "", QStringLiteral("U&nsoften Edges"), QKeySequence(), [this] { softenSelection(false); });
    act("texfit", "", QStringLiteral("Texture: &Fit to Face"), QKeySequence(), [this] { textureFitSelection(true); });
    act("texreset", "", QStringLiteral("Texture: &Reset Position"), QKeySequence(), [this] { textureFitSelection(false); });
    act("texshare", "", QStringLiteral("Texture: &Shared UV Map (One Surface)"), QKeySequence(), [this] { shareTextureSelection(); });
    act("texmap", "", QStringLiteral("Texture: &Map Texture…"), QKeySequence(), [this] { mapTextureDialog(); });
    acts_["texmap"]->setStatusTip(QStringLiteral("Lay the texture over the selected faces: as one surface over curves, or projected; turned in 3D"));
    act("makecomponent", "", QStringLiteral("Make &Component…"), QKeySequence(), [this] { makeComponent(); })
        ->setStatusTip(QStringLiteral("Turn the selected geometry into a component; copies of it share their geometry."));
    act("recordstate", "", QStringLiteral("&Record Animation State"), QKeySequence(Qt::Key_F5), [this] { promptRecordState(); })
        ->setStatusTip(QStringLiteral("Save the open component's geometry as a named state; move it and press F5 again for the next state."));
    act("entityprops", "", QStringLiteral("Propert&ies…"), QKeySequence(), [this] { showEntityProperties(); })
        ->setStatusTip(QStringLiteral("Make the selected component a door, button or actor, link it and script it."));
    act("saveprefab", "", QStringLiteral("Save as &Prefab…"), QKeySequence(), [this] { saveAsPrefab(); })
        ->setStatusTip(QStringLiteral("Save the selected component as a file in the prefab library, to drop into any model."));
    act("addcamera", "camera_place", QStringLiteral("Add Camera From &View"), QKeySequence(), [this] { addCameraFromView(); })
        ->setStatusTip(QStringLiteral("Put a camera in the world that sees what the view sees now."));
    act("materialbrowser", "paint", QStringLiteral("&Material Browser…"), QKeySequence(), [this] {
        materialBrowser()->show();
        materialBrowser()->raise();
    });
    act("materialeditor", "", QStringLiteral("Material &Editor…"), QKeySequence(), [this] {
        materialEditor()->show();
        materialEditor()->raise();
        materialEditor()->refresh();
    });
    act("prefabbrowser", "", QStringLiteral("&Prefab Browser…"), QKeySequence(), [this] {
        prefabBrowser()->show();
        prefabBrowser()->raise();
    });
    act("editcomponent", "", QStringLiteral("&Edit Component"), QKeySequence(), [this] { editComponent(); })
        ->setStatusTip(QStringLiteral("Edit the selected component in place (or double-click it); every copy changes too."));
    act("closecomponent", "", QStringLiteral("C&lose Component"), QKeySequence(), [this] {
        viewport_->cancelTool();
        doc_.closeComponent();
        viewport_->refreshToolStatus();
    })->setStatusTip(QStringLiteral("Stop editing the component (Esc, or click outside it)."));
    act("makeunique", "", QStringLiteral("Make &Unique"), QKeySequence(), [this] { makeUnique(); })
        ->setStatusTip(QStringLiteral("Give the selected copies their own geometry, separate from the other copies."));
    act("explode", "", QStringLiteral("E&xplode"), QKeySequence(), [this] { explode(); })
        ->setStatusTip(QStringLiteral("Turn the selected components back into loose geometry."));
    act("repairgeometry", "", QStringLiteral("&Repair Geometry"), QKeySequence(), [this] { repairGeometry(); })
        ->setStatusTip(QStringLiteral("Align every point to the grid of Model Info > Align points to, merge points in one place, "
                                      "split edges where points lie on them and join loose edges to the faces they lie on."));
    act("modelinfo", "info", QStringLiteral("&Model Info…"), QKeySequence(), [this] { modelInfo(); });

    act("zoomext", "zoomextents", QStringLiteral("Zoom E&xtents"), QKeySequence(QStringLiteral("Shift+Z")), [this] { viewport_->zoomExtents(); });
    act("view_iso", "view_iso", QStringLiteral("&Iso"), QKeySequence(), [this] { viewport_->setStandardView(Vec3(1, 1, -0.8)); });
    act("view_top", "view_top", QStringLiteral("&Top"), QKeySequence(), [this] { viewport_->setStandardView(Vec3(0, 0, -1)); });
    act("view_front", "view_front", QStringLiteral("&Front"), QKeySequence(), [this] { viewport_->setStandardView(Vec3(0, 1, 0)); });
    act("view_right", "view_right", QStringLiteral("&Right"), QKeySequence(), [this] { viewport_->setStandardView(Vec3(-1, 0, 0)); });
    act("view_back", "view_back", QStringLiteral("&Back"), QKeySequence(), [this] { viewport_->setStandardView(Vec3(0, -1, 0)); });
    act("view_left", "view_left", QStringLiteral("&Left"), QKeySequence(), [this] { viewport_->setStandardView(Vec3(1, 0, 0)); });
    act("view_bottom", "view_bottom", QStringLiteral("B&ottom"), QKeySequence(), [this] { viewport_->setStandardView(Vec3(0, 0, 1)); });

    auto* projGroup = new QActionGroup(this);
    perspectiveAct_ = act("perspective", "perspective", QStringLiteral("&Perspective"), QKeySequence(), [this] {
        viewport_->setPerspective(true);
    });
    parallelAct_ = act("parallel", "parallel", QStringLiteral("Parallel P&rojection"), QKeySequence(), [this] {
        viewport_->setPerspective(false);
    });
    for (QAction* a : {perspectiveAct_, parallelAct_}) {
        a->setCheckable(true);
        projGroup->addAction(a);
    }
    perspectiveAct_->setChecked(true);

    auto* pivotGroup = new QActionGroup(this);
    auto pivotAct = [this, &act, pivotGroup](const QString& key, const QString& text, Viewport::OrbitPivot p) {
        QAction* a = act(key, "", text, QKeySequence(), [this, p] {
            viewport_->setOrbitPivot(p);
            QSettings().setValue("camera/orbitPivot", (int)p);
        });
        a->setCheckable(true);
        a->setChecked(p == Viewport::OrbitPivot::Geometry);
        pivotGroup->addAction(a);
    };
    pivotAct("orbit_geometry", QStringLiteral("Around &Geometry"), Viewport::OrbitPivot::Geometry);
    pivotAct("orbit_target", QStringLiteral("Around Camera &Target"), Viewport::OrbitPivot::CameraTarget);

    auto styleToggle = [this, &act](const QString& key, const QString& icon, const QString& text, bool RenderStyle::*field) {
        QAction* a = act(key, icon, text, QKeySequence(), [] {});
        a->setCheckable(true);
        connect(a, &QAction::toggled, this, [this, field](bool on) {
            doc_.style.*field = on;
            styles_->refresh();
            sun_->refresh();
            viewport_->update();
        });
        return a;
    };
    // The Styles toolbar: X-ray, Back Edges, Wireframe, Colors, Shadows, Textures, Shaders, each on its own.
    for (int t = 0; t < StyleToggles::Count; ++t) {
        const StyleToggles::Info& in = StyleToggles::all()[t];
        QAction* a = act(QString::fromLatin1(in.key), QString::fromLatin1(in.icon), QString::fromUtf8(in.text), QKeySequence(), [] {});
        a->setCheckable(true);
        a->setToolTip(QString::fromUtf8(in.tip));
        a->setStatusTip(QString::fromUtf8(in.tip));
        connect(a, &QAction::toggled, this, [this, t](bool on) {
            StyleToggles::set(doc_.style, t, on);
            syncStyleActions(); // (one toggle can bring others along)
            styles_->refresh();
            sun_->refresh();
            for (Viewport* v : views_) v->update();
        });
        styleToggleActs_[t] = a;
    }
    xrayAct_ = styleToggleActs_[StyleToggles::XRay];
    backEdgesAct_ = styleToggleActs_[StyleToggles::BackEdges];
    edgesAct_ = styleToggle("edges", "", QStringLiteral("&Edges"), &RenderStyle::edges);
    profilesAct_ = styleToggle("profiles", "", QStringLiteral("&Profiles"), &RenderStyle::profiles);
    axesAct_ = styleToggle("axes", "", QStringLiteral("&Axes"), &RenderStyle::showAxes);
    guidesAct_ = styleToggle("guides", "", QStringLiteral("&Guides"), &RenderStyle::showGuides);
    objectsAct_ = styleToggle("objects", "", QStringLiteral("&Lights and Cameras"), &RenderStyle::showObjects);
    hiddenAct_ = styleToggle("hiddengeom", "", QStringLiteral("&Hidden Geometry"), &RenderStyle::showHidden);
    shadowsAct_ = styleToggleActs_[StyleToggles::Shadows];
    cinematicAct_ = styleToggle("cinematic", "", QStringLiteral("&Cinematic Lighting"), &RenderStyle::cinematic);
    cinematicAct_->setStatusTip(QStringLiteral("Ray traced soft shadows from the sun and every light, and light rays in the air (Window > Sun sets their strength). Needs a good graphics card."));
    aoAct_ = styleToggle("ambientocclusion", "", QStringLiteral("Ambient &Occlusion"), &RenderStyle::ambientOcclusion);
    antialiasAct_ = styleToggle("antialiasing", "", QStringLiteral("&Antialiasing"), &RenderStyle::antialiasing);
    sunAct_ = styleToggle("sun", "", QStringLiteral("S&un"), &RenderStyle::sun);
    sunAct_->setStatusTip(QStringLiteral("Sunlight and the sun in the sky. Window > Sun sets its direction and height."));
    cullAct_ = styleToggle("backfaceculling", "", QStringLiteral("&Backface Culling"), &RenderStyle::backfaceCulling);
    cullAct_->setStatusTip(QStringLiteral("Do not draw or pick the back of a face. A face looked at from behind becomes see-through."));
    solidsAct_ = styleToggle("highlightsolids", "", QStringLiteral("Highlight &Solids"), &RenderStyle::highlightSolids);
    solidsAct_->setStatusTip(QStringLiteral("Draw the edges of solid components (closed, usable with the Solid Tools) in green."));

    act("repeateffect", "effects", QStringLiteral("&Repeat Effect"), QKeySequence(QStringLiteral("Ctrl+F")), [this] {
        if (lastEffect_) runEffect(*lastEffect_, true);
    });
    for (const EffectDef& d : effectRegistry()) {
        const EffectDef* dp = &d;
        QAction* a = act(d.key(), d.icon, d.menuText + (d.params.empty() ? QString() : QStringLiteral("…")), QKeySequence(),
                         [this, dp] { runEffect(*dp, false); });
        a->setStatusTip(d.tip);
    }

    // The face styles that replace the faces' materials: on, or back to the faces.
    struct FS { RenderStyle::FaceStyle s; const char* icon; const char* text; };
    const FS fss[] = {{RenderStyle::HiddenLine, "style_hiddenline", "&Hidden Line"},
                      {RenderStyle::BoneWeights, "style_weights", "&Bone Weight Paint"}};
    for (const FS& f : fss) {
        auto* a = new QAction(Icons::get(f.icon), QString::fromUtf8(f.text), this);
        a->setCheckable(true);
        a->setToolTip(QString::fromUtf8(f.text).remove('&'));
        RenderStyle::FaceStyle s = f.s;
        connect(a, &QAction::triggered, this, [this, s](bool on) {
            RenderStyle& st = doc_.style;
            st.normalizeFaceStyle();
            if (on) st.faceStyle = s;
            else if (st.faceStyle == s) st.faceStyle = RenderStyle::Shaded;
            syncStyleActions();
            styles_->refresh();
            for (Viewport* v : views_) v->update();
        });
        faceStyleActs_[(int)f.s] = a;
    }

    act("protect", "", QStringLiteral("Pass&word Protection…"), QKeySequence(), [this] { passwordProtection(); })
        ->setStatusTip(QStringLiteral("Encrypt the scene's file: it opens with a password only."));
    act("instructor", "help", QStringLiteral("&Instructor"), QKeySequence(QStringLiteral("F1")), [this] {
        instructorDock_->setVisible(!instructorDock_->isVisible());
        if (instructorDock_->isVisible()) instructorDock_->raise();
    });
    act("shortcuts", "", QStringLiteral("&Keyboard Shortcuts"), QKeySequence(), [this] { showShortcuts(); });
    act("about", "", QStringLiteral("&About Forma"), QKeySequence(), [this] { about(); });
}

void MainWindow::buildMenus() {
    QMenu* file = menuBar()->addMenu(QStringLiteral("&File"));
    file->addAction(acts_["new"]);
    file->addAction(acts_["open"]);
    recentMenu_ = file->addMenu(QStringLiteral("Open &Recent"));
    recentMenu_->setObjectName(QStringLiteral("RecentMenu"));
    connect(recentMenu_, &QMenu::aboutToShow, this, [this] { rebuildRecentMenu(); });
    rebuildRecentMenu();
    file->addAction(acts_["save"]);
    file->addAction(acts_["saveas"]);
    file->addAction(acts_["protect"]);
    file->addSeparator();
    QMenu* imp = file->addMenu(Icons::get("import"), QStringLiteral("&Import"));
    imp->setObjectName(QStringLiteral("ImportMenu"));
    imp->addAction(acts_["importfiles"]);
    imp->addSeparator();
    imp->addAction(acts_["importobj"]);
    imp->addSection(QStringLiteral("Forma"));
    imp->addAction(QStringLiteral("Bones (*.spina)…"), this, [this] { importSpina(); })->setObjectName(QStringLiteral("importspina"));
    imp->addAction(QStringLiteral("Material (*.materia)…"), this, [this] { importMateria(); })->setObjectName(QStringLiteral("importmateria"));
    for (const LoadedPlugin& p : Plugins::all())   // (formats from plugins)
        if (FormatPlugin* f = p.format; f && f->canImport())
            imp->addAction(QStringLiteral("%1 (*.%2)…").arg(f->formatName(), f->extensions().join(", *.")), this, [this, f] { importPlugin(f); });
    imp->addSection(QStringLiteral("3D Printing"));
    for (const auto& [ext, text] : {std::pair<const char*, const char*>{"3mf", "3MF (*.3mf)…"}, {"amf", "AMF (*.amf)…"},
                                     {"stl", "STL, binary or ASCII (*.stl)…"}, {"ply", "PLY (*.ply)…"}, {"off", "OFF (*.off)…"}}) {
        const QString e = QString::fromLatin1(ext);
        QAction* a = imp->addAction(QString::fromUtf8(text), this, [this, e] { importForPrint(e); });
        a->setObjectName(QStringLiteral("import") + e);
    }
    QMenu* exp = file->addMenu(Icons::get("export"), QStringLiteral("&Export"));
    exp->setObjectName(QStringLiteral("ExportMenu"));
    exp->addSection(QStringLiteral("Forma"));
    exp->addAction(QStringLiteral("Body only (*.forma)…"), this, [this] { exportPart(QStringLiteral("forma")); })->setObjectName(QStringLiteral("exportbody"));
    exp->addAction(QStringLiteral("Bones (*.spina)…"), this, [this] { exportPart(QStringLiteral("spina")); })->setObjectName(QStringLiteral("exportspina"));
    exp->addSection(QStringLiteral("3D Model"));
    exp->addAction(acts_["exportobj"]);
    exp->addAction(acts_["exportgltf"]);
    for (const LoadedPlugin& p : Plugins::all())
        if (FormatPlugin* f = p.format; f && f->canExport())
            exp->addAction(QStringLiteral("%1 (*.%2)…").arg(f->formatName(), f->extensions().join(", *.")), this, [this, f] { exportPlugin(f); });
    exp->addSection(QStringLiteral("3D Printing"));
    exp->addAction(acts_["export3mf"]);
    exp->addAction(acts_["exportamf"]);
    exp->addAction(acts_["exportstl"]);
    exp->addAction(acts_["exportstlascii"]);
    exp->addAction(acts_["exportply"]);
    exp->addAction(acts_["exportoff"]);
    // The same formats for the selection only.
    exportSelMenu_ = file->addMenu(Icons::get("export"), QStringLiteral("Export &Selection"));
    exportSelMenu_->setObjectName(QStringLiteral("ExportSelectionMenu"));
    exportSelMenu_->setToolTipsVisible(true);
    exportSelMenu_->menuAction()->setToolTip(QStringLiteral("Write only what is selected to a file"));
    {
        QAction* own = exportSelMenu_->addAction(QStringLiteral("Forma scene (*.scena)…"), this, [this] { exportSelection(); });
        own->setObjectName(QStringLiteral("exportsel_forma"));
        for (QAction* a : exp->actions()) {
            if (a->isSeparator()) {
                exportSelMenu_->addSection(a->text());
                continue;
            }
            QAction* c = exportSelMenu_->addAction(a->icon(), a->text(), this, [this, a] { exportSelection([a] { a->trigger(); }); });
            c->setObjectName(QStringLiteral("exportsel_") + (a->objectName().isEmpty() ? a->text() : a->objectName()));
        }
    }
    exportSelMenu_->menuAction()->setEnabled(false);
    file->addSeparator();
    file->addAction(acts_["quit"]);

    QMenu* edit = menuBar()->addMenu(QStringLiteral("&Edit"));
    edit->addAction(undoAct_);
    edit->addAction(redoAct_);
    QMenu* points = edit->addMenu(Icons::get("history"), QStringLiteral("Chec&kpoints"));
    connect(points, &QMenu::aboutToShow, this, [this, points] { fillCheckpointMenu(points); });
    edit->addSeparator();
    edit->addAction(acts_["cut"]);
    edit->addAction(acts_["copy"]);
    edit->addAction(acts_["paste"]);
    edit->addAction(acts_["delete"]);
    edit->addAction(acts_["deleteguides"]);
    edit->addSeparator();
    edit->addAction(acts_["selectall"]);
    edit->addAction(acts_["selectnone"]);
    edit->addSeparator();
    edit->addAction(acts_["hide"]);
    edit->addAction(acts_["unhide"]);
    edit->addSeparator();
    edit->addAction(acts_["makecomponent"]);
    edit->addAction(acts_["editcomponent"]);
    edit->addAction(acts_["closecomponent"]);
    edit->addAction(acts_["makeunique"]);
    edit->addAction(acts_["explode"]);
    edit->addSeparator();
    edit->addAction(acts_["reverse"]);
    edit->addAction(acts_["soften"]);
    edit->addAction(acts_["unsoften"]);
    edit->addAction(acts_["texfit"]);
    edit->addAction(acts_["texreset"]);
    edit->addAction(acts_["texshare"]);
    edit->addAction(acts_["texmap"]);
    edit->addSeparator();
    edit->addAction(acts_["repairgeometry"]);

    QMenu* view = menuBar()->addMenu(QStringLiteral("&View"));
    fourViewsAct_ = view->addAction(Icons::get("view_iso"), QStringLiteral("&Four Views (Top, Front, Left, 3D)"));
    fourViewsAct_->setCheckable(true);
    fourViewsAct_->setShortcut(QKeySequence(QStringLiteral("Alt+4")));
    fourViewsAct_->setStatusTip(QStringLiteral("Split the view in four: Top, Front and Left in parallel projection, and the 3D view."));
    connect(fourViewsAct_, &QAction::toggled, this, [this](bool on) { setFourViews(on); });
    view->addAction(QStringLiteral("&New View Window"), QKeySequence(QStringLiteral("Alt+N")), this, [this] { newViewWindow(); });
    view->addSeparator();
    view->addAction(axesAct_);
    view->addAction(guidesAct_);
    view->addAction(objectsAct_);
    view->addAction(hiddenAct_);
    view->addSeparator();
    QMenu* edgeStyle = view->addMenu(QStringLiteral("Edge St&yle"));
    edgeStyle->addAction(edgesAct_);
    edgeStyle->addAction(backEdgesAct_);
    edgeStyle->addAction(profilesAct_);
    edgeStyle->addSeparator();
    edgeStyle->addAction(solidsAct_);
    QMenu* faceStyle = view->addMenu(QStringLiteral("&Face Style"));
    faceStyle->addAction(xrayAct_);
    faceStyle->addAction(styleToggleActs_[StyleToggles::Wireframe]);
    faceStyle->addAction(faceStyleActs_[(int)RenderStyle::HiddenLine]);
    faceStyle->addSeparator();
    for (int t : {StyleToggles::Colors, StyleToggles::Textures, StyleToggles::Shaders}) faceStyle->addAction(styleToggleActs_[t]);
    faceStyle->addSeparator();
    faceStyle->addAction(faceStyleActs_[(int)RenderStyle::BoneWeights]);
    QMenu* render = view->addMenu(QStringLiteral("&Render"));
    render->addAction(sunAct_);
    render->addAction(shadowsAct_);
    render->addAction(cinematicAct_);
    render->addAction(aoAct_);
    render->addAction(antialiasAct_);
    render->addAction(cullAct_);
    {   // (a viewing preference, not the model's style: kept in the settings, for every view)
        QAction* fade = render->addAction(QStringLiteral("&Fade Far Detail"));
        fade->setCheckable(true);
        fade->setChecked(QSettings().value(QStringLiteral("view/fadeFarDetail"), true).toBool());
        fade->setStatusTip(QStringLiteral("Leave far trees, rocks, grass and tufts out (func_detail and surfaces), as Game Mode and "
                                          "Spatia do: big worlds draw much faster."));
        connect(fade, &QAction::toggled, this, [this](bool on) {
            QSettings().setValue(QStringLiteral("view/fadeFarDetail"), on);
            for (const auto* list : {&views_, &fourViews_})
                for (Viewport* v : *list) {
                    v->renderer().setDetailReach(on);
                    v->update();
                }
        });
        QAction* refl = render->addAction(QStringLiteral("&Reflections"));
        refl->setCheckable(true);
        refl->setChecked(QSettings().value(QStringLiteral("view/reflections"), true).toBool());
        refl->setStatusTip(QStringLiteral("Reflections and the light around taken from the scene itself (light probes, a square "
                                          "50 m wide each), in the views and in Game Mode."));
        connect(refl, &QAction::toggled, this, [this](bool on) {
            QSettings().setValue(QStringLiteral("view/reflections"), on);
            for (const auto* list : {&views_, &fourViews_})
                for (Viewport* v : *list) {
                    v->renderer().setReflections(on ? 128 : 0);
                    v->update();
                }
        });
        QAction* gi = render->addAction(QStringLiteral("&Global Illumination"));
        gi->setCheckable(true);
        gi->setChecked(QSettings().value(QStringLiteral("view/globalIllumination"), true).toBool());
        gi->setStatusTip(QStringLiteral("Light traced as it goes and bounces: closed places dark, a room as light as what comes "
                                        "in (with Reflections on), in the views and in Game Mode."));
        connect(gi, &QAction::toggled, this, [this](bool on) {
            QSettings().setValue(QStringLiteral("view/globalIllumination"), on);
            for (const auto* list : {&views_, &fourViews_})
                for (Viewport* v : *list) {
                    v->renderer().setGlobalIllumination(on ? 32 : 0);
                    v->update();
                }
        });
    }
    view->addSeparator();
    view->addAction(acts_["instructor"]);

    QMenu* cam = menuBar()->addMenu(QStringLiteral("&Camera"));
    QMenu* sv = cam->addMenu(QStringLiteral("&Standard Views"));
    for (const char* k : {"view_top", "view_bottom", "view_front", "view_back", "view_left", "view_right", "view_iso"}) sv->addAction(acts_[k]);
    cam->addSeparator();
    cam->addAction(parallelAct_);
    cam->addAction(perspectiveAct_);
    cam->addSeparator();
    cam->addAction(toolActions_[ToolId::Orbit]);
    QMenu* orbitMode = cam->addMenu(QStringLiteral("Orbit &Mode"));
    orbitMode->addAction(acts_["orbit_geometry"]);
    orbitMode->addAction(acts_["orbit_target"]);
    cam->addAction(toolActions_[ToolId::Pan]);
    cam->addAction(toolActions_[ToolId::Zoom]);
    cam->addAction(toolActions_[ToolId::ZoomWindow]);
    cam->addAction(acts_["zoomext"]);
    cam->addSeparator();
    cam->addAction(acts_["addcamera"]);
    cam->addAction(toolActions_[ToolId::PlaceCamera]);
    QMenu* placed = cam->addMenu(QStringLiteral("Look &Through"));
    connect(placed, &QMenu::aboutToShow, this, [this, placed] {
        placed->clear();
        const auto& objs = doc_.state.objects;
        for (Id i = 0; i < (Id)objs.size(); ++i)
            if (objs[i].alive && objs[i].kind == SceneObject::ViewCamera)
                placed->addAction(QString::fromStdString(objs[i].name), this, [this, i] { viewport_->lookThrough(i); });
        if (placed->isEmpty()) placed->addAction(QStringLiteral("No cameras in the model"))->setEnabled(false);
    });

    buildRenderMenu();

    QMenu* draw = menuBar()->addMenu(QStringLiteral("&Draw"));
    QMenu* lines = draw->addMenu(QStringLiteral("&Lines"));
    lines->addAction(toolActions_[ToolId::Line]);
    lines->addAction(toolActions_[ToolId::Freehand]);
    lines->addAction(toolActions_[ToolId::Curve3D]);
    QMenu* rig = draw->addMenu(Icons::get("bone"), QStringLiteral("&Rigging"));
    rig->addAction(toolActions_[ToolId::Bone]);
    rig->addAction(toolActions_[ToolId::WeightPaint]);
    rig->addSeparator();
    rig->addAction(poseModeAct_);
    rig->addAction(restPoseAct_);
    QMenu* arcs = draw->addMenu(QStringLiteral("&Arcs"));
    arcs->addAction(toolActions_[ToolId::Arc]);
    QMenu* lightsMenu = draw->addMenu(Icons::get("light_point"), QStringLiteral("L&ights"));
    for (ToolId id : {ToolId::PlacePointLight, ToolId::PlaceSpotLight, ToolId::PlaceDirectionalLight}) lightsMenu->addAction(toolActions_[id]);
    draw->addAction(toolActions_[ToolId::PlaceSpawn]);
    // Point entities: the classes with no geometry at all (core/EntityClass.h). Picking one here chooses what the
    // next click puts down, as choosing from Hammer's entity list does.
    QMenu* pointEntities = draw->addMenu(Icons::get("entity_point"), QStringLiteral("Point &Entities"));
    for (const EntityClass& c : animus::entityClasses()) {
        if (!c.point) continue;
        const std::string cls = c.name;
        QAction* a = pointEntities->addAction(Icons::get(Icons::entityIconName(cls)), QString::fromStdString(cls));
        a->setStatusTip(QString::fromStdString(c.summary));
        connect(a, &QAction::triggered, this, [this, cls] {
            setPointEntityClass(cls);
            if (viewport_) viewport_->setTool(ToolId::PlacePointEntity);
        });
    }
    QMenu* shapes = draw->addMenu(QStringLiteral("&Shapes"));
    shapes->addAction(toolActions_[ToolId::Rectangle]);
    shapes->addAction(toolActions_[ToolId::Circle]);
    shapes->addAction(toolActions_[ToolId::Polygon]);
    draw->addSeparator();
    draw->addAction(acts_["primitive"]);
    QMenu* engineering = draw->addMenu(Icons::get("part_screw"), QStringLiteral("&Engineering"));
    for (const char* k : {"part_screw", "part_nut", "part_washer"}) engineering->addAction(acts_[k]);
    engineering->addSeparator();
    for (const char* k : {"part_propeller", "part_impeller"}) engineering->addAction(acts_[k]);
    QMenu* stairs = draw->addMenu(Icons::get("stairs"), QStringLiteral("S&tairs"));
    for (const char* k : {"stairs", "stairsramp"}) stairs->addAction(acts_[k]);
    QMenu* mechanical = draw->addMenu(Icons::get("fx_gear"), QStringLiteral("&Mechanical"));
    for (const char* k : {"part_gear", "part_rack", "part_bevel"}) mechanical->addAction(acts_[k]);
    mechanical->addSeparator();
    mechanical->addAction(acts_["gearup"]);
    mechanical->addSeparator();
    for (const char* k : {"mechanism", "ballistics"}) mechanical->addAction(acts_[k]);
    // Generators from plugins (plugin/GeneratorPlugin.h), each in the submenu it names (Draw > Nature > ...)
    {
        std::map<QString, QMenu*> subs;
        auto menuAt = [&](const QString& path) {
            QMenu* m = draw;
            QString sofar;
            for (const QString& part : path.split('/', Qt::SkipEmptyParts)) {
                sofar += '/' + part;
                QMenu*& sub = subs[sofar];
                if (!sub) {
                    sub = m->addMenu(QStringLiteral("&") + part);
                    sub->setObjectName(QStringLiteral("DrawMenu_") + QString(sofar).remove('/'));
                    if (part == QLatin1String("Nature")) sub->setIcon(Icons::get("mountain"));
                }
                m = sub;
            }
            return m;
        };
        for (const LoadedPlugin& p : Plugins::all()) {
            GeneratorPlugin* g = p.generator;
            if (!g) continue;
            QAction* a = menuAt(g->menuPath())->addAction(g->commandName() + QStringLiteral("…"), this, [this, g] { runGeneratorPlugin(g); });
            a->setObjectName(QStringLiteral("generator_") + QFileInfo(p.file).completeBaseName());
            a->setStatusTip(g->description());
        }
    }

    QMenu* tools = menuBar()->addMenu(QStringLiteral("&Tools"));
    for (ToolId id : {ToolId::Select, ToolId::Eraser, ToolId::Paint}) tools->addAction(toolActions_[id]);
    tools->addSeparator();
    for (ToolId id : {ToolId::Move, ToolId::Rotate, ToolId::Scale, ToolId::PushPull, ToolId::FollowMe, ToolId::Offset})
        tools->addAction(toolActions_[id]);
    tools->addSeparator();
    tools->addAction(toolActions_[ToolId::Tape]);
    tools->addSeparator();
    QMenu* terraform = tools->addMenu(Icons::get("mountain"), QStringLiteral("Terra&form"));
    for (ToolId id : {ToolId::Mountain, ToolId::Pit, ToolId::Flatten, ToolId::MaterialBrush, ToolId::SurfacePainter, ToolId::WaterBrush})
        terraform->addAction(toolActions_[id]);
    QMenu* solids = tools->addMenu(Icons::get("solid_union"), QStringLiteral("&Solid Tools"));
    for (ToolId id : kSolidTools) solids->addAction(toolActions_[id]);
    tools->addSeparator();
    {   // shadows worked out once, kept with the model (for Spatia)
        QAction* bake = tools->addAction(Icons::get("light_directional"), QStringLiteral("Bake S&hadows..."));
        bake->setObjectName(QStringLiteral("bakeshadows"));
        bake->setStatusTip(QStringLiteral("Work out the sun's shadows and the creases' darkening once, saved with the model for Spatia"));
        connect(bake, &QAction::triggered, this, [this] {
            BakeDialog dlg(&doc_, this);
            connect(&dlg, &BakeDialog::baked, this, [this] { say(QStringLiteral("Shadows baked: saved with the model")); });
            dlg.exec();
        });
    }
    {   // materials worked out once: one set of pictures for every surface, relief, grass and strewn things as faces
        QAction* bm = tools->addAction(Icons::get("materialbrush"), QStringLiteral("Bake &Materials..."));
        bm->setObjectName(QStringLiteral("bakematerials"));
        bm->setStatusTip(QStringLiteral("Turn every material, painted layer, relief, grass layer and strewn thing into plain geometry and pictures"));
        connect(bm, &QAction::triggered, this, [this] {
            if (doc_.state.editing != kNone) {
                QMessageBox::information(this, QStringLiteral("Bake Materials"), QStringLiteral("Close the component being edited first."));
                return;
            }
            // what it would make, counted first: each choice's cost is shown before anything is baked
            MaterialBakeReport est;
            std::string err;
            {
                QProgressDialog wait(QStringLiteral("Counting what the materials make..."), QString(), 0, 0, this);
                wait.setWindowModality(Qt::WindowModal);
                wait.setMinimumDuration(300);
                QApplication::processEvents();
                MaterialBakeSettings probe;
                probe.estimateOnly = true;
                if (!bakeMaterials(doc_.state, doc_.style, probe, &est, &err)) {
                    QMessageBox::warning(this, QStringLiteral("Bake Materials"), QString::fromStdString(err));
                    return;
                }
            }
            BakeMaterialsDialog dlg(est.estimate, MaterialBakeSettings().texelsPerMeter, this);
            if (dlg.exec() != QDialog::Accepted) return;
            const MaterialBakeSettings settings = dlg.settings();
            QProgressDialog prog(QStringLiteral("Baking materials..."), QStringLiteral("Stop"), 0, 100, this);
            prog.setWindowModality(Qt::WindowModal);
            prog.setMinimumDuration(0);
            ModelState baked = doc_.state;
            const std::shared_ptr<const BakeData> shadows = doc_.state.bake;
            MaterialBakeReport rep;
            const bool done = bakeMaterials(baked, doc_.style, settings, &rep, &err, [&](double f) {
                prog.setValue(int(f * (shadows ? 60 : 100)));
                QApplication::processEvents();
                return !prog.wasCanceled();
            });
            if (done && shadows) {   // (it had baked shadows: baked again for the new faces, as they were baked)
                prog.setLabelText(QStringLiteral("Baking shadows again..."));
                BakeSettings bs;
                bs.sun = shadows->sun, bs.texelsPerMeter = shadows->texelsPerMeter, bs.pageSize = shadows->pageSize;
                auto sh = std::make_shared<BakeData>();
                if (bakeShadows(baked, bs, *sh, [&](double f) {
                        prog.setValue(60 + int(f * 40));
                        QApplication::processEvents();
                        return !prog.wasCanceled();
                    }, &err))
                    baked.bake = sh;
            }
            prog.close();
            if (!done) {
                if (err != "stopped") QMessageBox::warning(this, QStringLiteral("Bake Materials"), QString::fromStdString(err));
                return;
            }
            doc_.beginOp("Bake Materials");
            doc_.state = std::move(baked);
            doc_.selection.clear();
            ++doc_.materialsRevision;
            doc_.commitOp();
            onDocChanged();
            qInfo("bake materials: %s", rep.text().c_str());
            say(QStringLiteral("Materials baked: %1").arg(QString::fromStdString(rep.text())));
        });
    }
    tools->addSeparator();
    tools->addAction(toolActions_[ToolId::Bend]);
    tools->addAction(toolActions_[ToolId::TexturePosition]);
    tools->addSeparator();
    tools->addAction(toolActions_[ToolId::PlaceCharacter]);
    tools->addAction(acts_["entityprops"]);
    tools->addAction(acts_["recordstate"]);

    QMenu* effects = menuBar()->addMenu(QStringLiteral("Effe&cts"));
    effects->addAction(acts_["repeateffect"]);
    effects->addSeparator();
    std::map<QString, QMenu*> effectMenus;
    for (const EffectDef& d : effectRegistry()) {
        QMenu*& sub = effectMenus[d.submenu];
        if (!sub) sub = effects->addMenu(d.submenu);
        sub->addAction(acts_[d.key()]);
    }
    // Commands that work on the selection, with a dialog and no clicking in
    // the model: they belong with the effects.
    effects->addSeparator();
    effects->addAction(acts_["roundcorners"]);
    effects->addAction(acts_["traceimage"]);

    // Commands from tool plugins (plugin/ToolPlugin.h).
    QMenu* extensions = nullptr;
    for (const LoadedPlugin& p : Plugins::all()) {
        ToolPlugin* t = p.tool;
        if (!t) continue;
        if (!extensions) {
            extensions = menuBar()->addMenu(QStringLiteral("E&xtensions"));
            extensions->setObjectName(QStringLiteral("ExtensionsMenu"));
        }
        QAction* a = extensions->addAction(t->commandName() + QStringLiteral("…"), this, [this, t] { runToolPlugin(t); });
        a->setObjectName(QStringLiteral("tool_") + QFileInfo(p.file).completeBaseName());
        a->setStatusTip(t->description());
    }

    QMenu* win = menuBar()->addMenu(QStringLiteral("&Window"));
    win->addAction(acts_["settings"]);
    QMenu* bars = win->addMenu(QStringLiteral("Tool&bars"));
    bars->setObjectName(QStringLiteral("ToolbarsMenu"));
    connect(bars, &QMenu::aboutToShow, this, [this, bars] {
        bars->clear();
        for (QToolBar* tb : findChildren<QToolBar*>(Qt::FindDirectChildrenOnly)) bars->addAction(tb->toggleViewAction());
        bars->addSeparator();
        QAction* home = bars->addAction(QStringLiteral("&Dock All Toolbars"), this, [this] {
            for (QToolBar* tb : findChildren<QToolBar*>(Qt::FindDirectChildrenOnly))
                if (tb->isFloating()) dockToolbarHome(this, tb);
        });
        home->setObjectName(QStringLiteral("dockalltoolbars"));
        const QList<QToolBar*> all = findChildren<QToolBar*>(Qt::FindDirectChildrenOnly);
        home->setEnabled(std::any_of(all.begin(), all.end(), [](QToolBar* tb) { return tb->isFloating(); }));
    });
    win->addSeparator();
    // Panels (the docks are made after the menus: looked up when the menu opens).
    struct PanelEntry { const char* text; QDockWidget* MainWindow::*dock; const char* key; };
    static const PanelEntry panels[] = {
        {"&Hierarchy", &MainWindow::hierarchyDock_, "panel_hierarchy"}, {"&Properties", &MainWindow::propertiesDock_, "panel_properties"},
        {"&Materials", &MainWindow::materialsDock_, "panel_materials"},  {"&Instructor", &MainWindow::instructorDock_, "panel_instructor"},
        {"&Environment", &MainWindow::environmentDock_, "panel_environment"}, {"&Animator", &MainWindow::animatorDock_, "panel_animator"},
        {"Histor&y", &MainWindow::historyDock_, "panel_history"}};
    for (const PanelEntry& e : panels) {
        QAction* a = win->addAction(QString::fromUtf8(e.text));
        a->setObjectName(QString::fromLatin1(e.key));
        a->setCheckable(true);
        QDockWidget* MainWindow::*dock = e.dock;
        connect(a, &QAction::triggered, this, [this, dock](bool on) {
            (this->*dock)->setVisible(on);
            if (on) (this->*dock)->raise();
        });
        connect(win, &QMenu::aboutToShow, this, [this, a, dock] {
            QSignalBlocker b(a);
            a->setChecked((this->*dock) && (this->*dock)->isVisible());
        });
    }
    win->addSeparator();
    win->addAction(acts_["modelinfo"]);
    win->addAction(acts_["materialbrowser"]);
    win->addAction(acts_["materialeditor"]);
    win->addAction(acts_["prefabbrowser"]);

    QMenu* build = menuBar()->addMenu(QStringLiteral("&Build"));
    build->setObjectName(QStringLiteral("BuildMenu"));
    QAction* creator = build->addAction(QStringLiteral("&Game Creator Companion…"), this, [this] { openGameCreator(); });
    creator->setObjectName(QStringLiteral("gamecreator"));
    creator->setStatusTip(QStringLiteral("Pack levels and an HTML HUD into a game of one file: a Windows .exe or a Linux .AppImage."));
    collabMenu_ = menuBar()->addMenu(QStringLiteral("&Collaborate"));
    QMenu* help = menuBar()->addMenu(QStringLiteral("&Help"));
    help->addAction(acts_["instructor"]);
    help->addAction(acts_["shortcuts"]);
    help->addAction(QStringLiteral("&Plugins…"), this, [this] { showPlugins(); });
    help->addAction(QStringLiteral("Open &Log Folder"), this, [] { QDesktopServices::openUrl(QUrl::fromLocalFile(Log::folder())); });
    help->addSeparator();
    help->addAction(acts_["about"]);
}

void MainWindow::buildToolbars() {
    auto* std = addToolBar(QStringLiteral("Standard"));
    std->setObjectName("StandardToolbar");
    std->setIconSize(QSize(24, 24));
    std->setMovable(true);
    for (const char* k : {"new", "open", "save"}) std->addAction(acts_[k]);
    std->addSeparator();
    for (const char* k : {"cut", "copy", "paste", "delete"}) std->addAction(acts_[k]);
    std->addSeparator();
    std->addAction(undoAct_);
    std->addAction(redoAct_);
    std->addSeparator();
    std->addAction(acts_["modelinfo"]);

    auto* views = addToolBar(QStringLiteral("Views"));
    views->setObjectName("ViewsToolbar");
    views->setIconSize(QSize(24, 24));
    for (const char* k : {"view_iso", "view_top", "view_front", "view_right", "view_back", "view_left"}) views->addAction(acts_[k]);

    auto* styles = addToolBar(QStringLiteral("Styles"));
    styles->setObjectName("StylesToolbar");
    styles->setIconSize(QSize(24, 24));
    for (QAction* a : styleToggleActs_) styles->addAction(a);

    auto* camera = addToolBar(QStringLiteral("Camera"));
    camera->setObjectName("CameraToolbar");
    camera->setIconSize(QSize(24, 24));
    for (ToolId id : {ToolId::Orbit, ToolId::Pan, ToolId::Zoom, ToolId::ZoomWindow}) camera->addAction(toolActions_[id]);
    camera->addAction(acts_["zoomext"]);
    camera->addSeparator();
    camera->addAction(perspectiveAct_);
    camera->addAction(parallelAct_);

    // Scene: lights and cameras, and their properties (a panel of its own).
    auto* scene = addToolBar(QStringLiteral("Scene"));
    scene->setObjectName("SceneToolbar");
    scene->setIconSize(QSize(24, 24));
    for (ToolId id : {ToolId::PlacePointLight, ToolId::PlaceSpotLight, ToolId::PlaceDirectionalLight, ToolId::PlaceCamera, ToolId::PlaceSpawn})
        scene->addAction(toolActions_[id]);
    {   // the point entities, with the class to put down next chosen from its menu
        auto* point = new QToolButton(scene);
        point->setIcon(Icons::get(Icons::entityIconName(pointEntityClass())));
        point->setToolTip(QStringLiteral("Place a point entity: one with no geometry, only a place (func_audio, func_origin)"));
        point->setPopupMode(QToolButton::MenuButtonPopup);
        auto* menu = new QMenu(point);
        for (const EntityClass& c : animus::entityClasses()) {
            if (!c.point) continue;
            const std::string cls = c.name;
            QAction* a = menu->addAction(Icons::get(Icons::entityIconName(cls)), QString::fromStdString(cls));
            a->setStatusTip(QString::fromStdString(c.summary));
            connect(a, &QAction::triggered, this, [this, cls, point] {
                setPointEntityClass(cls);
                point->setIcon(Icons::get(Icons::entityIconName(cls)));
                if (viewport_) viewport_->setTool(ToolId::PlacePointEntity);
            });
        }
        point->setMenu(menu);
        connect(point, &QToolButton::clicked, this, [this] {
            if (viewport_) viewport_->setTool(ToolId::PlacePointEntity);
        });
        scene->addWidget(point);
    }
    scene->addAction(acts_["addcamera"]);
    {
        auto* look = new QToolButton(scene);
        look->setText(QStringLiteral("Look Through"));
        look->setToolTip(QStringLiteral("Look through a camera placed in the model"));
        look->setIcon(Icons::get("look_through"));
        look->setPopupMode(QToolButton::InstantPopup);
        auto* menu = new QMenu(look);
        connect(menu, &QMenu::aboutToShow, this, [this, menu] {
            menu->clear();
            const auto& objs = doc_.state.objects;
            for (Id i = 0; i < (Id)objs.size(); ++i)
                if (objs[i].alive && objs[i].kind == SceneObject::ViewCamera)
                    menu->addAction(QString::fromStdString(objs[i].name), this, [this, i] { viewport_->lookThrough(i); });
            if (menu->isEmpty()) menu->addAction(QStringLiteral("No cameras in the model"))->setEnabled(false);
        });
        look->setMenu(menu);
        scene->addWidget(look);
    }
    scene->addSeparator();
    sceneAct_ = scene->addAction(Icons::get("info"), QStringLiteral("Properties"));
    sceneAct_->setObjectName(QStringLiteral("sceneprops"));
    sceneAct_->setToolTip(QStringLiteral("Properties: edit the selected light or camera, or the light tools' settings"));
    connect(sceneAct_, &QAction::triggered, this, [this] {
        propertiesDock_->show();
        propertiesDock_->raise();
    });

    // rigging: the bones and their weights, a bar of their own
    // (a row of its own, its buttons named: at the end of the top row it was out of sight. A new object name, so a
    // window state saved with the old place doesn't put it back there)
    addToolBarBreak(Qt::TopToolBarArea);
    auto* rigging = new QToolBar(QStringLiteral("Rigging"), this);
    addToolBar(Qt::TopToolBarArea, rigging);
    rigging->setObjectName("RiggingBar");
    rigging->setIconSize(QSize(24, 24));
    rigging->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    {
        auto* title = new QLabel(QStringLiteral("  Rigging: "), rigging);
        QFont f = title->font();
        f.setBold(true);
        title->setFont(f);
        rigging->addWidget(title);
    }
    rigging->addAction(toolActions_[ToolId::Bone]);
    rigging->addAction(toolActions_[ToolId::WeightPaint]);
    rigging->addAction(faceStyleActs_[(int)RenderStyle::BoneWeights]);
    rigging->addSeparator();
    rigging->addAction(poseModeAct_);
    rigging->addAction(restPoseAct_);
    auto* solids = addToolBar(QStringLiteral("Solid Tools"));
    solids->setObjectName("SolidToolsToolbar");
    solids->setIconSize(QSize(24, 24));
    for (ToolId id : kSolidTools) solids->addAction(toolActions_[id]);

    // Large tool set: two columns on the left like the reference layout.
    auto* large = new QToolBar(QStringLiteral("Large Tool Set"), this);
    large->setObjectName("LargeToolSet");
    large->setMovable(true);
    large->setOrientation(Qt::Vertical);
    auto* grid = new QWidget(large);
    auto* gl = new QGridLayout(grid);
    gl->setContentsMargins(2, 2, 2, 2);
    gl->setHorizontalSpacing(1);
    gl->setVerticalSpacing(1);
    // Cell values: tool id, -1 = empty, -2 = separator row, -3 = zoom extents.
    const int rows[][2] = {
        {(int)ToolId::Select, (int)ToolId::Paint},
        {(int)ToolId::Eraser, (int)ToolId::Tape},
        {-2, -2},
        {(int)ToolId::Line, (int)ToolId::Freehand},
        {(int)ToolId::Rectangle, (int)ToolId::Circle},
        {(int)ToolId::Polygon, (int)ToolId::Arc},
        {(int)ToolId::Curve3D, -1},
        {-2, -2},
        {(int)ToolId::Move, (int)ToolId::PushPull},
        {(int)ToolId::Rotate, (int)ToolId::Offset},
        {(int)ToolId::Scale, (int)ToolId::FollowMe},
        {(int)ToolId::Bend, (int)ToolId::TexturePosition},
        {-2, -2},
        {(int)ToolId::Mountain, (int)ToolId::Pit},
        {(int)ToolId::Flatten, (int)ToolId::MaterialBrush},
        {(int)ToolId::SurfacePainter, (int)ToolId::WaterBrush},
        {-2, -2},
        {(int)ToolId::Bone, (int)ToolId::WeightPaint},
        {-2, -2},
        {(int)ToolId::Orbit, (int)ToolId::Pan},
        {(int)ToolId::Zoom, (int)ToolId::ZoomWindow},
        {-3, (int)ToolId::PlaceCharacter},
    };
    int r = 0;
    for (const auto& row : rows) {
        if (row[0] == -2) {
            auto* sep = new QFrame(grid);
            sep->setFrameShape(QFrame::HLine);
            sep->setFrameShadow(QFrame::Sunken);
            gl->addWidget(sep, r++, 0, 1, 2);
            continue;
        }
        for (int c = 0; c < 2; ++c) {
            if (row[c] == -1) continue;
            auto* b = new QToolButton(grid);
            b->setIconSize(QSize(28, 28));
            b->setAutoRaise(true);
            b->setDefaultAction(row[c] == -3 ? acts_["zoomext"] : toolActions_[(ToolId)row[c]]);
            gl->addWidget(b, r, c);
        }
        ++r;
    }
    gl->setRowStretch(r, 1);
    large->addWidget(grid);
    addToolBar(Qt::LeftToolBarArea, large);
    for (QToolBar* tb : findChildren<QToolBar*>(Qt::FindDirectChildrenOnly)) {   // (undocked: a framed window, a close button)
        tb->setProperty("formaHomeArea", int(toolBarArea(tb)));
        giveToolbarFrame(tb);
    }
}

void MainWindow::buildTray() {
    // Separate panels (docks) instead of one tray: Hierarchy on the left,
    // Properties, Materials and Instructor on the right, Environment (sun
    // and styles) and the Animator from the Window menu.
    auto makeDock = [&](const QString& title, const char* name, QWidget* content, bool scroll) {
        auto* dock = new QDockWidget(title, this);
        dock->setObjectName(QString::fromLatin1(name));
        if (scroll) {
            auto* area = new QScrollArea(dock);
            area->setWidgetResizable(true);
            area->setFrameShape(QFrame::NoFrame);
            area->setWidget(content);
            dock->setWidget(area);
        } else {
            dock->setWidget(content);
        }
        giveDockTitleBar(dock);
        return dock;
    };
    entityInfo_ = new EntityInfoPanel(&doc_, viewport_, this);
    materials_ = new MaterialsPanel(&doc_, viewport_, this);
    styles_ = new StylesPanel(&doc_, viewport_, this);
    sun_ = new SunPanel(&doc_, viewport_, this);
    scene_ = new ScenePanel(&doc_, viewport_, this);
    instructor_ = new InstructorPanel(this);
    terrain_ = new TerrainPanel(&doc_, viewport_, this);
    placement_ = new PlacementSettings(this);
    // The skeleton's settings live in Properties (with the bone tools, or for selected bones).
    bones_ = new BonesPanel(&doc_, viewport_, this);
    bones_->setObjectName(QStringLiteral("BonesPanel"));
    properties_ = new PropertiesPanel(&doc_, viewport_, entityInfo_, scene_, terrain_, placement_, bones_, this);
    connect(properties_, &PropertiesPanel::entityPropertiesRequested, this, [this] { showEntityProperties(); });

    propertiesDock_ = makeDock(QStringLiteral("Properties"), "PropertiesPanel", properties_, true);
    materialsDock_ = makeDock(QStringLiteral("Materials"), "MaterialsPanel", materials_, true);
    instructorDock_ = makeDock(QStringLiteral("Instructor"), "InstructorPanel", instructor_, false);
    auto* env = new QWidget(this);
    {
        auto* lay = new QVBoxLayout(env);
        lay->setContentsMargins(4, 4, 4, 4);
        const std::pair<const char*, QWidget*> parts[] = {{"Sun", sun_}, {"Styles", styles_}};
        for (const auto& [title, w] : parts) {
            auto* l = new QLabel(QString::fromLatin1(title), env);
            l->setObjectName(QStringLiteral("SectionHeader"));
            lay->addWidget(l);
            w->setParent(env);
            lay->addWidget(w);
        }
        lay->addStretch(1);
    }
    environmentDock_ = makeDock(QStringLiteral("Environment"), "EnvironmentPanel", env, true);
    animator_ = new AnimatorPanel(&doc_, viewport_, this);
    animatorDock_ = makeDock(QStringLiteral("Animator"), "AnimatorPanel", animator_, false);
    for (QDockWidget* d : {propertiesDock_, materialsDock_, instructorDock_, environmentDock_}) {
        d->setMinimumWidth(300);
        addDockWidget(Qt::RightDockWidgetArea, d);
    }
    addDockWidget(Qt::BottomDockWidgetArea, animatorDock_);
    tabifyDockWidget(propertiesDock_, environmentDock_);
    propertiesDock_->raise();
    environmentDock_->hide();
    animatorDock_->hide();

    hierarchyDock_ = new QDockWidget(QStringLiteral("Hierarchy"), this);
    hierarchyDock_->setObjectName("Hierarchy");
    hierarchy_ = new HierarchyPanel(&doc_, viewport_, acts_["explode"], acts_["delete"], acts_["entityprops"], hierarchyDock_);
    hierarchyDock_->setWidget(hierarchy_);
    giveDockTitleBar(hierarchyDock_);
    hierarchyDock_->setMinimumWidth(230);
    addDockWidget(Qt::LeftDockWidgetArea, hierarchyDock_);
}

void MainWindow::buildStatusBar() {
    QStatusBar* sb = statusBar();
    sb->setSizeGripEnabled(true);
    auto iconLabel = [&](const char* name, const QString& tip) {
        auto* l = new QToolButton(sb);
        l->setIcon(Icons::get(name));
        l->setIconSize(QSize(16, 16));
        l->setAutoRaise(true);
        l->setToolTip(tip);
        sb->addWidget(l);
        return l;
    };
    iconLabel("geo", QStringLiteral("Model location (not set)"));
    iconLabel("credits", QStringLiteral("Forma is free software"));
    QToolButton* help = iconLabel("help", QStringLiteral("Show Instructor"));
    connect(help, &QToolButton::clicked, acts_["instructor"], &QAction::trigger);
    statusLabel_ = new QLabel(sb);
    statusLabel_->setMinimumWidth(100);
    sb->addWidget(statusLabel_, 1);
    vcbLabel_ = new QLabel(QStringLiteral("Measurements"), sb);
    vcbEdit_ = new QLineEdit(sb);
    vcbEdit_->setFixedWidth(190);
    vcbEdit_->setObjectName("Measurements");
    sb->addPermanentWidget(vcbLabel_);
    sb->addPermanentWidget(vcbEdit_);
    connect(vcbEdit_, &QLineEdit::returnPressed, this, [this] {
        QString t = vcbEdit_->text();
        viewport_->setFocus();
        viewport_->vcbEnter(t);
    });
}

// ---------------------------------------------------------------------------
// Document notifications
// ---------------------------------------------------------------------------

void MainWindow::onDocChanged() {
    updateTitle();
    updateUndoActions();
    if (animator_) animator_->documentChanged();
    if (bones_) bones_->refresh();
    if (properties_) properties_->refresh();
    entityInfo_->refresh();
    if (history_) history_->refresh();
    materials_->refresh();
    scene_->refresh();
    if (hierarchy_) hierarchy_->refresh();
    if (materialEditor_ && materialEditor_->isVisible()) materialEditor_->refresh();
    if (entityProps_ && entityProps_->isVisible()) entityProps_->refresh();
    if (materialBrowser_) materialBrowser_->refreshFromModel();
    viewport_->update();
}

void MainWindow::onSelectionChanged() {
    if (properties_) properties_->refresh();
    entityInfo_->refresh();
    scene_->refresh();
    if (hierarchy_) hierarchy_->refresh();
    if (bones_) bones_->selectionChanged();
    if (doc_.selection.objects.size() == 1 && !doc_.selection.faces.size() && !doc_.selection.edges.size() && !doc_.selection.instances.size())
        propertiesDock_->show(); // a light or camera alone: its properties
    bool any = !doc_.selection.empty();
    for (const char* k : {"cut", "copy", "delete", "hide", "roundcorners"}) acts_[k]->setEnabled(any);
    if (exportSelMenu_) exportSelMenu_->menuAction()->setEnabled(any);
    acts_["traceimage"]->setEnabled(!doc_.selection.faces.empty());
    const bool effectTargets = effectFaceCount(doc_.state, doc_.selection) > 0;
    const bool lineTargets = !doc_.selection.faces.empty() || !doc_.selection.edges.empty();
    const bool modelTargets = !doc_.selection.faces.empty() || !doc_.selection.instances.empty();
    auto targets = [&](const EffectDef& d) { return d.applyLines ? lineTargets : d.applyModel ? modelTargets : effectTargets; };
    for (const EffectDef& d : effectRegistry()) acts_[d.key()]->setEnabled(targets(d));
    acts_["repeateffect"]->setEnabled(lastEffect_ && targets(*lastEffect_));
    const bool geometry = !doc_.selection.faces.empty() || !doc_.selection.edges.empty();
    const bool instances = !doc_.selection.instances.empty();
    acts_["makecomponent"]->setEnabled(geometry || instances);
    acts_["saveprefab"]->setEnabled(geometry || instances);
    acts_["editcomponent"]->setEnabled(doc_.selection.instances.size() == 1 && hasDefinition(doc_.state, *doc_.selection.instances.begin()));
    acts_["entityprops"]->setEnabled(doc_.selection.instances.size() == 1 || doc_.editingComponent());
    acts_["closecomponent"]->setEnabled(doc_.editingComponent());
    acts_["explode"]->setEnabled(instances);
    bool shared = false;
    for (Id i : doc_.selection.instances) shared = shared || (hasDefinition(doc_.state, i) && instanceCount(doc_.state, doc_.state.instances[i].def) > 1);
    acts_["makeunique"]->setEnabled(shared);
    viewport_->update();
}

void MainWindow::updateTitle() {
    QString name = doc_.filePath.empty() ? QStringLiteral("Untitled") : QFileInfo(QString::fromStdString(doc_.filePath)).fileName();
    if (doc_.seal) name += i18n::tr(QStringLiteral(" (protected)"));
    setWindowTitle(QStringLiteral("%1%2 - Forma").arg(name, doc_.modified ? QStringLiteral("*") : QString()));
}

void MainWindow::updateUndoActions() {
    if (session_ && session_->mode() == Session::Joined) {   // (the shared model's history, kept by the host)
        const auto h = session_->history();
        const int i = session_->historyIndex();
        undoAct_->setEnabled(i > 0);
        redoAct_->setEnabled(i < (int)h.size());
        undoAct_->setText(i > 0 ? QStringLiteral("&Undo %1").arg(QString::fromStdString(h[i - 1].name)) : QStringLiteral("&Undo"));
        redoAct_->setText(i < (int)h.size() ? QStringLiteral("&Redo %1").arg(QString::fromStdString(h[i].name)) : QStringLiteral("&Redo"));
        return;
    }
    undoAct_->setEnabled(doc_.canUndo());
    redoAct_->setEnabled(doc_.canRedo());
    undoAct_->setText(doc_.canUndo() ? QStringLiteral("&Undo %1").arg(QString::fromStdString(doc_.undoName())) : QStringLiteral("&Undo"));
    redoAct_->setText(doc_.canRedo() ? QStringLiteral("&Redo %1").arg(QString::fromStdString(doc_.redoName())) : QStringLiteral("&Redo"));
}

void MainWindow::syncStyleActions() {
    const RenderStyle& s = doc_.style;
    for (QAction* a : {xrayAct_, backEdgesAct_, edgesAct_, profilesAct_, axesAct_, guidesAct_, hiddenAct_, shadowsAct_, cinematicAct_, aoAct_, antialiasAct_, sunAct_, cullAct_, objectsAct_, solidsAct_}) a->blockSignals(true);
    xrayAct_->setChecked(s.xray);
    backEdgesAct_->setChecked(s.backEdges);
    edgesAct_->setChecked(s.edges);
    profilesAct_->setChecked(s.profiles);
    axesAct_->setChecked(s.showAxes);
    guidesAct_->setChecked(s.showGuides);
    objectsAct_->setChecked(s.showObjects);
    hiddenAct_->setChecked(s.showHidden);
    shadowsAct_->setChecked(s.shadows);
    cinematicAct_->setChecked(s.cinematic);
    aoAct_->setChecked(s.ambientOcclusion);
    antialiasAct_->setChecked(s.antialiasing);
    sunAct_->setChecked(s.sun);
    cullAct_->setChecked(s.backfaceCulling);
    solidsAct_->setChecked(s.highlightSolids);
    for (QAction* a : {xrayAct_, backEdgesAct_, edgesAct_, profilesAct_, axesAct_, guidesAct_, hiddenAct_, shadowsAct_, cinematicAct_, aoAct_, antialiasAct_, sunAct_, cullAct_, objectsAct_, solidsAct_}) a->blockSignals(false);
    for (int t = 0; t < StyleToggles::Count; ++t) {
        QSignalBlocker block(styleToggleActs_[t]);
        styleToggleActs_[t]->setChecked(StyleToggles::isOn(s, t));
    }
    for (auto& [k, a] : faceStyleActs_) {
        QSignalBlocker block(a);
        a->setChecked((int)s.faceStyle == k);
    }
    perspectiveAct_->setChecked(viewport_->camera().perspective);
    parallelAct_->setChecked(!viewport_->camera().perspective);
}

// ---------------------------------------------------------------------------
// Files
// ---------------------------------------------------------------------------

bool MainWindow::maybeSave() {
    if (!doc_.modified) return true;
    auto r = QMessageBox::question(this, QStringLiteral("Forma"),
                                   QStringLiteral("Save changes to the current model?"),
                                   QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (r == QMessageBox::Cancel) return false;
    if (r == QMessageBox::Save) return save();
    return true;
}

namespace {
QString autosaveFolder() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath(QStringLiteral("autosave"));
}
} // namespace

void MainWindow::watchMemory() {
    const Log::Memory m = Log::memory();
    if (m.mine < 0) return;
    if (std::labs(m.mine - loggedMemory_) >= 512) {
        qInfo("memory: %ld MB held (undo %ld MB), %ld of %ld MB free", m.mine, long(doc_.historyBytes() >> 20), m.free, m.total);
        loggedMemory_ = m.mine;
    }
    if (m.free < 0 || m.free > m.total / 6 || doc_.inOp()) return;
    const size_t held = doc_.historyBytes();
    if (held < (size_t(128) << 20)) return;   // (it is not ours that fills it)
    doc_.trimHistory(held / 4);
    if (doc_.historyBytes() >= held) return;
#ifdef __GLIBC__
    malloc_trim(0);   // (what was freed goes back to the system, not only to our own heap)
#endif
    qWarning("memory is running out: undo steps let go, %ld MB of %ld", long((held - doc_.historyBytes()) >> 20), long(held >> 20));
    updateUndoActions();
    if (history_) history_->refresh();
    say(QStringLiteral("The computer is running out of memory: the oldest undo steps were let go"), 8000);
}

void MainWindow::failed(const QString& what, bool memory) {
    qCritical("failed: %s", qPrintable(what));
    viewport_->cancelTool();
    while (doc_.inOp()) doc_.cancelOp();
#ifdef __GLIBC__
    malloc_trim(0);
#endif
    QMessageBox::warning(this, QStringLiteral("Forma"),
                         memory ? QStringLiteral("There was not enough memory for that. The model is as it was before.")
                                : QStringLiteral("That did not work: %1. The model is as it was before.").arg(what));
}

void MainWindow::autosave() {
    // Not while something would be saved half done, nor what is saved anyway.
    if (!doc_.modified || doc_.posing() || autosaveThread_ || QApplication::activeModalWidget()) return;
    if (viewport_->tool() && viewport_->tool()->busy()) {
        QTimer::singleShot(10 * 1000, this, &MainWindow::autosave);   // (soon after the tool is done)
        return;
    }
    const QString folder = autosaveFolder();
    if (!QDir().mkpath(folder)) return;
    const QString origin = QString::fromStdString(doc_.filePath);
    const QString base = origin.isEmpty() ? QStringLiteral("Untitled") : QFileInfo(origin).completeBaseName();
    const QString path = QDir(folder).filePath(QStringLiteral("%1-%2.scena").arg(base).arg(QCoreApplication::applicationPid()));
    // (written on a thread of its own from a copy, as save() does, without a thumbnail: nothing on the GUI thread
    // but the copy)
    auto copy = std::make_shared<ModelState>(doc_.state);
    const QJsonObject view = viewState();
    auto ok = std::make_shared<bool>(false);
    auto err = std::make_shared<QString>();
    // (a protected model's autosave is protected the same)
    autosaveThread_ = QThread::create([copy, view, path, ok, err, key = sceneKeyOf(doc_)] { *ok = writeScena(*copy, path, view, {}, err.get(), key); });
    connect(autosaveThread_, &QThread::finished, this, [this, path, origin, ok, err] {
        autosaveThread_->deleteLater();
        autosaveThread_ = nullptr;
        if (!*ok) {
            qWarning("autosave failed: %s", qPrintable(*err));
            return;
        }
        QSaveFile o(path + QStringLiteral(".origin"));   // (the model's own file, for a recovery to be saved there)
        if (o.open(QIODevice::WriteOnly)) {
            o.write(origin.toUtf8());
            o.commit();
        }
        if (!autosaveFile_.isEmpty() && autosaveFile_ != path) {   // (one of another name before: a recovered one)
            QFile::remove(autosaveFile_);
            QFile::remove(autosaveFile_ + QStringLiteral(".origin"));
        }
        autosaveFile_ = path;
        qInfo("autosave: %s", qPrintable(path));
        statusLabel_->setText(QStringLiteral("Autosaved at %1").arg(QTime::currentTime().toString(QStringLiteral("HH:mm"))));
    });
    autosaveThread_->start(QThread::LowPriority);
}

void MainWindow::waitForAutosave() {
    if (autosaveThread_) autosaveThread_->wait();
}

void MainWindow::clearAutosave() {
    waitForAutosave();
    if (autosaveFile_.isEmpty()) return;
    QFile::remove(autosaveFile_);
    QFile::remove(autosaveFile_ + QStringLiteral(".origin"));
    autosaveFile_.clear();
}

QString MainWindow::newestAutosave() {
    QDir dir(autosaveFolder());
    const QFileInfoList all = dir.entryInfoList({QStringLiteral("*.scena")}, QDir::Files, QDir::Time);
    // (the ones of a week ago and more are let go)
    const QDateTime old = QDateTime::currentDateTime().addDays(-7);
    for (const QFileInfo& fi : all)
        if (fi.lastModified() < old) {
            QFile::remove(fi.filePath());
            QFile::remove(fi.filePath() + QStringLiteral(".origin"));
        }
    return all.isEmpty() || all.first().lastModified() < old ? QString() : all.first().filePath();
}

bool MainWindow::recoverAutosave(const QString& path) {
    qInfo("recover: %s", qPrintable(path));
    viewport_->cancelTool();
    QString origin;
    if (QFile o(path + QStringLiteral(".origin")); o.open(QIODevice::ReadOnly)) origin = QString::fromUtf8(o.readAll());
    QJsonObject view;
    ModelState read;
    QString err;
    SceneAccess access;
    {
        BusyWindow busy(this, QStringLiteral("Recovering %1").arg(QFileInfo(path).fileName()), false);
        if (!readAsking(busy, path, read, &view, &err, access)) {
            busy.close();
            if (err.isEmpty()) return false;   // (no password given)
            QMessageBox::warning(this, QStringLiteral("Recover"), QStringLiteral("Could not open %1:\n%2").arg(path, err));
            return false;
        }
    }
    adoptModel(doc_, std::move(read), origin, access.key);   // (saved where the model was, when it had a file)
    doc_.modified = true;
    applyViewState(view);
    styles_->refresh();
    syncStyleActions();
    onDocChanged();
    onSelectionChanged();
    updateTitle();
    animator_->modelReplaced();
    // (kept until the model is saved: the next autosave writes this window's own copy, and that one goes then)
    autosaveFile_ = path;
    statusLabel_->setText(QStringLiteral("Recovered the autosave of %1: save it to keep it")
                              .arg(origin.isEmpty() ? QStringLiteral("an untitled model") : QFileInfo(origin).fileName()));
    return true;
}

bool MainWindow::readAsking(BusyWindow& busy, const QString& path, ModelState& read, QJsonObject* view, QString* err, SceneAccess& access) {
    const bool sealed = isSealedFile(path);
    QString said;
    for (;;) {
        if (sealed) {
            QInputDialog ask(this);
            ask.setWindowTitle(QStringLiteral("Protected Scene"));
            ask.setLabelText((said.isEmpty() ? QString() : i18n::tr(said) + '\n') + i18n::tr(QStringLiteral("Password of %1:")).arg(QFileInfo(path).fileName()));
            ask.setTextEchoMode(QLineEdit::Password);
            if (ask.exec() != QDialog::Accepted) return err->clear(), false;
            access.password = ask.textValue();
        }
        const bool ok = busy.run([&] { return readModelFile(path, read, view, err, &access); });
        access.password.fill(QChar(0));
        access.password.clear();
        if (ok || !sealed || !access.needsPassword) return ok;
        said = *err;
    }
}

namespace {
// The file managers' own pictures of a file, from before it was protected (freedesktop.org's thumbnail cache)
void forgetPreviews(const QString& path) {
    const QByteArray uri = QUrl::fromLocalFile(QFileInfo(path).absoluteFilePath()).toEncoded();
    const QString name = QString::fromLatin1(QCryptographicHash::hash(uri, QCryptographicHash::Md5).toHex()) + QStringLiteral(".png");
    const QDir cache(QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/thumbnails"));
    for (const char* size : {"normal", "large", "x-large", "xx-large"}) QFile::remove(cache.filePath(QString::fromLatin1(size) + '/' + name));
}
} // namespace

void MainWindow::passwordProtection() {
    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Password Protection"));
    auto* form = new QFormLayout(&dlg);
    auto* about = new QLabel(QStringLiteral("The scene's file is encrypted (AES-256) and opens with this password only. There is no way to recover a "
                                            "forgotten password. Exports to other formats, prefabs and shared sessions are not encrypted."));
    about->setWordWrap(true);
    form->addRow(about);
    auto* on = new QCheckBox(QStringLiteral("Protect this scene with a password"));
    on->setChecked(true);
    if (doc_.seal) form->addRow(on);
    auto *one = new QLineEdit, *two = new QLineEdit;
    for (QLineEdit* e : {one, two}) e->setEchoMode(QLineEdit::Password);
    form->addRow(doc_.seal ? QStringLiteral("New password:") : QStringLiteral("Password:"), one);
    form->addRow(QStringLiteral("Once more:"), two);
    auto* hint = new QLabel;
    form->addRow(hint);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(box);
    connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    auto check = [&] {
        const bool want = on->isChecked(), same = one->text() == two->text();
        one->setEnabled(want), two->setEnabled(want);
        box->button(QDialogButtonBox::Ok)->setEnabled(!want || (!one->text().isEmpty() && same));
        hint->setText(!want ? i18n::tr(QStringLiteral("The file is written unencrypted the next time it is saved."))
                      : !same && !two->text().isEmpty() ? i18n::tr(QStringLiteral("The two are not the same."))
                      : !one->text().isEmpty() && one->text().size() < 12 ? i18n::tr(QStringLiteral("Short: a dozen characters or more, or several words, are much harder to guess."))
                                                                         : QString());
    };
    connect(on, &QCheckBox::toggled, &dlg, check);
    connect(one, &QLineEdit::textChanged, &dlg, check);
    connect(two, &QLineEdit::textChanged, &dlg, check);
    check();
    if (dlg.exec() != QDialog::Accepted) return;
    if (on->isChecked()) {
        QString err;
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const SceneKeyPtr key = makeSceneKey(one->text(), &err);
        QApplication::restoreOverrideCursor();
        if (!key) {
            QMessageBox::warning(this, QStringLiteral("Password Protection"), err);
            return;
        }
        clearAutosave();   // (one written before, unencrypted)
        doc_.seal = key;
        statusLabel_->setText(QStringLiteral("Protected: the file is encrypted when you save it"));
    } else {
        doc_.seal.reset();
        statusLabel_->setText(QStringLiteral("No longer protected: the file is written unencrypted when you save it"));
    }
    doc_.modified = true;
    updateTitle();
}

void MainWindow::newFile() {
    if (!maybeSave()) return;
    clearAutosave();
    viewport_->cancelTool();
    doc_.reset();
    animator_->modelReplaced();
    viewport_->camera() = Camera();
    viewport_->update();
    updateTitle();
}

void MainWindow::open() {
    if (!maybeSave()) return;
    QSettings s;
    QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Open Model"), s.value("files/lastDir").toString(),
                                                QStringLiteral("Forma (*.scena *.forma *.gsketch);;Forma Scene (*.scena);;Forma Body (*.forma);;Wavefront OBJ (*.obj);;3D Printing (*.3mf *.amf *.stl *.ply *.off)") +
                                                    (Plugins::fileFilters(false).isEmpty() ? QString() : ";;" + Plugins::fileFilters(false)));
    if (path.isEmpty()) return;
    s.setValue("files/lastDir", QFileInfo(path).absolutePath());
    openFile(path);
}

namespace {
// Faces in the model (a big world's opening or saving says so at once, before what it does on the GUI thread)
size_t modelFaces(const ModelState& st) {
    size_t n = st.mesh.faces.size();
    for (const ComponentDef& d : st.defs) n += d.mesh.faces.size();
    return n;
}
} // namespace

bool MainWindow::openFile(const QString& path) {
    qInfo("open: %s", qPrintable(path));
    viewport_->cancelTool();
    clearAutosave();   // (the model before was saved, or its changes let go)
    QString err;
    if (FormatPlugin* f = Plugins::forFile(path, false)) {
        const bool ok = importWithPlugin(f, path, true);
        if (ok) addRecentFile(path);
        animator_->modelReplaced();
        return ok;
    }
    if (!printImportFormat(path).isEmpty()) {
        const bool ok = importPrintFile(path, true);
        if (ok) {
            addRecentFile(path);
            animator_->modelReplaced();
        }
        return ok;
    }
    if (path.endsWith(".obj", Qt::CaseInsensitive)) {
        doc_.reset();
        if (forma::importObj(doc_, path, true, 1.0, &err) < 0) {
            QMessageBox::warning(this, QStringLiteral("Open"), err);
            return false;
        }
        doc_.modified = true;
        viewport_->zoomExtents();
        onDocChanged();
        addRecentFile(path);
        animator_->modelReplaced();
        return true;
    }
    QJsonObject view;
    {   // (read on a thread of its own, a window saying how it goes; the document changed here, when it is read)
        BusyWindow busy(this, QStringLiteral("Opening %1").arg(QFileInfo(path).fileName()), false);
        ModelState read;
        SceneAccess access;
        if (!readAsking(busy, path, read, &view, &err, access)) {
            busy.close();
            if (err.isEmpty()) return false;   // (no password given)
            QMessageBox::warning(this, QStringLiteral("Open"), QStringLiteral("Could not open %1:\n%2").arg(path, err));
            return false;
        }
        const bool big = modelFaces(read) > 20000;
        if (big) busy.say(QStringLiteral("Preparing the view…"));
        adoptModel(doc_, std::move(read), path, access.key);
        applyViewState(view);
        styles_->refresh();
        syncStyleActions();
        onDocChanged();
        onSelectionChanged();
        if (big) {   // (its first picture drawn while the window still says so: a big world's takes a moment)
            viewport_->update();
            QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        }
    }
    giveFileThumbnail(path);   // (one without a picture of itself, for the file managers' previews, gets one now)
    addRecentFile(path);
    animator_->modelReplaced();
    return true;
}

QByteArray MainWindow::viewThumbnail() {
    QByteArray png;
    const QImage seen = OffscreenRenderer::instance().modelSeen(doc_.state, mainView_->camera(), doc_.style, kThumbnailSize);
    QBuffer buf(&png);
    if (seen.isNull() || !buf.open(QIODevice::WriteOnly) || !seen.save(&buf, "PNG")) png = modelThumbnail(doc_.state);
    return png;
}

void MainWindow::giveFileThumbnail(const QString& path) {
    const QString ext = QFileInfo(path).suffix().toLower();
    if ((ext != QLatin1String("scena") && ext != QLatin1String("forma")) || !QFileInfo(path).isWritable()) return;
    if (fileThumbnailState(path) != 0) return;   // (one already; or a plain JSON file, that cannot keep one)
    if (thumbnailThread_) thumbnailThread_->wait();
    const QByteArray png = viewThumbnail();
    if (png.isEmpty()) return;
    thumbnailThread_ = QThread::create([path, png] {
        QString err;
        if (addThumbnailToFile(path, png, &err)) qInfo("thumbnail added: %s", qPrintable(path));
        else qWarning("thumbnail not added to %s: %s", qPrintable(path), qPrintable(err));
    });
    connect(thumbnailThread_, &QThread::finished, this, [this, t = thumbnailThread_] {
        t->deleteLater();
        if (thumbnailThread_ == t) thumbnailThread_ = nullptr;
    });
    thumbnailThread_->start(QThread::LowPriority);
}

bool MainWindow::save() {
    // (a scene is saved as .scena; an older .forma, or a body alone, is offered as one beside it)
    if (doc_.filePath.empty() || !QString::fromStdString(doc_.filePath).endsWith(".scena", Qt::CaseInsensitive)) return saveAs();
    QString err;
    if (thumbnailThread_) thumbnailThread_->wait();   // (one adding a picture to the file opened: done before it is written)
    if (doc_.posing()) doc_.exitPose();   // (the model is saved at rest)
    qInfo("save: %s", doc_.filePath.c_str());
    bool saved;
    {   // (written on a thread of its own from a copy, as the view may draw the document meanwhile; the thumbnail is
        // drawn here)
        const QString path = QString::fromStdString(doc_.filePath);
        BusyWindow busy(this, QStringLiteral("Saving %1").arg(QFileInfo(path).fileName()), true);
        const SceneKeyPtr key = sceneKeyOf(doc_);
        if (!key && modelFaces(doc_.state) > 20000) busy.say(QStringLiteral("Drawing the thumbnail…"));
        const QByteArray thumbnail = key ? QByteArray() : viewThumbnail();   // (the file's preview; a protected one has none)
        const ModelState copy = doc_.state;
        const QJsonObject view = viewState();
        saved = busy.run([&] { return writeScena(copy, path, view, thumbnail, &err, key); });
        if (saved && key) forgetPreviews(path);
    }
    if (!saved) {
        qWarning("save failed: %s", qPrintable(err));
        QMessageBox::warning(this, QStringLiteral("Save"), err);
        return false;
    }
    doc_.modified = false;
    clearAutosave();
    updateTitle();
    addRecentFile(QString::fromStdString(doc_.filePath));
    statusLabel_->setText(QStringLiteral("Saved %1").arg(QString::fromStdString(doc_.filePath)));
    return true;
}

bool MainWindow::saveAs() {
    QSettings s;
    QString start = s.value("files/lastDir").toString();
    if (!doc_.filePath.empty()) {   // (an opened .forma: the same name, as a .scena)
        const QFileInfo fi(QString::fromStdString(doc_.filePath));
        start = fi.absoluteDir().filePath(fi.completeBaseName() + QStringLiteral(".scena"));
    }
    QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Save Scene"), start, QString::fromUtf8(kFileFilter));
    if (path.isEmpty()) return false;
    if (!path.endsWith(".scena", Qt::CaseInsensitive)) path += ".scena";
    s.setValue("files/lastDir", QFileInfo(path).absolutePath());
    doc_.filePath = path.toStdString();
    return save();
}

// What File > Import > Files… and a drop take (FORMATS.md: Mass import).
static bool isSceneFile(const QString& p) {
    return p.endsWith(".scena", Qt::CaseInsensitive) || p.endsWith(".forma", Qt::CaseInsensitive) || p.endsWith(".gsketch", Qt::CaseInsensitive);
}
// A file that becomes one component when several are imported at once (a
// plugin's format goes in as the plugin reads it).
static bool isModelFile(const QString& p) {
    if (Plugins::forFile(p, false)) return false;
    return isSceneFile(p) || p.endsWith(".obj", Qt::CaseInsensitive) || !printImportFormat(p).isEmpty();
}
static bool isImportableFile(const QString& p) {
    return isModelFile(p) || Plugins::forFile(p, false) || p.endsWith(".materia", Qt::CaseInsensitive) || p.endsWith(".spina", Qt::CaseInsensitive) ||
           isImageFile(p);
}

// One model file as a prefab-shaped model (AssetLibrary.h: modelAsPrefab), read
// on its own, apart from the document.
bool loadModelPart(const QString& path, double printMetersPerUnit, ModelState& out, QString* err) {
    if (isSceneFile(path)) return loadPrefab(path, out, nullptr, nullptr, err);
    Document tmp;
    if (path.endsWith(".obj", Qt::CaseInsensitive)) {
        if (forma::importObj(tmp, path, true, 1.0, err) < 0) return false;
    } else {
        double unit = printMetersPerUnit;
        printFileUnit(path, unit);   // (the file's own, when it says)
        PrintModel model;
        if (!readPrintFile(path, unit, model, err)) return false;
        if (importPrintModel(tmp, model, QFileInfo(path).completeBaseName().toStdString(), err) == kNone) return false;
    }
    out = std::move(tmp.state);
    return modelAsPrefab(out, path, err);
}

void MainWindow::importFilesDialog() {
    QSettings s;
    QStringList pats = {"*.scena", "*.forma", "*.gsketch", "*.obj", "*.3mf", "*.amf", "*.stl", "*.ply", "*.off", "*.materia", "*.spina"};
    for (const LoadedPlugin& p : Plugins::all())
        if (FormatPlugin* f = p.format; f && f->canImport())
            for (const QString& e : f->extensions()) pats << "*." + e;
    pats.removeDuplicates();
    QString filter = QStringLiteral("Everything Forma reads (%1 *.png *.jpg *.jpeg *.bmp *.tga *.webp)").arg(pats.join(' ')) +
                     QStringLiteral(";;3D Models (*.scena *.forma *.gsketch *.obj *.3mf *.amf *.stl *.ply *.off)") +
                     (Plugins::fileFilters(false).isEmpty() ? QString() : ";;" + Plugins::fileFilters(false)) + QStringLiteral(";;All files (*)");
    const QStringList paths = QFileDialog::getOpenFileNames(this, QStringLiteral("Import Files"), s.value("files/lastDir").toString(), filter);
    if (paths.isEmpty()) return;
    s.setValue("files/lastDir", QFileInfo(paths.first()).absolutePath());
    importFiles(paths);
}

void MainWindow::importFiles(const QStringList& paths) {
    // Folders: the model files in them, all the way down (their textures stay theirs).
    QStringList files, skipped;
    for (const QString& p : paths) {
        const QFileInfo fi(p);
        if (fi.isDir()) {
            QStringList found;
            QDirIterator it(fi.absoluteFilePath(), QDir::Files, QDirIterator::Subdirectories);
            while (it.hasNext()) {
                const QString f = it.next();
                if (isModelFile(f) || Plugins::forFile(f, false)) found << f;
            }
            found.sort(Qt::CaseInsensitive);
            files << found;
        } else if (fi.isFile()) {
            if (isImportableFile(p)) files << fi.absoluteFilePath();
            else skipped << fi.fileName();
        }
    }
    files.removeDuplicates();
    if (files.isEmpty()) {
        if (!skipped.isEmpty()) statusLabel_->setText(QStringLiteral("Forma does not read %1").arg(skipped.join(", ")));
        return;
    }

    // One file: as it has always gone in.
    if (files.size() == 1) {
        const QString& p = files.first();
        if (isSceneFile(p)) {
            if (maybeSave()) openFile(p);
        } else if (p.endsWith(".materia", Qt::CaseInsensitive)) {
            importMateria(p);
        } else if (p.endsWith(".spina", Qt::CaseInsensitive)) {
            importSpina(p);
        } else if (FormatPlugin* f = Plugins::forFile(p, false)) {
            importWithPlugin(f, p, false);
        } else if (!printImportFormat(p).isEmpty()) {
            importPrintFile(p, false);
        } else if (p.endsWith(".obj", Qt::CaseInsensitive)) {
            importObj(p);
        } else if (isImageFile(p)) {
            materials_->addImageMaterial(p);
        }
        return;
    }

    QStringList models, plugged, materias, spinas, images;
    for (const QString& p : files) {
        if (isModelFile(p)) models << p;
        else if (Plugins::forFile(p, false)) plugged << p;
        else if (p.endsWith(".materia", Qt::CaseInsensitive)) materias << p;
        else if (p.endsWith(".spina", Qt::CaseInsensitive)) spinas << p;
        else if (isImageFile(p)) images << p;
    }

    viewport_->cancelTool();
    // The unit of the unitless print files: asked once for all of them.
    double printUnit = 1e-3;
    for (const QString& p : models) {
        double u;
        if (!printImportFormat(p).isEmpty() && !printFileUnit(p, u)) {
            if (!askPrintUnit(QStringLiteral("Import %1 Files").arg(files.size()), printUnit)) return;
            break;
        }
    }

    QStringList report;
    for (const QString& f : skipped) report << QStringLiteral("%1: not a format Forma reads").arg(f);
    int done = 0;
    QProgressDialog progress(QStringLiteral("Importing…"), QStringLiteral("Stop"), 0, models.size() + plugged.size(), this);
    progress.setWindowTitle(QStringLiteral("Import Files"));
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(500);
    int step = 0;
    bool stopped = false;
    auto next = [&](const QString& p) {
        progress.setLabelText(QStringLiteral("Importing %1…").arg(QFileInfo(p).fileName()));
        progress.setValue(step++);
        return !(stopped = stopped || progress.wasCanceled());
    };

    // Models: each a component, in a row along X to the right of what is
    // there, standing on the ground; all of them one undo step.
    if (!models.isEmpty()) {
        Vec3 mn, mx;
        bool any = false;
        flattenModel(doc_.state).bounds(mn, mx, any);
        double cursor = any ? mx.x : 0.0;
        bool gapBefore = any;
        int placed = 0;
        doc_.beginOp(QStringLiteral("Import %1 Files").arg(models.size()).toStdString());
        doc_.selection.clear();
        for (const QString& p : models) {
            if (!next(p)) break;
            ModelState part;
            QString err;
            if (!loadModelPart(p, printUnit, part, &err)) {
                report << QStringLiteral("%1: %2").arg(QFileInfo(p).fileName(), err.isEmpty() ? QStringLiteral("could not be read") : err);
                continue;
            }
            const Id def = importDefinition(doc_, part, 0);
            if (!canPlaceInActive(doc_.state, def)) {
                report << QStringLiteral("%1: a component cannot go inside itself").arg(QFileInfo(p).fileName());
                continue;
            }
            Vec3 dmn, dmx;
            bool dany = false;
            definitionBounds(doc_.state, def, dmn, dmx, dany);
            if (!dany) {
                report << QStringLiteral("%1: has no geometry").arg(QFileInfo(p).fileName());
                continue;
            }
            const double w = dmx.x - dmn.x;
            if (gapBefore) cursor += std::max(0.1 * std::max(w, dmx.y - dmn.y), 1e-3);
            Instance in;
            in.def = def;
            in.parent = doc_.state.activeDef();
            in.xf = Mat4::translation(Vec3(cursor - dmn.x, -dmn.y, -dmn.z));
            if (!part.instances.empty()) in.entity = part.instances[0].entity;
            doc_.state.instances.push_back(in);
            doc_.selection.instances.insert((Id)doc_.state.instances.size() - 1);
            cursor += w;
            gapBefore = true;
            ++placed;
        }
        if (placed > 0) doc_.commitOp();
        else doc_.cancelOp();
        done += placed;
        doc_.notifySelection();
    }
    // A plugin's format: as the plugin reads it, into the open model, a step each.
    for (const QString& p : plugged) {
        if (!next(p)) break;
        if (importWithPlugin(Plugins::forFile(p, false), p, false, &report)) ++done;
    }
    progress.setValue(progress.maximum());

    if (!stopped && !materias.isEmpty()) {
        doc_.beginOp(materias.size() == 1 ? "Import Material" : "Import Materials");
        int added = 0;
        for (const QString& p : materias) {
            QFile f(p);
            Material m;
            QString err = f.open(QIODevice::ReadOnly) ? QString() : f.errorString();
            if (err.isEmpty() && materialFromMateria(f.readAll(), m, &err)) {
                doc_.addMaterial(m);
                ++added;
            } else {
                report << QStringLiteral("%1: %2").arg(QFileInfo(p).fileName(), err);
            }
        }
        if (added) doc_.commitOp();
        else doc_.cancelOp();
        done += added;
    }
    if (!stopped)
        for (const QString& p : spinas) {   // (bones onto the model: the last one read wins)
            importSpina(p);
            ++done;
        }
    if (!stopped)
        for (const QString& p : images) {
            materials_->addImageMaterial(p);
            ++done;
        }

    if (!models.isEmpty() || !plugged.isEmpty()) viewport_->zoomExtents();
    onDocChanged();
    onSelectionChanged();
    QString msg = QStringLiteral("Imported %1 of %2 files").arg(done).arg(files.size() + skipped.size());
    if (stopped) msg += QStringLiteral(" (stopped)");
    statusLabel_->setText(msg);
    if (!report.isEmpty()) {
        QMessageBox box(QMessageBox::Warning, QStringLiteral("Import Files"),
                        QStringLiteral("%1. %2 could not be imported or had something to say.").arg(msg).arg(report.size()), QMessageBox::Ok, this);
        if (report.size() <= 8) box.setInformativeText(report.join('\n'));
        else box.setDetailedText(report.join('\n'));
        box.exec();
    }
}

void MainWindow::importObj(QString path) {
    QSettings s;
    if (path.isEmpty()) {
        path = QFileDialog::getOpenFileName(this, QStringLiteral("Import OBJ"), s.value("files/lastDir").toString(), QStringLiteral("Wavefront OBJ (*.obj)"));
        if (path.isEmpty()) return;
        s.setValue("files/lastDir", QFileInfo(path).absolutePath());
    }
    viewport_->cancelTool();
    QString err;
    doc_.beginOp("Import");
    int n = forma::importObj(doc_, path, true, 1.0, &err);
    if (n < 0) {
        doc_.cancelOp();
        QMessageBox::warning(this, QStringLiteral("Import"), err);
        return;
    }
    doc_.commitOp();
    viewport_->zoomExtents();
    onDocChanged();
    statusLabel_->setText(QStringLiteral("Imported %1 faces from %2").arg(n).arg(QFileInfo(path).fileName()));
}

bool MainWindow::importWithPlugin(FormatPlugin* f, const QString& path, bool intoEmpty, QStringList* report) {
    viewport_->cancelTool();
    if (intoEmpty) doc_.reset();
    QStringList msgs;
    doc_.beginOp(QStringLiteral("Import %1").arg(f->formatName()).toStdString());
    if (!f->importFile(doc_, path, &msgs)) {
        doc_.cancelOp();
        if (report) *report << QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), msgs.isEmpty() ? QStringLiteral("could not be read") : msgs.join(' '));
        else
            QMessageBox::warning(this, intoEmpty ? QStringLiteral("Open") : QStringLiteral("Import"),
                                 QStringLiteral("Could not read %1:\n%2").arg(path, msgs.join('\n')));
        return false;
    }
    doc_.commitOp();
    if (intoEmpty) doc_.clearHistory();
    doc_.modified = true;
    viewport_->zoomExtents();
    onDocChanged();
    onSelectionChanged();
    if (!msgs.isEmpty()) {
        if (report) *report << QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), msgs.join(' '));
        else QMessageBox::information(this, f->formatName(), msgs.join('\n'));
    }
    statusLabel_->setText(QStringLiteral("Read %1").arg(QFileInfo(path).fileName()));
    return true;
}

void MainWindow::importPlugin(FormatPlugin* f) {
    QSettings s;
    QStringList pats;
    for (const QString& e : f->extensions()) pats << "*." + e;
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Import %1").arg(f->formatName()), s.value("files/lastDir").toString(),
                                                      QStringLiteral("%1 (%2)").arg(f->formatName(), pats.join(' ')));
    if (path.isEmpty()) return;
    s.setValue("files/lastDir", QFileInfo(path).absolutePath());
    importWithPlugin(f, path, false);
}

void MainWindow::exportPlugin(FormatPlugin* f) {
    QSettings s;
    QStringList pats;
    for (const QString& e : f->extensions()) pats << "*." + e;
    QString path = QFileDialog::getSaveFileName(this, exportTitle(f->formatName()), s.value("files/lastDir").toString(),
                                                QStringLiteral("%1 (%2)").arg(f->formatName(), pats.join(' ')));
    if (path.isEmpty()) return;
    if (!f->extensions().isEmpty() && !f->extensions().contains(QFileInfo(path).suffix().toLower())) path += "." + f->extensions().first();
    s.setValue("files/lastDir", QFileInfo(path).absolutePath());
    QStringList msgs;
    if (!f->exportFile(exportDoc(), path, &msgs)) {
        QMessageBox::warning(this, QStringLiteral("Export"), QStringLiteral("Could not write %1:\n%2").arg(path, msgs.join('\n')));
        return;
    }
    if (!msgs.isEmpty()) QMessageBox::information(this, f->formatName(), msgs.join('\n'));
    statusLabel_->setText(QStringLiteral("Exported %1").arg(path));
}

void MainWindow::runGeneratorPlugin(GeneratorPlugin* g) {
    viewport_->cancelTool();
    if (!g->configure(this)) return;
    Generated made;
    QString why;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = g->generate(made, &why);
    QApplication::restoreOverrideCursor();
    if (!ok || made.mesh.aliveFaceCount() == 0) {
        QMessageBox::information(this, g->commandName(), why.isEmpty() ? QStringLiteral("It made nothing.") : why);
        return;
    }
    const std::string name = made.name.empty() ? g->commandName().toStdString() : made.name;
    startMeshPlacement(std::move(made.mesh), name, {}, nullptr, std::move(made.materials));
    updateTitle();
    onDocChanged();
}

void MainWindow::runToolPlugin(ToolPlugin* t) {
    viewport_->cancelTool();
    QString why;
    if (!t->canRun(doc_, &why)) {
        QMessageBox::information(this, t->commandName(), why.isEmpty() ? QStringLiteral("It can't run on what is selected.") : why);
        return;
    }
    t->run(doc_, this);
    if (doc_.inOp()) doc_.cancelOp(); // (a plugin that forgot to finish its step changes nothing)
    updateTitle();
    onDocChanged();
    onSelectionChanged();
}

void MainWindow::showPlugins() {
    PluginBrowser dlg(this);
    connect(&dlg, &PluginBrowser::restartRequested, this, [this] {
        if (!maybeSave()) return;
        // The same program again, with the model that is open.
        QStringList args;
        if (!doc_.filePath.empty()) args << QString::fromStdString(doc_.filePath);
        doc_.modified = false;
        if (QProcess::startDetached(QCoreApplication::applicationFilePath(), args)) qApp->quit();
    });
    dlg.exec();
}

QString MainWindow::exportTitle(const QString& format) const {
    return exportSource_ ? QStringLiteral("Export Selection as %1").arg(format) : QStringLiteral("Export %1").arg(format);
}

bool MainWindow::exportSelection(const std::function<void()>& exportFn) {
    if (doc_.selection.empty()) return false;
    viewport_->cancelTool();
    Document part;
    part.state = extractSelection(doc_.state, doc_.selection);
    part.units = doc_.units;
    part.style = doc_.style;
    part.seal = doc_.seal;   // (a part of a protected model, as a .scena: protected the same)
    if (exportFn) {
        exportSource_ = &part;
        exportFn();
        exportSource_ = nullptr;
        return true;
    }
    // As a model of its own.
    QSettings s;
    QString path = QFileDialog::getSaveFileName(this, exportTitle(QStringLiteral("Forma Scene")), s.value("files/lastDir").toString(),
                                                QStringLiteral("Forma scene (*.scena)"));
    if (path.isEmpty()) return true;
    if (!path.endsWith(".scena", Qt::CaseInsensitive)) path += ".scena";
    s.setValue("files/lastDir", QFileInfo(path).absolutePath());
    QString err;
    if (!saveNative(part, path, {}, &err)) QMessageBox::warning(this, QStringLiteral("Export"), err);
    else statusLabel_->setText(QStringLiteral("Exported the selection to %1").arg(path));
    return true;
}

void MainWindow::exportPart(const QString& ext) {
    QSettings s;
    const bool body = ext == QLatin1String("forma");
    QString path = QFileDialog::getSaveFileName(this, exportTitle(body ? QStringLiteral("Forma Body") : QStringLiteral("Bones")),
                                                s.value("files/lastDir").toString(),
                                                body ? QStringLiteral("Forma body (*.forma)") : QStringLiteral("Forma bones (*.spina)"));
    if (path.isEmpty()) return;
    if (!path.endsWith("." + ext, Qt::CaseInsensitive)) path += "." + ext;
    s.setValue("files/lastDir", QFileInfo(path).absolutePath());
    if (doc_.posing()) doc_.exitPose();
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return void(QMessageBox::warning(this, QStringLiteral("Export"), f.errorString()));
    f.write(body ? modelToBody(doc_.state) : modelToSpina(doc_.state));
    if (!f.commit()) return void(QMessageBox::warning(this, QStringLiteral("Export"), f.errorString()));
    statusLabel_->setText(QStringLiteral("Exported %1").arg(path));
}

void MainWindow::importSpina(QString path) {
    QSettings s;
    if (path.isEmpty())
        path = QFileDialog::getOpenFileName(this, QStringLiteral("Import Bones"), s.value("files/lastDir").toString(), QStringLiteral("Forma bones (*.spina)"));
    if (path.isEmpty()) return;
    QFile f(path);
    QString err = f.open(QIODevice::ReadOnly) ? QString() : f.errorString();
    if (doc_.posing()) doc_.exitPose();
    doc_.beginOp("Import Bones");
    if (err.isEmpty() && spinaIntoModel(f.readAll(), doc_.state, &err)) doc_.commitOp();
    else {
        doc_.cancelOp();
        QMessageBox::warning(this, QStringLiteral("Import Bones"), QStringLiteral("Could not read %1:\n%2").arg(path, err));
        return;
    }
    onDocChanged();
    statusLabel_->setText(QStringLiteral("Bones from %1").arg(path));
}

void MainWindow::importMateria(QString path) {
    QSettings s;
    if (path.isEmpty())
        path = QFileDialog::getOpenFileName(this, QStringLiteral("Import Material"), s.value("files/lastDir").toString(), QStringLiteral("Forma material (*.materia)"));
    if (path.isEmpty()) return;
    QFile f(path);
    Material m;
    QString err = f.open(QIODevice::ReadOnly) ? QString() : f.errorString();
    if (!err.isEmpty() || !materialFromMateria(f.readAll(), m, &err))
        return void(QMessageBox::warning(this, QStringLiteral("Import Material"), QStringLiteral("Could not read %1:\n%2").arg(path, err)));
    doc_.beginOp("Import Material");
    doc_.addMaterial(m);
    doc_.commitOp();
    onDocChanged();
    statusLabel_->setText(QStringLiteral("Material %1 added").arg(QString::fromStdString(m.name)));
}

void MainWindow::exportObj() {
    QSettings s;
    QString path = QFileDialog::getSaveFileName(this, exportTitle(QStringLiteral("OBJ")), s.value("files/lastDir").toString(),
                                                QStringLiteral("Wavefront OBJ (*.obj)"));
    if (path.isEmpty()) return;
    if (!path.endsWith(".obj", Qt::CaseInsensitive)) path += ".obj";
    QString err;
    if (!forma::exportObj(exportDoc(), path, {}, &err)) QMessageBox::warning(this, QStringLiteral("Export"), err);
    else statusLabel_->setText(QStringLiteral("Exported %1").arg(path));
}

void MainWindow::exportGltf() {
    QSettings s;
    QString path = QFileDialog::getSaveFileName(this, exportTitle(QStringLiteral("glTF")), s.value("files/lastDir").toString(),
                                                QStringLiteral("glTF 2.0 (*.gltf)"));
    if (path.isEmpty()) return;
    if (!path.endsWith(".gltf", Qt::CaseInsensitive)) path += ".gltf";
    QString err;
    if (!forma::exportGltf(exportDoc(), path, &err)) QMessageBox::warning(this, QStringLiteral("Export"), err);
    else statusLabel_->setText(QStringLiteral("Exported %1").arg(path));
}

void MainWindow::exportStl() { exportForPrint((int)PrintFormat::StlBinary); }

void MainWindow::exportForPrint(int format) {
    const auto fmt = (PrintFormat)format;
    // Unit: the model's own by default (that is what "keeping units" means for
    // the formats without a unit field).
    QDialog dlg(this);
    dlg.setWindowTitle(exportTitle(QString::fromLatin1(printFormatName(fmt))));
    auto* form = new QFormLayout(&dlg);
    auto* unitBox = new QComboBox(&dlg);
    unitBox->setObjectName(QStringLiteral("PrintUnit"));
    unitBox->addItems({QStringLiteral("Millimeters"), QStringLiteral("Centimeters"), QStringLiteral("Meters"), QStringLiteral("Inches"), QStringLiteral("Feet")});
    unitBox->setCurrentIndex((int)doc_.units.unit);
    form->addRow(QStringLiteral("Unit:"), unitBox);
    auto* note = new QLabel(&dlg);
    note->setProperty("hint", true);
    note->setWordWrap(true);
    auto updateNote = [&] {
        const auto u = (LengthUnit)unitBox->currentIndex();
        const bool declared = fmt == PrintFormat::ThreeMF || fmt == PrintFormat::Amf;
        QString t = declared ? QStringLiteral("The unit is stored in the file (%1); slicers scale it correctly.").arg(QString::fromLatin1(printUnitName(fmt, u)))
                             : QStringLiteral("This format has no unit field: numbers are written in %1. Most slicers assume millimeters.")
                                   .arg(unitBox->currentText().toLower());
        if (printUnitFor(fmt, u) != u) t += QStringLiteral(" AMF has no centimeters, millimeters are used.");
        Vec3 mn, mx;
        bool any = false;
        flattenModel(exportDoc().state).bounds(mn, mx, any);
        if (any) {
            const double k = 1.0 / Units::toMeters(printUnitFor(fmt, u));
            const Vec3 d = (mx - mn) * k;
            t += QStringLiteral("\nSize: %1 × %2 × %3").arg(d.x, 0, 'g', 6).arg(d.y, 0, 'g', 6).arg(d.z, 0, 'g', 6);
        }
        note->setText(t);
    };
    updateNote();
    connect(unitBox, &QComboBox::currentIndexChanged, &dlg, updateNote);
    form->addRow(note);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    form->addRow(box);
    connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted) return;
    const auto unit = (LengthUnit)unitBox->currentIndex();

    QSettings s;
    const QString ext = QString::fromLatin1(printFormatExtension(fmt));
    QString path = QFileDialog::getSaveFileName(this, dlg.windowTitle(), s.value("files/lastDir").toString(),
                                                QStringLiteral("%1 (*.%2)").arg(QString::fromLatin1(printFormatName(fmt)), ext));
    if (path.isEmpty()) return;
    if (!path.endsWith("." + ext, Qt::CaseInsensitive)) path += "." + ext;
    s.setValue("files/lastDir", QFileInfo(path).absolutePath());
    QString err;
    if (!exportPrint(exportDoc(), path, fmt, unit, &err)) QMessageBox::warning(this, QStringLiteral("Export"), err);
    else statusLabel_->setText(QStringLiteral("Exported %1 (%2)").arg(path, QString::fromLatin1(printUnitName(fmt, unit))));
}

void MainWindow::applyUiSizes() {
    // Window > Settings: toolbar icons at the chosen size (the large tool
    // set's a little bigger, as it was).
    const int px = Theme::current().iconSize;
    for (QToolBar* tb : findChildren<QToolBar*>(Qt::FindDirectChildrenOnly)) {
        if (tb->objectName() == QLatin1String("LargeToolSet")) {
            for (QToolButton* b : tb->findChildren<QToolButton*>()) b->setIconSize(QSize(px * 7 / 6, px * 7 / 6));
        } else {
            tb->setIconSize(QSize(px, px));
        }
    }
}

void MainWindow::importForPrint(const QString& ext) {
    QSettings s;
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Import %1").arg(ext.toUpper()), s.value("files/lastDir").toString(),
                                                      QStringLiteral("%1 (*.%2)").arg(ext.toUpper(), ext));
    if (path.isEmpty()) return;
    s.setValue("files/lastDir", QFileInfo(path).absolutePath());
    importPrintFile(path, false);
}

bool MainWindow::askPrintUnit(const QString& title, double& metersPerUnit) {
    QSettings s;
    QDialog dlg(this);
    dlg.setWindowTitle(title);
    auto* form = new QFormLayout(&dlg);
    auto* note = new QLabel(QStringLiteral("The file does not say which unit its numbers are in. 3D printing files are usually in millimeters."), &dlg);
    note->setWordWrap(true);
    form->addRow(note);
    auto* unit = new QComboBox(&dlg);
    unit->setObjectName(QStringLiteral("ImportUnit"));
    unit->addItems({QStringLiteral("Millimeters"), QStringLiteral("Centimeters"), QStringLiteral("Meters"), QStringLiteral("Inches"), QStringLiteral("Feet")});
    unit->setCurrentIndex(std::clamp(s.value("files/printImportUnit", 0).toInt(), 0, 4));
    form->addRow(QStringLiteral("Unit:"), unit);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    form->addRow(box);
    connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted) return false;
    s.setValue("files/printImportUnit", unit->currentIndex());
    metersPerUnit = Units::toMeters((LengthUnit)unit->currentIndex());
    return true;
}

bool MainWindow::importPrintFile(const QString& path, bool intoEmpty) {
    viewport_->cancelTool();
    // STL, PLY and OFF have no unit: Forma's own say it in a comment,
    // for the others ask (slicers take millimeters).
    double metersPerUnit = 1e-3;
    if (!printFileUnit(path, metersPerUnit) && !askPrintUnit(QStringLiteral("Import %1").arg(QFileInfo(path).fileName()), metersPerUnit)) return false;
    // Read and joined up on a thread of its own, into a model of its own (a scan of a million triangles takes
    // seconds), and only then put into this one.
    size_t triangles = 0;
    QString err;
    Document read;
    if (!intoEmpty) read.state.materials = doc_.state.materials;
    Id made = kNone;
    {
        Log::doing(qPrintable(QStringLiteral("Import ") + QFileInfo(path).fileName()));
        BusyWindow busy(this, QStringLiteral("Importing %1").arg(QFileInfo(path).fileName()), false);
        const bool ok = busy.run([&] {
            PrintModel model;
            if (!readPrintFile(path, metersPerUnit, model, &err)) return false;
            triangles = model.tris.size();
            made = importPrintModel(read, model, QFileInfo(path).completeBaseName().toStdString(), &err);
            return true;
        });
        busy.close();
        if (!ok || made == kNone) {
            QMessageBox::warning(this, QStringLiteral("Import"), ok ? err : QStringLiteral("Could not read %1:\n%2").arg(path, err));
            return false;
        }
    }
    if (intoEmpty) doc_.reset();
    doc_.beginOp("Import");
    ComponentDef def = std::move(read.state.defs[read.state.instances[made].def]);
    def.name = uniqueComponentName(doc_.state, def.name);
    if (read.state.materials.size() != doc_.state.materials.size()) {
        doc_.state.materials = std::move(read.state.materials);
        ++doc_.materialsRevision;
    }
    doc_.state.defs.push_back(std::move(def));
    Instance placed;
    placed.def = (Id)doc_.state.defs.size() - 1;
    placed.parent = doc_.state.activeDef();
    doc_.state.instances.push_back(placed);
    const Id inst = (Id)doc_.state.instances.size() - 1;
    doc_.selection.clear();
    doc_.selection.instances.insert(inst);
    doc_.commitOp();
    if (intoEmpty) {
        doc_.clearHistory();
        doc_.modified = true;
    }
    doc_.notifySelection();
    viewport_->zoomExtents();
    Vec3 mn, mx;
    instanceBounds(doc_.state, inst, mn, mx);
    const Vec3 size = mx - mn;
    statusLabel_->setText(QStringLiteral("Imported %1 triangles as the component \"%2\", %3 × %4 × %5")
                              .arg(triangles)
                              .arg(QString::fromStdString(doc_.state.defs[doc_.state.instances[inst].def].name))
                              .arg(QString::fromStdString(doc_.units.format(size.x)), QString::fromStdString(doc_.units.format(size.y)),
                                   QString::fromStdString(doc_.units.format(size.z))));
    return true;
}

void MainWindow::say(const QString& message, int ms) { statusBar()->showMessage(i18n::tr(message), ms); }

void MainWindow::showSettings() {
    SettingsDialog dlg(this);
    dlg.exec();
    viewport_->update();
    if (!dlg.languageChanged()) return;
    // The language changes when Forma starts again: now, if asked (the model saved or not, as on closing).
    QMessageBox ask(QMessageBox::Question, QStringLiteral("Language"),
                    QStringLiteral("The language changes when Forma starts again. Restart now?"), QMessageBox::NoButton, this);
    QPushButton* now = ask.addButton(QStringLiteral("Restart Now"), QMessageBox::AcceptRole);
    ask.addButton(QStringLiteral("Later"), QMessageBox::RejectRole);
    ask.exec();
    if (ask.clickedButton() != now) return;
    const QString file = QString::fromStdString(doc_.filePath);
    if (!close()) return; // (Cancel on "save changes?")
    QStringList args;
    if (!file.isEmpty() && QFileInfo::exists(file)) args << file;
    QProcess::startDetached(QCoreApplication::applicationFilePath(), args);
}

QStringList MainWindow::recentFiles() const {
    QStringList out;
    for (const QString& p : QSettings().value("files/recent").toStringList())
        if (QFileInfo::exists(p) && !out.contains(p)) out << p;
    return out;
}

void MainWindow::addRecentFile(const QString& path) {
    const QString abs = QFileInfo(path).absoluteFilePath();
    QStringList list = QSettings().value("files/recent").toStringList();
    list.removeAll(abs);
    list.prepend(abs);
    while (list.size() > 12) list.removeLast();
    QSettings().setValue("files/recent", list);
    rebuildRecentMenu();
}

void MainWindow::clearRecentFiles() {
    QSettings().remove("files/recent");
    rebuildRecentMenu();
}

void MainWindow::rebuildRecentMenu() {
    if (!recentMenu_) return;
    recentMenu_->clear();
    const QStringList list = recentFiles();
    for (int i = 0; i < list.size(); ++i) {
        const QString path = list[i];
        QString label = QFileInfo(path).fileName();
        if (i < 9) label = QStringLiteral("&%1  %2").arg(i + 1).arg(label);
        QAction* a = recentMenu_->addAction(label, this, [this, path] {
            if (!maybeSave()) return;
            openFile(path);
        });
        a->setToolTip(path);
        a->setStatusTip(path);
    }
    if (list.isEmpty()) recentMenu_->addAction(QStringLiteral("No recent files"))->setEnabled(false);
    else {
        recentMenu_->addSeparator();
        recentMenu_->addAction(QStringLiteral("Clear Recent Files"), this, [this] { clearRecentFiles(); });
    }
    recentMenu_->setEnabled(true);
}

// Edit > Checkpoints: keep the model as it is, or go back to how it was (io/Checkpoints.h).
void MainWindow::fillCheckpointMenu(QMenu* menu) {
    menu->clear();
    menu->addAction(QStringLiteral("Save Checkpoint…"), this, [this] {
        if (doc_.filePath.empty() && !saveAs()) return;
        bool ok = false;
        const QString name = QInputDialog::getText(this, QStringLiteral("Save Checkpoint"), QStringLiteral("Name:"), QLineEdit::Normal,
                                                   QString::fromStdString(doc_.undoName()), &ok);
        if (!ok) return;
        Checkpoint c;
        QString e;
        if (!saveCheckpoint(doc_, name, QString::fromStdString(doc_.author), &c, &e)) QMessageBox::warning(this, QStringLiteral("Save Checkpoint"), e);
        else say(QStringLiteral("Checkpoint saved: %1").arg(c.name), 5000);
    });
    const auto all = checkpoints(QString::fromStdString(doc_.filePath));
    if (all.empty()) return;
    menu->addSeparator();
    for (size_t i = all.size(), shown = 0; i-- > 0 && shown < 40; ++shown) {   // (the latest first)
        const Checkpoint& c = all[i];
        QString label = c.name;
        label.replace(QLatin1Char('&'), QStringLiteral("&&"));
        label += QLatin1Char('\t') + QLocale().toString(c.time, QLocale::ShortFormat);
        QAction* a = menu->addAction(label, this, [this, n = c.number, name = c.name] {
            QString password;
            if (doc_.seal) {
                bool ok = false;
                password = QInputDialog::getText(this, QStringLiteral("Checkpoints"), QStringLiteral("Password:"), QLineEdit::Password, {}, &ok);
                if (!ok) return;
            }
            QString e;
            if (!restoreCheckpoint(doc_, n, &e, password)) {
                QMessageBox::warning(this, QStringLiteral("Checkpoints"), e);
                return;
            }
            viewport_->update();
            say(QStringLiteral("Back to checkpoint: %1 (Undo takes it back)").arg(name), 6000);
        });
        a->setToolTip(c.author);
    }
}

QJsonObject MainWindow::viewState() const {
    QJsonObject o;
    const Camera& c = viewport_->camera();
    QJsonObject cam;
    cam["eye"] = vec(c.eye);
    cam["target"] = vec(c.target);
    cam["fov"] = c.fovY;
    cam["perspective"] = c.perspective;
    o["camera"] = cam;
    o["style"] = styleToJson(doc_.style);
    o["units"] = (int)doc_.units.unit;
    o["precision"] = doc_.units.precision;
    o["lengthSnap"] = (int)doc_.units.snap;
    o["snapStep"] = doc_.units.snapStep;
    o["alignStep"] = doc_.units.alignStep;
    return o;
}

void MainWindow::applyViewState(const QJsonObject& o) {
    Camera& c = viewport_->camera();
    if (o.contains("camera")) {
        QJsonObject cam = o["camera"].toObject();
        c.eye = vec(cam["eye"], c.eye);
        c.target = vec(cam["target"], c.target);
        c.fovY = cam["fov"].toDouble(35.0);
        c.perspective = cam["perspective"].toBool(true);
    } else {
        viewport_->zoomExtents();
    }
    if (o.contains("style")) styleFromJson(o["style"].toObject(), doc_.style);
    if (o.contains("units")) doc_.units.unit = (LengthUnit)std::clamp(o["units"].toInt(), 0, 4);
    if (o.contains("precision")) doc_.units.precision = std::clamp(o["precision"].toInt(), 0, 6);
    if (o.contains("lengthSnap")) doc_.units.snap = (Units::Snap)std::clamp(o["lengthSnap"].toInt(), 0, 2);
    if (o.contains("snapStep")) doc_.units.snapStep = std::max(1e-6, o["snapStep"].toDouble());
    if (o.contains("alignStep")) doc_.units.alignStep = std::clamp(o["alignStep"].toDouble(), 0.0, 0.01);
    viewport_->update();
}

// ---------------------------------------------------------------------------
// Editing commands
// ---------------------------------------------------------------------------

// Geometry goes to the system clipboard as .forma JSON under this type, so
// it can be pasted into any Forma window or process.
static const QString kClipMime = QStringLiteral("application/x-forma");

void MainWindow::copySelection(bool cut) {
    if (doc_.selection.empty()) return;
    const ModelState clip = extractSelection(doc_.state, doc_.selection);
    const Mesh& m = clip.mesh;
    const size_t count = m.faces.size() + m.edges.size() + clip.instances.size();
    auto* md = new QMimeData;
    md->setData(kClipMime, modelToJson(clip));
    QApplication::clipboard()->setMimeData(md);
    if (cut) deleteSelection();
    statusLabel_->setText(cut ? QStringLiteral("Cut %1 entities").arg(count) : QStringLiteral("Copied %1 entities").arg(count));
}

bool MainWindow::pasteImages(const QMimeData* md) {
    QPoint local = viewport_->mapFromGlobal(QCursor::pos());
    if (!viewport_->rect().contains(local)) local = viewport_->rect().center();
    if (md->hasImage()) {
        QImage img = qvariant_cast<QImage>(md->imageData());
        if (!img.isNull()) return viewport_->addImagePlane(textureFromImage(img), QStringLiteral("Pasted image"), local.x(), local.y());
    }
    bool any = false;
    if (md->hasUrls()) {
        for (const QUrl& u : md->urls()) {
            if (!u.isLocalFile() || !isImageFile(u.toLocalFile())) continue;
            if (!any) any = viewport_->addImagePlane(u.toLocalFile(), local.x(), local.y());
            else materials_->addImageMaterial(u.toLocalFile());
        }
    }
    return any;
}

void MainWindow::paste() {
    const QMimeData* md = QApplication::clipboard()->mimeData();
    if (!md) return;
    viewport_->cancelTool();
    ModelState c;
    if (!md->hasFormat(kClipMime) || !modelFromJson(md->data(kClipMime), c)) {
        if (!pasteImages(md)) statusLabel_->setText(QStringLiteral("Nothing to paste: copy Forma geometry or an image first."));
        return;
    }
    viewport_->setTool(ToolId::Move);
    Mesh& m = doc_.mesh();
    doc_.beginOp("Paste");
    // Map clipboard materials onto document materials (when they look the same).
    std::vector<Id> matMap(c.materials.size(), kNone);
    for (size_t i = 0; i < c.materials.size(); ++i) {
        const Material& cm = c.materials[i];
        for (Id j = 0; j < (Id)doc_.state.materials.size(); ++j) {
            if (sameMaterial(doc_.state.materials[j], cm)) matMap[i] = j;
        }
    }
    auto mapMat = [&](Id id) -> Id {
        if (id < 0 || id >= (Id)matMap.size()) return kNone;
        if (matMap[id] == kNone) matMap[id] = doc_.addMaterial(c.materials[id]);
        return matMap[id];
    };
    // Pasted vertices stay separate from the model (no weld): the paste lands
    // in place and is moved next; the move welds wherever it is dropped.
    std::vector<Id> vmap(c.mesh.vertices.size());
    for (size_t i = 0; i < c.mesh.vertices.size(); ++i) {
        vmap[i] = m.addVertexRaw(c.mesh.vertices[i].p);
        for (PaintWeight w : c.mesh.vertices[i].paint)
            if ((w.material = mapMat(w.material)) != kNone) m.vertices[vmap[i]].paint.push_back(w);
    }
    Selection sel;
    std::map<Id, Id> curveMap;
    for (const Edge& e : c.mesh.edges) {
        Id ne = m.addEdgeRaw(vmap[e.v[0]], vmap[e.v[1]]);
        if (ne == kNone) continue;
        m.edges[ne].soft = e.soft;
        m.edges[ne].smooth = e.smooth;
        m.edges[ne].hidden = false; // pasted copies of hidden geometry show
        if (e.curve != kNone) {
            if (!curveMap.count(e.curve)) curveMap[e.curve] = m.newCurveId();
            m.edges[ne].curve = curveMap[e.curve];
        }
        sel.edges.insert(ne);
    }
    for (const Face& f : c.mesh.faces) {
        std::vector<Id> o;
        for (Id v : f.outer) o.push_back(vmap[v]);
        std::vector<std::vector<Id>> hs;
        for (const auto& h : f.holes) {
            std::vector<Id> nh;
            for (Id v : h) nh.push_back(vmap[v]);
            hs.push_back(nh);
        }
        Id nf = m.addFaceRaw(o, hs, f.normal);
        if (nf == kNone) continue;
        m.faces[nf].front = f.front;
        m.faces[nf].back = f.back;
        m.faces[nf].front.material = mapMat(f.front.material);
        m.faces[nf].back.material = mapMat(f.back.material);
        m.faces[nf].hidden = false;
        sel.faces.insert(nf);
    }
    // Components: reuse a definition with the same identity so pasted copies
    // stay linked to the originals. Materials merge on the way in.
    for (const Instance& in : c.instances) {
        if (in.parent != kNone) continue;
        if (in.def < 0 && in.entity.isEntity()) {   // (a point entity: no component to bring)
            Instance ni = in;
            ni.parent = doc_.state.activeDef();
            ni.alive = true;
            doc_.state.instances.push_back(ni);
            sel.instances.insert((Id)doc_.state.instances.size() - 1);
            continue;
        }
        if (in.def < 0 || in.def >= (Id)c.defs.size()) continue;
        const Id d = importDefinition(doc_, c, in.def);
        if (d == kNone) continue;
        if (!canPlaceInActive(doc_.state, d)) {
            // Into itself: paste its geometry instead.
            appendMesh(m, c.defs[in.def].mesh, in.xf, nullptr, nullptr, false, &sel);
            continue;
        }
        Instance ni = in;
        ni.def = d;
        ni.parent = doc_.state.activeDef();
        ni.alive = true;
        doc_.state.instances.push_back(ni);
        sel.instances.insert((Id)doc_.state.instances.size() - 1);
    }
    if (!doc_.editingComponent())
        for (const SceneObject& o : c.objects) sel.objects.insert(doc_.addObject(o));
    doc_.selection = sel;
    doc_.validateSelection();
    doc_.notifySelection();
    // Grab the paste by the bottom corner of its bounding box and let it follow
    // the cursor; the click that places it finishes the "Paste" operation.
    Vec3 mn(1e300, 1e300, 1e300);
    bool any = false;
    auto grow = [&](const Vec3& p) {
        for (int k = 0; k < 3; ++k) mn[k] = std::min(mn[k], p[k]);
        any = true;
    };
    for (Id v : selectionVertices(doc_.mesh(), sel)) grow(doc_.mesh().pos(v));
    for (Id i : sel.instances) {
        Vec3 a, b;
        if (instanceBounds(doc_.state, i, a, b)) grow(a);
    }
    for (Id o : sel.objects) grow(doc_.state.objects[o].pos);
    QPoint local = viewport_->mapFromGlobal(QCursor::pos());
    if (!viewport_->rect().contains(local)) local = viewport_->rect().center();
    auto* move = dynamic_cast<MoveTool*>(viewport_->tool());
    if (!any || !move || !move->startPlacement(mn, local.x(), local.y())) {
        doc_.commitOp();
        statusLabel_->setText(QStringLiteral("Pasted in place."));
        return;
    }
    viewport_->setFocus();
    viewport_->update();
}

void MainWindow::deleteSelection() {
    if (doc_.selection.empty()) return;
    viewport_->cancelTool();
    Mesh& m = doc_.mesh();
    doc_.beginOp("Erase");
    for (Id f : doc_.selection.faces) m.eraseFace(f);
    // An edge between two faces in one plane goes and they become one face
    // (as with the Eraser); otherwise the faces it bounds go with it.
    for (Id e : doc_.selection.edges) m.eraseEdge(e, true);
    for (Id v : doc_.selection.verts)   // (a vertex: the edges that meet at it, the faces as an edge's erasing takes them)
        if (v >= 0 && v < (Id)m.vertices.size() && m.vertices[v].alive)
            for (Id e : std::vector<Id>(m.vertexEdges(v).begin(), m.vertexEdges(v).end()))
                if (m.edges[e].alive) m.eraseEdge(e, true);
    for (Id i : doc_.selection.instances) doc_.state.instances[i].alive = false;
    for (Id o : doc_.selection.objects) doc_.state.objects[o].alive = false;
    for (Id b : doc_.selection.bones) doc_.state.activeSkeleton().remove(b);   // (its children hang from its parent)
    m.removeOrphanVertices();
    m.touch();
    doc_.selection.clear();
    doc_.commitOp();
    doc_.notifySelection();
}

void MainWindow::selectAll() {
    const Mesh& m = doc_.mesh();
    doc_.selection.clear();
    for (Id f = 0; f < (Id)m.faces.size(); ++f)
        if (m.faces[f].alive && !m.faces[f].hidden) doc_.selection.faces.insert(f);
    for (Id e = 0; e < (Id)m.edges.size(); ++e)
        if (m.edges[e].alive && !m.edges[e].hidden) doc_.selection.edges.insert(e);
    const auto& insts = doc_.state.instances;
    for (Id i = 0; i < (Id)insts.size(); ++i)
        if (insts[i].alive && !insts[i].hidden && insts[i].parent == doc_.state.activeDef()) doc_.selection.instances.insert(i);
    const auto& objs = doc_.state.objects;
    for (Id i = 0; i < (Id)objs.size() && !doc_.editingComponent() && doc_.style.showObjects; ++i)
        if (objs[i].alive) doc_.selection.objects.insert(i);
    doc_.dropLocked(doc_.selection);   // (locked things: passed by)
    doc_.notifySelection();
}

void MainWindow::hideSelection() {
    if (doc_.selection.empty()) return;
    doc_.beginOp("Hide");
    for (Id f : doc_.selection.faces) doc_.mesh().faces[f].hidden = true;
    for (Id e : doc_.selection.edges) doc_.mesh().edges[e].hidden = true;
    for (Id i : doc_.selection.instances) doc_.state.instances[i].hidden = true;
    for (Id o : doc_.selection.objects) doc_.state.objects[o].hidden = true;
    for (Id b : doc_.selection.bones) doc_.state.activeSkeleton().bones[b].hidden = true;
    doc_.mesh().touch();
    doc_.selection.clear();
    doc_.commitOp();
    doc_.notifySelection();
}

void MainWindow::unhideAll() {
    doc_.beginOp("Unhide All");
    for (Face& f : doc_.mesh().faces) f.hidden = false;
    for (Edge& e : doc_.mesh().edges) e.hidden = false;
    for (Instance& i : doc_.state.instances) i.hidden = false;
    for (SceneObject& o : doc_.state.objects) o.hidden = false;
    for (Bone& b : doc_.state.skeleton.bones) b.hidden = false;
    for (ComponentDef& d : doc_.state.defs)
        for (Bone& b : d.skeleton.bones) b.hidden = false;
    doc_.mesh().touch();
    doc_.commitOp();
}

void MainWindow::reverseFaces() {
    if (doc_.selection.faces.empty()) return;
    doc_.beginOp("Reverse Faces");
    for (Id f : doc_.selection.faces) doc_.mesh().reverseFace(f);
    doc_.mesh().touch();
    doc_.commitOp();
}

void MainWindow::softenSelection(bool soft) {
    std::set<Id> edges = doc_.selection.edges;
    if (edges.empty()) {
        // Soften the edges between selected faces.
        for (Id f : doc_.selection.faces)
            for (Id e : doc_.mesh().faceEdges(f)) {
                int n = 0;
                for (Id g : doc_.mesh().edgeFaces(e)) n += doc_.selection.faces.count(g);
                if (n >= 2) edges.insert(e);
            }
    }
    if (edges.empty()) return;
    doc_.beginOp(soft ? "Soften Edges" : "Unsoften Edges");
    for (Id e : edges) doc_.mesh().edges[e].soft = doc_.mesh().edges[e].smooth = soft;
    doc_.mesh().touch();
    doc_.commitOp();
}

void MainWindow::textureFitSelection(bool fit) {
    if (doc_.selection.faces.empty()) return;
    Mesh& m = doc_.mesh();
    const Camera& c = viewport_->camera();
    doc_.beginOp(fit ? "Fit Texture" : "Reset Texture");
    for (Id f : doc_.selection.faces) {
        bool front = c.perspective ? m.faces[f].normal.dot(c.eye - m.faceInteriorPoint(f)) > 0
                                   : m.faces[f].normal.dot(c.forward()) < 0;
        FaceSide& s = front ? m.faces[f].front : m.faces[f].back;
        if (fit) s.tex = fitTextureToFace(m, f, front);
        else s.tex.valid = false;
    }
    m.touch();
    doc_.commitOp();
}

void MainWindow::shareTextureSelection() {
    if (doc_.selection.faces.empty()) {
        say(QStringLiteral("Shared UV Map: select the faces that are to show the texture as one surface"));
        return;
    }
    doc_.beginOp("Shared UV Map");
    const SharedUvResult r = shareTextureMap(doc_.mesh(), doc_.selection.faces, doc_.materials());
    doc_.commitOp();
    QString msg = QStringLiteral("Shared UV Map: %1 faces as %2").arg(r.faces).arg(r.surfaces == 1 ? QStringLiteral("one surface") : QStringLiteral("%1 surfaces").arg(r.surfaces));
    if (r.tilesAround > 0) msg += QStringLiteral(", closing around in %1 whole tiles").arg(r.tilesAround);
    if (r.tilesAround2 > 0) msg += QStringLiteral(" (and %1 the other way)").arg(r.tilesAround2);
    say(msg);
}

void MainWindow::mapTextureDialog() {
    if (doc_.selection.faces.empty()) {
        say(QStringLiteral("Map Texture: select the faces to lay the texture over"));
        return;
    }
    viewport_->cancelTool();
    Mesh& m = doc_.mesh();
    const std::set<Id> faces = doc_.selection.faces;
    // What they were, to show the choices on and to go back to.
    std::vector<std::pair<Id, std::pair<FaceSide, FaceSide>>> before;
    for (Id f : faces)
        if (f >= 0 && f < (Id)m.faces.size() && m.faces[f].alive) before.push_back({f, {m.faces[f].front, m.faces[f].back}});
    auto restore = [&] {
        for (const auto& [f, s] : before) m.faces[f].front = s.first, m.faces[f].back = s.second;
        m.touch();
    };

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Map Texture"));
    dlg.setObjectName(QStringLiteral("mapTextureDialog"));
    auto* form = new QFormLayout(&dlg);
    auto* mode = new QComboBox(&dlg);
    mode->setObjectName(QStringLiteral("mapMode"));
    mode->addItem(QStringLiteral("One surface (follows curves)"), (int)TextureProjection::Surface);
    mode->addItem(QStringLiteral("Planar projection"), (int)TextureProjection::Planar);
    mode->addItem(QStringLiteral("Box projection"), (int)TextureProjection::Box);
    mode->setToolTip(QStringLiteral("One surface: the texture runs on over every edge of the faces, curves included; where they do not "
                                    "unfold flat it is stretched a little instead of broken. Planar: projected straight through. Box: "
                                    "each face from the side it faces most."));
    form->addRow(QStringLiteral("Mapping:"), mode);
    QSettings st;
    auto angle = [&](const char* name, const QString& tip) {
        auto* b = new QDoubleSpinBox(&dlg);
        b->setObjectName(QLatin1String(name));
        b->setRange(-180, 180);
        b->setWrapping(true);
        b->setSingleStep(5);
        b->setDecimals(1);
        b->setSuffix(QStringLiteral("°"));
        b->setToolTip(tip);
        return b;
    };
    auto* rx = angle("mapRotX", QStringLiteral("Turns the texture about the red (X) axis: tips it forward or back."));
    auto* ry = angle("mapRotY", QStringLiteral("Turns the texture about the green (Y) axis: rolls it sideways, as on a wall seen from the front."));
    auto* rz = angle("mapRotZ", QStringLiteral("Turns the texture about the blue (Z) axis: swings it round, as seen from above."));
    form->addRow(QStringLiteral("Turn about X:"), rx);
    form->addRow(QStringLiteral("Turn about Y:"), ry);
    form->addRow(QStringLiteral("Turn about Z:"), rz);
    auto* scale = new QDoubleSpinBox(&dlg);
    scale->setObjectName(QStringLiteral("mapScale"));
    scale->setRange(1, 10000);
    scale->setDecimals(0);
    scale->setSingleStep(10);
    scale->setSuffix(QStringLiteral(" %"));
    scale->setToolTip(QStringLiteral("The tiles' size, against the material's own (200 %: twice as big)."));
    form->addRow(QStringLiteral("Tile size:"), scale);
    auto* info = new QLabel(&dlg);
    info->setObjectName(QStringLiteral("mapInfo"));
    info->setWordWrap(true);
    form->addRow(info);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Reset, &dlg);
    form->addRow(buttons);
    mode->setCurrentIndex(std::clamp(st.value("texmap/mode", 0).toInt(), 0, 2));
    rx->setValue(st.value("texmap/rx", 0.0).toDouble());
    ry->setValue(st.value("texmap/ry", 0.0).toDouble());
    rz->setValue(st.value("texmap/rz", 0.0).toDouble());
    scale->setValue(st.value("texmap/scale", 100.0).toDouble());
    auto options = [&] {
        TextureProjection o;
        o.mode = (TextureProjection::Mode)mode->currentData().toInt();
        o.rotationDegrees = Vec3(rx->value(), ry->value(), rz->value());
        o.scale = scale->value() / 100;
        return o;
    };
    auto show = [&] {
        restore();
        const SharedUvResult r = mapTexture(m, faces, doc_.materials(), options());
        double stretch = 1;
        const double gap = textureSeamGap(m, faces, doc_.materials(), &stretch);
        QString t = QStringLiteral("%1 faces").arg(r.faces);
        if (options().mode == TextureProjection::Surface) {
            t += r.surfaces == 1 ? QStringLiteral(", one surface") : QStringLiteral(", %1 separate surfaces").arg(r.surfaces);
            if (r.tilesAround > 0) t += QStringLiteral(", %1 whole tiles around").arg(r.tilesAround);
        }
        t += gap < 1e-3 ? QStringLiteral("; no breaks over the edges") : QStringLiteral("; breaks over the edges up to %1 of a tile").arg(gap, 0, 'f', 2);
        t += stretch < 1.05 ? QStringLiteral(", not stretched") : QStringLiteral(", stretched up to ×%1 one way").arg(stretch, 0, 'f', 2);
        info->setText(t);
        viewport_->update();
    };
    for (QDoubleSpinBox* b : {rx, ry, rz, scale}) connect(b, &QDoubleSpinBox::valueChanged, &dlg, show);
    connect(mode, &QComboBox::currentIndexChanged, &dlg, show);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    connect(buttons->button(QDialogButtonBox::Reset), &QPushButton::clicked, &dlg, [&] {
        const QSignalBlocker b1(rx), b2(ry), b3(rz), b4(scale);
        rx->setValue(0), ry->setValue(0), rz->setValue(0), scale->setValue(100);
        show();
    });
    show();
    const bool ok = dlg.exec() == QDialog::Accepted;
    restore();
    if (!ok) {
        viewport_->update();
        return;
    }
    st.setValue("texmap/mode", mode->currentIndex());
    st.setValue("texmap/rx", rx->value());
    st.setValue("texmap/ry", ry->value());
    st.setValue("texmap/rz", rz->value());
    st.setValue("texmap/scale", scale->value());
    doc_.beginOp("Map Texture");
    mapTexture(m, faces, doc_.materials(), options());
    doc_.commitOp();
    say(QStringLiteral("Map Texture: ") + info->text());
}

void MainWindow::deleteGuides() {
    if (doc_.state.guides.empty()) return;
    doc_.beginOp("Delete Guides");
    doc_.state.guides.clear();
    doc_.mesh().touch();
    doc_.commitOp();
}

void MainWindow::repairGeometry() {
    viewport_->cancelTool();
    doc_.beginOp("Repair Geometry");
    Mesh& m = doc_.mesh();
    const int faces = m.aliveFaceCount(), edges = m.aliveEdgeCount(), verts = m.aliveVertexCount();
    int changes = m.alignVertices({}, doc_.units.alignStep);
    // Edges lying on a face without dividing it (left over by older versions).
    std::vector<Id> loose;
    for (Id e = 0; e < (Id)m.edges.size(); ++e) {
        if (!m.edges[e].alive) continue;
        bool used = false;
        for (Id f : m.edgeFaces(e)) used = used || m.faces[f].alive;
        if (!used) loose.push_back(e);
    }
    if (!loose.empty()) m.attachLyingEdges(loose);
    changes += m.removeDegenerateFaces();
    m.touch();
    doc_.commitOp();
    doc_.validateSelection();
    say(QStringLiteral("Repair Geometry: %1 fixes; faces %2 → %3, edges %4 → %5, vertices %6 → %7")
                                 .arg(changes).arg(faces).arg(m.aliveFaceCount()).arg(edges).arg(m.aliveEdgeCount())
                                 .arg(verts).arg(m.aliveVertexCount()), 8000);
    viewport_->update();
}

void MainWindow::modelInfo() {
    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Model Info"));
    auto* fl = new QFormLayout(&dlg);
    const Units before = doc_.units;
    auto* units = new UnitsSettings(&doc_, true, &dlg);
    units->setObjectName(QStringLiteral("ModelInfoUnits"));
    connect(units, &UnitsSettings::changed, this, [this] {
        entityInfo_->refresh();
        properties_->refresh();
        viewport_->update();
    });
    fl->addRow(units);
    const Mesh& m = doc_.mesh();
    fl->addRow(QStringLiteral("Statistics:"), new QLabel(QStringLiteral("%1 faces, %2 edges, %3 vertices, %4 materials, %5 guides")
                                                             .arg(m.aliveFaceCount()).arg(m.aliveEdgeCount()).arg(m.aliveVertexCount())
                                                             .arg(doc_.state.materials.size()).arg(doc_.state.guides.size()), &dlg));
    // the Material Brush's paint: texels a metre, on faces painted from now on (those painted keep theirs)
    auto* paintRes = new QSpinBox(&dlg);
    paintRes->setObjectName(QStringLiteral("ModelInfoPaintResolution"));
    paintRes->setRange(4, 1024);
    paintRes->setSuffix(QStringLiteral(" px/m"));
    paintRes->setValue((int)std::lround(doc_.state.maskDensity));
    paintRes->setToolTip(QStringLiteral("How fine the Material Brush paints: pixels a metre on a face painted for the first time "
                                        "(faces already painted keep theirs). 128 = about 8 mm a pixel; more is finer, and heavier."));
    fl->addRow(QStringLiteral("Paint resolution:"), paintRes);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    fl->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted) {
        doc_.units = before; // the changes showed live
        UnitsSettings::remember(before);
    } else {
        doc_.modified = true;
        if (paintRes->value() != (int)std::lround(doc_.state.maskDensity)) {
            doc_.beginOp("Paint Resolution");
            doc_.state.maskDensity = paintRes->value();
            doc_.commitOp();
        }
    }
    entityInfo_->refresh();
    materials_->refresh();
    properties_->refresh();
    viewport_->update();
}

void MainWindow::runEffect(const EffectDef& def, bool repeat) {
    viewport_->cancelTool();
    const Selection original = doc_.selection;
    const bool lines = (bool)def.applyLines, whole = (bool)def.applyModel;
    const int before = lines ? int(original.faces.size() + original.edges.size())
                       : whole ? int(original.faces.size() + original.instances.size())
                               : effectFaceCount(doc_.state, original);
    if (before == 0) {
        say(lines ? QStringLiteral("Select faces, curves or lines for %1 first.").arg(def.name)
                                       : QStringLiteral("Select faces or components for the effect first."),
                                 5000);
        return;
    }
    QSettings settings;
    settings.beginGroup(QStringLiteral("effects"));
    QVariantMap values = settings.value(def.key()).toMap();
    for (const EffectParam& p : def.params)
        if (!values.contains(p.key)) {
            if (p.type == EffectParam::Bool) values[p.key] = p.def != 0;
            else if (p.type == EffectParam::Double) values[p.key] = p.def;
            else values[p.key] = (int)p.def;
        }

    // Live preview: the operation stays open and is redone from the original
    // geometry whenever a setting changes.
    const std::string opName = def.name.toStdString();
    QString lastMessage;
    Selection result;
    bool ok = false;
    doc_.beginOp(opName);
    auto apply = [&](const QVariantMap& v, bool& okOut) {
        doc_.cancelOp();
        doc_.beginOp(opName);
        result = original;
        bool limited = false;
        std::string err;
        QString text, note;
        if (lines) {
            result.instances.clear();
            result.objects.clear();
            ok = def.applyLines(doc_.mesh(), result, v, text, &err);
        } else if (whole) {
            result.edges.clear();
            result.objects.clear();
            ok = def.applyModel(doc_.state, result, v, text, &err);
        } else {
            ok = applyEffect(doc_.state, result, [&](Mesh& m, const std::set<Id>& faces, EffectResult* out, std::string* e) {
                const bool fine = def.apply(m, faces, v, out, e);
                if (fine && out) note = QString::fromStdString(out->note);
                return fine;
            }, &limited, &err);
        }
        if (ok && (lines || whole)) {
            doc_.mesh().touch();
        } else if (ok) {
            text = QStringLiteral("Polygons: %1 → %2").arg(before).arg(effectFaceCount(doc_.state, result));
            if (!note.isEmpty()) text += QStringLiteral(" (%1)").arg(note);
            if (limited) text += QStringLiteral(". Detail reduced: the area is too large for this density.");
        } else {
            // Nothing half-done is left on screen.
            doc_.cancelOp();
            doc_.beginOp(opName);
            text = QString::fromStdString(err);
        }
        doc_.selection.clear(); // the result is easier to judge without the highlight
        viewport_->update();
        okOut = ok;
        lastMessage = text;
        return text;
    };

    bool accepted = true;
    if (repeat || def.params.empty()) {
        bool unused;
        apply(values, unused);
    } else {
        EffectDialog dlg(def, values, apply, this);
        accepted = dlg.exec() == QDialog::Accepted;
        values = dlg.values();
    }
    if (accepted && ok) {
        settings.setValue(def.key(), values);
        doc_.selection = result;
        doc_.commitOp();
        lastEffect_ = &def;
        acts_["repeateffect"]->setText(QStringLiteral("&Repeat %1").arg(def.name));
        say(QStringLiteral("%1: %2").arg(def.name, lastMessage), 5000);
    } else {
        doc_.cancelOp();
        doc_.selection = original;
        if (!lastMessage.isEmpty()) say(lastMessage, 5000);
    }
    doc_.notifySelection();
    viewport_->update();
}

// The Game Creator Companion (companion/): a program of its own, beside this one. The model open here goes with it as
// a level, from its file: so it is saved first.
void MainWindow::openGameCreator() {
    QString program = QCoreApplication::applicationDirPath() + QStringLiteral("/forma-game-creator");
#ifdef Q_OS_WIN
    program += QStringLiteral(".exe");
#endif
    QStringList args;
    if (!maybeSave()) return;
    const QString model = QString::fromStdString(doc_.filePath);
    if (model.endsWith(QLatin1String(".scena"), Qt::CaseInsensitive) || model.endsWith(QLatin1String(".forma"), Qt::CaseInsensitive))
        args << QStringLiteral("--level") << QFileInfo(model).absoluteFilePath();
    if (!QProcess::startDetached(program, args))
        QMessageBox::warning(this, QStringLiteral("Game Creator Companion"), QStringLiteral("The Game Creator Companion could not be started: %1").arg(program));
}

void MainWindow::launchGame(const Vec3& feet, double yaw, bool native) {
    if (game_) {
        game_->disconnect(this);
        game_->kill();
        game_->waitForFinished(2000);
        game_->deleteLater();
        game_ = nullptr;
    }
    if (entityProps_) entityProps_->applyScript(); // what is being typed counts
    if (!gameDir_) gameDir_ = std::make_unique<QTemporaryDir>();
    const QString path = gameDir_->filePath(QStringLiteral("game.forma"));
    QString error;
    if (doc_.posing()) doc_.exitPose();
    bool written = false;
    QString gamePassword;
    if (gameDir_->isValid()) {   // (written on a thread of its own, a window saying so: a big world takes seconds)
        BusyWindow busy(this, QStringLiteral("Game Mode"), true);
        if (modelFaces(doc_.state) > 20000) busy.say(QStringLiteral("Preparing the world for Game Mode…"));
        const ModelState copy = doc_.state;
        const QJsonObject view = viewState();
        const bool sealed = doc_.seal != nullptr;
        // (a protected model never lies plain on the disk: the game's copy has a password of its own, told to it alone)
        if (sealed) gamePassword = QString::number(QRandomGenerator::system()->generate64(), 16) + QString::number(QRandomGenerator::system()->generate64(), 16);
        written = busy.run([&] {
            const SceneKeyPtr key = sealed ? makeSceneKey(gamePassword, &error) : nullptr;
            return (key || !sealed) && writeScena(copy, path, view, QByteArray(), &error, key);
        });   // (no thumbnail: the game needs none)
        busy.close();
    }
    if (!written) {
        QMessageBox::warning(this, QStringLiteral("Game Mode"), QStringLiteral("Could not prepare the model for the game: %1").arg(error));
        return;
    }
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    // See GameMode.h: mouse look needs XWayland on a Wayland session.
    const bool viaX = !native && QGuiApplication::platformName().startsWith(QLatin1String("wayland")) && env.contains(QStringLiteral("DISPLAY"));
    if (viaX) {
        env.remove(QStringLiteral("WAYLAND_DISPLAY"));
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("xcb"));
    }
    game_ = new QProcess(this);
    game_->setProcessEnvironment(env);
    game_->setProcessChannelMode(QProcess::ForwardedChannels);
    auto started = std::make_shared<QElapsedTimer>();
    started->start();
    connect(game_, &QProcess::finished, this, [this, feet, yaw, viaX, started](int code, QProcess::ExitStatus status) {
        const bool failed = code != 0 || status != QProcess::NormalExit;
        if (failed && started->elapsed() < 5000) {
            if (viaX) {
                // No usable XWayland: run natively, the mouse just stops at the window edges.
                QTimer::singleShot(0, this, [this, feet, yaw] { launchGame(feet, yaw, true); });
                return;
            }
            QMessageBox::warning(this, QStringLiteral("Game Mode"), QStringLiteral("The game window could not start."));
        }
    });
    game_->start(QCoreApplication::applicationFilePath(),
                 {QStringLiteral("--game"), path,
                  QStringLiteral("--spawn"), QStringLiteral("%1,%2,%3").arg(feet.x, 0, 'g', 17).arg(feet.y, 0, 'g', 17).arg(feet.z, 0, 'g', 17),
                  QStringLiteral("--yaw"), QString::number(yaw, 'g', 17)});
    if (!gamePassword.isEmpty()) game_->write(gamePassword.toLatin1() + '\n');
    game_->closeWriteChannel();
    statusLabel_->setText(QStringLiteral("Game Mode started in its own window."));
}

void MainWindow::roundCorners() {
    viewport_->cancelTool();
    // Selected edges plus the outlines of selected faces.
    std::set<Id> edges = doc_.selection.edges;
    for (Id f : doc_.selection.faces)
        for (Id e : doc_.mesh().faceEdges(f)) edges.insert(e);
    if (edges.empty()) {
        say(QStringLiteral("Select the edges or faces to round first."), 5000);
        return;
    }

    QSettings settings;
    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Round Corners"));
    auto* fl = new QFormLayout(&dlg);
    auto* radius = new QDoubleSpinBox(&dlg);
    radius->setRange(0.01, 1e6);
    radius->setDecimals(2);
    radius->setSuffix(QStringLiteral(" mm"));
    radius->setValue(settings.value("roundCorners/radiusMm", 10.0).toDouble());
    auto* segments = new QSpinBox(&dlg);
    segments->setRange(1, 64);
    segments->setValue(settings.value("roundCorners/segments", 6).toInt());
    auto* msg = new QLabel(&dlg);
    msg->setWordWrap(true);
    fl->addRow(QStringLiteral("Radius:"), radius);
    fl->addRow(QStringLiteral("Segments:"), segments);
    fl->addRow(msg);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    fl->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    // Live preview: the operation stays open while the dialog is shown and is
    // re-applied to the original geometry whenever a value changes.
    bool ok = false;
    doc_.beginOp("Round Corners");
    auto apply = [&] {
        doc_.cancelOp();
        doc_.beginOp("Round Corners");
        std::string err;
        ok = forma::roundCorners(doc_.mesh(), edges, radius->value() / 1000.0, segments->value(), &err);
        msg->setText(ok ? QString() : QString::fromStdString(err));
        bb->button(QDialogButtonBox::Ok)->setEnabled(ok);
        viewport_->update();
    };
    connect(radius, &QDoubleSpinBox::valueChanged, &dlg, apply);
    connect(segments, &QSpinBox::valueChanged, &dlg, apply);
    apply();

    if (dlg.exec() == QDialog::Accepted && ok) {
        settings.setValue("roundCorners/radiusMm", radius->value());
        settings.setValue("roundCorners/segments", segments->value());
        doc_.selection.clear();
        doc_.commitOp();
        doc_.notifySelection();
    } else {
        doc_.cancelOp();
    }
    viewport_->update();
}

void MainWindow::makeComponent() {
    const Selection& s = doc_.selection;
    if (s.faces.empty() && s.edges.empty() && s.instances.empty()) return;
    viewport_->cancelTool();
    bool ok = false;
    QString name = QInputDialog::getText(this, QStringLiteral("Make Component"), QStringLiteral("Name:"), QLineEdit::Normal,
                                         QString::fromStdString(uniqueComponentName(doc_.state, "Component")), &ok);
    if (!ok) return;
    doc_.beginOp("Make Component");
    Id inst = forma::makeComponent(doc_.state, s, name.trimmed().toStdString());
    if (inst == kNone) {
        doc_.cancelOp();
        return;
    }
    doc_.selection.clear();
    doc_.selection.instances.insert(inst);
    doc_.commitOp();
    doc_.notifySelection();
    statusLabel_->setText(QStringLiteral("Made component \"%1\". Ctrl+Move copies it; double-click to edit every copy at once.")
                              .arg(QString::fromStdString(doc_.state.defs[doc_.state.instances[inst].def].name)));
}

QString MainWindow::savePrefabOf(Id instance, const QString& name) {
    if (!hasDefinition(doc_.state, instance)) return {};
    const Id def = doc_.state.instances[instance].def;
    const QImage thumb = OffscreenRenderer::instance().modelThumbnail(extractDefinition(doc_.state, def), 256);
    QString err;
    const QString path = savePrefab(doc_.state, def, name, thumb, &err, doc_.state.instances[instance].entity);
    if (path.isEmpty()) {
        statusLabel_->setText(QStringLiteral("Could not save the prefab: %1").arg(err));
        return {};
    }
    statusLabel_->setText(QStringLiteral("Saved prefab to %1").arg(path));
    if (prefabBrowser_ && prefabBrowser_->isVisible()) prefabBrowser_->rebuildNow();
    return path;
}

void MainWindow::saveAsPrefab() {
    viewport_->cancelTool();
    Selection s = doc_.selection;
    // A point entity is no component, so no prefab by itself: one in a group is saved with the group.
    std::erase_if(s.instances, [&](Id i) { return !hasDefinition(doc_.state, i); });
    if (s.instances.empty() && s.faces.empty() && s.edges.empty()) {
        statusLabel_->setText(QStringLiteral("Group a point entity (Make Component) to save it as a prefab."));
        return;
    }
    QString suggested = QStringLiteral("Prefab");
    std::set<Id> defs;
    for (Id i : s.instances) defs.insert(doc_.state.instances[i].def);
    if (defs.size() == 1) suggested = QString::fromStdString(doc_.state.defs[*defs.begin()].name);
    bool ok = true;
    // Several components: each becomes a prefab under its own name.
    QString name = suggested;
    if (defs.size() <= 1) {
        name = QInputDialog::getText(this, QStringLiteral("Save as Prefab"), QStringLiteral("Name:"), QLineEdit::Normal, suggested, &ok).trimmed();
        if (!ok || name.isEmpty()) return;
    }
    // Loose geometry becomes a component first, like Make Component.
    if (!s.faces.empty() || !s.edges.empty()) {
        doc_.beginOp("Make Component");
        Selection loose = s;
        loose.instances.clear();
        loose.objects.clear();
        const Id inst = forma::makeComponent(doc_.state, loose, name.toStdString());
        if (inst == kNone) {
            doc_.cancelOp();
            return;
        }
        doc_.selection.clear();
        doc_.selection.instances = s.instances;
        doc_.selection.instances.insert(inst);
        doc_.commitOp();
        doc_.notifySelection();
        s = doc_.selection;
    }
    std::set<Id> done;
    QStringList saved;
    for (Id i : s.instances) {
        const Id d = doc_.state.instances[i].def;
        if (!done.insert(d).second) continue;
        const QString path = savePrefabOf(i, done.size() == 1 && s.instances.size() == 1 ? name : QString::fromStdString(doc_.state.defs[d].name));
        if (!path.isEmpty()) saved << path;
    }
    if (saved.size() > 1) statusLabel_->setText(QStringLiteral("Saved %1 prefabs to %2").arg(saved.size()).arg(assetDir(QStringLiteral("prefabs"))));
}

bool MainWindow::startPrefabPlacement(const QString& path) {
    ModelState prefab;
    QString err;
    if (!loadPrefab(path, prefab, nullptr, nullptr, &err)) {
        statusLabel_->setText(err);
        return false;
    }
    viewport_->cancelTool();
    viewport_->setTool(ToolId::Move);
    doc_.beginOp("Place Prefab");
    const Id def = importDefinition(doc_, prefab, 0);
    doc_.state.defs[def].prefab = QFileInfo(path).completeBaseName().toStdString();
    if (!canPlaceInActive(doc_.state, def)) {
        doc_.cancelOp();
        statusLabel_->setText(QStringLiteral("A component cannot go inside itself."));
        return false;
    }
    Instance in;
    in.def = def;
    in.parent = doc_.state.activeDef();
    if (!prefab.instances.empty()) in.entity = prefab.instances[0].entity;
    doc_.state.instances.push_back(in);
    return attachToCursor((Id)doc_.state.instances.size() - 1);
}

bool MainWindow::attachToCursor(Id inst) {
    doc_.selection.clear();
    doc_.selection.instances.insert(inst);
    doc_.notifySelection();
    Vec3 mn, mx;
    if (!instanceBounds(doc_.state, inst, mn, mx)) {
        doc_.cancelOp();
        return false;
    }
    if (placeAt_) {   // (from a dialog that showed it in the view: put where it was shown)
        Instance& in = doc_.state.instances[inst];
        in.xf = Mat4::translation(*placeAt_ - Vec3((mn.x + mx.x) * 0.5, (mn.y + mx.y) * 0.5, mn.z)) * in.xf;
        doc_.commitOp();
        doc_.notifySelection();
        viewport_->update();
        return true;
    }
    QPoint local = viewport_->mapFromGlobal(QCursor::pos());
    if (!viewport_->rect().contains(local)) local = viewport_->rect().center();
    auto* move = dynamic_cast<MoveTool*>(viewport_->tool());
    if (!move || !move->startPlacement(Vec3((mn.x + mx.x) * 0.5, (mn.y + mx.y) * 0.5, mn.z), local.x(), local.y())) {
        doc_.commitOp();
        return true;
    }
    activateWindow();
    viewport_->setFocus();
    viewport_->update();
    return true;
}

bool MainWindow::startPrimitivePlacement(const PrimitiveParams& params) {
    Mesh mesh;
    std::string err;
    if (!buildPrimitive(params, mesh, &err)) {
        statusLabel_->setText(QString::fromStdString(err));
        return false;
    }
    return startMeshPlacement(std::move(mesh), primitiveName(params.kind));
}

bool MainWindow::startMeshPlacement(Mesh mesh, const std::string& name, const std::string& extra, const Mat4* at,
                                    std::vector<Material> materials) {
    viewport_->cancelTool();
    viewport_->setTool(ToolId::Move);
    doc_.beginOp("Add " + name);
    if (!materials.empty()) {   // (a generator's: the model's own where it has the same one, else added)
        std::vector<Id> to(materials.size(), kNone);
        for (size_t i = 0; i < materials.size(); ++i) {
            for (size_t j = 0; j < doc_.state.materials.size() && to[i] == kNone; ++j)
                if (doc_.state.materials[j].name == materials[i].name && sameMaterial(doc_.state.materials[j], materials[i])) to[i] = (Id)j;
            if (to[i] == kNone) {
                doc_.state.materials.push_back(std::move(materials[i]));
                to[i] = (Id)doc_.state.materials.size() - 1;
            }
        }
        auto remap = [&](Id& m) { m = m >= 0 && m < (Id)to.size() ? to[m] : kNone; };
        for (Face& f : mesh.faces) remap(f.front.material), remap(f.back.material);
        for (Vertex& v : mesh.vertices)
            for (PaintWeight& w : v.paint) remap(w.material);
        doc_.materialsRevision++;
    }
    ComponentDef def;
    def.name = uniqueComponentName(doc_.state, name);
    def.uid = newComponentUid();
    def.mesh = std::move(mesh);
    def.mesh.touch();
    def.extra = extra;
    doc_.state.defs.push_back(std::move(def));
    Instance in;
    in.def = (Id)doc_.state.defs.size() - 1;
    in.parent = doc_.state.activeDef();
    if (at) in.xf = *at;
    doc_.state.instances.push_back(in);
    if (at) {
        doc_.selection.clear();
        doc_.selection.instances.insert((Id)doc_.state.instances.size() - 1);
        doc_.notifySelection();
        doc_.commitOp();
        viewport_->update();
        return true;
    }
    if (!attachToCursor((Id)doc_.state.instances.size() - 1)) return false;
    statusLabel_->setText((placeAt_ ? QStringLiteral("Placed the %1 where it was shown (selected: Move takes it elsewhere). ")
                                    : QStringLiteral("Click to place the %1. ")).arg(QString::fromStdString(name)) +
                          QStringLiteral("Explode it to merge it with the model's geometry."));
    return true;
}

bool MainWindow::startPartPlacement(const PartChoice& part) {
    Mesh mesh;
    std::string name, err;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = part.rotor ? buildRotor(part.rotorParams, mesh, &name, nullptr, &err)
                    : part.gear ? buildGear(part.gearParams, mesh, &name, nullptr, &err)
                                : buildFastener(part.fastener, mesh, &name, &err);
    QApplication::restoreOverrideCursor();
    if (!ok) {
        statusLabel_->setText(QString::fromStdString(err));
        return false;
    }
    if (!part.gear) return startMeshPlacement(std::move(mesh), name);
    // Gears keep their parameters, so later gears can be fitted to them.
    const std::string tag = withGearTag({}, part.gearParams);
    if (part.pair && part.gearParams.kind == GearKind::Bevel) {
        // Both bevel gears, meshing, in one component (explode it to have two).
        GearParams mate = part.gearParams;
        std::swap(mate.teeth, mate.mateTeeth);
        Mesh mateMesh;
        std::string mateName;
        Mat4 rel;
        if (!buildGear(mate, mateMesh, &mateName, nullptr, &err) || !gearMeshPlacement(part.gearParams, mate, rel, &err)) {
            statusLabel_->setText(QString::fromStdString(err));
            return false;
        }
        viewport_->cancelTool();
        viewport_->setTool(ToolId::Move);
        char buf[96];
        std::snprintf(buf, sizeof buf, "Bevel Gear Pair m%g z%d-%d", part.gearParams.module * 1000, part.gearParams.teeth,
                      part.gearParams.mateTeeth);
        const std::string pairName = buf;
        doc_.beginOp("Add " + pairName);
        ModelState& st = doc_.state;
        auto addDef = [&](Mesh&& m, const std::string& n, const std::string& extra) {
            ComponentDef def;
            def.name = uniqueComponentName(st, n);
            def.uid = newComponentUid();
            def.mesh = std::move(m);
            def.mesh.touch();
            def.extra = extra;
            st.defs.push_back(std::move(def));
            return (Id)st.defs.size() - 1;
        };
        const Id defA = addDef(std::move(mesh), name, tag);
        const Id defB = addDef(std::move(mateMesh), mateName, withGearTag({}, mate));
        const Id group = addDef(Mesh(), pairName, {});
        for (auto [d, xf] : {std::pair<Id, Mat4>{defA, Mat4()}, std::pair<Id, Mat4>{defB, rel}}) {
            Instance in;
            in.def = d;
            in.parent = group;
            in.xf = xf;
            st.instances.push_back(in);
        }
        Instance top;
        top.def = group;
        top.parent = st.activeDef();
        st.instances.push_back(top);
        if (!attachToCursor((Id)st.instances.size() - 1)) return false;
        statusLabel_->setText((placeAt_ ? QStringLiteral("Placed the %1 where it was shown (selected: Move takes it elsewhere). ")
                                        : QStringLiteral("Click to place the %1. ")).arg(QString::fromStdString(pairName)) +
                              QStringLiteral("Explode it to move the gears on their own."));
        return true;
    }
    const Id with = part.meshWith;
    if (with != kNone && with < (Id)doc_.state.instances.size() && doc_.state.instances[with].alive) {
        Mat4 rel;
        if (!gearMeshPlacement(part.meshParams, part.gearParams, rel, &err)) {
            statusLabel_->setText(QString::fromStdString(err));
            return false;
        }
        const Mat4 xf = doc_.state.instances[with].xf * rel;
        if (!startMeshPlacement(std::move(mesh), name, tag, &xf)) return false;
        statusLabel_->setText(QStringLiteral("The %1 is placed meshing with the selected gear. Turn either about its own "
                                             "axis by whole teeth to keep them meshing.")
                                  .arg(QString::fromStdString(name)));
        return true;
    }
    return startMeshPlacement(std::move(mesh), name, tag);
}

std::vector<GearRef> MainWindow::gearsInModel() const {
    std::vector<GearRef> out;
    const ModelState& st = doc_.state;
    // Selected placements first: those can be meshed with right away.
    std::set<Id> listed;
    for (Id i : doc_.selection.instances) {
        if (i < 0 || i >= (Id)st.instances.size() || !st.instances[i].alive) continue;
        const Instance& in = st.instances[i];
        GearRef g;
        if (in.def < 0 || in.def >= (Id)st.defs.size() || !gearFromComponent(st.defs[in.def].extra, st.defs[in.def].name, g.params))
            continue;
        // Only an unscaled placement: a scaled one has other teeth than it says.
        const double sx = in.xf.transformDir({1, 0, 0}).length(), sy = in.xf.transformDir({0, 1, 0}).length(),
                     sz = in.xf.transformDir({0, 0, 1}).length();
        if (std::fabs(sx - 1) > 1e-6 || std::fabs(sy - 1) > 1e-6 || std::fabs(sz - 1) > 1e-6) continue;
        g.name = st.defs[in.def].name;
        g.instance = i;
        g.xf = in.xf;
        out.push_back(g);
        listed.insert(in.def);
    }
    for (Id d = 0; d < (Id)st.defs.size(); ++d) {
        if (listed.count(d)) continue;
        bool placed = false;
        for (const Instance& in : st.instances) placed = placed || (in.alive && in.def == d);
        GearRef g;
        if (!placed || !gearFromComponent(st.defs[d].extra, st.defs[d].name, g.params)) continue;
        g.name = st.defs[d].name;
        out.push_back(g);
    }
    return out;
}

namespace {
// The part a dialog makes, shown in the model while the dialog is open, where Place puts it: on the surface under the
// cursor (under the middle of the view when the cursor is elsewhere, as after choosing it from the menu). It is a
// component in a step of its own that is never kept: drawn as it will be, among what is there, at its real size.
class ViewShape : public ShapeView {
public:
    ViewShape(Document& doc, Viewport* vp) : doc_(doc), vp_(vp) {
        QPoint at = vp->mapFromGlobal(QCursor::pos());
        if (!vp->rect().contains(at)) at = vp->rect().center();
        if (!vp->surfacePointAt(at.x(), at.y(), spot_)) spot_ = vp->camera().target;
    }
    ~ViewShape() override { clear(); }
    const Vec3& spot() const { return spot_; }
    // What else the step does while the shape is shown (a ramp hidden, whose place it takes).
    std::function<void(ModelState&)> meanwhile;
    void clear() {
        if (!open_) return;
        open_ = false;
        doc_.cancelOp();
        vp_->update();
    }
    void showShape(const Mesh* mesh, const std::optional<Mat4>& at) override {
        if (!mesh) return clear();
        if (!open_) {
            doc_.beginOp("Preview");
            ComponentDef def;
            def.name = "Preview";
            def.uid = newComponentUid();
            doc_.state.defs.push_back(std::move(def));
            def_ = (Id)doc_.state.defs.size() - 1;
            Instance in;
            in.def = def_;
            in.parent = doc_.state.activeDef();
            doc_.state.instances.push_back(in);
            inst_ = (Id)doc_.state.instances.size() - 1;
            open_ = true;
            if (meanwhile) meanwhile(doc_.state);
        }
        ComponentDef& d = doc_.state.defs[def_];
        d.mesh = *mesh;
        d.mesh.touch();
        Mat4 xf;
        if (at) xf = *at;
        else {   // (its base centre on the spot, as Place puts it)
            Vec3 mn, mx;
            bool any = false;
            mesh->bounds(mn, mx, any);
            if (any) xf = Mat4::translation(spot_ - Vec3((mn.x + mx.x) * 0.5, (mn.y + mx.y) * 0.5, mn.z));
        }
        doc_.state.instances[inst_].xf = xf;
        vp_->update();
    }
    QRect dialogPlace(const QSize& size) const override {
        // (by the view's top right corner: the middle, where the part usually is, left in sight)
        const QRect v(vp_->mapToGlobal(QPoint(0, 0)), vp_->size());
        if (v.width() < size.width() * 2) return {};
        return QRect(QPoint(v.right() - size.width() - 16, v.top() + 16), size);
    }

private:
    Document& doc_;
    Viewport* vp_;
    Vec3 spot_;
    bool open_ = false;
    Id def_ = kNone, inst_ = kNone;
};
} // namespace

void MainWindow::makeGearsFromSelected() {
    viewport_->cancelTool();
    QString said;
    if (makeGearsDialog(this, doc_, viewport_, &said)) say(said, 15000);
}

void MainWindow::insertStairs() {
    viewport_->cancelTool();
    StairParams p;
    ViewShape shown(doc_, viewport_);
    const bool ok = stairsDialog(this, p, &shown, shown.spot());
    shown.clear();
    if (!ok) return;
    Mesh mesh;
    std::string name, err;
    if (!buildStairs(p, mesh, &name, nullptr, &err)) return say(QString::fromStdString(err));
    const Mat4 at = stairsAt(p, shown.spot());
    if (startMeshPlacement(std::move(mesh), name, {}, &at))
        say(i18n::tr(QStringLiteral("Placed the %1 where it was shown (selected: Move takes it elsewhere). ")).arg(QString::fromStdString(name)));
}

void MainWindow::stairsFromRamp() {
    viewport_->cancelTool();
    const Selection ramp = wholeRamp(doc_.state, doc_.selection);
    RampShape shape;
    std::string err;
    if (!findRamps(doc_.state, ramp, shape, &err)) {
        QMessageBox::information(this, QStringLiteral("Stairs from Ramp"),
                                 i18n::tr(QString::fromStdString(err)) + QStringLiteral("\n\n") +
                                     i18n::tr(QStringLiteral("A ramp can be a wedge, a sloping slab or face, several slopes with landings between, a curved ramp, or an upright triangle.")));
        return;
    }
    StairParams p;
    bool keep = false;
    ViewShape shown(doc_, viewport_);
    shown.meanwhile = [&ramp](ModelState& st) {
        for (Id i : ramp.instances) st.instances[i].hidden = true;
        if (ramp.faces.empty()) return;
        Mesh& m = st.activeMesh();
        for (Id f : ramp.faces) {
            m.faces[f].hidden = true;
            for (Id e : m.faceEdges(f)) m.edges[e].hidden = true;
        }
        m.touch();
    };
    const bool ok = stairsDialog(this, p, &shown, shown.spot(), &shape, &keep);
    shown.clear();
    if (!ok) return;
    Mesh mesh;
    std::string name;
    if (!buildRampStairs(shape, p, mesh, &name, nullptr, &err)) return say(QString::fromStdString(err));
    doc_.beginOp("Stairs from Ramp");
    if (!keep) removeRamp(doc_.state, ramp);
    doc_.selection.clear();
    const Mat4 at;
    startMeshPlacement(std::move(mesh), name, {}, &at);
    if (doc_.commitOp()) say(keep ? QStringLiteral("Stairs made on the ramp.") : QStringLiteral("Stairs made in the ramp's place."));
    doc_.notifySelection();
}

void MainWindow::insertPart(PartFamily family) {
    viewport_->cancelTool();
    PartChoice part;
    const bool gear = family == PartFamily::SpurGear || family == PartFamily::Rack || family == PartFamily::BevelGear;
    ViewShape shown(doc_, viewport_);
    const bool ok = runPartDialog(this, family, part, gear ? gearsInModel() : std::vector<GearRef>{}, &shown);
    shown.clear();
    if (!ok) return;
    placeAt_ = shown.spot();   // (where it was shown)
    startPartPlacement(part);
    placeAt_.reset();
}

void MainWindow::insertPrimitive() {
    viewport_->cancelTool();
    QSettings settings;
    settings.beginGroup(QStringLiteral("primitive"));
    const LengthUnit unit = doc_.units.unit;
    const double unitM = Units::toMeters(unit);

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Primitive"));
    auto* fl = new QFormLayout(&dlg);
    ViewShape shown(doc_, viewport_);
    auto* shape = new ShapePreview(dlg, &shown);   // (the primitive shown in the view, where Place puts it)
    auto* kind = new QComboBox(&dlg);
    kind->setObjectName(QStringLiteral("primitiveKind"));
    for (int k = 0; k < kPrimitiveKindCount; ++k) kind->addItem(QString::fromUtf8(primitiveName(PrimitiveKind(k))), k);
    kind->setCurrentIndex(std::clamp(settings.value("kind", int(PrimitiveKind::Sphere)).toInt(), 0, kPrimitiveKindCount - 1));
    fl->addRow(QStringLiteral("Shape:"), kind);

    const PrimitiveParams defaults;
    auto length = [&](const char* key, double defMeters) {
        auto* sb = new QDoubleSpinBox(&dlg);
        sb->setObjectName(QString::fromUtf8(key));
        sb->setDecimals(unit == LengthUnit::Meters ? 3 : 2);
        sb->setRange(0, 1e6);
        sb->setSuffix(QStringLiteral(" ") + QString::fromUtf8(Units::suffix(unit)));
        sb->setValue(settings.value(key, defMeters).toDouble() / unitM);
        return sb;
    };
    auto count = [&](const char* key, int def, int lo, int hi) {
        auto* sb = new QSpinBox(&dlg);
        sb->setObjectName(QString::fromUtf8(key));
        sb->setRange(lo, hi);
        sb->setValue(settings.value(key, def).toInt());
        return sb;
    };
    auto* radius = length("radius", defaults.radius);
    auto* radius2 = length("radius2", defaults.radius2);
    auto* width = length("width", defaults.width);
    auto* depth = length("depth", defaults.depth);
    auto* height = length("height", defaults.height);
    auto* segments = count("segments", defaults.segments, 3, 512);
    auto* rings = count("rings", defaults.rings, 2, 256);
    auto* frequency = count("frequency", defaults.frequency, 1, 32);
    auto* smooth = new QCheckBox(QStringLiteral("Smooth the curved surface"), &dlg);
    smooth->setChecked(settings.value("smooth", defaults.smooth).toBool());
    auto* radiusLabel = new QLabel(&dlg);
    auto* radius2Label = new QLabel(&dlg);
    auto* ringsLabel = new QLabel(&dlg);
    // (the Platonic solids, and a cylinder's or cone's base, sized by the radius or by one edge: the first field
    // shows the one chosen, the radius worked out from an edge)
    auto* sizeBy = new QComboBox(&dlg);
    sizeBy->setObjectName(QStringLiteral("sizeBy"));
    sizeBy->addItem(QStringLiteral("Radius"));
    sizeBy->addItem(QStringLiteral("Edge length"));
    sizeBy->setCurrentIndex(settings.value("sizeBy", 0).toInt() == 1 ? 1 : 0);
    fl->addRow(QStringLiteral("Size by:"), sizeBy);
    fl->addRow(radiusLabel, radius);
    fl->addRow(radius2Label, radius2);
    fl->addRow(QStringLiteral("Width:"), width);
    fl->addRow(QStringLiteral("Depth:"), depth);
    fl->addRow(QStringLiteral("Height:"), height);
    fl->addRow(QStringLiteral("Segments:"), segments);
    fl->addRow(ringsLabel, rings);
    fl->addRow(QStringLiteral("Subdivisions:"), frequency);
    fl->addRow(QString(), smooth);
    auto* info = new QLabel(&dlg);
    info->setWordWrap(true);
    fl->addRow(info);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    bb->button(QDialogButtonBox::Ok)->setText(QStringLiteral("Place"));
    fl->addRow(bb);
    shape->guardAccept(bb);

    bool shownAsEdge = false;   // what the first field holds now: an edge (else the radius)
    auto params = [&] {
        PrimitiveParams p;
        p.kind = PrimitiveKind(kind->currentData().toInt());
        p.segments = segments->value();
        p.radius = shownAsEdge ? primitiveRadiusForEdge(p, radius->value() * unitM) : radius->value() * unitM;
        p.radius2 = radius2->value() * unitM;
        p.width = width->value() * unitM;
        p.depth = depth->value() * unitM;
        p.height = height->value() * unitM;
        p.segments = segments->value();
        p.rings = rings->value();
        p.frequency = frequency->value();
        p.smooth = smooth->isChecked();
        return p;
    };
    // Shows the fields the shape uses and what it would build.
    auto refresh = [&] {
        {   // (the shape kept as it is when the field turns from the radius to an edge or back)
            PrimitiveParams q = params();
            const bool byEdge = sizeBy->currentIndex() == 1 && primitiveEdgePerRadius(q) > 0;
            if (byEdge != shownAsEdge) {
                const QSignalBlocker block(radius);
                const double r = q.radius;
                shownAsEdge = byEdge;
                radius->setValue((byEdge ? r * primitiveEdgePerRadius(q) : r) / unitM);
            }
        }
        const PrimitiveParams p = params();
        const PrimitiveFields f = primitiveFields(p.kind);
        const bool edgeSizes = primitiveEdgePerRadius(p) > 0;
        const bool torus = p.kind == PrimitiveKind::Torus, cone = p.kind == PrimitiveKind::Cone;
        const bool platonic = p.kind >= PrimitiveKind::Tetrahedron;
        radiusLabel->setText(shownAsEdge ? (platonic ? QStringLiteral("Edge length:") : QStringLiteral("Base edge length:"))
                             : torus ? QStringLiteral("Ring radius:")
                             : (cone || p.kind == PrimitiveKind::Cylinder) ? QStringLiteral("Base radius:")
                             : platonic ? QStringLiteral("Radius (to corners):") : QStringLiteral("Radius:"));
        radius2Label->setText(torus ? QStringLiteral("Tube radius:") : QStringLiteral("Top radius:"));
        ringsLabel->setText(torus ? QStringLiteral("Tube segments:") : QStringLiteral("Rings:"));
        rings->setMinimum(torus ? 3 : 2);
        fl->setRowVisible(sizeBy, edgeSizes);
        fl->setRowVisible(radius, f.radius);
        fl->setRowVisible(radius2, f.radius2);
        fl->setRowVisible(width, f.width);
        fl->setRowVisible(depth, f.depth);
        fl->setRowVisible(height, f.height);
        fl->setRowVisible(segments, f.segments);
        fl->setRowVisible(rings, f.rings);
        fl->setRowVisible(frequency, f.frequency);
        fl->setRowVisible(smooth, f.smooth);
        QString size;   // (the other of the two: the radius of an edge given, or the edge of a radius)
        auto len = [&](double m) {
            return QString::number(m / unitM, 'f', unit == LengthUnit::Meters ? 4 : 3) + QStringLiteral(" ") + QString::fromUtf8(Units::suffix(unit));
        };
        if (edgeSizes)
            size = shownAsEdge ? QStringLiteral(", radius %1").arg(len(p.radius))
                               : QStringLiteral(", %1 %2").arg(platonic ? QStringLiteral("edges") : QStringLiteral("base edges"),
                                                                len(p.radius * primitiveEdgePerRadius(p)));
        // (built on the preview's thread: what it says comes when the shape does)
        shape->request([p](Mesh& m, std::string& err) { return buildPrimitive(p, m, &err); },
                       [info, bb, size](bool ok, const std::string& err, const Mesh& m) {
                           info->setText(ok ? QStringLiteral("%1 faces, %2 edges%3").arg(m.aliveFaceCount()).arg(m.aliveEdgeCount()).arg(size)
                                            : QString::fromStdString(err));
                           bb->button(QDialogButtonBox::Ok)->setEnabled(ok);
                       });
        dlg.adjustSize();
    };
    connect(kind, &QComboBox::currentIndexChanged, &dlg, refresh);
    connect(sizeBy, &QComboBox::currentIndexChanged, &dlg, refresh);
    for (QDoubleSpinBox* sb : {radius, radius2, width, depth, height}) connect(sb, &QDoubleSpinBox::valueChanged, &dlg, refresh);
    for (QSpinBox* sb : {segments, rings, frequency}) connect(sb, &QSpinBox::valueChanged, &dlg, refresh);
    connect(smooth, &QCheckBox::toggled, &dlg, refresh);
    refresh();

    const bool accepted = dlg.exec() == QDialog::Accepted;
    delete shape;   // (nothing more shown)
    shown.clear();
    if (!accepted) return;
    const PrimitiveParams p = params();
    settings.setValue("kind", int(p.kind));
    settings.setValue("radius", p.radius);
    settings.setValue("radius2", p.radius2);
    settings.setValue("width", p.width);
    settings.setValue("depth", p.depth);
    settings.setValue("height", p.height);
    settings.setValue("segments", p.segments);
    settings.setValue("rings", p.rings);
    settings.setValue("frequency", p.frequency);
    settings.setValue("smooth", p.smooth);
    settings.setValue("sizeBy", sizeBy->currentIndex());
    placeAt_ = shown.spot();   // (where it was shown)
    startPrimitivePlacement(p);
    placeAt_.reset();
}

bool MainWindow::recordState(const QString& name) {
    if (!doc_.editingComponent() || name.trimmed().isEmpty()) return false;
    viewport_->cancelTool();
    doc_.beginOp("Record State");
    if (!forma::recordState(doc_.state, name.trimmed().toStdString())) {
        doc_.cancelOp();
        return false;
    }
    doc_.commitOp();
    const int n = (int)doc_.state.defs[doc_.state.instances[doc_.state.editing].def].states.size();
    statusLabel_->setText(QStringLiteral("Saved state \"%1\" (%2 in all). Move or rotate the geometry and press F5 for the next one.").arg(name.trimmed()).arg(n));
    return true;
}

void MainWindow::promptRecordState() {
    if (!doc_.editingComponent()) {
        statusLabel_->setText(QStringLiteral("Open a component first (double-click it), then F5 saves its geometry as a state."));
        return;
    }
    Instance& in = doc_.state.instances[doc_.state.editing];
    const ComponentDef& def = doc_.state.defs[in.def];
    const std::string& cls = in.entity.classname;
    // Names that fit: the first state is where it starts.
    QStringList suggestions;
    if (cls == "func_door") suggestions = {QStringLiteral("CLOSED"), QStringLiteral("OPEN")};
    else if (cls == "func_button") suggestions = {QStringLiteral("IDLE"), QStringLiteral("PRESSED")};
    QStringList names;
    for (const AnimState& s : def.states) names << QString::fromStdString(s.name);
    for (const QString& s : suggestions)
        if (!names.contains(s)) names.prepend(s);
    std::stable_sort(names.begin(), names.end(), [&](const QString& a, const QString& b) {
        return findState(def, a.toStdString()) < findState(def, b.toStdString());
    });
    QString suggested = QStringLiteral("STATE%1").arg(def.states.size() + 1);
    for (const QString& s : suggestions)
        if (findState(def, s.toStdString()) < 0) {
            suggested = s;
            break;
        }
    if (!names.contains(suggested)) names.prepend(suggested);
    bool ok = false;
    const QString name = QInputDialog::getItem(this, QStringLiteral("Record State"), QStringLiteral("Name of this state:"), names,
                                               (int)names.indexOf(suggested), true, &ok);
    if (ok) recordState(name);
    viewport_->setFocus();
}

EntityProperties* MainWindow::entityProperties() {
    if (!entityProps_) {
        entityProps_ = new EntityProperties(&doc_, viewport_, this);
        connect(entityProps_, &EntityProperties::recordRequested, this, [this] { promptRecordState(); });
    }
    return entityProps_;
}

void MainWindow::showEntityProperties() {
    // What is selected in the open component, or else the open component.
    Id inst = doc_.selection.instances.size() == 1 ? *doc_.selection.instances.begin() : doc_.state.editing;
    if (inst == kNone) return;
    entityProperties()->setInstance(inst);
    entityProps_->show();
    entityProps_->raise();
}

void MainWindow::addCameraFromView() {
    if (doc_.editingComponent()) {
        statusLabel_->setText(QStringLiteral("Close the open component first."));
        return;
    }
    viewport_->cancelTool();
    doc_.beginOp("Add Camera");
    const Id id = doc_.addObject(viewport_->objectFromView(SceneObject::ViewCamera));
    doc_.selection.clear();
    doc_.selection.objects.insert(id);
    doc_.commitOp();
    doc_.notifySelection();
}

MaterialEditor* MainWindow::materialEditor() {
    if (!materialEditor_) {
        materialEditor_ = new MaterialEditor(&doc_, viewport_, MaterialEditor::InWindow, this);
        connect(materialEditor_, &MaterialEditor::saved, this, [this] {
            if (materialBrowser_ && materialBrowser_->isVisible()) materialBrowser_->rebuildNow();
        });
    }
    return materialEditor_;
}

MaterialBrowser* MainWindow::materialBrowser() {
    if (!materialBrowser_) {
        materialBrowser_ = new MaterialBrowser(&doc_, viewport_, materials_, this);
        connect(materialBrowser_, &MaterialBrowser::chosen, this, [this] {
            materials_->refresh();
            entityInfo_->refresh();
            if (materialEditor_ && materialEditor_->isVisible()) materialEditor_->refresh();
        });
        connect(materialBrowser_, &MaterialBrowser::editRequested, this, [this] {
            materialEditor()->show();
            materialEditor()->raise();
            materialEditor()->refresh();
        });
    }
    return materialBrowser_;
}

PrefabBrowser* MainWindow::prefabBrowser() {
    if (!prefabBrowser_) {
        prefabBrowser_ = new PrefabBrowser(this);
        connect(prefabBrowser_, &PrefabBrowser::placeRequested, this, [this](const QString& p) { startPrefabPlacement(p); });
        connect(prefabBrowser_, &PrefabBrowser::openRequested, this, [this](const QString& p) {
            if (maybeSave()) openFile(p);
        });
    }
    return prefabBrowser_;
}

void MainWindow::makeUnique() {
    if (doc_.selection.instances.empty()) return;
    viewport_->cancelTool();
    doc_.beginOp("Make Unique");
    forma::makeUnique(doc_.state, doc_.selection.instances);
    doc_.commitOp();
    doc_.notifySelection();
}

void MainWindow::explode() {
    if (doc_.selection.instances.empty()) return;
    viewport_->cancelTool();
    doc_.beginOp("Explode");
    Selection out;
    for (Id i : doc_.selection.instances) explodeInstance(doc_.state, i, &out);
    doc_.selection = out;
    doc_.commitOp();
    doc_.validateSelection();
    doc_.notifySelection();
}

void MainWindow::editComponent() {
    if (doc_.selection.instances.size() != 1) return;
    viewport_->cancelTool();
    doc_.openComponent(*doc_.selection.instances.begin());
    viewport_->refreshToolStatus();
}

void MainWindow::traceImage() {
    viewport_->cancelTool();
    // Selected faces that show an image, with the side and mapping to trace.
    struct Target {
        Id face;
        TexMap map;
        Id material;
    };
    std::vector<Target> targets;
    const Mesh& mesh = doc_.mesh();
    for (Id f : doc_.selection.faces) {
        const Face& F = mesh.faces[f];
        for (bool front : {true, false}) {
            Id mid = front ? F.front.material : F.back.material;
            const Material* mat = doc_.material(mid);
            if (!mat || !mat->hasTexture()) continue;
            targets.push_back({f, effectiveTexMap(F, front, mat), mid});
            break;
        }
    }
    if (targets.empty()) {
        say(QStringLiteral("Select a face that shows an image (drop an image file into the scene to make one)."), 6000);
        return;
    }
    std::map<Id, QImage> images;
    bool alpha = false;
    for (const Target& t : targets) {
        if (images.count(t.material)) continue;
        images[t.material] = decodeTexture(doc_.material(t.material)->texture);
        alpha = alpha || hasTransparency(images[t.material]);
    }

    QSettings settings;
    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Trace Image"));
    auto* fl = new QFormLayout(&dlg);
    auto* source = new QComboBox(&dlg);
    source->addItems({QStringLiteral("Alpha cutout (transparent background)"), QStringLiteral("Dark shapes (black on white)"),
                      QStringLiteral("Light shapes (white on black)")});
    source->setCurrentIndex(alpha ? 0 : 1);
    auto* threshold = new QSpinBox(&dlg);
    threshold->setRange(1, 99);
    threshold->setSuffix(QStringLiteral(" %"));
    threshold->setValue(settings.value("traceImage/threshold", 50).toInt());
    auto* detail = new QDoubleSpinBox(&dlg);
    detail->setRange(0.2, 20);
    detail->setSingleStep(0.25);
    detail->setSuffix(QStringLiteral(" px"));
    detail->setValue(settings.value("traceImage/simplify", 1.0).toDouble());
    detail->setToolTip(QStringLiteral("How far the outline may deviate from the image. Larger values give fewer edges."));
    auto* specks = new QSpinBox(&dlg);
    specks->setRange(0, 100000);
    specks->setSuffix(QStringLiteral(" px²"));
    specks->setValue(settings.value("traceImage/minArea", 16).toInt());
    auto* removeBg = new QCheckBox(QStringLiteral("Remove the background (cut out the shape)"), &dlg);
    removeBg->setChecked(settings.value("traceImage/removeBackground", true).toBool());
    auto* msg = new QLabel(&dlg);
    msg->setWordWrap(true);
    fl->addRow(QStringLiteral("Trace:"), source);
    fl->addRow(QStringLiteral("Threshold:"), threshold);
    fl->addRow(QStringLiteral("Smoothing:"), detail);
    fl->addRow(QStringLiteral("Ignore specks below:"), specks);
    fl->addRow(removeBg);
    fl->addRow(msg);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    fl->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    // Per-material pixel values for the current source (recomputed on change).
    std::map<Id, ScalarImage> values;
    int valuesSource = -1;
    bool ok = false;
    doc_.beginOp("Trace Image");
    auto apply = [&] {
        doc_.cancelOp();
        doc_.beginOp("Trace Image");
        if (valuesSource != source->currentIndex()) {
            values.clear();
            for (const auto& [mid, img] : images) values[mid] = scalarImage(img, (TraceSource)source->currentIndex());
            valuesSource = source->currentIndex();
        }
        TraceOptions opt;
        opt.threshold = threshold->value() / 100.0;
        opt.simplify = detail->value();
        opt.minArea = specks->value();
        opt.removeBackground = removeBg->isChecked();
        std::string err;
        int traced = 0;
        for (const Target& t : targets) {
            std::string e;
            if (traceImageOnFace(doc_.mesh(), t.face, t.map, values[t.material], opt, &e)) ++traced;
            else err = e;
        }
        ok = traced > 0;
        msg->setText(ok ? QStringLiteral("%1 faces, %2 edges in the model.").arg(doc_.mesh().aliveFaceCount()).arg(doc_.mesh().aliveEdgeCount())
                        : QString::fromStdString(err));
        bb->button(QDialogButtonBox::Ok)->setEnabled(ok);
        viewport_->update();
    };
    connect(source, &QComboBox::currentIndexChanged, &dlg, apply);
    connect(threshold, &QSpinBox::valueChanged, &dlg, apply);
    connect(detail, &QDoubleSpinBox::valueChanged, &dlg, apply);
    connect(specks, &QSpinBox::valueChanged, &dlg, apply);
    connect(removeBg, &QCheckBox::toggled, &dlg, apply);
    apply();

    if (dlg.exec() == QDialog::Accepted && ok) {
        settings.setValue("traceImage/threshold", threshold->value());
        settings.setValue("traceImage/simplify", detail->value());
        settings.setValue("traceImage/minArea", specks->value());
        settings.setValue("traceImage/removeBackground", removeBg->isChecked());
        doc_.selection.clear();
        doc_.commitOp();
        doc_.notifySelection();
    } else {
        doc_.cancelOp();
    }
    viewport_->update();
}

void MainWindow::about() {
    // What the program runs on: OpenGL of the viewport, Qt, system, compiler.
    const QString gl = viewport_->backendName();   // (the GPU the viewport draws on: Vulkan's, or OpenGL's)
#if defined(__clang__)
    const QString compiler = QStringLiteral("Clang %1.%2").arg(__clang_major__).arg(__clang_minor__);
#elif defined(__GNUC__)
    const QString compiler = QStringLiteral("GCC %1.%2").arg(__GNUC__).arg(__GNUC_MINOR__);
#elif defined(_MSC_VER)
    const QString compiler = QStringLiteral("MSVC %1").arg(_MSC_VER);
#else
    const QString compiler = QStringLiteral("unknown");
#endif
    int plugins = 0;
    for (const LoadedPlugin& p : Plugins::all()) plugins += p.format != nullptr || p.tool != nullptr;

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("About Forma"));
    auto* lay = new QHBoxLayout(&dlg);
    auto* icon = new QLabel(&dlg);
    icon->setPixmap(QIcon(QStringLiteral(":/forma.png")).pixmap(96, 96));
    icon->setAlignment(Qt::AlignTop);
    lay->addWidget(icon);
    auto* col = new QVBoxLayout;
    lay->addLayout(col);
    auto* text = new QLabel(&dlg);
    text->setObjectName(QStringLiteral("AboutText"));
    text->setTextFormat(Qt::RichText);
    text->setOpenExternalLinks(true);
    text->setWordWrap(true);
    text->setMinimumWidth(460);
    text->setText(QStringLiteral(
        "<h2 style='margin-bottom:0'>Forma %1</h2>"
        "<p style='margin-top:2px'><b>Dev1lroot Software: Forma</b>, formerly GNUSketch<br>"
        "<i>3D modelling with direct drawing and push/pull</i> &mdash; alpha</p>"
        "<p>For architectural and engineering models, game levels and 3D printing: n-gon modelling with "
        "inference, components, solid tools and effects; PBR materials and custom shaders; animation, "
        "scripting and physics; a first-person Game Mode; cinematic ray traced lighting.</p>"
        "<p>Models are open JSON (<tt>.forma</tt>). Import and export OBJ, glTF 2.0, 3MF, AMF, STL, PLY and "
        "OFF; plugins add more (%2 loaded, Help &gt; Plugins).</p>"
        "<p><a href='https://github.com/Dev1lroot/Forma'>github.com/Dev1lroot/Forma</a> &middot; "
        "<a href='https://github.com/Dev1lroot/Forma/blob/main/DOCUMENTATION.md'>Documentation</a> &middot; "
        "<a href='https://github.com/Dev1lroot/Forma/issues'>Report a problem</a></p>"
        "<p>Copyright &copy; 2026 David Eichendorf. Free software under the "
        "<a href='https://www.gnu.org/licenses/agpl-3.0.html'>GNU AGPL, version 3 or later</a>; "
        "it comes with no warranty.</p>"
        "<p><small>Built with Qt %3 (running %4), %5, for %6.<br>OpenGL: %7</small></p>"
        "<p><small>SketchUp is a trademark of Trimble Inc.; Source, Hammer and Valve are trademarks of "
        "Valve Corporation. Forma is independent and not affiliated with either.</small></p>")
                      .arg(QApplication::applicationVersion())
                      .arg(plugins)
                      .arg(QStringLiteral(QT_VERSION_STR), QString::fromLatin1(qVersion()), compiler, QSysInfo::prettyProductName(), gl.toHtmlEscaped()));
    col->addWidget(text);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok, &dlg);
    connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    col->addWidget(box);
    dlg.exec();
}

void MainWindow::showShortcuts() {
    QMessageBox::information(this, QStringLiteral("Keyboard Shortcuts"),
                             QStringLiteral("<table>"
                                            "<tr><td><b>Space</b></td><td>Select</td><td><b>E</b></td><td>Eraser</td></tr>"
                                            "<tr><td><b>B</b></td><td>Paint Bucket</td><td><b>L</b></td><td>Line</td></tr>"
                                            "<tr><td><b>R</b></td><td>Rectangle</td><td><b>C</b></td><td>Circle</td></tr>"
                                            "<tr><td><b>G</b></td><td>Polygon</td><td><b>A</b></td><td>2 Point Arc</td></tr>"
                                            "<tr><td><b>P</b></td><td>Push/Pull</td><td><b>M</b></td><td>Move</td></tr>"
                                            "<tr><td><b>Q</b></td><td>Rotate</td><td><b>S</b></td><td>Scale</td></tr>"
                                            "<tr><td><b>F</b></td><td>Offset</td><td><b>T</b></td><td>Tape Measure</td></tr>"
                                            "<tr><td><b>O</b></td><td>Orbit</td><td><b>H</b></td><td>Pan</td></tr>"
                                            "<tr><td><b>Alt+Z</b></td><td>Zoom</td><td><b>Shift+Z</b></td><td>Zoom Extents</td></tr>"
                                            "<tr><td><b>Hold X / Y / Z</b></td><td>Keep the tool on the red / green / blue axis</td><td></td><td></td></tr>"
                                            "<tr><td><b>Middle mouse</b></td><td>Orbit</td><td><b>Shift+Middle</b></td><td>Pan</td></tr>"
                                            "<tr><td><b>Arrows</b></td><td>Lock axis / plane</td><td><b>Shift</b></td><td>Lock inference</td></tr>"
                                            "<tr><td><b>Ctrl+T</b></td><td>Select none</td><td><b>Esc</b></td><td>Cancel</td></tr>"
                                            "<tr><td><b>Ctrl+F</b></td><td>Repeat last effect</td><td><b>Ctrl+G</b></td><td>Game Mode</td></tr>"
                                            "<tr><td><b>Ctrl+B</b></td><td>Bend</td><td><b>Ctrl+U</b></td><td>Position Texture</td></tr>"
                                            "</table><p>Type numbers at any time to enter exact values in the Measurements box.</p>"));
}

void MainWindow::contextMenu(const QPoint& globalPos, const PickResult& pick) {
    Selection& s = doc_.selection;
    bool picked = pick.face != kNone || pick.edge != kNone || pick.instance != kNone || pick.object != kNone;
    bool inSel = pick.object != kNone ? s.objects.count(pick.object) > 0
                                      : (pick.face != kNone && s.faces.count(pick.face)) || (pick.edge != kNone && s.edges.count(pick.edge)) ||
                                            (pick.instance != kNone && s.instances.count(pick.instance));
    if (picked && !inSel) {
        s.clear();
        if (pick.object != kNone) {
            s.objects.insert(pick.object);
        } else if (pick.instance != kNone) {
            s.instances.insert(pick.instance);
        } else if (pick.edge != kNone) {
            s.edges.insert(pick.edge);
            expandCurves(doc_.mesh(), s.edges);
        } else {
            s.faces.insert(pick.face);
        }
        doc_.notifySelection();
    }
    QMenu menu(this);
    const bool geometry = !s.faces.empty() || !s.edges.empty();
    if (!s.instances.empty()) {
        if (s.instances.size() == 1 && !hasDefinition(doc_.state, *s.instances.begin())) {
            menu.addSection(QStringLiteral("Point Entity: %1").arg(QString::fromStdString(instanceName(doc_.state, *s.instances.begin()))));
            menu.addAction(acts_["entityprops"]);
        } else if (s.instances.size() == 1) {
            const ComponentDef& d = doc_.state.defs[doc_.state.instances[*s.instances.begin()].def];
            menu.addSection(QStringLiteral("Component: %1").arg(QString::fromStdString(d.name)));
            menu.addAction(acts_["editcomponent"]);
            menu.addAction(acts_["entityprops"]);
        }
        menu.addAction(acts_["saveprefab"]);
        menu.addAction(acts_["makeunique"]);
        menu.addAction(acts_["explode"]);
        menu.addAction(acts_["gearup"]);
        menu.addAction(acts_["stairsramp"]);
        QMenu* solids = menu.addMenu(Icons::get("solid_union"), QStringLiteral("Solid Tools"));
        for (ToolId id : kSolidTools) solids->addAction(toolActions_[id]);
        menu.addSeparator();
    }
    if (s.objects.size() == 1) {
        const Id id = *s.objects.begin();
        const SceneObject& o = doc_.state.objects[id];
        menu.addSection(QStringLiteral("%1: %2").arg(QString::fromLatin1(sceneObjectTypeName(o.kind)), QString::fromStdString(o.name)));
        if (o.kind == SceneObject::ViewCamera)
            menu.addAction(QStringLiteral("Look Through"), this, [this, id] { viewport_->lookThrough(id); });
        menu.addSeparator();
    }
    if (doc_.editingComponent()) {
        menu.addAction(acts_["entityprops"]);
        menu.addAction(acts_["recordstate"]);
        menu.addAction(acts_["closecomponent"]);
        menu.addSeparator();
    }
    if (!s.empty()) {
        if (geometry || !s.instances.empty()) {
            menu.addAction(acts_["makecomponent"]);
            if (geometry) menu.addAction(acts_["saveprefab"]);
            menu.addSeparator();
        }
        menu.addAction(acts_["delete"]);
        menu.addAction(acts_["hide"]);
        if (geometry) menu.addAction(acts_["roundcorners"]);
        if (!s.faces.empty()) menu.addAction(acts_["traceimage"]);
        menu.addSeparator();
    }
    if (geometry) {
        QAction* conn = menu.addAction(QStringLiteral("Select All Connected"));
        connect(conn, &QAction::triggered, this, [this] {
            selectConnected(doc_.mesh(), doc_.selection);
            doc_.notifySelection();
        });
        if (!s.faces.empty()) {
            QAction* bound = menu.addAction(QStringLiteral("Select Bounding Edges"));
            connect(bound, &QAction::triggered, this, [this] {
                for (Id f : std::set<Id>(doc_.selection.faces))
                    for (Id e : doc_.mesh().faceEdges(f)) doc_.selection.edges.insert(e);
                doc_.notifySelection();
            });
            menu.addSeparator();
            menu.addAction(acts_["reverse"]);
            QMenu* tex = menu.addMenu(QStringLiteral("Texture"));
            tex->addAction(toolActions_[ToolId::TexturePosition]);
            tex->addAction(acts_["texfit"]);
            tex->addAction(acts_["texreset"]);
            tex->addAction(acts_["texshare"]);
            tex->addAction(acts_["texmap"]);
        }
        menu.addAction(acts_["soften"]);
        menu.addAction(acts_["unsoften"]);
        menu.addSeparator();
    }
    if (!s.empty()) {
        QAction* zs = menu.addAction(QStringLiteral("Zoom Selection"));
        connect(zs, &QAction::triggered, this, [this] {
            std::set<Id> vs = selectionVertices(doc_.mesh(), doc_.selection);
            Vec3 mn(1e300, 1e300, 1e300), mx(-1e300, -1e300, -1e300);
            bool any = false;
            auto grow = [&](const Vec3& p) {
                for (int i = 0; i < 3; ++i) {
                    mn[i] = std::min(mn[i], p[i]);
                    mx[i] = std::max(mx[i], p[i]);
                }
                any = true;
            };
            for (Id v : vs) grow(doc_.mesh().pos(v));
            for (Id i : doc_.selection.instances) {
                Vec3 a, b;
                if (!instanceBounds(doc_.state, i, a, b)) continue;
                grow(a);
                grow(b);
            }
            for (Id o : doc_.selection.objects) grow(doc_.state.objects[o].pos);
            if (!any) return;
            viewport_->camera().zoomExtents(mn, mx);
            viewport_->update();
        });
        menu.addSeparator();
    }
    menu.addAction(acts_["unhide"]);
    menu.addAction(acts_["selectall"]);
    menu.addAction(acts_["zoomext"]);
    menu.exec(globalPos);
}

// ---------------------------------------------------------------------------
// Window events
// ---------------------------------------------------------------------------

void MainWindow::closeEvent(QCloseEvent* e) {
    if (!maybeSave()) {
        e->ignore();
        return;
    }
    clearAutosave();
    QSettings s;
    s.setValue("window/geometry", saveGeometry());
    s.setValue("window/state", saveState());
    e->accept();
}

void MainWindow::dragEnterEvent(QDragEnterEvent* e) {
    if (e->mimeData()->hasUrls())
        for (const QUrl& u : e->mimeData()->urls()) {
            const QString p = u.toLocalFile();
            if (!p.isEmpty() && (QFileInfo(p).isDir() || isImportableFile(p))) {
                e->acceptProposedAction();
                return;
            }
        }
    e->ignore();
}

void MainWindow::dropEvent(QDropEvent* e) {
    QStringList paths;
    for (const QUrl& u : e->mimeData()->urls())
        if (u.isLocalFile()) paths << u.toLocalFile();
    e->acceptProposedAction();
    // (after the drop is done: the source isn't kept waiting on dialogs)
    QTimer::singleShot(0, this, [this, paths] { importFiles(paths); });
}

} // namespace forma

namespace forma {

void MainWindow::wireView(Viewport* v) {
    // the view worked in: the menus and the tools' box act on it
    connect(v, &Viewport::activated, this, [this, v] {
        if (viewport_ == v) return;
        viewport_ = v;
        auto it = toolActions_.find(v->toolId());
        if (it != toolActions_.end()) it->second->setChecked(true);
        for (Viewport* o : views_)
            if (o != v) o->update();   // (their frames: the one worked in shows it)
    });
    // a tool chosen in one is chosen in all (each view its own of it)
    connect(v, &Viewport::toolChanged, this, [this, v](ToolId id) {
        static const ToolId posers[] = {ToolId::Select, ToolId::Move, ToolId::Rotate, ToolId::Orbit, ToolId::Pan, ToolId::Zoom, ToolId::ZoomWindow};
        if (doc_.posing() && std::find(std::begin(posers), std::end(posers), id) == std::end(posers)) doc_.exitPose();
        if (syncingViews_) return;
        syncingViews_ = true;
        for (Viewport* o : views_)
            if (o != v && o->toolId() != id) o->setTool(id);
        syncingViews_ = false;
    });
    // the picked bone: the same in all, and the Bones panel follows (it hears the main view)
    connect(v, &Viewport::activeBoneChanged, this, [this, v](Id b) {
        if (syncingViews_) return;
        syncingViews_ = true;
        for (Viewport* o : views_)
            if (o != v) o->setActiveBone(b);
        syncingViews_ = false;
    });
    if (v != mainView_) {
        connect(v, &Viewport::boneChosen, mainView_, &Viewport::boneChosen);
        connect(v, &Viewport::statusText, this, [this](const QString& t) { statusLabel_->setText(i18n::tr(t)); });
        connect(v, &Viewport::vcbChanged, this, [this, v](const QString& label, const QString& value) {
            if (v != viewport_) return;
            if (!label.isEmpty()) vcbLabel_->setText(i18n::tr(label));
            if (!vcbEdit_->hasFocus()) vcbEdit_->setText(value);
        });
        connect(v, &Viewport::materialPicked, this, [this] { materials_->refresh(); entityInfo_->refresh(); });
        connect(v, &Viewport::imageDropped, this, [this](const QString& p) { materials_->addImageMaterial(p); });
        connect(v, &Viewport::filesDropped, this, [this](const QStringList& p) { QTimer::singleShot(0, this, [this, p] { importFiles(p); }); });
        connect(v, &Viewport::contextMenuAt, this, [this](const QPoint& p, PickResult pr) { contextMenu(p, pr); });
        connect(v, &Viewport::characterPlaced, this, [this](const Vec3& feet, double yaw) { launchGame(feet, yaw); });
    }
    // what the one worked in shows, the others show too (drawn again a moment after it, 25 times a second at most)
    connect(v, &Viewport::painted, this, [this, v] {
        if (v != viewport_ || views_.size() < 2) return;
        const qint64 t = QDateTime::currentMSecsSinceEpoch();
        if (t - othersPaintedAt_ < 40) {
            QTimer::singleShot(45, this, [this] {
                for (Viewport* o : views_)
                    if (o != viewport_) o->update();
            });
            return;
        }
        othersPaintedAt_ = t;
        for (Viewport* o : views_)
            if (o != v) o->update();
    });
}

void MainWindow::setFourViews(bool on) {
    if (fourViewsAct_ && fourViewsAct_->isChecked() != on) fourViewsAct_->setChecked(on);
    if (on == !fourViews_.empty()) return;
    if (on) {
        // Top (left above), Front (right above), Left (left below), the 3D view (right below)
        struct F { const char* name; Vec3 dir; int r, c; };
        const F fs[] = {{"Top", Vec3(0, 0, -1), 0, 0}, {"Front", Vec3(0, 1, 0), 0, 1}, {"Left", Vec3(1, 0, 0), 1, 0}};
        viewGrid_->removeWidget(mainView_);
        for (const F& f : fs) {
            auto* v = new Viewport(&doc_, viewArea_);
            v->setTool(mainView_->toolId());
            v->setActiveBone(mainView_->activeBone());
            v->setShowBones(mainView_->showBones());
            views_.push_back(v);
            fourViews_.push_back(v);
            wireView(v);
            viewGrid_->addWidget(v, f.r, f.c);
            const QString name = QString::fromUtf8(f.name);
            const Vec3 dir = f.dir;
            QTimer::singleShot(0, v, [v, name, dir] {
                v->setFixedView(name, dir);
                v->zoomExtents();
            });
        }
        viewGrid_->addWidget(mainView_, 1, 1);
    } else {
        for (Viewport* v : fourViews_) dropView(v);
        fourViews_.clear();
        viewGrid_->removeWidget(mainView_);
        viewGrid_->addWidget(mainView_, 0, 0);
    }
    viewport_ = mainView_;
    mainView_->setFocus();
}

Viewport* MainWindow::newViewWindow() {
    auto* dock = new QDockWidget(QStringLiteral("View %1").arg(views_.size() + 1), this);
    dock->setObjectName(QStringLiteral("ViewWindow%1").arg(views_.size() + 1));
    dock->setAttribute(Qt::WA_DeleteOnClose);
    auto* v = new Viewport(&doc_, dock);
    v->camera() = mainView_->camera();
    v->setTool(mainView_->toolId());
    v->setActiveBone(mainView_->activeBone());
    v->setShowBones(mainView_->showBones());
    dock->setWidget(v);
    giveDockTitleBar(dock);
    views_.push_back(v);
    wireView(v);
    addDockWidget(Qt::RightDockWidgetArea, dock);
    dock->setFloating(true);
    dock->resize(640, 480);
    dock->show();
    connect(dock, &QObject::destroyed, this, [this, v] { std::erase(views_, v); if (viewport_ == v) viewport_ = mainView_; });
    return v;
}

void MainWindow::dropView(Viewport* v) {
    std::erase(views_, v);
    if (viewport_ == v) viewport_ = mainView_;
    viewGrid_->removeWidget(v);
    v->deleteLater();
}

} // namespace forma
