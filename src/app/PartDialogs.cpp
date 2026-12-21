// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PartDialogs.h"
#include "ShapePreview.h"

#include "core/Components.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <functional>

namespace forma {

namespace {

QString mm(double v) { return QLocale::c().toString(v, 'g', 6); }

// An editable list of standard values (millimetres or degrees): any number
// typed in works too. value() is NaN when the text is not a number.
class PresetCombo : public QComboBox {
public:
    PresetCombo(const std::vector<double>& presets, double current, const QString& objectName, QWidget* parent)
        : QComboBox(parent) {
        setObjectName(objectName);
        setEditable(true);
        setInsertPolicy(QComboBox::NoInsert);
        for (double v : presets) addItem(mm(v));
        setValue(current);
    }
    double value() const {
        bool ok = false;
        const double v = QLocale::c().toDouble(currentText().trimmed().replace(QLatin1Char(','), QLatin1Char('.')), &ok);
        return ok ? v : std::nan("");
    }
    void setValue(double v) {
        const int i = findText(mm(v));
        if (i >= 0) setCurrentIndex(i);
        else setEditText(mm(v));
    }
};

QDoubleSpinBox* mmBox(QWidget* parent, const char* name, double value, double lo, double hi, int decimals = 2) {
    auto* sb = new QDoubleSpinBox(parent);
    sb->setObjectName(QString::fromUtf8(name));
    sb->setDecimals(decimals);
    sb->setRange(lo, hi);
    sb->setSuffix(QStringLiteral(" mm"));
    sb->setValue(value);
    return sb;
}

QComboBox* sizeCombo(QWidget* parent, int current) {
    auto* c = new QComboBox(parent);
    c->setObjectName(QStringLiteral("partSize"));
    for (const MetricSize& s : metricSizes()) c->addItem(QString::fromUtf8(s.name));
    c->setCurrentIndex(std::clamp(current, 0, c->count() - 1));
    return c;
}

QDialogButtonBox* placeButtons(QDialog& dlg) {
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    bb->button(QDialogButtonBox::Ok)->setText(QStringLiteral("Place"));
    QObject::connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    return bb;
}

bool fastenerDialog(QWidget* parent, PartFamily family, FastenerParams& out, ShapeView* view) {
    QSettings settings;
    settings.beginGroup(family == PartFamily::Screw ? QStringLiteral("part_screw")
                        : family == PartFamily::Nut ? QStringLiteral("part_nut")
                                                    : QStringLiteral("part_washer"));
    QDialog dlg(parent);
    dlg.setObjectName(QStringLiteral("PartDialog"));
    dlg.setWindowTitle(family == PartFamily::Screw ? QStringLiteral("Screw") : family == PartFamily::Nut ? QStringLiteral("Nut")
                                                                                                         : QStringLiteral("Washer"));
    auto* fl = new QFormLayout(&dlg);
    auto* shape = new ShapePreview(dlg, view);   // (the shape shown in the view, where Place puts it)

    std::vector<FastenerKind> kinds;
    if (family == PartFamily::Screw)
        kinds = {FastenerKind::HexBolt, FastenerKind::SocketCap, FastenerKind::Countersunk, FastenerKind::ThreadedRod};
    else if (family == PartFamily::Nut) kinds = {FastenerKind::HexNut, FastenerKind::SquareNut};
    else kinds = {FastenerKind::Washer};
    auto* kind = new QComboBox(&dlg);
    kind->setObjectName(QStringLiteral("partType"));
    for (FastenerKind k : kinds)
        kind->addItem(QStringLiteral("%1 (%2)").arg(QString::fromUtf8(fastenerKindName(k)), QString::fromUtf8(fastenerStandard(k))),
                      int(k));
    kind->setCurrentIndex(std::max(0, kind->findData(settings.value("kind", int(kinds[0])).toInt())));
    if (kinds.size() > 1) fl->addRow(QStringLiteral("Type:"), kind);

    auto* size = sizeCombo(&dlg, settings.value("size", metricSizeIndex("M6")).toInt());
    fl->addRow(QStringLiteral("Size:"), size);
    auto* length = new PresetCombo(standardScrewLengths(), settings.value("length", 20.0).toDouble(), QStringLiteral("partLength"), &dlg);
    auto* lengthLabel = new QLabel(QStringLiteral("Length (mm):"), &dlg);
    fl->addRow(lengthLabel, length);
    auto* pitch = new QComboBox(&dlg);
    pitch->setObjectName(QStringLiteral("partPitch"));
    fl->addRow(QStringLiteral("Pitch:"), pitch);
    auto* thread = new QCheckBox(QStringLiteral("Model the thread (off: a plain shank or hole, far fewer polygons)"), &dlg);
    thread->setObjectName(QStringLiteral("partThread"));
    thread->setChecked(settings.value("thread", true).toBool());
    fl->addRow(QString(), thread);
    auto* leftHand = new QCheckBox(QStringLiteral("Left-hand thread"), &dlg);
    leftHand->setObjectName(QStringLiteral("partLeftHand"));
    leftHand->setChecked(settings.value("leftHand", false).toBool());
    fl->addRow(QString(), leftHand);
    auto* segments = new QSpinBox(&dlg);
    segments->setObjectName(QStringLiteral("partSegments"));
    segments->setRange(8, 256);
    segments->setValue(settings.value("segments", 36).toInt());
    segments->setToolTip(QStringLiteral("Pieces around round surfaces. More is smoother but makes more polygons."));
    fl->addRow(QStringLiteral("Segments:"), segments);
    auto* info = new QLabel(&dlg);
    info->setObjectName(QStringLiteral("partInfo"));
    info->setWordWrap(true);
    info->setMinimumWidth(340);
    fl->addRow(info);
    auto* bb = placeButtons(dlg);
    shape->guardAccept(bb);
    fl->addRow(bb);
    pitch->addItem(QString(), false);
    pitch->addItem(QString(), true);
    pitch->setCurrentIndex(settings.value("fine", false).toBool() ? 1 : 0);

    auto params = [&] {
        FastenerParams p;
        p.kind = FastenerKind(kind->currentData().toInt());
        p.size = size->currentIndex();
        p.length = length->value() * 0.001;
        p.finePitch = pitch->currentIndex() == 1;
        p.thread = thread->isChecked();
        p.leftHand = leftHand->isChecked();
        p.segments = segments->value();
        return p;
    };
    auto refresh = [&] {
        const FastenerParams p = params();
        const MetricSize& s = metricSizes()[p.size];
        pitch->setItemText(0, QStringLiteral("Coarse (%1 mm)").arg(mm(s.pitch)));
        pitch->setItemText(1, QStringLiteral("Fine (%1 mm)").arg(mm(s.finePitch)));
        const bool hasLength = fastenerHasLength(p.kind), hasThread = fastenerHasThread(p.kind);
        fl->setRowVisible(length, hasLength);
        fl->setRowVisible(pitch, hasThread);
        fl->setRowVisible(thread, hasThread);
        fl->setRowVisible(leftHand, hasThread && p.thread);
        lengthLabel->setText(p.kind == FastenerKind::Countersunk ? QStringLiteral("Length, overall (mm):")
                             : p.kind == FastenerKind::ThreadedRod ? QStringLiteral("Length (mm):")
                                                                    : QStringLiteral("Length under head (mm):"));
        QString dims;
        switch (p.kind) {
        case FastenerKind::HexBolt: dims = QStringLiteral("head %1 across flats × %2").arg(mm(s.nutS), mm(s.headK)); break;
        case FastenerKind::SocketCap: dims = QStringLiteral("head Ø %1 × %2, hex key %3").arg(mm(s.capDk), mm(s.d), mm(s.capKey)); break;
        case FastenerKind::Countersunk: dims = QStringLiteral("head Ø %1 at 90°, hex key %2").arg(mm(s.cskDk), mm(s.cskKey)); break;
        case FastenerKind::ThreadedRod: dims = QStringLiteral("threaded all along"); break;
        case FastenerKind::HexNut: dims = QStringLiteral("%1 across flats × %2 high").arg(mm(s.nutS), mm(s.nutM)); break;
        case FastenerKind::SquareNut: dims = QStringLiteral("%1 square × %2 high").arg(mm(s.sqS), mm(s.sqM)); break;
        case FastenerKind::Washer: dims = QStringLiteral("Ø %1 / %2 × %3").arg(mm(s.washD1), mm(s.washD2), mm(s.washH)); break;
        }
        // (built on the preview's thread: what it says comes when the shape does)
        const bool noLength = hasLength && std::isnan(length->value());
        auto name = std::make_shared<std::string>();
        shape->request(
            [p, noLength, name](Mesh& m, std::string& err) {
                if (noLength) return err = "Type a length in millimetres.", false;
                return buildFastener(p, m, name.get(), &err);
            },
            [&, p, dims, hasThread, name](bool ok, const std::string& err, const Mesh& m) {
                const MetricSize& s = metricSizes()[p.size];
                if (ok)
                    info->setText(QStringLiteral("<b>%1</b> — %2<br>%3%4<br>%5 faces")
                                      .arg(QString::fromStdString(*name), QString::fromUtf8(fastenerStandard(p.kind)), dims,
                                           hasThread ? QStringLiteral(", pitch %1 mm, thread depth %2 mm")
                                                           .arg(mm(p.finePitch ? s.finePitch : s.pitch))
                                                           .arg(metricThreadDepth(p.finePitch ? s.finePitch : s.pitch), 0, 'f', 3)
                                                     : QString())
                                      .arg(m.aliveFaceCount()));
                else info->setText(QString::fromStdString(err));
                bb->button(QDialogButtonBox::Ok)->setEnabled(ok);
            });
        dlg.adjustSize();
    };
    QObject::connect(kind, &QComboBox::currentIndexChanged, &dlg, refresh);
    QObject::connect(size, &QComboBox::currentIndexChanged, &dlg, refresh);
    QObject::connect(pitch, &QComboBox::currentIndexChanged, &dlg, refresh);
    QObject::connect(length, &QComboBox::currentTextChanged, &dlg, refresh);
    QObject::connect(thread, &QCheckBox::toggled, &dlg, refresh);
    QObject::connect(leftHand, &QCheckBox::toggled, &dlg, refresh);
    QObject::connect(segments, &QSpinBox::valueChanged, &dlg, refresh);
    refresh();
    if (dlg.exec() != QDialog::Accepted) return false;
    out = params();
    settings.setValue("kind", int(out.kind));
    settings.setValue("size", out.size);
    if (fastenerHasLength(out.kind)) settings.setValue("length", out.length * 1000);
    settings.setValue("fine", out.finePitch);
    settings.setValue("thread", out.thread);
    settings.setValue("leftHand", out.leftHand);
    settings.setValue("segments", out.segments);
    return true;
}

bool gearDialog(QWidget* parent, PartFamily family, PartChoice& choice, const std::vector<GearRef>& allGears, ShapeView* view) {
    const bool rack = family == PartFamily::Rack;
    // A rack meshes with spur gears only.
    std::vector<GearRef> gears;
    for (const GearRef& g : allGears)
        if (g.params.kind == GearKind::Spur || (!rack && g.params.kind == GearKind::Rack)) gears.push_back(g);
    QSettings settings;
    settings.beginGroup(rack ? QStringLiteral("part_rack") : QStringLiteral("part_gear"));
    QDialog dlg(parent);
    dlg.setObjectName(QStringLiteral("PartDialog"));
    dlg.setWindowTitle(rack ? QStringLiteral("Gear Rack") : QStringLiteral("Spur Gear"));
    auto* fl = new QFormLayout(&dlg);
    auto* shape = new ShapePreview(dlg, view);   // (the shape shown in the view, where Place puts it)

    // ---- what it fits ------------------------------------------------------------
    auto* fit = new QComboBox(&dlg);
    fit->setObjectName(QStringLiteral("gearFitTo"));
    fit->addItem(QStringLiteral("Nothing: start a new gear set"));
    int selected = 0;
    for (size_t i = 0; i < gears.size(); ++i) {
        fit->addItem(QString::fromStdString(gears[i].name) +
                     (gears[i].instance != kNone ? QStringLiteral(" (selected)") : QString()));
        if (gears[i].instance != kNone && !selected) selected = int(i) + 1;
    }
    fit->setCurrentIndex(selected);
    fit->setToolTip(QStringLiteral("Gears with the same tooth size (module) and pressure angle mesh. Fitting to a gear "
                                   "in the model takes both from it, so only the size is left to choose."));
    fl->addRow(QStringLiteral("Fit to:"), fit);
    fl->setRowVisible(fit, !gears.empty());
    auto* beside = new QCheckBox(rack ? QStringLiteral("Place it under the selected gear, meshing")
                                      : QStringLiteral("Place it next to the selected gear, meshing"),
                                 &dlg);
    beside->setObjectName(QStringLiteral("gearPlaceMeshing"));
    beside->setChecked(true);
    beside->setToolTip(QStringLiteral("Off: it comes on the cursor like any part."));
    fl->addRow(QString(), beside);

    auto* mode = new QComboBox(&dlg);
    mode->setObjectName(QStringLiteral("gearMode"));
    mode->addItem(rack ? QStringLiteral("Length (the number of teeth follows)") : QStringLiteral("Size (the number of teeth follows)"));
    mode->addItem(QStringLiteral("Module and number of teeth (engineering)"));
    mode->setCurrentIndex(std::clamp(settings.value("mode", 0).toInt(), 0, 1));
    fl->addRow(QStringLiteral("Choose by:"), mode);

    auto* module = new PresetCombo(standardModules(), settings.value("module", 1.0).toDouble(), QStringLiteral("gearModule"), &dlg);
    module->setToolTip(QStringLiteral("The tooth size (ISO 54 modules): teeth are π × module apart and a gear's pitch "
                                      "diameter is module × teeth. Keep it the same for gears that mesh."));
    fl->addRow(QStringLiteral("Tooth size, module (mm):"), module);
    auto* diameter = mmBox(&dlg, rack ? "gearLength" : "gearDiameter",
                           settings.value(rack ? "length" : "diameter", rack ? 31.4 : 22.0).toDouble(), 0.1, 100000);
    diameter->setToolTip(rack ? QStringLiteral("About this long: rounded to whole teeth.")
                              : QStringLiteral("About this wide across the tips: rounded to whole teeth, so it keeps meshing."));
    fl->addRow(rack ? QStringLiteral("Length:") : QStringLiteral("Diameter:"), diameter);
    auto* teeth = new QSpinBox(&dlg);
    teeth->setObjectName(QStringLiteral("gearTeeth"));
    teeth->setRange(rack ? 1 : 6, rack ? 2000 : 1000);
    teeth->setValue(settings.value("teeth", rack ? 10 : 20).toInt());
    fl->addRow(QStringLiteral("Teeth:"), teeth);
    auto* angle = new PresetCombo({20, 14.5, 25}, settings.value("angle", 20.0).toDouble(), QStringLiteral("gearPressureAngle"), &dlg);
    fl->addRow(QStringLiteral("Pressure angle (°):"), angle);
    auto* width = mmBox(&dlg, "gearFaceWidth", settings.value("faceWidth", 8.0).toDouble(), 0.01, 10000);
    fl->addRow(QStringLiteral("Thickness:"), width);
    auto* bore = mmBox(&dlg, "gearBore", settings.value("bore", 5.0).toDouble(), 0, 10000);
    bore->setSpecialValueText(QStringLiteral("None"));
    bore->setToolTip(QStringLiteral("The hole for the shaft."));
    fl->addRow(QStringLiteral("Shaft hole:"), bore);
    auto* height = mmBox(&dlg, "gearRackHeight", settings.value("rackHeight", 0.0).toDouble(), 0, 10000);
    height->setSpecialValueText(QStringLiteral("3 × module"));
    fl->addRow(QStringLiteral("Height to pitch line:"), height);
    auto* backlash = mmBox(&dlg, "gearBacklash", settings.value("backlash", 0.0).toDouble(), 0, 100, 3);
    backlash->setToolTip(QStringLiteral("Taken off each tooth's thickness so meshing gears do not bind (0 = exact profile)."));
    fl->addRow(QStringLiteral("Backlash:"), backlash);
    auto* steps = new QSpinBox(&dlg);
    steps->setObjectName(QStringLiteral("gearFlankSteps"));
    steps->setRange(1, 64);
    steps->setValue(settings.value("flankSteps", 6).toInt());
    fl->addRow(QStringLiteral("Flank pieces:"), steps);
    auto* info = new QLabel(&dlg);
    info->setObjectName(QStringLiteral("partInfo"));
    info->setWordWrap(true);
    info->setMinimumWidth(360);
    fl->addRow(info);
    auto* bb = placeButtons(dlg);
    shape->guardAccept(bb);
    fl->addRow(bb);

    auto target = [&]() -> const GearRef* { return fit->currentIndex() > 0 ? &gears[fit->currentIndex() - 1] : nullptr; };
    auto bySize = [&] { return mode->currentIndex() == 0; };
    auto teethNow = [&](double m) {
        if (!bySize()) return teeth->value();
        const double v = diameter->value() * 0.001;
        return rack ? rackTeethForLength(m, v) : gearTeethForDiameter(m, v - 2 * m);
    };
    auto params = [&] {
        GearParams p;
        p.kind = rack ? GearKind::Rack : GearKind::Spur;
        const GearRef* t = target();
        p.module = t ? t->params.module : module->value() * 0.001;
        p.pressureAngle = t ? t->params.pressureAngle : angle->value();
        p.teeth = teethNow(p.module);
        p.faceWidth = width->value() * 0.001;
        p.bore = bore->value() * 0.001;
        p.rackHeight = height->value() * 0.001;
        p.backlash = backlash->value() * 0.001;
        p.flankSteps = steps->value();
        return p;
    };
    auto layoutRows = [&] {
        const bool size = bySize(), fitted = target() != nullptr;
        fl->setRowVisible(beside, fitted && target()->instance != kNone);
        fl->setRowVisible(diameter, size);
        fl->setRowVisible(teeth, !size);
        // The finer points are for whoever chose to give the teeth.
        fl->setRowVisible(angle, !size);
        fl->setRowVisible(backlash, !size);
        fl->setRowVisible(steps, !size && !rack);
        fl->setRowVisible(bore, !rack);
        fl->setRowVisible(height, rack && !size);
        module->setEnabled(!fitted);
        angle->setEnabled(!fitted);
    };
    auto refresh = [&] {
        layoutRows();
        const GearParams p = params();
        if (const GearRef* t = target()) {
            QSignalBlocker b1(module), b2(angle);
            module->setValue(t->params.module * 1000);
            angle->setValue(t->params.pressureAngle);
        }
        // (built on the preview's thread: what it says comes when the shape does)
        struct Made {
            std::string name;
            GearInfo gi;
        };
        auto made = std::make_shared<Made>();
        // (shown meshing with the selected gear when it goes there, as Place puts it)
        std::optional<Mat4> at;
        if (const GearRef* t = target(); t && t->instance != kNone && beside->isChecked() && !std::isnan(p.module)) {
            Mat4 rel;
            if (gearMeshPlacement(t->params, p, rel)) at = t->xf * rel;
        }
        shape->request(
            [p, made](Mesh& m, std::string& err) {
                if (std::isnan(p.module) || std::isnan(p.pressureAngle)) return err = "Type a number.", false;
                return buildGear(p, m, &made->name, &made->gi, &err);
            },
            [&, p, made](bool ok, const std::string& err, const Mesh& m) {
        const std::string& name = made->name;
        const GearInfo& gi = made->gi;
        QString text;
        if (!ok) text = err.empty() ? QStringLiteral("Type a number.") : QString::fromStdString(err);
        else if (rack)
            text = QStringLiteral("<b>%1</b><br>%2 teeth, %3 mm long (teeth %4 mm apart)<br>%5 faces")
                       .arg(QString::fromStdString(name))
                       .arg(p.teeth)
                       .arg(gi.length * 1000, 0, 'f', 2)
                       .arg(gi.pitch * 1000, 0, 'f', 3)
                       .arg(m.aliveFaceCount());
        else
            text = QStringLiteral("<b>%1</b><br>%2 teeth, Ø %3 mm across the tips<br>"
                                  "pitch Ø %4 mm, root Ø %5 mm, base Ø %6 mm<br>%7%8 faces")
                       .arg(QString::fromStdString(name))
                       .arg(p.teeth)
                       .arg(gi.outsideDiameter * 1000, 0, 'f', 2)
                       .arg(gi.pitchDiameter * 1000, 0, 'f', 2)
                       .arg(gi.rootDiameter * 1000, 0, 'f', 2)
                       .arg(gi.baseDiameter * 1000, 0, 'f', 2)
                       .arg(gi.undercut ? QStringLiteral("Few teeth for this pressure angle: a cut gear would be "
                                                         "undercut (not modelled). ")
                                        : QString())
                       .arg(m.aliveFaceCount());
        if (ok) {
            if (const GearRef* t = target()) {
                const QString other = QString::fromStdString(t->name);
                if (t->params.kind == GearKind::Spur && !rack)
                    text += QStringLiteral("<br>Meshes with %1: centres %2 mm apart, turns %3× as fast")
                                .arg(other)
                                .arg(gearCentreDistance(p.module, t->params.teeth, p.teeth) * 1000, 0, 'f', 2)
                                .arg(double(t->params.teeth) / p.teeth, 0, 'g', 4);
                else if (t->params.kind == GearKind::Spur)
                    text += QStringLiteral("<br>Meshes with %1: its pitch line %2 mm from the gear's centre, "
                                           "moving %3 mm per turn")
                                .arg(other)
                                .arg(t->params.module * t->params.teeth / 2 * 1000, 0, 'f', 2)
                                .arg(kPi * t->params.module * t->params.teeth * 1000, 0, 'f', 2);
                else
                    text += QStringLiteral("<br>Meshes with %1: its centre %2 mm above the rack's pitch line, "
                                           "%3 mm along it per turn")
                                .arg(other)
                                .arg(p.module * p.teeth / 2 * 1000, 0, 'f', 2)
                                .arg(kPi * p.module * p.teeth * 1000, 0, 'f', 2);
            } else {
                text += QStringLiteral("<br>Meshes with any gear or rack of module %1 and %2°.")
                            .arg(p.module * 1000, 0, 'g', 4)
                            .arg(p.pressureAngle, 0, 'g', 4);
            }
        }
        info->setText(text);
        bb->button(QDialogButtonBox::Ok)->setEnabled(ok);
            },
            at);
        dlg.adjustSize();
    };
    // Switching modes keeps the gear: the size follows the teeth and back.
    QObject::connect(mode, &QComboBox::currentIndexChanged, &dlg, [&](int i) {
        const double m = params().module;
        if (!std::isnan(m)) {
            QSignalBlocker b1(teeth), b2(diameter);
            if (i == 0) diameter->setValue((rack ? kPi * m * teeth->value() : m * (teeth->value() + 2)) * 1000);
            else {
                const double v = diameter->value() * 0.001;
                teeth->setValue(rack ? rackTeethForLength(m, v) : gearTeethForDiameter(m, v - 2 * m));
            }
        }
        refresh();
    });
    // A gear to fit to brings its thickness along (still changeable).
    QObject::connect(fit, &QComboBox::currentIndexChanged, &dlg, [&] {
        if (const GearRef* t = target()) {
            QSignalBlocker b(width);
            width->setValue(t->params.faceWidth * 1000);
        }
        refresh();
    });
    QObject::connect(module, &QComboBox::currentTextChanged, &dlg, refresh);
    QObject::connect(angle, &QComboBox::currentTextChanged, &dlg, refresh);
    QObject::connect(teeth, &QSpinBox::valueChanged, &dlg, refresh);
    QObject::connect(steps, &QSpinBox::valueChanged, &dlg, refresh);
    QObject::connect(beside, &QCheckBox::toggled, &dlg, refresh);
    for (QDoubleSpinBox* sb : {diameter, width, bore, height, backlash}) QObject::connect(sb, &QDoubleSpinBox::valueChanged, &dlg, refresh);
    if (target()) width->setValue(target()->params.faceWidth * 1000);
    refresh();
    if (dlg.exec() != QDialog::Accepted) return false;
    GearParams& out = choice.gearParams;
    out = params();
    if (const GearRef* t = target(); t && t->instance != kNone && beside->isChecked()) {
        choice.meshWith = t->instance;
        choice.meshParams = t->params;
    }
    settings.setValue("mode", mode->currentIndex());
    if (!target()) {
        settings.setValue("module", out.module * 1000);
        settings.setValue("angle", out.pressureAngle);
    }
    settings.setValue("teeth", out.teeth);
    settings.setValue(rack ? "length" : "diameter", diameter->value());
    settings.setValue("faceWidth", out.faceWidth * 1000);
    if (!rack) settings.setValue("bore", out.bore * 1000);
    else settings.setValue("rackHeight", out.rackHeight * 1000);
    settings.setValue("backlash", out.backlash * 1000);
    settings.setValue("flankSteps", out.flankSteps);
    return true;
}

bool bevelDialog(QWidget* parent, PartChoice& choice, const std::vector<GearRef>& allGears, ShapeView* view) {
    std::vector<GearRef> gears;
    for (const GearRef& g : allGears)
        if (g.params.kind == GearKind::Bevel) gears.push_back(g);
    QSettings settings;
    settings.beginGroup(QStringLiteral("part_bevel"));
    QDialog dlg(parent);
    dlg.setObjectName(QStringLiteral("PartDialog"));
    dlg.setWindowTitle(QStringLiteral("Bevel Gear"));
    auto* fl = new QFormLayout(&dlg);
    auto* shape = new ShapePreview(dlg, view);   // (the shape shown in the view, where Place puts it)
    auto* fit = new QComboBox(&dlg);
    fit->setObjectName(QStringLiteral("gearFitTo"));
    fit->addItem(QStringLiteral("Nothing: a new pair"));
    int selected = 0;
    for (size_t i = 0; i < gears.size(); ++i) {
        fit->addItem(QString::fromStdString(gears[i].name) + (gears[i].instance != kNone ? QStringLiteral(" (selected)") : QString()));
        if (gears[i].instance != kNone && !selected) selected = int(i) + 1;
    }
    fit->setCurrentIndex(selected);
    fit->setToolTip(QStringLiteral("A bevel gear is made for one mate: fitting to a bevel gear in the model makes that mate."));
    fl->addRow(QStringLiteral("Fit to:"), fit);
    fl->setRowVisible(fit, !gears.empty());
    auto* beside = new QCheckBox(QStringLiteral("Place it on the selected gear, meshing"), &dlg);
    beside->setObjectName(QStringLiteral("gearPlaceMeshing"));
    beside->setChecked(true);
    fl->addRow(QString(), beside);
    auto* pair = new QCheckBox(QStringLiteral("Place both gears, meshing (one component, explode to separate)"), &dlg);
    pair->setObjectName(QStringLiteral("gearPlacePair"));
    pair->setChecked(settings.value("pair", true).toBool());
    fl->addRow(QString(), pair);
    auto* mode = new QComboBox(&dlg);
    mode->setObjectName(QStringLiteral("gearMode"));
    mode->addItem(QStringLiteral("Size (the number of teeth follows)"));
    mode->addItem(QStringLiteral("Module and number of teeth (engineering)"));
    mode->setCurrentIndex(std::clamp(settings.value("mode", 0).toInt(), 0, 1));
    fl->addRow(QStringLiteral("Choose by:"), mode);
    auto* module = new PresetCombo(standardModules(), settings.value("module", 1.0).toDouble(), QStringLiteral("gearModule"), &dlg);
    module->setToolTip(QStringLiteral("The tooth size at the large end (ISO 54 modules)."));
    fl->addRow(QStringLiteral("Tooth size, module (mm):"), module);
    auto* diameter = mmBox(&dlg, "gearDiameter", settings.value("diameter", 20.0).toDouble(), 1, 100000);
    diameter->setToolTip(QStringLiteral("Pitch diameter at the large end, about: rounded to whole teeth."));
    fl->addRow(QStringLiteral("Diameter:"), diameter);
    auto* mateDiameter = mmBox(&dlg, "gearMateDiameter", settings.value("mateDiameter", 20.0).toDouble(), 1, 100000);
    mateDiameter->setToolTip(QStringLiteral("The gear it meshes with, at right angles. The same size makes a 45° miter pair."));
    fl->addRow(QStringLiteral("Other gear's diameter:"), mateDiameter);
    auto* teeth = new QSpinBox(&dlg);
    teeth->setObjectName(QStringLiteral("gearTeeth"));
    teeth->setRange(6, 400);
    teeth->setValue(settings.value("teeth", 20).toInt());
    fl->addRow(QStringLiteral("Teeth:"), teeth);
    auto* mateTeeth = new QSpinBox(&dlg);
    mateTeeth->setObjectName(QStringLiteral("gearMateTeeth"));
    mateTeeth->setRange(6, 400);
    mateTeeth->setValue(settings.value("mateTeeth", 20).toInt());
    fl->addRow(QStringLiteral("Other gear's teeth:"), mateTeeth);
    auto* angle = new PresetCombo({20, 14.5, 25}, settings.value("angle", 20.0).toDouble(), QStringLiteral("gearPressureAngle"), &dlg);
    fl->addRow(QStringLiteral("Pressure angle (°):"), angle);
    auto* width = mmBox(&dlg, "gearFaceWidth", settings.value("faceWidth", 0.0).toDouble(), 0, 10000);
    width->setSpecialValueText(QStringLiteral("Auto (a third of the cone)"));
    width->setToolTip(QStringLiteral("How long the teeth are, along the cone towards its tip."));
    fl->addRow(QStringLiteral("Tooth length:"), width);
    auto* bore = mmBox(&dlg, "gearBore", settings.value("bore", 0.0).toDouble(), 0, 10000);
    bore->setSpecialValueText(QStringLiteral("None"));
    fl->addRow(QStringLiteral("Shaft hole:"), bore);
    auto* backlash = mmBox(&dlg, "gearBacklash", settings.value("backlash", 0.0).toDouble(), 0, 100, 3);
    fl->addRow(QStringLiteral("Backlash:"), backlash);
    auto* steps = new QSpinBox(&dlg);
    steps->setObjectName(QStringLiteral("gearFlankSteps"));
    steps->setRange(1, 64);
    steps->setValue(settings.value("flankSteps", 6).toInt());
    fl->addRow(QStringLiteral("Flank pieces:"), steps);
    auto* info = new QLabel(&dlg);
    info->setObjectName(QStringLiteral("partInfo"));
    info->setWordWrap(true);
    info->setMinimumWidth(380);
    fl->addRow(info);
    auto* bb = placeButtons(dlg);
    shape->guardAccept(bb);
    fl->addRow(bb);

    auto target = [&]() -> const GearRef* { return fit->currentIndex() > 0 ? &gears[fit->currentIndex() - 1] : nullptr; };
    auto bySize = [&] { return mode->currentIndex() == 0; };
    auto params = [&] {
        GearParams p;
        p.kind = GearKind::Bevel;
        const GearRef* t = target();
        p.module = t ? t->params.module : module->value() * 0.001;
        p.pressureAngle = t ? t->params.pressureAngle : angle->value();
        if (t) {
            p.teeth = t->params.mateTeeth > 0 ? t->params.mateTeeth : t->params.teeth;
            p.mateTeeth = t->params.teeth;
        } else if (bySize()) {
            p.teeth = std::clamp(gearTeethForDiameter(p.module, diameter->value() * 0.001), 6, 400);
            p.mateTeeth = std::clamp(gearTeethForDiameter(p.module, mateDiameter->value() * 0.001), 6, 400);
        } else {
            p.teeth = teeth->value();
            p.mateTeeth = mateTeeth->value();
        }
        p.faceWidth = width->value() * 0.001;
        p.bore = bore->value() * 0.001;
        p.backlash = backlash->value() * 0.001;
        p.flankSteps = steps->value();
        return p;
    };
    auto refresh = [&] {
        const GearRef* t = target();
        const bool size = bySize();
        fl->setRowVisible(beside, t && t->instance != kNone);
        fl->setRowVisible(pair, !t);
        fl->setRowVisible(mode, !t);
        fl->setRowVisible(diameter, !t && size);
        fl->setRowVisible(mateDiameter, !t && size);
        fl->setRowVisible(teeth, !t && !size);
        fl->setRowVisible(mateTeeth, !t && !size);
        fl->setRowVisible(angle, !size || t);
        fl->setRowVisible(backlash, !size);
        fl->setRowVisible(steps, !size);
        module->setEnabled(!t);
        angle->setEnabled(!t);
        if (t) {
            QSignalBlocker b1(module), b2(angle);
            module->setValue(t->params.module * 1000);
            angle->setValue(t->params.pressureAngle);
        }
        const GearParams p = params();
        // (built on the preview's thread, with its mate meshing when both are placed: what it says comes when the
        // shape does)
        struct Made {
            std::string name;
            GearInfo gi;
            int faces = 0;
        };
        auto made = std::make_shared<Made>();
        const bool both = !t && pair->isChecked();
        shape->request(
            [p, both, made](Mesh& m, std::string& err) {
                if (std::isnan(p.module) || std::isnan(p.pressureAngle)) return err = "Type a number.", false;
                if (!buildGear(p, m, &made->name, &made->gi, &err)) return false;
                made->faces = m.aliveFaceCount();
                if (both) {
                    GearParams q = p;
                    std::swap(q.teeth, q.mateTeeth);
                    Mesh m2;
                    Mat4 rel;
                    std::string e2;
                    if (!buildGear(q, m2, nullptr, nullptr, &e2) || !gearMeshPlacement(p, q, rel, &e2))
                        return err = "The other gear: " + (e2.empty() ? std::string("it cannot be built") : e2), false;
                    appendMesh(m, m2, rel);
                }
                return true;
            },
            [&, p, made](bool ok, const std::string& err, const Mesh&) {
                QString text;
                if (!ok) text = err.empty() ? QStringLiteral("Type a number.") : QString::fromStdString(err);
                else {
                    const GearInfo& gi = made->gi;
                    text = QStringLiteral("<b>%1</b><br>%2 teeth, cone %3°, pitch Ø %4 mm, outside Ø %5 mm<br>"
                                          "teeth %6 mm long; meshes at right angles with a %7-tooth bevel gear (ratio %8)<br>%9%10 faces")
                               .arg(QString::fromStdString(made->name))
                               .arg(p.teeth)
                               .arg(gi.coneAngle, 0, 'f', 2)
                               .arg(gi.pitchDiameter * 1000, 0, 'f', 2)
                               .arg(gi.outsideDiameter * 1000, 0, 'f', 2)
                               .arg(gi.faceWidth * 1000, 0, 'f', 2)
                               .arg(p.mateTeeth)
                               .arg(double(p.mateTeeth) / p.teeth, 0, 'g', 4)
                               .arg(gi.undercut ? QStringLiteral("Few teeth for this pressure angle: a cut gear would be undercut "
                                                                 "(not modelled). ")
                                                : QString())
                               .arg(made->faces);
                    if (const GearRef* t = target()) text += QStringLiteral("<br>The mate of %1.").arg(QString::fromStdString(t->name));
                }
                info->setText(text);
                bb->button(QDialogButtonBox::Ok)->setEnabled(ok);
            });
        dlg.adjustSize();
    };
    QObject::connect(mode, &QComboBox::currentIndexChanged, &dlg, [&](int i) {
        const double m = module->value() * 0.001;
        if (!std::isnan(m)) {
            QSignalBlocker b1(teeth), b2(diameter), b3(mateTeeth), b4(mateDiameter);
            if (i == 0) {
                diameter->setValue(m * teeth->value() * 1000);
                mateDiameter->setValue(m * mateTeeth->value() * 1000);
            } else {
                teeth->setValue(gearTeethForDiameter(m, diameter->value() * 0.001));
                mateTeeth->setValue(gearTeethForDiameter(m, mateDiameter->value() * 0.001));
            }
        }
        refresh();
    });
    QObject::connect(fit, &QComboBox::currentIndexChanged, &dlg, refresh);
    QObject::connect(module, &QComboBox::currentTextChanged, &dlg, refresh);
    QObject::connect(angle, &QComboBox::currentTextChanged, &dlg, refresh);
    for (QSpinBox* sb : {teeth, mateTeeth, steps}) QObject::connect(sb, &QSpinBox::valueChanged, &dlg, refresh);
    for (QCheckBox* cb : {beside, pair}) QObject::connect(cb, &QCheckBox::toggled, &dlg, refresh);
    for (QDoubleSpinBox* sb : {diameter, mateDiameter, width, bore, backlash}) QObject::connect(sb, &QDoubleSpinBox::valueChanged, &dlg, refresh);
    refresh();
    if (dlg.exec() != QDialog::Accepted) return false;
    choice.gearParams = params();
    const GearRef* t = target();
    if (t && t->instance != kNone && beside->isChecked()) {
        choice.meshWith = t->instance;
        choice.meshParams = t->params;
    }
    choice.pair = !t && pair->isChecked();
    settings.setValue("mode", mode->currentIndex());
    settings.setValue("pair", pair->isChecked());
    if (!t) {
        settings.setValue("module", choice.gearParams.module * 1000);
        settings.setValue("angle", choice.gearParams.pressureAngle);
        settings.setValue("teeth", choice.gearParams.teeth);
        settings.setValue("mateTeeth", choice.gearParams.mateTeeth);
        settings.setValue("diameter", diameter->value());
        settings.setValue("mateDiameter", mateDiameter->value());
    }
    settings.setValue("faceWidth", width->value());
    settings.setValue("bore", bore->value());
    settings.setValue("backlash", backlash->value());
    settings.setValue("flankSteps", steps->value());
    return true;
}

// ---- propellers and impellers ---------------------------------------------------

bool rotorDialog(QWidget* parent, PartFamily family, RotorParams& out, ShapeView* view) {
    const bool prop = family == PartFamily::Propeller;
    QSettings settings;
    settings.beginGroup(prop ? QStringLiteral("part_propeller") : QStringLiteral("part_impeller"));
    QDialog dlg(parent);
    dlg.setObjectName(QStringLiteral("PartDialog"));
    dlg.setWindowTitle(prop ? QStringLiteral("Propeller") : QStringLiteral("Impeller"));
    auto* fl = new QFormLayout(&dlg);
    auto* shape = new ShapePreview(dlg, view);   // (the shape shown in the view, where Place puts it)

    struct Type {
        QString label;
        RotorKind kind;
        ImpellerShroud shroud;
    };
    std::vector<Type> types;
    if (prop)
        types = {{QStringLiteral("Marine propeller"), RotorKind::MarinePropeller, ImpellerShroud::Closed},
                 {QStringLiteral("Aircraft propeller"), RotorKind::AircraftPropeller, ImpellerShroud::Closed},
                 {QStringLiteral("Axial fan"), RotorKind::AxialFan, ImpellerShroud::Closed}};
    else
        types = {{QStringLiteral("Closed impeller (pump)"), RotorKind::CentrifugalImpeller, ImpellerShroud::Closed},
                 {QStringLiteral("Semi-open impeller"), RotorKind::CentrifugalImpeller, ImpellerShroud::SemiOpen},
                 {QStringLiteral("Open impeller"), RotorKind::CentrifugalImpeller, ImpellerShroud::Open},
                 {QStringLiteral("Rushton turbine (mixer)"), RotorKind::RushtonTurbine, ImpellerShroud::Closed},
                 {QStringLiteral("Pitched-blade turbine (mixer)"), RotorKind::PitchedBladeTurbine, ImpellerShroud::Closed}};
    auto* type = new QComboBox(&dlg);
    type->setObjectName(QStringLiteral("rotorType"));
    for (const Type& t : types) type->addItem(t.label);
    type->setCurrentIndex(std::clamp(settings.value("type", 0).toInt(), 0, (int)types.size() - 1));
    fl->addRow(QStringLiteral("Type:"), type);
    auto kindNow = [&] { return types[type->currentIndex()].kind; };

    // The fields, each tied to a parameter; `show` says for which rotors.
    using Show = std::function<bool(const RotorParams&)>;
    auto axial = [](const RotorParams& p) { return rotorIsAxial(p.kind); };
    auto screwLike = [](const RotorParams& p) { return rotorIsAxial(p.kind) && p.kind != RotorKind::PitchedBladeTurbine; };
    auto centrifugal = [](const RotorParams& p) { return p.kind == RotorKind::CentrifugalImpeller; };
    struct Num {
        double RotorParams::* m;
        QDoubleSpinBox* sb;
        Show show;
        double scale; // shown = value × scale
        bool length;  // scales with the diameter
    };
    std::vector<Num> nums;
    auto num = [&](const char* name, const QString& label, double RotorParams::* m, Show show, double lo, double hi,
                   const QString& suffix, double scale, bool length, const QString& tip = QString(), const QString& zero = QString()) {
        auto* sb = new QDoubleSpinBox(&dlg);
        sb->setObjectName(QString::fromUtf8(name));
        sb->setDecimals(length ? 2 : 1);
        sb->setRange(lo, hi);
        sb->setSuffix(suffix);
        sb->setToolTip(tip);
        if (!zero.isEmpty()) sb->setSpecialValueText(zero);
        fl->addRow(label, sb);
        nums.push_back({m, sb, show, scale, length});
        return sb;
    };
    const QString mmS = QStringLiteral(" mm"), degS = QStringLiteral("°");
    auto all = [](const RotorParams&) { return true; };
    auto* diameter = num("rotorDiameter", QStringLiteral("Diameter:"), &RotorParams::diameter, all, 2, 100000, mmS, 1000, false,
                         QStringLiteral("Across the blade tips. The other sizes follow it, keeping their proportions."));
    auto* blades = new QSpinBox(&dlg);
    blades->setObjectName(QStringLiteral("rotorBlades"));
    blades->setRange(1, 32);
    fl->addRow(QStringLiteral("Blades:"), blades);
    auto* hand = new QComboBox(&dlg);
    hand->setObjectName(QStringLiteral("rotorHand"));
    hand->addItem(QStringLiteral("Right hand"));
    hand->addItem(QStringLiteral("Left hand"));
    hand->setToolTip(QStringLiteral("Right hand turns counter-clockwise seen from the top (+Z): a propeller then pushes "
                                    "towards the top, an impeller draws in at its eye."));
    fl->addRow(QStringLiteral("Turning:"), hand);
    num("rotorPitch", QStringLiteral("Pitch:"), &RotorParams::pitch, screwLike, 0.1, 1000000, mmS, 1000, true,
        QStringLiteral("How far the blades would screw forward in one turn. Pitch ÷ diameter is typically 0.6–1.2 "
                       "for boats and aircraft, more for fans."));
    num("rotorBladeAngle", QStringLiteral("Blade angle:"), &RotorParams::bladeAngle,
        [](const RotorParams& p) { return p.kind == RotorKind::PitchedBladeTurbine; }, 5, 90, degS, 1, false,
        QStringLiteral("From the plane of rotation: 45° is the usual mixer, 90° a flat paddle."));
    num("rotorBladeWidth", QStringLiteral("Blade width:"), &RotorParams::bladeWidth, axial, 0.01, 100000, mmS, 1000, true,
        QStringLiteral("The widest chord. Near the hub it narrows if the hub is too short or the blades too many."));
    num("rotorSkew", QStringLiteral("Skew:"), &RotorParams::skew, screwLike, -75, 75, degS, 1, false,
        QStringLiteral("How far round the tips sweep back against the turn (quieter, smoother)."));
    num("rotorRake", QStringLiteral("Rake:"), &RotorParams::rake, screwLike, -30, 30, degS, 1, false,
        QStringLiteral("How far the blades lean back along the axis."));
    auto* section = new QComboBox(&dlg);
    section->setObjectName(QStringLiteral("rotorSection"));
    section->addItem(QStringLiteral("Flat plate"), int(BladeSection::Flat));
    section->addItem(QStringLiteral("Ogival (flat face, round back)"), int(BladeSection::Ogival));
    section->addItem(QStringLiteral("Airfoil"), int(BladeSection::Airfoil));
    fl->addRow(QStringLiteral("Blade section:"), section);
    num("rotorCamber", QStringLiteral("Camber:"), &RotorParams::camber,
        [](const RotorParams& p) { return rotorIsAxial(p.kind) && p.section != BladeSection::Ogival; }, -12, 12,
        QStringLiteral(" %"), 100, false, QStringLiteral("How much the blade is curved, of its width (0: straight)."));
    num("rotorRootThickness", QStringLiteral("Thickness at the root:"), &RotorParams::rootThickness, axial, 0.01, 10000, mmS,
        1000, true);
    num("rotorTipThickness", QStringLiteral("Thickness at the tip:"), &RotorParams::tipThickness, axial, 0.01, 10000, mmS, 1000,
        true);
    auto* ducted = new QCheckBox(QStringLiteral("In a duct (a ring round the tips)"), &dlg);
    ducted->setObjectName(QStringLiteral("rotorDucted"));
    fl->addRow(QString(), ducted);
    auto inDuct = [screwLike](const RotorParams& p) { return screwLike(p) && p.ducted; };
    num("rotorDuctLength", QStringLiteral("Duct length:"), &RotorParams::ductLength, inDuct, 0, 1000000, mmS, 1000, true,
        QString(), QStringLiteral("Auto"));
    num("rotorDuctThickness", QStringLiteral("Duct wall:"), &RotorParams::ductThickness, inDuct, 0, 100000, mmS, 1000, true,
        QString(), QStringLiteral("Auto"));
    num("rotorInlet", QStringLiteral("Eye (inlet) diameter:"), &RotorParams::inletDiameter, centrifugal, 0.1, 1000000, mmS, 1000,
        true, QStringLiteral("Where the blades start, and the opening of a closed impeller."));
    num("rotorInletWidth", QStringLiteral("Blade height at the eye:"), &RotorParams::inletWidth, centrifugal, 0.01, 100000, mmS,
        1000, true);
    auto* outletWidth = num("rotorOutletWidth", QStringLiteral("Blade height at the rim:"), &RotorParams::outletWidth,
                            [](const RotorParams& p) { return p.kind == RotorKind::CentrifugalImpeller || p.kind == RotorKind::RushtonTurbine; },
                            0.01, 100000, mmS, 1000, true);
    num("rotorInletAngle", QStringLiteral("Inlet angle β1:"), &RotorParams::inletAngle, centrifugal, 5, 175, degS, 1, false,
        QStringLiteral("Blade to the circle at the eye: 90° radial."));
    num("rotorOutletAngle", QStringLiteral("Outlet angle β2:"), &RotorParams::outletAngle, centrifugal, 5, 175, degS, 1, false,
        QStringLiteral("Blade to the circle at the rim: under 90° backward-curved (pumps, efficient fans), 90° radial, "
                       "over 90° forward-curved (squirrel-cage blowers)."));
    auto* splitters = new QCheckBox(QStringLiteral("Splitter blades (a short one between each two)"), &dlg);
    splitters->setObjectName(QStringLiteral("rotorSplitters"));
    fl->addRow(QString(), splitters);
    auto bladeT = [](const RotorParams& p) { return p.kind == RotorKind::CentrifugalImpeller || p.kind == RotorKind::RushtonTurbine; };
    num("rotorBladeThickness", QStringLiteral("Blade thickness:"), &RotorParams::bladeThickness, bladeT, 0.01, 10000, mmS, 1000, true);
    num("rotorDiscThickness", QStringLiteral("Disc thickness:"), &RotorParams::discThickness,
        [](const RotorParams& p) {
            return p.kind == RotorKind::RushtonTurbine || (p.kind == RotorKind::CentrifugalImpeller && p.shroud != ImpellerShroud::Open);
        },
        0.01, 10000, mmS, 1000, true);
    num("rotorHubDiameter", QStringLiteral("Hub diameter:"), &RotorParams::hubDiameter, all, 0.1, 100000, mmS, 1000, true);
    auto* hubLength = num("rotorHubLength", QStringLiteral("Hub length:"), &RotorParams::hubLength, all, 0, 100000, mmS, 1000, true);
    num("rotorBore", QStringLiteral("Shaft hole:"), &RotorParams::bore, all, 0, 100000, mmS, 1000, true, QString(),
        QStringLiteral("None"));
    auto* nose = new QComboBox(&dlg);
    nose->setObjectName(QStringLiteral("rotorNose"));
    nose->addItem(QStringLiteral("Plain"), int(HubNose::None));
    nose->addItem(QStringLiteral("Spinner in front"), int(HubNose::Spinner));
    nose->addItem(QStringLiteral("Boss cap behind"), int(HubNose::BossCap));
    fl->addRow(QStringLiteral("Hub end:"), nose);
    auto* segments = new QSpinBox(&dlg);
    segments->setObjectName(QStringLiteral("partSegments"));
    segments->setRange(8, 256);
    segments->setValue(settings.value("segments", 48).toInt());
    segments->setToolTip(QStringLiteral("Pieces around the hub and discs."));
    fl->addRow(QStringLiteral("Segments:"), segments);
    auto* span = new QSpinBox(&dlg);
    span->setObjectName(QStringLiteral("rotorSpanSteps"));
    span->setRange(2, 64);
    span->setValue(settings.value("spanSteps", 12).toInt());
    fl->addRow(QStringLiteral("Pieces along a blade:"), span);
    auto* chord = new QSpinBox(&dlg);
    chord->setObjectName(QStringLiteral("rotorChordSteps"));
    chord->setRange(2, 64);
    chord->setValue(settings.value("chordSteps", 10).toInt());
    fl->addRow(QStringLiteral("Pieces across a blade:"), chord);
    auto* typical = new QPushButton(QStringLiteral("Typical Proportions"), &dlg);
    typical->setObjectName(QStringLiteral("rotorTypical"));
    typical->setToolTip(QStringLiteral("Every size back to the usual proportions of this type, at this diameter."));
    fl->addRow(QString(), typical);
    auto* info = new QLabel(&dlg);
    info->setObjectName(QStringLiteral("partInfo"));
    info->setWordWrap(true);
    info->setMinimumWidth(380);
    fl->addRow(info);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    bb->button(QDialogButtonBox::Ok)->setText(QStringLiteral("Place"));
    fl->addRow(bb);

    // ---- between the fields and the parameters ----------------------------------------
    bool loading = false;
    double shownDiameter = 0;
    auto fill = [&](const RotorParams& p) {
        loading = true;
        for (Num& n : nums) {
            QSignalBlocker b(n.sb);
            n.sb->setValue(p.*n.m * n.scale);
        }
        blades->setValue(p.blades);
        hand->setCurrentIndex(p.leftHand ? 1 : 0);
        section->setCurrentIndex(std::max(0, section->findData(int(p.section))));
        nose->setCurrentIndex(std::max(0, nose->findData(int(p.nose))));
        ducted->setChecked(p.ducted);
        splitters->setChecked(p.splitters);
        shownDiameter = diameter->value();
        loading = false;
    };
    auto params = [&] {
        RotorParams p;
        p.kind = kindNow();
        p.shroud = types[type->currentIndex()].shroud;
        for (const Num& n : nums) p.*n.m = n.sb->value() / n.scale;
        p.blades = blades->value();
        p.leftHand = hand->currentIndex() == 1;
        p.section = BladeSection(section->currentData().toInt());
        p.nose = HubNose(nose->currentData().toInt());
        p.ducted = ducted->isChecked() && rotorIsAxial(p.kind) && p.kind != RotorKind::PitchedBladeTurbine;
        p.splitters = splitters->isChecked();
        p.segments = segments->value();
        p.spanSteps = span->value();
        p.chordSteps = chord->value();
        return p;
    };
    auto typicalFor = [&](double d) {
        RotorParams p = rotorDefaults(kindNow(), d);
        p.shroud = types[type->currentIndex()].shroud;
        return p;
    };
    // The last rotor of this dialog, or the usual one.
    {
        const RotorKind k = kindNow();
        RotorParams p = typicalFor(settings.value("diameter", prop ? 200.0 : 150.0).toDouble() / 1000);
        if (settings.value("kind", -1).toInt() == int(k)) {
            for (Num& n : nums) p.*n.m = settings.value(n.sb->objectName(), p.*n.m * n.scale).toDouble() / n.scale;
            p.blades = settings.value("blades", p.blades).toInt();
            p.leftHand = settings.value("leftHand", false).toBool();
            p.section = BladeSection(settings.value("section", int(p.section)).toInt());
            p.nose = HubNose(settings.value("nose", int(p.nose)).toInt());
            p.ducted = settings.value("ducted", false).toBool();
            p.splitters = settings.value("splitters", false).toBool();
        }
        fill(p);
    }

    // ---- what it will be ---------------------------------------------------------------
    auto layoutRows = [&] {
        const RotorParams p = params();
        for (const Num& n : nums) fl->setRowVisible(n.sb, n.show(p));
        const bool ax = rotorIsAxial(p.kind), scr = ax && p.kind != RotorKind::PitchedBladeTurbine;
        fl->setRowVisible(hand, p.kind != RotorKind::RushtonTurbine);
        fl->setRowVisible(section, ax);
        fl->setRowVisible(ducted, scr);
        fl->setRowVisible(splitters, p.kind == RotorKind::CentrifugalImpeller);
        fl->setRowVisible(nose, ax);
        fl->setRowVisible(span, ax);
        fl->setRowVisible(chord, ax || p.kind == RotorKind::CentrifugalImpeller);
        auto* hl = qobject_cast<QLabel*>(fl->labelForField(hubLength));
        if (hl) hl->setText(p.kind == RotorKind::CentrifugalImpeller && p.shroud != ImpellerShroud::Open ? QStringLiteral("Hub height:")
                                                                                                        : QStringLiteral("Hub length:"));
        auto* ol = qobject_cast<QLabel*>(fl->labelForField(outletWidth));
        if (ol) ol->setText(p.kind == RotorKind::RushtonTurbine ? QStringLiteral("Blade height:") : QStringLiteral("Blade height at the rim:"));
    };
    // (built on the preview's thread a moment after typing pauses: what it says comes when the shape does)
    auto preview = [&] {
        const RotorParams p = params();
        struct Made {
            std::string name;
            RotorInfo ri;
        };
        auto made = std::make_shared<Made>();
        shape->request([p, made](Mesh& m, std::string& err) { return buildRotor(p, m, &made->name, &made->ri, &err); },
                       [&, p, made](bool built, const std::string& err, const Mesh& m) {
        const std::string& name = made->name;
        const RotorInfo& ri = made->ri;
        if (!built) {
            info->setText(QString::fromStdString(err));
        } else {
            QString text = QStringLiteral("<b>%1</b><br>").arg(QString::fromStdString(name));
            const QString turn = p.leftHand ? QStringLiteral("clockwise") : QStringLiteral("counter-clockwise");
            if (rotorIsAxial(p.kind)) {
                if (p.kind == RotorKind::PitchedBladeTurbine)
                    text += p.bladeAngle >= 89.95 ? QStringLiteral("Flat paddles: pushes round and out, not along the axis.<br>")
                                                  : QStringLiteral("Blades at %1°: pitch ÷ diameter %2 at 0.7 of the radius.<br>")
                                                        .arg(p.bladeAngle, 0, 'g', 4)
                                                        .arg(ri.pitchRatio, 0, 'f', 2);
                else
                    text += QStringLiteral("Pitch ÷ diameter %1; the blades at %2° by the hub, %3° at the tips.<br>")
                                .arg(ri.pitchRatio, 0, 'f', 2)
                                .arg(ri.rootAngle, 0, 'f', 1)
                                .arg(ri.tipAngle, 0, 'f', 1);
                text += QStringLiteral("Blade area %1 of the disc. Turning %2 seen from the top, it pushes %3.<br>")
                            .arg(ri.areaRatio, 0, 'f', 2)
                            .arg(turn)
                            .arg(p.kind == RotorKind::PitchedBladeTurbine ? QStringLiteral("down") : QStringLiteral("towards the bottom (moving up)"));
            } else if (p.kind == RotorKind::CentrifugalImpeller) {
                const QString curve = p.outletAngle < 89.5   ? QStringLiteral("backward-curved")
                                      : p.outletAngle > 90.5 ? QStringLiteral("forward-curved")
                                                             : QStringLiteral("radial");
                text += QStringLiteral("Blades %1, turning %2° round from the eye to the rim.<br>Turning %3 seen from the top, it draws "
                                       "in at the eye and throws out at the rim.<br>")
                            .arg(curve)
                            .arg(ri.wrapAngle, 0, 'f', 1)
                            .arg(turn);
            } else {
                text += QStringLiteral("Disc Ø %1 mm; blades %2 mm long, %3 mm high.<br>")
                            .arg(p.diameter * 750, 0, 'f', 1)
                            .arg(p.diameter * 250, 0, 'f', 1)
                            .arg(p.outletWidth * 1000, 0, 'f', 1);
            }
            text += QStringLiteral("%1 mm high, %2 faces").arg(ri.height * 1000, 0, 'f', 1).arg(m.aliveFaceCount());
            info->setText(text);
        }
        bb->button(QDialogButtonBox::Ok)->setEnabled(built);
        dlg.adjustSize();
                       });
    };
    auto changed = [&] {
        if (loading) return;
        layoutRows();
        preview();
    };
    QObject::connect(type, &QComboBox::currentIndexChanged, &dlg, [&] {
        fill(typicalFor(diameter->value() / 1000));
        changed();
    });
    QObject::connect(typical, &QPushButton::clicked, &dlg, [&] {
        fill(typicalFor(diameter->value() / 1000));
        changed();
    });
    // A new diameter takes the other sizes along.
    QObject::connect(diameter, &QDoubleSpinBox::valueChanged, &dlg, [&](double v) {
        if (loading) return;
        if (shownDiameter > 0 && v > 0) {
            const double k = v / shownDiameter;
            for (Num& n : nums)
                if (n.length) {
                    QSignalBlocker b(n.sb);
                    n.sb->setValue(n.sb->value() * k);
                }
        }
        shownDiameter = v;
        changed();
    });
    for (Num& n : nums)
        if (n.sb != diameter) QObject::connect(n.sb, &QDoubleSpinBox::valueChanged, &dlg, changed);
    for (QSpinBox* sb : {blades, segments, span, chord}) QObject::connect(sb, &QSpinBox::valueChanged, &dlg, changed);
    for (QComboBox* c : {hand, section, nose}) QObject::connect(c, &QComboBox::currentIndexChanged, &dlg, changed);
    for (QCheckBox* c : {ducted, splitters}) QObject::connect(c, &QCheckBox::toggled, &dlg, changed);
    // Place: with what the fields say now, if it builds.
    shape->guardAccept(bb);
    layoutRows();
    preview();
    if (dlg.exec() != QDialog::Accepted) return false;
    out = params();
    settings.setValue("type", type->currentIndex());
    settings.setValue("kind", int(out.kind));
    for (const Num& n : nums) settings.setValue(n.sb->objectName(), n.sb->value());
    settings.setValue("diameter", diameter->value());
    settings.setValue("blades", out.blades);
    settings.setValue("leftHand", out.leftHand);
    settings.setValue("section", int(out.section));
    settings.setValue("nose", int(out.nose));
    settings.setValue("ducted", out.ducted);
    settings.setValue("splitters", out.splitters);
    settings.setValue("segments", out.segments);
    settings.setValue("spanSteps", out.spanSteps);
    settings.setValue("chordSteps", out.chordSteps);
    return true;
}

} // namespace

bool runPartDialog(QWidget* parent, PartFamily family, PartChoice& out, const std::vector<GearRef>& gears, ShapeView* view) {
    out = PartChoice();
    if (family == PartFamily::Propeller || family == PartFamily::Impeller) {
        out.rotor = true;
        return rotorDialog(parent, family, out.rotorParams, view);
    }
    if (family == PartFamily::BevelGear) {
        out.gear = true;
        return bevelDialog(parent, out, gears, view);
    }
    if (family == PartFamily::SpurGear || family == PartFamily::Rack) {
        out.gear = true;
        return gearDialog(parent, family, out, gears, view);
    }
    return fastenerDialog(parent, family, out.fastener, view);
}

std::string withGearTag(const std::string& extra, const GearParams& p) {
    QJsonObject root = QJsonDocument::fromJson(QByteArray::fromStdString(extra)).object();
    QJsonObject g;
    g[QStringLiteral("kind")] = p.kind == GearKind::Rack    ? QStringLiteral("rack")
                                : p.kind == GearKind::Bevel ? QStringLiteral("bevel")
                                                            : QStringLiteral("spur");
    if (p.kind == GearKind::Bevel) g[QStringLiteral("mateTeeth")] = p.mateTeeth;
    g[QStringLiteral("module")] = p.module;
    g[QStringLiteral("teeth")] = p.teeth;
    g[QStringLiteral("pressureAngle")] = p.pressureAngle;
    g[QStringLiteral("faceWidth")] = p.faceWidth;
    g[QStringLiteral("bore")] = p.bore;
    g[QStringLiteral("rackHeight")] = p.rackHeight;
    g[QStringLiteral("backlash")] = p.backlash;
    root[QStringLiteral("formaGear")] = g;
    return QJsonDocument(root).toJson(QJsonDocument::Compact).toStdString();
}

bool gearFromComponent(const std::string& extra, const std::string& name, GearParams& out) {
    if (!extra.empty()) {
        const QJsonObject root = QJsonDocument::fromJson(QByteArray::fromStdString(extra)).object();
        QJsonObject g = root.value(QStringLiteral("formaGear")).toObject();
        if (g.isEmpty()) g = root.value(QStringLiteral("gnusketchGear")).toObject(); // saved before the rename to Forma
        if (!g.isEmpty() && g.value(QStringLiteral("module")).toDouble() > 0 && g.value(QStringLiteral("teeth")).toInt() > 0) {
            out = GearParams();
            const QString kind = g.value(QStringLiteral("kind")).toString();
            out.kind = kind == QLatin1String("rack") ? GearKind::Rack : kind == QLatin1String("bevel") ? GearKind::Bevel : GearKind::Spur;
            out.mateTeeth = g.value(QStringLiteral("mateTeeth")).toInt(0);
            out.module = g.value(QStringLiteral("module")).toDouble();
            out.teeth = g.value(QStringLiteral("teeth")).toInt();
            out.pressureAngle = g.value(QStringLiteral("pressureAngle")).toDouble(20);
            out.faceWidth = g.value(QStringLiteral("faceWidth")).toDouble(out.faceWidth);
            out.bore = g.value(QStringLiteral("bore")).toDouble(out.bore);
            out.rackHeight = g.value(QStringLiteral("rackHeight")).toDouble(0);
            out.backlash = g.value(QStringLiteral("backlash")).toDouble(0);
            return true;
        }
    }
    // Gears placed before the parameters were kept: their names say enough
    // (the pressure angle is taken as the usual 20°).
    static const QRegularExpression spur(QStringLiteral("^Spur Gear m([0-9.]+) z([0-9]+)")),
        rackName(QString::fromUtf8("^Gear Rack m([0-9.]+) \u00d7 ([0-9]+)"));
    const QString n = QString::fromStdString(name);
    QRegularExpressionMatch mt = spur.match(n);
    const bool isRack = !mt.hasMatch() && (mt = rackName.match(n)).hasMatch();
    if (!mt.hasMatch()) return false;
    out = GearParams();
    out.kind = isRack ? GearKind::Rack : GearKind::Spur;
    out.module = mt.captured(1).toDouble() * 0.001;
    out.teeth = mt.captured(2).toInt();
    return out.module > 0 && out.teeth > 0;
}

} // namespace forma
