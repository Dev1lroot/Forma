// SPDX-License-Identifier: AGPL-3.0-or-later
#include "StairsDialog.h"

#include "I18n.h"
#include "ShapePreview.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <memory>

namespace forma {

Mat4 stairsAt(const StairParams& p, const Vec3& spot) {
    const bool mirrored = p.right && p.kind != StairKind::Straight;
    return Mat4::translation(spot + Vec3(mirrored ? p.width / 2 : -p.width / 2, 0, 0));
}

bool stairsDialog(QWidget* parent, StairParams& out, ShapeView* view, const Vec3& spot, const RampShape* ramp, bool* keepRamp) {
    auto tr = [](const char* s) { return i18n::tr(QString::fromUtf8(s)); };
    auto mm = [](double m) { return QLocale::c().toString(std::round(m * 1e4) / 10, 'g', 7); };
    QSettings settings;
    settings.beginGroup(ramp ? QStringLiteral("stairs_ramp") : QStringLiteral("stairs"));
    QDialog dlg(parent);
    dlg.setObjectName(QStringLiteral("StairsDialog"));
    dlg.setWindowTitle(ramp ? QStringLiteral("Stairs from Ramp") : QStringLiteral("Stairs"));
    auto* all = new QVBoxLayout(&dlg);
    auto* columns = new QHBoxLayout;
    all->addLayout(columns);
    auto* shapeForm = new QFormLayout;  // its shape on the left, what it is made of on the right
    auto* buildForm = new QFormLayout;
    columns->addLayout(shapeForm), columns->addSpacing(12), columns->addLayout(buildForm);
    auto* preview = new ShapePreview(dlg, view);

    // The fields, each with when it shows.
    using Show = std::function<bool(const StairParams&)>;
    struct Row {
        QFormLayout* form;
        QWidget* w;
        Show show;
    };
    struct Num {
        double StairParams::* m;
        QDoubleSpinBox* sb;
        double scale;
    };
    struct Int {
        int StairParams::* m;
        QSpinBox* sb;
    };
    struct Flag {
        bool StairParams::* m;
        QCheckBox* cb;
    };
    std::vector<Row> rows;
    std::vector<Num> nums;
    std::vector<Int> ints;
    std::vector<Flag> flags;
    auto combo = [&](QFormLayout* f, const char* name, const QString& label, const QStringList& items, Show show) {
        auto* c = new QComboBox(&dlg);
        c->setObjectName(QString::fromLatin1(name));
        c->addItems(items);
        f->addRow(label, c);
        rows.push_back({f, c, std::move(show)});
        return c;
    };
    auto num = [&](QFormLayout* f, const char* name, const QString& label, double StairParams::* m, double lo, double hi, Show show, const QString& zero = {},
                   const QString& tip = {}, const QString& suffix = QStringLiteral(" mm"), double scale = 1000) {
        auto* sb = new QDoubleSpinBox(&dlg);
        sb->setObjectName(QString::fromLatin1(name));
        sb->setDecimals(1);
        sb->setRange(lo, hi);
        sb->setSingleStep(scale == 1000 ? 10 : 15);
        sb->setSuffix(suffix);
        sb->setToolTip(tip);
        if (!zero.isEmpty()) sb->setSpecialValueText(zero);
        f->addRow(label, sb);
        rows.push_back({f, sb, std::move(show)});
        nums.push_back({m, sb, scale});
        return sb;
    };
    auto count = [&](QFormLayout* f, const char* name, const QString& label, int StairParams::* m, int lo, int hi, Show show, const QString& least = {}, const QString& tip = {}) {
        auto* sb = new QSpinBox(&dlg);
        sb->setObjectName(QString::fromLatin1(name));
        sb->setRange(lo, hi);
        sb->setToolTip(tip);
        if (!least.isEmpty()) sb->setSpecialValueText(least);
        f->addRow(label, sb);
        rows.push_back({f, sb, std::move(show)});
        ints.push_back({m, sb});
        return sb;
    };
    auto flag = [&](QFormLayout* f, const char* name, const QString& text, bool StairParams::* m, Show show, const QString& tip = {}) {
        auto* cb = new QCheckBox(text, &dlg);
        cb->setObjectName(QString::fromLatin1(name));
        cb->setToolTip(tip);
        f->addRow(QString(), cb);
        rows.push_back({f, cb, std::move(show)});
        flags.push_back({m, cb});
        return cb;
    };
    const Show always = [](const StairParams&) { return true; };
    const Show fresh = [ramp](const StairParams&) { return !ramp; };
    auto turning = [](const StairParams& p) { return p.kind == StairKind::Quarter || p.kind == StairKind::Half || p.kind == StairKind::Open; };
    auto arc = [](const StairParams& p) { return p.kind == StairKind::Spiral || p.kind == StairKind::Helical; };
    const bool curvedRamp = ramp && std::any_of(ramp->parts.begin(), ramp->parts.end(), [](const RampPart& r) { return r.curved; });
    const bool rampWidth = ramp && std::all_of(ramp->parts.begin(), ramp->parts.end(), [](const RampPart& r) { return r.width > 0; });
    const QString autoText = QStringLiteral("Auto");

    auto* kind = combo(shapeForm, "stairKind", QStringLiteral("Shape:"),
                       {QStringLiteral("Straight (no turn)"), QStringLiteral("L-shaped (quarter turn)"), QStringLiteral("U-shaped (half turn)"),
                        QStringLiteral("Round an open well (two turns)"), QStringLiteral("Spiral (round a column)"), QStringLiteral("Curved")},
                       fresh);
    QStringList names;
    for (const StairStandard& s : stairStandards()) names << QString::fromUtf8(s.name);
    auto* standard = combo(shapeForm, "stairStandard", QStringLiteral("Standard:"), names, always);
    standard->setToolTip(QStringLiteral("Risers and goings are worked out by it, and what it does not allow is shown below. A summary to design by: check the code in force where you build."));
    num(shapeForm, "stairRise", QStringLiteral("Floor to floor:"), &StairParams::rise, 50, 200000, fresh);
    num(shapeForm, "stairWidth", QStringLiteral("Width:"), &StairParams::width, 200, 100000, [rampWidth](const StairParams&) { return !rampWidth; });
    count(shapeForm, "stairRisers", QStringLiteral("Risers:"), &StairParams::risers, 0, 1000, always, autoText);
    num(shapeForm, "stairGoing", QStringLiteral("Going:"), &StairParams::going, 0, 5000, [ramp, arc](const StairParams& p) { return !ramp && !(arc(p) && p.sweep > 0); }, autoText,
        QStringLiteral("From one step's front edge to the next's; on winders and curves, on the walking line."));
    auto* hand = combo(shapeForm, "stairHand", QStringLiteral("Turns:"), {QStringLiteral("To the left going up"), QStringLiteral("To the right going up")},
                       [ramp](const StairParams& p) { return !ramp && p.kind != StairKind::Straight; });
    auto* turn = combo(shapeForm, "stairTurn", QStringLiteral("Turn on:"), {QStringLiteral("A landing"), QStringLiteral("Winders")},
                       [ramp, turning](const StairParams& p) { return !ramp && turning(p); });
    count(shapeForm, "stairWinders", QStringLiteral("Winders in a quarter turn:"), &StairParams::winders, 2, 6,
          [ramp, turning](const StairParams& p) { return !ramp && turning(p) && p.turn == StairTurn::Winders; });
    count(shapeForm, "stairFirst", QStringLiteral("Steps before the turn:"), &StairParams::firstFlight, -1, 500, [ramp, turning](const StairParams& p) { return !ramp && turning(p); }, autoText);
    count(shapeForm, "stairFlights", QStringLiteral("Flights:"), &StairParams::flights, 0, 50, [ramp](const StairParams& p) { return !ramp && p.kind == StairKind::Straight; }, autoText,
          QStringLiteral("With a landing between each two. Auto: as many as the standard asks for."));
    num(shapeForm, "stairLanding", QStringLiteral("Landing depth:"), &StairParams::landing, 0, 50000,
        [ramp](const StairParams& p) { return !ramp && (p.kind == StairKind::Straight || (p.kind == StairKind::Half && p.turn == StairTurn::Landing)); }, QStringLiteral("As the width"));
    num(shapeForm, "stairWell", QStringLiteral("Between the flights:"), &StairParams::well, 0, 50000, [ramp](const StairParams& p) { return !ramp && p.kind == StairKind::Half; }, autoText);
    auto* inner = num(shapeForm, "stairInner", QStringLiteral("Inner radius:"), &StairParams::innerRadius, 20, 100000, [ramp, arc](const StairParams& p) { return !ramp && arc(p); });
    num(shapeForm, "stairSweep", QStringLiteral("Whole turn:"), &StairParams::sweep, 0, 7200, [ramp, arc](const StairParams& p) { return !ramp && arc(p); }, autoText,
        QStringLiteral("Auto: as the going gives. 360° ends above where it starts."), QStringLiteral("°"), 1);
    count(shapeForm, "stairSegments", QStringLiteral("Pieces in a circle:"), &StairParams::segments, 8, 360, [curvedRamp, arc](const StairParams& p) { return curvedRamp || arc(p); });
    flag(shapeForm, "stairTop", QStringLiteral("Last step level with the upper floor"), &StairParams::topTread, always,
         QStringLiteral("Off: the last riser goes up to the floor itself, which is the last step."));

    auto parts = [](const StairParams& p) { return p.build == StairBuild::Stringers || p.build == StairBuild::Floating; };
    auto railed = [](const StairParams& p) { return p.rail != StairRail::None; };
    auto* build = combo(buildForm, "stairBuild", QStringLiteral("Built as:"),
                        {QStringLiteral("Solid to the floor"), QStringLiteral("Sloping slab"), QStringLiteral("Treads on stringers"), QStringLiteral("Treads alone")}, always);
    num(buildForm, "stairSlab", QStringLiteral("Slab thickness:"), &StairParams::slab, 10, 5000, [](const StairParams& p) { return p.build == StairBuild::Slab; });
    num(buildForm, "stairTread", QStringLiteral("Tread thickness:"), &StairParams::tread, 4, 1000, parts);
    num(buildForm, "stairNosing", QStringLiteral("Nosing:"), &StairParams::nosing, 0, 500, parts, {}, QStringLiteral("How far each tread reaches out over the one below."));
    flag(buildForm, "stairClosed", QStringLiteral("Closed risers"), &StairParams::closedRisers, parts);
    num(buildForm, "stairStringer", QStringLiteral("Stringer thickness:"), &StairParams::stringer, 4, 1000, [](const StairParams& p) { return p.build == StairBuild::Stringers; });
    auto* rail = combo(buildForm, "stairRail", QStringLiteral("Railing:"),
                       {QStringLiteral("None"), QStringLiteral("Handrail on posts"), QStringLiteral("Balusters"), QStringLiteral("Panels (glass)")}, always);
    const Show left = [railed](const StairParams& p) { return railed(p) && !(p.kind == StairKind::Spiral && !p.right); };
    const Show right = [railed](const StairParams& p) { return railed(p) && !(p.kind == StairKind::Spiral && p.right); };
    flag(buildForm, "stairRailLeft", QStringLiteral("On the left going up"), &StairParams::railLeft, left);
    flag(buildForm, "stairRailRight", QStringLiteral("On the right going up"), &StairParams::railRight, right);
    num(buildForm, "stairRailHeight", QStringLiteral("Handrail height:"), &StairParams::railHeight, 200, 3000, railed, {}, QStringLiteral("Above the front edges of the steps."));
    flag(buildForm, "stairRound", QStringLiteral("Round handrail and balusters"), &StairParams::roundRail, railed);
    num(buildForm, "stairPost", QStringLiteral("Post thickness:"), &StairParams::post, 10, 1000, railed);
    num(buildForm, "stairBaluster", QStringLiteral("Baluster thickness:"), &StairParams::baluster, 4, 500, [](const StairParams& p) { return p.rail == StairRail::Balusters; });
    num(buildForm, "stairGap", QStringLiteral("Between balusters, at most:"), &StairParams::balusterGap, 10, 2000, [](const StairParams& p) { return p.rail == StairRail::Balusters; });
    auto* keep = new QCheckBox(QStringLiteral("Keep the ramp too"), &dlg);
    keep->setObjectName(QStringLiteral("stairKeepRamp"));
    buildForm->addRow(QString(), keep);
    buildForm->setRowVisible(keep, ramp != nullptr);
    auto* info = new QLabel(&dlg);
    info->setObjectName(QStringLiteral("stairInfo"));
    info->setWordWrap(true);
    info->setProperty("i18nSkip", true);   // (translated as it is put together)
    all->addWidget(info);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    bb->button(QDialogButtonBox::Ok)->setText(ramp ? QStringLiteral("Make Stairs") : QStringLiteral("Place"));
    QObject::connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    all->addWidget(bb);

    // ---- between the fields and the parameters
    bool loading = false;
    auto fill = [&](const StairParams& p) {
        loading = true;
        for (const Num& n : nums) n.sb->setValue(p.*n.m * n.scale);
        for (const Int& n : ints) n.sb->setValue(p.*n.m);
        for (const Flag& f : flags) f.cb->setChecked(p.*f.m);
        kind->setCurrentIndex(int(p.kind)), standard->setCurrentIndex(p.standard), hand->setCurrentIndex(p.right);
        turn->setCurrentIndex(int(p.turn)), build->setCurrentIndex(int(p.build)), rail->setCurrentIndex(int(p.rail));
        loading = false;
    };
    auto params = [&] {
        StairParams p;
        for (const Num& n : nums) p.*n.m = n.sb->value() / n.scale;
        for (const Int& n : ints) p.*n.m = n.sb->value();
        for (const Flag& f : flags) p.*f.m = f.cb->isChecked();
        p.kind = ramp ? (curvedRamp ? StairKind::Helical : StairKind::Straight) : StairKind(kind->currentIndex());
        p.standard = standard->currentIndex(), p.right = hand->currentIndex() == 1;
        p.turn = StairTurn(turn->currentIndex()), p.build = StairBuild(build->currentIndex()), p.rail = StairRail(rail->currentIndex());
        return p;
    };
    {   // the last ones made here
        StairParams p;
        p.topTread = ramp != nullptr;
        for (const Num& n : nums) p.*n.m = settings.value(n.sb->objectName(), p.*n.m * n.scale).toDouble() / n.scale;
        for (const Int& n : ints) p.*n.m = settings.value(n.sb->objectName(), p.*n.m).toInt();
        for (const Flag& f : flags) p.*f.m = settings.value(f.cb->objectName(), p.*f.m).toBool();
        auto last = [&](QComboBox* c, int def) { return std::clamp(settings.value(c->objectName(), def).toInt(), 0, c->count() - 1); };
        p.kind = StairKind(last(kind, 0)), p.right = last(hand, 0), p.turn = StairTurn(last(turn, 0)), p.rail = StairRail(last(rail, 0));
        p.standard = std::max(0, stairStandardIndex(settings.value(QStringLiteral("standard")).toString().toStdString()));
        p.build = StairBuild(last(build, int(StairBuild::Slab)));
        if (ramp) {   // (built as the ramp is; so many risers were for another ramp)
            p.build = ramp->solid ? StairBuild::Solid : StairBuild::Slab;
            if (ramp->thickness > 0) p.slab = ramp->thickness;
            p.risers = 0;
        }
        fill(p);
    }

    // ---- what it will be
    const RampShape rampCopy = ramp ? *ramp : RampShape();
    auto layoutRows = [&] {
        const StairParams p = params();
        for (const Row& r : rows) r.form->setRowVisible(r.w, r.show(p));
        if (auto* l = qobject_cast<QLabel*>(shapeForm->labelForField(inner)))
            l->setText(p.kind == StairKind::Spiral ? QStringLiteral("Column radius:") : QStringLiteral("Inner radius:"));
    };
    auto show = [&] {
        const StairParams p = params();
        const bool inPlace = ramp != nullptr;
        struct Made {
            std::string name;
            StairInfo i;
        };
        auto made = std::make_shared<Made>();
        preview->request(
            [p, made, inPlace, rampCopy](Mesh& m, std::string& err) {
                return inPlace ? buildRampStairs(rampCopy, p, m, &made->name, &made->i, &err) : buildStairs(p, m, &made->name, &made->i, &err);
            },
            [&, made, p](bool ok, const std::string& err, const Mesh& m) {
                const StairInfo& i = made->i;
                if (!ok) {
                    info->setText(i18n::tr(QString::fromStdString(err)).toHtmlEscaped());
                } else {
                    QStringList t;
                    t << QStringLiteral("<b>%1</b>").arg(QString::fromStdString(made->name));
                    t << tr("%1 risers of %2 mm, going %3 mm").arg(i.risers).arg(mm(i.riser), mm(i.going));
                    t << tr("Slope %1°, 2 risers + going %2 mm").arg(i.pitch, 0, 'f', 1).arg(mm(i.step));
                    if (i.flights.size() > 1) {
                        QStringList n;
                        for (int f : i.flights) n << QString::number(f);
                        t << tr("Risers in each flight: %1").arg(n.join(QStringLiteral(" + ")));
                    }
                    if (i.narrow > 0) t << tr("Winders: %1 mm at the narrow end, %2 mm on the walking line").arg(mm(i.narrow), mm(i.winderGoing));
                    if (i.sweep > 0) t << tr("Turns %1° in all").arg(i.sweep, 0, 'f', 1);
                    if (i.headroom > 0) t << tr("Headroom under the turn above: %1 mm").arg(mm(i.headroom));
                    t << tr("%1 × %2 × %3 mm, %4 faces").arg(mm(i.size.x), mm(i.size.y), mm(i.size.z)).arg(m.aliveFaceCount());
                    for (const std::string& n : rampCopy.notes) t << i18n::tr(QString::fromStdString(n)).toHtmlEscaped();
                    if (i.issues.empty()) {
                        t << QStringLiteral("<span style='color:#3a9a4a'>✓ %1</span>").arg(p.standard ? tr("As the standard asks, in what is checked here.") : tr("Comfortable to walk."));
                    } else {
                        t << QStringLiteral("<b>%1</b>").arg(p.standard ? tr("The standard does not allow:") : tr("Less comfortable:"));
                        for (const std::string& s : i.issues) t << QStringLiteral("<span style='color:#d07020'>⚠ %1</span>").arg(i18n::tr(QString::fromStdString(s)).toHtmlEscaped());
                    }
                    info->setText(t.join(QStringLiteral("<br>")));
                }
                bb->button(QDialogButtonBox::Ok)->setEnabled(ok);
                dlg.adjustSize();
            },
            ramp ? Mat4() : stairsAt(p, spot));
    };
    auto changed = [&] {
        if (loading) return;
        layoutRows();
        show();
    };
    for (const Num& n : nums) QObject::connect(n.sb, &QDoubleSpinBox::valueChanged, &dlg, changed);
    for (const Int& n : ints) QObject::connect(n.sb, &QSpinBox::valueChanged, &dlg, changed);
    for (const Flag& f : flags) QObject::connect(f.cb, &QCheckBox::toggled, &dlg, changed);
    for (QComboBox* c : {hand, turn, build, rail}) QObject::connect(c, &QComboBox::currentIndexChanged, &dlg, changed);
    int kindWas = kind->currentIndex();
    QObject::connect(kind, &QComboBox::currentIndexChanged, &dlg, [&] {
        if (loading) return;
        StairParams p = params();
        if (p.kind == StairKind::Spiral) {   // (a column, treads on it, a rail round it: the usual one)
            p.innerRadius = 0.06, p.build = StairBuild::Floating, p.width = std::min(p.width, 0.8), p.sweep = 0;
            if (p.rail == StairRail::None) p.rail = StairRail::Balusters;
        } else if (kindWas == int(StairKind::Spiral)) {
            p.innerRadius = 0.6, p.build = StairBuild::Slab, p.sweep = 0, p.width = std::max({1.0, p.width, stairStandards()[p.standard].widthMin});
        }
        kindWas = int(p.kind);
        fill(p);
        changed();
    });
    QObject::connect(standard, &QComboBox::currentIndexChanged, &dlg, [&] {
        if (loading) return;
        StairParams p = params();   // (as wide as it asks, the rail at its height)
        const StairStandard& s = stairStandards()[p.standard];
        p.width = std::max(p.width, p.kind == StairKind::Spiral && s.spiralWidthMin > 0 ? s.spiralWidthMin : s.widthMin);
        if (s.railMin > 0) p.railHeight = std::max(p.railHeight, s.railMin);
        if (s.railMax > 0) p.railHeight = std::min(p.railHeight, s.railMax);
        // (the fields show tenths of a millimetre: not rounded to less than it asks)
        p.width = std::ceil(p.width * 1e4 - 1e-6) / 1e4;
        p.railHeight = s.railMax > 0 && p.railHeight >= s.railMax ? std::floor(p.railHeight * 1e4 + 1e-6) / 1e4 : std::ceil(p.railHeight * 1e4 - 1e-6) / 1e4;
        fill(p);
        changed();
    });
    preview->guardAccept(bb);
    layoutRows();
    show();
    if (dlg.exec() != QDialog::Accepted) return false;
    out = params();
    if (keepRamp) *keepRamp = keep->isChecked();
    for (const Num& n : nums) settings.setValue(n.sb->objectName(), n.sb->value());
    for (const Int& n : ints) settings.setValue(n.sb->objectName(), n.sb->value());
    for (const Flag& f : flags) settings.setValue(f.cb->objectName(), f.cb->isChecked());
    for (QComboBox* c : {kind, hand, turn, build, rail}) settings.setValue(c->objectName(), c->currentIndex());
    settings.setValue(QStringLiteral("standard"), QString::fromLatin1(stairStandards()[out.standard].id));
    return true;
}

} // namespace forma
