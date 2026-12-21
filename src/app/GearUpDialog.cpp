// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - Make Gears from Selected (see GearUpDialog.h).
#include "GearUpDialog.h"
#include "I18n.h"

#include "Viewport.h"
#include "core/GearAdapt.h"
#include "io/GearTag.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

#include <cmath>

namespace forma {

namespace {

QString num(double v, int prec = 3) { return QLocale::c().toString(v, 'g', prec); }
QString mmText(double meters) { return QLocale::c().toString(std::round(meters * 1e5) / 100, 'g', 6) + QStringLiteral(" mm"); }

// How a part turns, said simply, against its group's part that stays put.
QString speedText(const GearUpPart& P, const GearUpPlan& plan) {
    if (P.anchor) return i18n::tr(QStringLiteral("stays put; the others turn against it"));
    const GearUpPart* A = nullptr;
    for (const GearUpPart& Q : plan.parts)
        if (Q.anchor && Q.group == P.group) A = &Q;
    const double s = std::fabs(P.speed);
    const QString name = A ? QString::fromStdString(A->name) : i18n::tr(QStringLiteral("it"));
    // The way it turns, seen along the anchor's axis (parts at right angles: no "way" to compare).
    QString way;
    if (A && std::fabs(P.axis.dot(A->axis)) > 0.999)
        way = P.speed * P.axis.dot(A->axis) < 0 ? i18n::tr(QStringLiteral(", the other way")) : i18n::tr(QStringLiteral(", the same way"));
    if (std::fabs(s - 1) < 1e-9) return i18n::tr(QStringLiteral("as fast as %1%2")).arg(name, way);
    if (s < 1) return i18n::tr(QStringLiteral("once per %1 turns of %2%3")).arg(num(1 / s, 4), name, way);
    return i18n::tr(QStringLiteral("%1× as fast as %2%3")).arg(num(s), name, way);
}

// What a part becomes, in a few words.
QString becomes(const GearUpPart& P) {
    auto hand = [](double h) { return i18n::tr(h > 0 ? QStringLiteral("right hand") : QStringLiteral("left hand")); };
    switch (P.role) {
    case GearRole::Worm:
        return (P.starts > 1 ? i18n::tr(QStringLiteral("worm, %1 starts, thread %2 apart (%3° slant)")).arg(P.starts)
                             : i18n::tr(QStringLiteral("worm, 1 start, thread %1 apart (%2° slant)")))
            .arg(mmText(P.pitch), num(P.leadAngle, 2));
    case GearRole::LeadScrew:
        return i18n::tr(QStringLiteral("lead screw Tr %1×%2: a nut travels %3 per turn%4"))
            .arg(num(std::round(P.radius * 2e4) / 10, 4), num(std::round(P.lead * 1e4) / 10, 4), mmText(P.lead),
                 P.teeth ? i18n::tr(QStringLiteral("; %1 teeth where gears meet it")).arg(P.teeth) : QString());
    case GearRole::WormWheel:
    case GearRole::Gear: {
        QString t = i18n::tr(QStringLiteral("%1 teeth, %2 across")).arg(P.teeth).arg(mmText(2 * P.pitchRadius));
        if (P.role == GearRole::WormWheel) t += i18n::tr(QStringLiteral(", worm wheel"));
        double helix = 0;
        for (const GearUpBand& b : P.bands)
            if (!b.worm && b.helix != 0) helix = b.helix;
        if (helix != 0) t += i18n::tr(QStringLiteral(", slanted %1° %2")).arg(num(std::fabs(helix), 3), hand(helix));
        if (!P.bands.empty() && P.pieces.size() > 1) t += i18n::tr(QStringLiteral(", teeth where it meets"));
        return t;
    }
    default: return i18n::tr(QStringLiteral("left as it is"));
    }
}

const struct {
    GearRole role;
    const char* text;
    const char* tip;
} kRoles[] = {
    {GearRole::Auto, "Automatic", "A gear; where a part meets it at right angles, the slimmer of the two is a worm and the other its wheel."},
    {GearRole::Gear, "Gear", "Teeth where it meets other gears (a worm wheel where a worm meets it)."},
    {GearRole::Worm, "Worm (threaded rod)", "A rod with a thread that turns a wheel at right angles to it: one turn of the worm, one tooth of the wheel. Strong slow-down, and it holds still when stopped."},
    {GearRole::WormWheel, "Worm wheel", "The wheel a worm turns: slanted teeth that sit in the worm's thread."},
    {GearRole::LeadScrew, "Lead screw (actuator rod)", "A rod with a trapezoidal thread all along, turned by the gears it meets: a nut on it moves along as it turns."},
    {GearRole::Leave, "Leave as it is", "Not changed."},
};

} // namespace

bool makeGearsDialog(QWidget* parent, Document& doc, Viewport* vp, QString* said) {
    const std::set<Id> sel = doc.selection.instances;
    QSettings settings;
    settings.beginGroup(QStringLiteral("gear_up"));
    GearUpOptions base;
    base.depth = std::clamp(settings.value("depth", 100).toInt(), 20, 150) / 100.0;
    base.wholeLength = settings.value("wholeLength", false).toBool();
    base.pressureAngle = std::clamp(settings.value("pressureAngle", 20.0).toDouble(), 10.0, 35.0);
    base.backlash = std::clamp(settings.value("backlash", 0.0).toDouble(), 0.0, 5.0) * 0.001;
    base.flankSteps = std::clamp(settings.value("flankSteps", 6).toInt(), 1, 64);
    base.reach = std::clamp(settings.value("reach", 30).toInt(), 1, 100) / 100.0;
    base.helixAngle = std::clamp(settings.value("helix", 0.0).toDouble(), 0.0, 45.0);
    base.wormStarts = std::clamp(settings.value("wormStarts", 1).toInt(), 1, 8);
    base.leadStarts = std::clamp(settings.value("leadStarts", 1).toInt(), 1, 8);
    base.leadPitch = std::clamp(settings.value("leadPitch", 0.0).toDouble(), 0.0, 50.0) * 0.001;
    base.leftHand = settings.value("leftHand", false).toBool();
    // The round parts selected (the dialog opens for one, to make it a lead screw).
    std::vector<std::pair<Id, QString>> rounds;
    for (Id i : sel) {
        if (i < 0 || i >= (Id)doc.state.instances.size() || !doc.state.instances[i].alive) continue;
        const Id d = doc.state.instances[i].def;
        RoundShape rs;
        if (d >= 0 && d < (Id)doc.state.defs.size() && findRoundShape(doc.state.defs[d].mesh, rs))
            rounds.push_back({i, QString::fromStdString(doc.state.defs[d].name)});
    }
    {
        GearUpPlan probe;
        std::string err;
        if (rounds.empty()) {
            planGears(doc.state, sel, base, probe, &err);
            QMessageBox::information(parent, QStringLiteral("Make Gears from Selected"),
                                     QString::fromStdString(err) +
                                         QStringLiteral("\n\nSelect round parts (each a component: a circle pushed/pulled "
                                                        "into a disc or a rod, with or without a hole). Side by side on "
                                                        "parallel axes they become gears that mesh; a rod across a disc's "
                                                        "rim, at right angles, becomes a worm and its wheel; a rod can "
                                                        "also become a lead screw."));
            return false;
        }
    }

    QDialog dlg(parent);
    dlg.setObjectName(QStringLiteral("GearUpDialog"));
    dlg.setWindowTitle(QStringLiteral("Make Gears from Selected"));
    auto* outer = new QVBoxLayout(&dlg);
    auto* intro = new QLabel(QStringLiteral("The selected round parts become gears that mesh where they touch. Each keeps "
                                            "its size; choose how big the teeth are, and what each part becomes."),
                             &dlg);
    intro->setWordWrap(true);
    outer->addWidget(intro);
    // ---- what each part becomes -----------------------------------------------------------------------------
    auto* rolesBox = new QGridLayout;
    rolesBox->setHorizontalSpacing(10);
    std::vector<std::pair<Id, QComboBox*>> roleBoxes;
    std::vector<QLabel*> roleSays;
    {
        auto* head = new QLabel(QStringLiteral("<b>Part</b>"), &dlg);
        rolesBox->addWidget(head, 0, 0);
        rolesBox->addWidget(new QLabel(QStringLiteral("<b>Becomes</b>"), &dlg), 0, 1, 1, 2);
        int row = 1;
        for (const auto& [inst, name] : rounds) {
            auto* combo = new QComboBox(&dlg);
            combo->setObjectName(QStringLiteral("gearUpRole_%1").arg(inst));
            for (const auto& r : kRoles) {
                combo->addItem(QString::fromUtf8(r.text), int(r.role));
                combo->setItemData(combo->count() - 1, QString::fromUtf8(r.tip), Qt::ToolTipRole);
            }
            combo->setToolTip(QStringLiteral("What this part becomes. Automatic suits most: gears side by side, a worm and "
                                             "its wheel at right angles. Choose Lead screw for a rod that should drive a "
                                             "nut along it."));
            auto* says = new QLabel(&dlg);
            says->setObjectName(QStringLiteral("gearUpBecomes_%1").arg(inst));
            says->setWordWrap(true);
            says->setMinimumWidth(260);
            auto* nameLabel = new QLabel(name, &dlg);
            nameLabel->setProperty("i18nSkip", true); // (the part's own name)
            rolesBox->addWidget(nameLabel, row, 0);
            rolesBox->addWidget(combo, row, 1);
            rolesBox->addWidget(says, row, 2);
            rolesBox->setColumnStretch(2, 1);
            roleBoxes.push_back({inst, combo});
            roleSays.push_back(says);
            ++row;
        }
    }
    outer->addLayout(rolesBox);
    auto* fl = new QFormLayout;
    outer->addLayout(fl);

    // ---- the easy part -----------------------------------------------------------------------------------------
    auto* size = new QComboBox(&dlg);
    size->setObjectName(QStringLiteral("gearUpSize"));
    size->setToolTip(QStringLiteral("Gears mesh when their teeth are the same size. Sizes marked \"fits\" need nothing "
                                    "moved; with the others some parts move a little so the teeth fit."));
    fl->addRow(QStringLiteral("Tooth size:"), size);
    auto* depth = new QSpinBox(&dlg);
    depth->setObjectName(QStringLiteral("gearUpDepth"));
    depth->setRange(20, 150);
    depth->setSuffix(QStringLiteral(" %"));
    depth->setValue(int(std::lround(base.depth * 100)));
    depth->setToolTip(QStringLiteral("How deep the teeth are: 100 % is the standard tooth (2.25 × the tooth size). "
                                     "Shallower teeth are stronger and print more easily, but hold less firmly."));
    auto* depthMM = new QLabel(&dlg);
    auto* depthRow = new QHBoxLayout;
    depthRow->addWidget(depth);
    depthRow->addWidget(depthMM, 1);
    fl->addRow(QStringLiteral("Tooth depth:"), depthRow);
    auto* helix = new QSpinBox(&dlg);
    helix->setObjectName(QStringLiteral("gearUpHelix"));
    helix->setRange(0, 45);
    helix->setSuffix(QStringLiteral("°"));
    helix->setSpecialValueText(QStringLiteral("Straight"));
    helix->setValue(int(std::lround(base.helixAngle)));
    helix->setToolTip(QStringLiteral("Slanted (helical) teeth on gears side by side: quieter and smoother, and stronger, "
                                     "but they push each gear along its shaft. Neighbours slant opposite ways. "
                                     "15° to 30° is usual. (A worm wheel always slants as its worm.)"));
    fl->addRow(QStringLiteral("Teeth slant:"), helix);
    auto* whole = new QCheckBox(QStringLiteral("Teeth all along each part"), &dlg);
    whole->setObjectName(QStringLiteral("gearUpWholeLength"));
    whole->setChecked(base.wholeLength);
    whole->setToolTip(QStringLiteral("Off: a long part (a rod, a shaft) gets teeth only where it meets another gear, "
                                     "and stays round elsewhere. A lead screw keeps its thread wherever it has no teeth."));
    fl->addRow(QString(), whole);
    auto* turn = new QSlider(Qt::Horizontal, &dlg);
    turn->setObjectName(QStringLiteral("gearUpTurn"));
    turn->setRange(-180, 180);
    turn->setValue(0);
    turn->setToolTip(QStringLiteral("Turns the gears in the view, each at its true speed: see them roll on each other. "
                                    "Nothing is kept turned."));
    fl->addRow(QStringLiteral("Try it, turn:"), turn);
    auto* summary = new QLabel(&dlg);
    summary->setProperty("i18nSkip", true); // (translated as it is written: the parts' names stay theirs)
    summary->setObjectName(QStringLiteral("gearUpSummary"));
    summary->setTextFormat(Qt::RichText);
    summary->setWordWrap(true);
    summary->setMinimumWidth(440);
    outer->addWidget(summary);
    auto* notes = new QLabel(&dlg);
    notes->setObjectName(QStringLiteral("gearUpNotes"));
    notes->setWordWrap(true);
    notes->setStyleSheet(QStringLiteral("color: #b86e00;"));
    outer->addWidget(notes);

    // ---- for engineers -----------------------------------------------------------------------------------------
    auto* pro = new QCheckBox(QStringLiteral("Engineering settings"), &dlg);
    pro->setObjectName(QStringLiteral("gearUpEngineering"));
    pro->setChecked(settings.value("engineering", false).toBool());
    outer->addWidget(pro);
    auto* proBox = new QWidget(&dlg);
    auto* pl = new QFormLayout(proBox);
    pl->setContentsMargins(16, 0, 0, 0);
    auto* module = new QDoubleSpinBox(proBox);
    module->setObjectName(QStringLiteral("gearUpModule"));
    module->setDecimals(3);
    module->setRange(0.05, 50);
    module->setSingleStep(0.05);
    module->setSuffix(QStringLiteral(" mm"));
    module->setToolTip(QStringLiteral("Any module, standard or not (it sets the tooth size above to Other)."));
    pl->addRow(QStringLiteral("Module:"), module);
    auto* angle = new QComboBox(proBox);
    angle->setObjectName(QStringLiteral("gearUpPressureAngle"));
    for (double a : {20.0, 14.5, 25.0}) angle->addItem(QStringLiteral("%1°").arg(num(a)), a);
    angle->setCurrentIndex(std::max(0, angle->findData(base.pressureAngle)));
    pl->addRow(QStringLiteral("Pressure angle:"), angle);
    auto* backlash = new QDoubleSpinBox(proBox);
    backlash->setObjectName(QStringLiteral("gearUpBacklash"));
    backlash->setDecimals(3);
    backlash->setRange(0, 5);
    backlash->setSingleStep(0.05);
    backlash->setSuffix(QStringLiteral(" mm"));
    backlash->setValue(base.backlash * 1000);
    backlash->setToolTip(QStringLiteral("Taken off each tooth's thickness so printed gears do not bind (0.1–0.2 mm)."));
    pl->addRow(QStringLiteral("Backlash:"), backlash);
    auto* steps = new QSpinBox(proBox);
    steps->setObjectName(QStringLiteral("gearUpFlankSteps"));
    steps->setRange(1, 64);
    steps->setValue(base.flankSteps);
    pl->addRow(QStringLiteral("Flank pieces:"), steps);
    auto* reach = new QSpinBox(proBox);
    reach->setObjectName(QStringLiteral("gearUpReach"));
    reach->setRange(1, 100);
    reach->setSuffix(QStringLiteral(" %"));
    reach->setValue(int(std::lround(base.reach * 100)));
    reach->setToolTip(QStringLiteral("Parts whose sides are this far apart (or into each other), as a share of the smaller "
                                     "one's radius, still count as touching; they are moved to mesh exactly."));
    pl->addRow(QStringLiteral("Touching within:"), reach);
    auto* wormStarts = new QSpinBox(proBox);
    wormStarts->setObjectName(QStringLiteral("gearUpWormStarts"));
    wormStarts->setRange(1, 8);
    wormStarts->setValue(base.wormStarts);
    wormStarts->setToolTip(QStringLiteral("Threads side by side on a worm: each turn of it moves the wheel this many teeth. "
                                          "One start holds the wheel still when stopped (self-locking)."));
    pl->addRow(QStringLiteral("Worm starts:"), wormStarts);
    auto* leadPitch = new QDoubleSpinBox(proBox);
    leadPitch->setObjectName(QStringLiteral("gearUpLeadPitch"));
    leadPitch->setDecimals(2);
    leadPitch->setRange(0, 50);
    leadPitch->setSingleStep(0.5);
    leadPitch->setSuffix(QStringLiteral(" mm"));
    leadPitch->setSpecialValueText(QStringLiteral("ISO 2904 for its size"));
    leadPitch->setValue(base.leadPitch * 1000);
    leadPitch->setToolTip(QStringLiteral("The lead screw's thread pitch (30° trapezoidal). Tr 8×1.5, Tr 10×2, Tr 12×3, "
                                         "Tr 16×4… are the standard ones."));
    pl->addRow(QStringLiteral("Lead screw pitch:"), leadPitch);
    auto* leadStarts = new QSpinBox(proBox);
    leadStarts->setObjectName(QStringLiteral("gearUpLeadStarts"));
    leadStarts->setRange(1, 8);
    leadStarts->setValue(base.leadStarts);
    leadStarts->setToolTip(QStringLiteral("Threads side by side on a lead screw: it travels starts × pitch per turn "
                                          "(the common 3D-printer Tr8×8 has 4 starts of 2 mm)."));
    pl->addRow(QStringLiteral("Lead screw starts:"), leadStarts);
    auto* leftHand = new QCheckBox(QStringLiteral("Left-hand threads (worms and lead screws)"), proBox);
    leftHand->setObjectName(QStringLiteral("gearUpLeftHand"));
    leftHand->setChecked(base.leftHand);
    pl->addRow(QString(), leftHand);
    outer->addWidget(proBox);
    proBox->setVisible(pro->isChecked());

    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    bb->button(QDialogButtonBox::Ok)->setText(QStringLiteral("Make Gears"));
    QObject::connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    outer->addWidget(bb);

    // ---- sizes on offer ------------------------------------------------------------------------------------------
    auto options = [&](bool withModule) {
        GearUpOptions o = base;
        o.depth = depth->value() / 100.0;
        o.wholeLength = whole->isChecked();
        o.pressureAngle = angle->currentData().toDouble();
        o.backlash = backlash->value() * 0.001;
        o.flankSteps = steps->value();
        o.reach = reach->value() / 100.0;
        o.helixAngle = helix->value();
        o.wormStarts = wormStarts->value();
        o.leadPitch = leadPitch->value() * 0.001;
        o.leadStarts = leadStarts->value();
        o.leftHand = leftHand->isChecked();
        o.roles.clear();
        for (const auto& [inst, combo] : roleBoxes) o.roles[inst] = GearRole(combo->currentData().toInt());
        if (withModule) {
            const double m = size->currentData().toDouble();
            o.module = m > 0 ? m : module->value() * 0.001;
        }
        return o;
    };
    auto fillSizes = [&] {
        const double keep = size->count() ? size->currentData().toDouble() : 0;
        QSignalBlocker block(size);
        size->clear();
        GearUpOptions o = options(false);
        GearUpPlan best;
        std::string e;
        o.module = 0;
        const bool any = planGears(doc.state, sel, o, best, &e);
        if (any)
            for (double m : best.module > 0 ? best.possible : std::vector<double>{}) {
                o.module = m;
                GearUpPlan p;
                if (!planGears(doc.state, sel, o, p, &e)) continue;
                int lo = 1 << 30, hi = 0;
                for (const GearUpPart& P : p.parts)
                    if (P.group >= 0 && P.teeth > 0) {
                        lo = std::min(lo, P.teeth);
                        hi = std::max(hi, P.teeth);
                    }
                const QString teeth = hi == 0 ? QString() : lo == hi ? QStringLiteral("%1 teeth").arg(lo) : QStringLiteral("%1–%2 teeth").arg(lo).arg(hi);
                const QString how = p.largestMove < 1e-5 ? QStringLiteral("fits where they are")
                                                         : QStringLiteral("moves parts up to %1").arg(mmText(p.largestMove));
                QString text = QStringLiteral("%1  ·  %2  ·  %3").arg(mmText(m), how, teeth);
                if (std::fabs(m - best.module) < 1e-12) text += QStringLiteral("  (suggested)");
                size->addItem(text, m);
            }
        if (any && best.module <= 0) size->addItem(QStringLiteral("No teeth needed"), 0.0);
        size->addItem(QStringLiteral("Other: the module in the engineering settings"), -1.0);
        int at = size->findData(keep > 0 ? keep : best.module);
        if (keep < 0) at = size->count() - 1;
        if (any && best.module <= 0) at = 0; // (no teeth needed)
        size->setCurrentIndex(at >= 0 ? at : 0);
        size->setEnabled(!(any && best.module <= 0));
        if (any && module->value() <= 0.05 + 1e-9) module->setValue(best.module * 1000);
    };
    fillSizes();
    if (module->value() <= 0.05 + 1e-9) module->setValue(1);

    // ---- shown in the model while the dialog is open ---------------------------------------------------------
    bool shown = false;
    GearUpPlan plan;
    auto unshow = [&] {
        if (!shown) return;
        shown = false;
        doc.cancelOp();
        if (vp) vp->update();
    };
    auto refresh = [&] {
        unshow();
        std::string e;
        const GearUpOptions o = options(true);
        bool ok = planGears(doc.state, sel, o, plan, &e);
        if (ok) {
            doc.beginOp("Preview");
            shown = true;
            ok = applyGears(doc.state, plan, &e);
            // Try it: each turned at its speed, about its own axis.
            const double t = turn->value() * kPi / 180;
            if (ok && t != 0)
                for (const GearUpPart& P : plan.parts) {
                    if (P.group < 0) continue;
                    const Vec3 c = P.base + P.move;
                    Instance& in = doc.state.instances[P.instance];
                    in.xf = Mat4::translation(c) * Mat4::rotation(P.axis, t * P.speed) * Mat4::translation(c * -1.0) * in.xf;
                }
            if (!ok) unshow();
            else doc.notifyChanged();
        }
        if (vp) vp->update();
        depthMM->setText(QStringLiteral("= %1 deep%2")
                             .arg(mmText(2.25 * depth->value() / 100.0 * (plan.module > 0 ? plan.module : o.module)),
                                  depth->value() == 100 ? QStringLiteral(" (standard)") : QString()));
        if (!ok) {
            summary->setText(QStringLiteral("<span style='color:#c0392b'>%1</span>").arg(QString::fromStdString(e).toHtmlEscaped()));
            notes->clear();
            for (QLabel* l : roleSays) l->clear();
            bb->button(QDialogButtonBox::Ok)->setEnabled(false);
            return;
        }
        bb->button(QDialogButtonBox::Ok)->setEnabled(true);
        for (size_t r = 0; r < roleBoxes.size(); ++r) {
            QString t = QStringLiteral("left as it is");
            for (const GearUpPart& P : plan.parts)
                if (P.instance == roleBoxes[r].first && P.group >= 0) t = becomes(P);
            roleSays[r]->setText(t);
        }
        QString rows;
        for (const GearUpPart& P : plan.parts) {
            if (P.group < 0 || (P.anchor && P.driver < 0 && [&] {
                    for (const GearUpPart& Q : plan.parts)
                        if (&Q != &P && Q.group == P.group) return false;
                    return true;
                }()))
                continue; // (alone: nothing turns against it)
            rows += QStringLiteral("<tr><td><b>%1</b></td><td>&nbsp;%2</td></tr>")
                        .arg(QString::fromStdString(P.name).toHtmlEscaped(), speedText(P, plan));
        }
        summary->setText(rows.isEmpty() ? QString() : QStringLiteral("<b>%1</b><table>%2</table>").arg(i18n::tr(QStringLiteral("Turning")), rows));
        QStringList ns;
        for (const std::string& n : plan.notes) ns << QString::fromStdString(n);
        notes->setText(ns.join(QLatin1Char('\n')));
        notes->setVisible(!ns.isEmpty());
    };
    QTimer later;
    later.setSingleShot(true);
    later.setInterval(80);
    QObject::connect(&later, &QTimer::timeout, &dlg, [&] { refresh(); });
    auto soon = [&] { later.start(); };
    QObject::connect(size, &QComboBox::currentIndexChanged, &dlg, [&] {
        if (size->currentData().toDouble() < 0 && !pro->isChecked()) pro->setChecked(true);
        soon();
    });
    QObject::connect(depth, &QSpinBox::valueChanged, &dlg, [&] { soon(); });
    QObject::connect(whole, &QCheckBox::toggled, &dlg, [&] { soon(); });
    QObject::connect(helix, &QSpinBox::valueChanged, &dlg, [&] { soon(); });
    // (the sizes on offer are planned on the parts as they are: the preview comes off first)
    auto resize = [&] {
        unshow();
        fillSizes();
        soon();
    };
    for (const auto& rb : roleBoxes) QObject::connect(rb.second, &QComboBox::currentIndexChanged, &dlg, resize);
    QObject::connect(wormStarts, &QSpinBox::valueChanged, &dlg, resize);
    QObject::connect(leadPitch, &QDoubleSpinBox::valueChanged, &dlg, [&] { soon(); });
    QObject::connect(leadStarts, &QSpinBox::valueChanged, &dlg, [&] { soon(); });
    QObject::connect(leftHand, &QCheckBox::toggled, &dlg, [&] { soon(); });
    QObject::connect(turn, &QSlider::valueChanged, &dlg, [&] { refresh(); });
    QObject::connect(module, &QDoubleSpinBox::valueChanged, &dlg, [&] {
        const int other = size->count() - 1;
        if (size->currentIndex() != other) {
            QSignalBlocker b(size);
            size->setCurrentIndex(other);
        }
        soon();
    });
    QObject::connect(angle, &QComboBox::currentIndexChanged, &dlg, resize);
    QObject::connect(reach, &QSpinBox::valueChanged, &dlg, resize);
    QObject::connect(backlash, &QDoubleSpinBox::valueChanged, &dlg, [&] { soon(); });
    QObject::connect(steps, &QSpinBox::valueChanged, &dlg, [&] { soon(); });
    QObject::connect(pro, &QCheckBox::toggled, &dlg, [&](bool on) {
        proBox->setVisible(on);
        dlg.adjustSize();
    });
    refresh();

    // By the window's right edge, level with the view's top: over the panels there, leaving the parts (in the
    // middle of the view, where they usually are) in sight.
    dlg.adjustSize();
    if (vp) {
        const QWidget* win = vp->window();
        const QRect v(vp->mapToGlobal(QPoint(0, 0)), vp->size());
        const QRect wr(win->mapToGlobal(QPoint(0, 0)), win->size());
        dlg.move(std::max(wr.left(), wr.right() - dlg.width() - 16), v.top() + 16);
    }
    const bool accepted = dlg.exec() == QDialog::Accepted;
    later.stop();
    unshow();
    settings.setValue("depth", depth->value());
    settings.setValue("wholeLength", whole->isChecked());
    settings.setValue("pressureAngle", angle->currentData().toDouble());
    settings.setValue("backlash", backlash->value());
    settings.setValue("flankSteps", steps->value());
    settings.setValue("reach", reach->value());
    settings.setValue("engineering", pro->isChecked());
    settings.setValue("helix", helix->value());
    settings.setValue("wormStarts", wormStarts->value());
    settings.setValue("leadPitch", leadPitch->value());
    settings.setValue("leadStarts", leadStarts->value());
    settings.setValue("leftHand", leftHand->isChecked());
    if (!accepted) return false;

    // Made for good: planned again on the model as it is, as one step.
    std::string e;
    GearUpPlan made;
    if (!planGears(doc.state, sel, options(true), made, &e)) {
        QMessageBox::warning(parent, QStringLiteral("Make Gears from Selected"), QString::fromStdString(e));
        return false;
    }
    doc.beginOp("Make Gears");
    if (!applyGears(doc.state, made, &e)) {
        doc.cancelOp();
        QMessageBox::warning(parent, QStringLiteral("Make Gears from Selected"), QString::fromStdString(e));
        return false;
    }
    std::set<Id> tagged;
    QStringList what;
    for (const GearUpPart& P : made.parts) {
        if (P.group < 0) continue;
        if (P.gear.teeth > 0 && tagged.insert(P.def).second)
            doc.state.defs[P.def].extra = withGearTag(doc.state.defs[P.def].extra, P.gear);
        what << QStringLiteral("%1 (%2)").arg(QString::fromStdString(P.name), becomes(P));
    }
    if (!doc.commitOp()) return false;
    doc.notifyChanged();
    if (said)
        *said = made.module > 0
                    ? QStringLiteral("Made gears of %1 teeth: %2. Fit more gears to them with Spur Gear… (they remember their teeth).")
                          .arg(mmText(made.module), what.join(QStringLiteral("; ")))
                    : QStringLiteral("Made %1.").arg(what.join(QStringLiteral("; ")));
    return true;
}

} // namespace forma
