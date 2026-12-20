// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Properties.h"
#include "GameMode.h"

#include "BonesPanel.h"
#include "Panels.h"
#include "ModifyTools.h"
#include "SceneTools.h"
#include "Viewport.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QSlider>
#include <QFormLayout>
#include <QLineEdit>
#include <QSettings>

#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace forma {

namespace {

bool isTerraform(ToolId id) {
    return id == ToolId::Mountain || id == ToolId::Pit || id == ToolId::Flatten || id == ToolId::MaterialBrush || id == ToolId::SurfacePainter ||
           id == ToolId::WaterBrush;
}

bool isBoneTool(ToolId id) { return id == ToolId::Bone || id == ToolId::WeightPaint; }

bool isLightTool(ToolId id) {
    return id == ToolId::PlacePointLight || id == ToolId::PlaceSpotLight || id == ToolId::PlaceDirectionalLight;
}

} // namespace

UnitsSettings::UnitsSettings(Document* doc, bool showUnit, QWidget* parent) : QWidget(parent), doc_(doc) {
    auto* form = new QFormLayout(this);
    form->setContentsMargins(8, 6, 8, 8);
    if (showUnit) {
        unit_ = new QComboBox(this);
        unit_->setObjectName(QStringLiteral("UnitCombo"));
        unit_->addItems({QStringLiteral("Millimeters"), QStringLiteral("Centimeters"), QStringLiteral("Meters"), QStringLiteral("Inches"),
                         QStringLiteral("Feet and inches")});
        form->addRow(QStringLiteral("Length unit:"), unit_);
        connect(unit_, &QComboBox::currentIndexChanged, this, [this](int i) {
            if (updating_) return;
            // A new unit starts with its usual decimals.
            doc_->units.unit = (LengthUnit)i;
            doc_->units.precision = Units::defaultPrecision((LengthUnit)i);
            refresh();
            apply();
        });
    }
    precision_ = new QComboBox(this);
    precision_->setObjectName(QStringLiteral("PrecisionCombo"));
    precision_->setToolTip(QStringLiteral("How lengths are shown (and the step of \"To display precision\" snapping)"));
    form->addRow(QStringLiteral("Display precision:"), precision_);
    snap_ = new QComboBox(this);
    snap_->setObjectName(QStringLiteral("SnapCombo"));
    snap_->addItems({QStringLiteral("Off"), QStringLiteral("To display precision"), QStringLiteral("Every step:")});
    snap_->setToolTip(QStringLiteral("Lengths drawn freely (lines, rectangles, circles, push/pull, move, offset, tape) become whole steps"));
    form->addRow(QStringLiteral("Length snapping:"), snap_);
    step_ = new QLineEdit(this);
    step_->setObjectName(QStringLiteral("SnapStep"));
    step_->setToolTip(QStringLiteral("Any length: 1m, 10cm, 5mm, 1/16\", 6\""));
    stepLabel_ = new QLabel(QStringLiteral("Step:"), this);
    form->addRow(stepLabel_, step_);
    align_ = new QLineEdit(this);
    align_->setObjectName(QStringLiteral("AlignStep"));
    align_->setToolTip(QStringLiteral("After every edit, the points it made or moved are rounded to this grid, points in one place "
                                      "become one and edges they lie on are split there, so micrometer drift never leaves "
                                      "almost-meeting geometry. Slanted lines may lose up to one step of exactness. "
                                      "0 = off (points still merge and split edges). Any unit: 0.001mm, 1um, 0.01mm"));
    form->addRow(QStringLiteral("Align points to:"), align_);
    connect(align_, &QLineEdit::editingFinished, this, [this] { apply(); });
    connect(precision_, &QComboBox::currentIndexChanged, this, [this] { apply(); });
    connect(snap_, &QComboBox::currentIndexChanged, this, [this] { apply(); });
    connect(step_, &QLineEdit::editingFinished, this, [this] { apply(); });
    refresh();
}

void UnitsSettings::fillPrecision() {
    precision_->clear();
    Units sample = doc_->units;
    for (int p = 0; p <= 6; ++p) {
        sample.precision = p;
        precision_->addItem(QString::fromStdString(sample.format(0)), p);
    }
}

void UnitsSettings::refresh() {
    updating_ = true;
    const Units& u = doc_->units;
    if (unit_) unit_->setCurrentIndex((int)u.unit);
    fillPrecision();
    precision_->setCurrentIndex(std::clamp(u.precision, 0, 6));
    snap_->setCurrentIndex((int)u.snap);
    if (!step_->hasFocus()) step_->setText(QString::fromStdString(u.format(u.snapStep)));
    if (!align_->hasFocus())
        align_->setText(u.alignStep > 0 ? QString::number(u.alignStep * 1000.0, 'g', 6) + QStringLiteral("mm") : QStringLiteral("0"));
    step_->setVisible(u.snap == Units::Snap::Step);
    stepLabel_->setVisible(u.snap == Units::Snap::Step);
    updating_ = false;
}

void UnitsSettings::apply() {
    if (updating_) return;
    Units& u = doc_->units;
    u.precision = precision_->currentData().toInt();
    u.snap = (Units::Snap)snap_->currentIndex();
    double step;
    if (u.parseLength(step_->text().toStdString(), step) && step > 1e-9) u.snapStep = step;
    {
        QString t = align_->text().trimmed();
        double a = -1;
        if (t.endsWith(QStringLiteral("um")) || t.endsWith(QChar(0xB5) + QStringLiteral("m"))) {
            if (parseNumber(t.chopped(2).trimmed().toStdString(), a)) a *= 1e-6; // micrometers
            else a = -1;
        } else if (!u.parseLength(t.toStdString(), a)) {
            a = -1;
        }
        if (a >= 0) u.alignStep = a < 1e-12 ? 0 : std::min(a, 0.01);
    }
    remember(u);
    refresh();
    emit changed();
}

void UnitsSettings::remember(const Units& u) {
    QSettings s;
    s.setValue("model/units", (int)u.unit);
    s.setValue("model/precision", u.precision);
    s.setValue("model/snapMode", (int)u.snap);
    s.setValue("model/snapStep", u.snapStep);
    s.setValue("model/alignStep", u.alignStep);
}

void UnitsSettings::loadDefaults(Units& u) {
    QSettings s;
    u.unit = (LengthUnit)std::clamp(s.value("model/units", (int)LengthUnit::Millimeters).toInt(), 0, 4);
    u.precision = std::clamp(s.value("model/precision", Units::defaultPrecision(u.unit)).toInt(), 0, 6);
    u.snap = (Units::Snap)std::clamp(s.value("model/snapMode", 0).toInt(), 0, 2);
    u.snapStep = std::max(1e-6, s.value("model/snapStep", 0.01).toDouble());
    u.alignStep = std::clamp(s.value("model/alignStep", 0.0).toDouble(), 0.0, 0.01);
}

ScaleSettings::ScaleSettings(Document* doc, Viewport* vp, QWidget* parent) : QWidget(parent), doc_(doc), vp_(vp) {
    auto* form = new QFormLayout(this);
    form->setContentsMargins(8, 6, 8, 8);
    note_ = new QLabel(this);
    note_->setWordWrap(true);
    note_->setProperty("hint", true);
    form->addRow(note_);
    const char* names[3] = {"W (red):", "L (green):", "H (blue):"};
    for (int k = 0; k < 3; ++k) {
        fields_[k] = new QLineEdit(this);
        fields_[k]->setObjectName(QStringLiteral("ScaleSize%1").arg(k));
        fields_[k]->setToolTip(QStringLiteral("Type a size (any unit: 120, 12cm, 1.2m, 4'), then Enter"));
        form->addRow(QString::fromLatin1(names[k]), fields_[k]);
        connect(fields_[k], &QLineEdit::editingFinished, this, [this, k] {
            if (!updating_ && fields_[k]->isModified()) enter(k, fields_[k]->text());
        });
    }
    keep_ = new QCheckBox(QStringLiteral("Keep proportions"), this);
    keep_->setToolTip(QStringLiteral("Changing one size changes the other two by the same ratio"));
    keep_->setChecked(QSettings().value("scale/keepProportions", true).toBool());
    connect(keep_, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue("scale/keepProportions", on); });
    form->addRow(keep_);
    anchor_ = new QComboBox(this);
    anchor_->addItems({QStringLiteral("Bottom centre"), QStringLiteral("Corner (min)"), QStringLiteral("Centre")});
    anchor_->setToolTip(QStringLiteral("The point of the box that stays where it is"));
    anchor_->setCurrentIndex(std::clamp(QSettings().value("scale/anchor", 0).toInt(), 0, 2));
    connect(anchor_, &QComboBox::currentIndexChanged, this, [](int i) { QSettings().setValue("scale/anchor", i); });
    form->addRow(QStringLiteral("Keep in place:"), anchor_);
    refresh();
}

bool ScaleSettings::proportional() const { return keep_->isChecked(); }
void ScaleSettings::setProportional(bool on) { keep_->setChecked(on); }

void ScaleSettings::refresh() {
    updating_ = true;
    auto* tool = dynamic_cast<ScaleTool*>(vp_->tool());
    Vec3 l;
    const bool have = tool && tool->boxLengths(l);
    for (int k = 0; k < 3; ++k) {
        fields_[k]->setEnabled(have && l[k] > kTol);
        if (!fields_[k]->hasFocus() || !fields_[k]->isModified())
            fields_[k]->setText(have ? QString::fromStdString(doc_->units.format(l[k])) : QString());
        fields_[k]->setModified(false);
    }
    note_->setText(have ? QStringLiteral("Sizes of the selection's box. Type a new one to rescale it.")
                        : QStringLiteral("Select something to see its sizes and set new ones."));
    updating_ = false;
}

bool ScaleSettings::enter(int axis, const QString& text) {
    auto* tool = dynamic_cast<ScaleTool*>(vp_->tool());
    Vec3 l;
    double v;
    if (!tool || axis < 0 || axis > 2 || !tool->boxLengths(l) || l[axis] <= kTol || !doc_->units.parseLength(text.toStdString(), v) || v <= kTol) {
        refresh();
        return false;
    }
    Vec3 want = l;
    if (keep_->isChecked()) {
        const double r = v / l[axis];
        want = l * r;
    } else {
        want[axis] = v;
    }
    const bool ok = tool->setDimensions(want, (ScaleTool::Anchor)anchor_->currentIndex());
    refresh();
    return ok;
}

EraserBrushSettings::EraserBrushSettings(Viewport* vp, QWidget* parent) : QWidget(parent), vp_(vp) {
    setObjectName(QStringLiteral("EraserBrushSettings"));
    auto* form = new QFormLayout(this);
    form->setContentsMargins(0, 0, 0, 0);
    auto* row = new QWidget(this);
    auto* h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    slider_ = new QSlider(Qt::Horizontal, row);
    slider_->setObjectName(QStringLiteral("eraserSizeSlider"));
    slider_->setRange((int)EraserSettings::kMin, 100);
    size_ = new QDoubleSpinBox(row);
    size_->setObjectName(QStringLiteral("eraserSize"));
    size_->setRange(EraserSettings::kMin, EraserSettings::kMax);
    size_->setDecimals(0);
    size_->setSuffix(QStringLiteral(" px"));
    h->addWidget(slider_, 1);
    h->addWidget(size_);
    row->setToolTip(QStringLiteral("Radius of the brush circle around the cursor, in screen pixels. "
                                   "Every visible edge it touches is erased. [ and ] change it too."));
    form->addRow(QStringLiteral("Brush size:"), row);
    auto* note = new QLabel(QStringLiteral("Only what you can see is erased: edges and components behind a face are "
                                           "left alone (turn on X-ray to reach them)."),
                            this);
    note->setWordWrap(true);
    note->setProperty("hint", true);
    form->addRow(note);
    auto set = [this](double v) {
        if (updating_) return;
        EraserSettings::instance().setRadius(v);
    };
    connect(slider_, &QSlider::valueChanged, this, [set](int v) { set(v); });
    connect(size_, &QDoubleSpinBox::valueChanged, this, set);
    connect(&EraserSettings::instance(), &EraserSettings::changed, this, [this] {
        refresh();
        vp_->refreshToolStatus();
        vp_->update();
    });
    refresh();
}

void EraserBrushSettings::refresh() {
    updating_ = true;
    const double r = EraserSettings::instance().radius();
    slider_->setValue((int)std::lround(std::min(r, 100.0)));
    size_->setValue(r);
    updating_ = false;
}

PlayerSettingsPanel::PlayerSettingsPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("PlayerSettings"));
    auto* form = new QFormLayout(this);
    form->setContentsMargins(0, 0, 0, 0);
    auto spin = [&](const char* name, double lo, double hi, int decimals, const QString& suffix, const QString& tip) {
        auto* b = new QDoubleSpinBox(this);
        b->setObjectName(QLatin1String(name));
        b->setRange(lo, hi);
        b->setDecimals(decimals);
        b->setSuffix(suffix);
        b->setToolTip(tip);
        b->setKeyboardTracking(false);
        connect(b, &QDoubleSpinBox::valueChanged, this, [this] { store(); });
        return b;
    };
    const QString cm = QStringLiteral(" cm");
    height_ = spin("playerHeight", 30, 400, 0, cm, QStringLiteral("How tall the player is, head to feet. The eyes go up and down with it."));
    eye_ = spin("playerEyeHeight", 20, 398, 0, cm, QStringLiteral("How high above the feet the camera is."));
    width_ = spin("playerWidth", 10, 200, 0, cm, QStringLiteral("How wide the player is: what it can squeeze through."));
    walk_ = spin("playerWalkSpeed", 0.5, 150, 1, QStringLiteral(" km/h"), QStringLiteral("Walking speed (WASD)."));
    run_ = spin("playerRunSpeed", 0.5, 300, 1, QStringLiteral(" km/h"), QStringLiteral("Running speed (with Shift)."));
    jump_ = spin("playerJump", 0, 500, 0, cm, QStringLiteral("How high a jump (Space) lifts the feet."));
    step_ = spin("playerStep", 0, 200, 0, cm, QStringLiteral("The highest step walked up without a jump: stairs, kerbs."));
    slope_ = spin("playerSlope", 0, 89, 0, QStringLiteral("°"), QStringLiteral("The steepest slope that can be walked up; steeper ones slide down."));
    fov_ = spin("playerFov", 20, 120, 0, QStringLiteral("°"), QStringLiteral("The camera's field of view, top to bottom."));
    mouse_ = spin("playerMouse", 0.1, 5, 2, QStringLiteral(" ×"), QStringLiteral("How fast the view turns with the mouse (1 = normal)."));
    form->addRow(QStringLiteral("Player height:"), height_);
    form->addRow(QStringLiteral("Eye height:"), eye_);
    form->addRow(QStringLiteral("Width:"), width_);
    form->addRow(QStringLiteral("Walk speed:"), walk_);
    form->addRow(QStringLiteral("Run speed:"), run_);
    form->addRow(QStringLiteral("Jump height:"), jump_);
    form->addRow(QStringLiteral("Step height:"), step_);
    form->addRow(QStringLiteral("Steepest slope:"), slope_);
    form->addRow(QStringLiteral("Field of view:"), fov_);
    form->addRow(QStringLiteral("Mouse sensitivity:"), mouse_);
    auto* reset = new QPushButton(QStringLiteral("Reset to Defaults"), this);
    reset->setObjectName(QStringLiteral("playerReset"));
    connect(reset, &QPushButton::clicked, this, [this] {
        PlayerSettings::reset();
        refresh();
    });
    form->addRow(reset);
    auto* note = new QLabel(QStringLiteral("Click on the model to place the player and start walking. These apply from the next "
                                           "start of the game window; the green capsule shows the player's size."),
                            this);
    note->setWordWrap(true);
    note->setProperty("hint", true);
    form->addRow(note);
    refresh();
}

void PlayerSettingsPanel::refresh() {
    const PlayerSettings p = PlayerSettings::load();
    updating_ = true;
    height_->setValue(p.walker.height * 100);
    eye_->setValue(p.walker.eyeHeight * 100);
    width_->setValue(p.walker.radius * 200);
    walk_->setValue(p.walker.walkSpeed * 3.6);
    run_->setValue(p.walker.runSpeed * 3.6);
    jump_->setValue(p.jumpHeight() * 100);
    step_->setValue(p.walker.stepHeight * 100);
    slope_->setValue(p.walker.maxSlopeDegrees);
    fov_->setValue(p.fovDegrees);
    mouse_->setValue(p.mouseSensitivity);
    lastHeight_ = height_->value();
    updating_ = false;
}

void PlayerSettingsPanel::store() {
    if (updating_) return;
    PlayerSettings p = PlayerSettings::load();
    // A new height takes the eyes with it.
    const double dh = height_->value() - lastHeight_;
    double eye = eye_->value() + (std::fabs(dh) > 1e-9 ? dh : 0);
    p.walker.height = height_->value() / 100;
    p.walker.eyeHeight = std::clamp(eye, 20.0, height_->value() - 2) / 100;
    p.walker.radius = width_->value() / 200;
    p.walker.walkSpeed = walk_->value() / 3.6;
    p.walker.runSpeed = run_->value() / 3.6;
    p.setJumpHeight(jump_->value() / 100);
    p.walker.stepHeight = step_->value() / 100;
    p.walker.maxSlopeDegrees = slope_->value();
    p.fovDegrees = fov_->value();
    p.mouseSensitivity = mouse_->value();
    p.save();
    refresh(); // (what was kept, after the limits)
    if (auto* vp = window()->findChild<Viewport*>()) vp->update(); // the capsule shown
}

PropertiesPanel::PropertiesPanel(Document* doc, Viewport* vp, EntityInfoPanel* info, ScenePanel* scene, TerrainPanel* terrain,
                                 PlacementSettings* placement, BonesPanel* bones, QWidget* parent)
    : QWidget(parent), doc_(doc), vp_(vp), info_(info), scene_(scene), terrain_(terrain), placement_(placement), bones_(bones) {
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(4, 4, 4, 4);
    lay->setSpacing(4);
    title_ = new QLabel(this);
    title_->setObjectName(QStringLiteral("SectionHeader"));
    hint_ = new QLabel(this);
    hint_->setWordWrap(true);
    hint_->setProperty("hint", true);
    scale_ = new ScaleSettings(doc, vp, this);
    units_ = new UnitsSettings(doc, false, this);
    eraser_ = new EraserBrushSettings(vp, this);
    player_ = new PlayerSettingsPanel(this);
    connect(units_, &UnitsSettings::changed, this, [this] { scale_->refresh(); info_->refresh(); });
    entityBtn_ = new QPushButton(QStringLiteral("Game Properties…"), this);
    entityBtn_->setToolTip(QStringLiteral("How the component behaves in Game Mode: door, button, script, physics"));
    connect(entityBtn_, &QPushButton::clicked, this, &PropertiesPanel::entityPropertiesRequested);
    scene_->setListVisible(false);
    for (QWidget* w : {static_cast<QWidget*>(title_), static_cast<QWidget*>(hint_), static_cast<QWidget*>(terrain_),
                       static_cast<QWidget*>(placement_), static_cast<QWidget*>(eraser_), static_cast<QWidget*>(player_), static_cast<QWidget*>(scale_), static_cast<QWidget*>(units_), static_cast<QWidget*>(scene_), static_cast<QWidget*>(bones_), static_cast<QWidget*>(info_),
                       static_cast<QWidget*>(entityBtn_)}) {
        w->setParent(this);
        lay->addWidget(w);
    }
    lay->addStretch(1);
    refresh();
}

void PropertiesPanel::setTool(ToolId id, const QString& name) {
    tool_ = id;
    toolName_ = QString(name).remove('&');
    refresh();
}

void PropertiesPanel::refresh() {
    const Selection& s = doc_->selection;
    const bool terraform = isTerraform(tool_), light = isLightTool(tool_), scale = tool_ == ToolId::Scale,
               eraser = tool_ == ToolId::Eraser, boneTool = isBoneTool(tool_), game = tool_ == ToolId::PlaceCharacter;
    // The skeleton's settings: with the Bone and Weight Paint tools, or for selected bones.
    bones_->setVisible(boneTool || !s.bones.empty());
    // The tools that draw lengths show the snapping and precision settings
    // (above what is selected).
    const bool lengths = tool_ == ToolId::Line || tool_ == ToolId::Rectangle || tool_ == ToolId::Circle || tool_ == ToolId::Polygon ||
                         tool_ == ToolId::Arc || tool_ == ToolId::Curve3D || tool_ == ToolId::PushPull || tool_ == ToolId::Move || tool_ == ToolId::Offset ||
                         tool_ == ToolId::Tape;
    units_->setVisible(lengths || scale);
    if (lengths || scale) units_->refresh();
    terrain_->setVisible(terraform);
    placement_->setVisible(light);
    eraser_->setVisible(eraser);
    if (eraser) eraser_->refresh();
    player_->setVisible(game);
    if (game) player_->refresh();
    scale_->setVisible(scale);
    if (scale) scale_->refresh();
    if (terraform || light || scale || eraser || boneTool || game) {
        // The equipped tool's settings.
        showing_ = QStringLiteral("tool");
        title_->setText(toolName_);
        hint_->hide();
        scene_->hide();
        info_->hide();
        entityBtn_->hide();
        if (terraform) terrain_->setTool(tool_);
        if (light) {
            placement_->setKind(tool_ == ToolId::PlaceSpotLight ? SceneObject::SpotLight
                                : tool_ == ToolId::PlaceDirectionalLight ? SceneObject::DirectionalLight
                                                                          : SceneObject::PointLight);
        }
        return;
    }
    showing_ = QStringLiteral("selection");
    const bool oneObject = s.objects.size() == 1 && s.faces.empty() && s.edges.empty() && s.instances.empty();
    const bool onlyBones = !s.bones.empty() && s.faces.empty() && s.edges.empty() && s.instances.empty() && s.objects.empty() && s.verts.empty();
    scene_->setVisible(oneObject);
    info_->setVisible(!oneObject && !onlyBones);
    entityBtn_->setVisible(s.instances.size() == 1 && s.faces.empty() && s.edges.empty());
    if (oneObject) {
        const SceneObject& o = doc_->state.objects[*s.objects.begin()];
        title_->setText(QString::fromLatin1(sceneObjectTypeName(o.kind)));
        scene_->refresh();
    } else if (onlyBones) {
        title_->setText(s.bones.size() == 1 ? QStringLiteral("Bone") : QStringLiteral("%1 Bones").arg(s.bones.size()));
    } else {
        title_->setText(s.empty() ? toolName_ : QStringLiteral("Selection"));
        info_->refresh();
    }
    hint_->setVisible(s.empty());
    hint_->setText(QStringLiteral("Select something to see and change its properties. The terraform brushes, the Eraser, the light "
                                  "tools, the Bone and Weight Paint tools and Game Mode show their settings here."));
}

} // namespace forma
