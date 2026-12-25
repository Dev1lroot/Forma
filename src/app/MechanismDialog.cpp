// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MechanismDialog.h"

#include "BusyWindow.h"
#include "I18n.h"
#include "io/GearTag.h"
#include "io/MechanismIo.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace forma {

namespace {

QString tr(const char* s) { return i18n::tr(QString::fromUtf8(s)); }
QString num(double v, int prec = 4) { return QLocale::c().toString(v, 'g', prec); }

// A curve or two over a common line: time, or range.
class Plot : public QWidget {
public:
    explicit Plot(QWidget* parent = nullptr) : QWidget(parent) { setMinimumSize(360, 180); }
    void show(std::vector<QPointF> p, const QString& x, const QString& y) {
        pts_ = std::move(p), xName_ = x, yName_ = y;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter g(this);
        g.setRenderHint(QPainter::Antialiasing);
        const QPalette& c = palette();
        g.fillRect(rect(), c.base());
        const QRectF r = QRectF(rect()).adjusted(70, 24, -14, -30);
        g.setPen(c.color(QPalette::Mid));
        g.drawRect(r);
        if (pts_.size() < 2) return;
        double x0 = pts_[0].x(), x1 = x0, y0 = pts_[0].y(), y1 = y0;
        for (const QPointF& p : pts_) x0 = std::min(x0, p.x()), x1 = std::max(x1, p.x()), y0 = std::min(y0, p.y()), y1 = std::max(y1, p.y());
        if (y1 - y0 < 1e-12 * (1 + std::fabs(y1))) y0 -= 1, y1 += 1;
        if (x1 <= x0) x1 = x0 + 1;
        g.setPen(c.color(QPalette::Text));
        for (int i = 0; i <= 4; ++i) {
            const double y = y0 + (y1 - y0) * i / 4, py = r.bottom() - r.height() * i / 4;
            g.drawText(QRectF(0, py - 8, 64, 16), Qt::AlignRight | Qt::AlignVCenter, num(std::fabs(y) < 1e-9 * (y1 - y0) ? 0 : y));
            const double x = x0 + (x1 - x0) * i / 4, px = r.left() + r.width() * i / 4;
            g.drawText(QRectF(px - 40, r.bottom() + 2, 80, 14), Qt::AlignCenter, num(x, 3));
        }
        g.drawText(QRectF(r.left(), 2, r.width(), 18), Qt::AlignLeft | Qt::AlignVCenter, yName_);
        g.drawText(QRectF(r.left(), 2, r.width(), 18), Qt::AlignRight | Qt::AlignVCenter, xName_);
        QPolygonF line;
        for (const QPointF& p : pts_) line << QPointF(r.left() + r.width() * (p.x() - x0) / (x1 - x0), r.bottom() - r.height() * (p.y() - y0) / (y1 - y0));
        g.setPen(QPen(c.color(QPalette::Highlight), 1.6));
        g.drawPolyline(line);
    }

private:
    std::vector<QPointF> pts_;
    QString xName_, yName_;
};

// A table whose rows are JSON objects: each column one of its values.
struct Column {
    enum Kind { Text, Number, Check, Part, PartOrFrame, Choice, Profile };
    const char* key;
    const char* title;
    Kind kind = Number;
    double unit = 1;               // the value is what is shown times this
    std::vector<std::pair<const char*, const char*>> choices = {};   // (value, text)
    const char* tip = "";
};
class Rows : public QTableWidget {
public:
    Rows(std::vector<Column> columns, QWidget* parent) : QTableWidget(0, int(columns.size()), parent), columns_(std::move(columns)) {
        for (int c = 0; c < int(columns_.size()); ++c) {
            auto* h = new QTableWidgetItem(tr(columns_[size_t(c)].title));
            h->setToolTip(tr(columns_[size_t(c)].tip));
            setHorizontalHeaderItem(c, h);
        }
        horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
        verticalHeader()->hide();
        setSelectionBehavior(SelectRows);
    }
    QStringList parts;             // the axes' names, for Part columns
    void add(const QJsonObject& o) {
        const int r = rowCount();
        insertRow(r);
        kept_.push_back(o);
        for (int c = 0; c < int(columns_.size()); ++c) {
            const Column& C = columns_[size_t(c)];
            const QJsonValue v = o[QLatin1String(C.key)];
            if (C.kind == Column::Part || C.kind == Column::PartOrFrame || C.kind == Column::Choice) {
                auto* box = new QComboBox;
                if (C.kind == Column::PartOrFrame) box->addItem(tr("the frame"), -1);
                if (C.kind == Column::Choice)
                    for (const auto& [value, text] : C.choices) box->addItem(tr(text), QString::fromLatin1(value));
                else
                    for (int i = 0; i < parts.size(); ++i) box->addItem(parts[i], i);
                const int at = C.kind == Column::Choice ? box->findData(v.toString()) : box->findData(v.toInt(C.kind == Column::PartOrFrame ? -1 : 0));
                box->setCurrentIndex(std::max(0, at));
                setCellWidget(r, c, box);
                continue;
            }
            auto* item = new QTableWidgetItem;
            if (C.kind == Column::Check) {
                item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
                item->setCheckState(v.toBool() ? Qt::Checked : Qt::Unchecked);
            } else if (C.kind == Column::Profile) {
                QStringList s;
                for (const QJsonValue& p : v.toArray()) s << num(p.toArray().at(0).toDouble() / C.unit, 12) + ':' + num(p.toArray().at(1).toDouble() / 1e-3, 12);
                item->setText(s.join(QStringLiteral("  ")));
            } else {
                item->setText(C.kind == Column::Text ? v.toString() : v.isDouble() ? num(v.toDouble() / C.unit, 12) : QString());
            }
            setItem(r, c, item);
        }
    }
    void removeSelected() {
        std::set<int, std::greater<int>> rows;
        for (const QModelIndex& i : selectionModel()->selectedRows()) rows.insert(i.row());
        for (int r : rows) removeRow(r), kept_.erase(kept_.begin() + r);
    }
    QJsonArray read(QString* wrong) const {
        QJsonArray a;
        for (int r = 0; r < rowCount(); ++r) {
            QJsonObject o = kept_[size_t(r)];   // (what a script gave that has no column stays)
            for (int c = 0; c < int(columns_.size()); ++c) {
                const Column& C = columns_[size_t(c)];
                const QString key = QString::fromLatin1(C.key);
                if (auto* box = qobject_cast<QComboBox*>(cellWidget(r, c))) {
                    o[key] = QJsonValue::fromVariant(box->currentData());
                    continue;
                }
                const QString text = item(r, c)->text().trimmed();
                if (C.kind == Column::Check) {
                    o[key] = item(r, c)->checkState() == Qt::Checked;
                } else if (C.kind == Column::Text) {
                    o[key] = text;
                } else if (text.isEmpty()) {
                    o.remove(key);
                } else if (C.kind == Column::Profile) {
                    QJsonArray pts;
                    for (const QString& p : text.split(QRegularExpression(QStringLiteral("[\\s;]+")), Qt::SkipEmptyParts)) {
                        const QStringList two = p.split(':');
                        bool ok1 = false, ok2 = false;
                        if (two.size() == 2) pts.append(QJsonArray{QLocale::c().toDouble(two[0], &ok1) * C.unit, QLocale::c().toDouble(two[1], &ok2) * 1e-3});
                        if (!ok1 || !ok2) *wrong = tr("Profile: pairs such as 0:0 5:2 (position : height)");
                    }
                    o[key] = pts;
                } else {
                    bool ok = false;
                    const double v = QLocale::c().toDouble(QString(text).replace(',', '.'), &ok);
                    if (!ok) *wrong = tr("Not a number: %1").arg(text);
                    o[key] = v * C.unit;
                }
            }
            a.append(o);
        }
        return a;
    }

private:
    std::vector<Column> columns_;
    std::vector<QJsonObject> kept_;
};

constexpr double kMm = 1e-3;

} // namespace

void mechanismDialog(QWidget* parent, Document& doc, QString* said) {
    if (doc.editingComponent()) {
        QMessageBox::information(parent, QStringLiteral("Simulate Mechanism"), QStringLiteral("Close the open component first."));
        return;
    }
    QJsonObject machine = modelMechanism(doc.state);
    QDialog dlg(parent);
    dlg.setWindowTitle(QStringLiteral("Simulate Mechanism"));
    dlg.resize(980, 680);
    auto* all = new QVBoxLayout(&dlg);
    auto* about = new QLabel(QStringLiteral("Each part turns about an axis or slides along one. Gears, racks, worms and lead screws made in Forma mesh by "
                                            "themselves where they stand. Mass and inertia come from the parts' solids. Select components before opening this to add them."));
    about->setWordWrap(true);
    all->addWidget(about);
    auto* tabs = new QTabWidget;
    all->addWidget(tabs, 3);

    // turning parts: degrees; sliding ones: millimetres (converted when read, below)
    auto* parts = new Rows({{"name", "Part", Column::Text},
                            {"slides", "Slides", Column::Check, 1, {}, "On: it slides along its axis. Off: it turns about it."},
                            {"mass", "Mass, kg", Column::Number, 1, {}, "Empty: from its solid and the density."},
                            {"x", "Start, mm or °"},
                            {"min", "Stop from, mm or °"},
                            {"max", "Stop to, mm or °"},
                            {"friction", "Friction, N or N·m"},
                            {"load", "Load, N or N·m", Column::Number, 1, {}, "Always there: a weight, a torque to work against."}},
                           &dlg);
    auto* springs = new Rows({{"name", "Name", Column::Text},
                              {"a", "Part", Column::Part},
                              {"b", "Against", Column::PartOrFrame},
                              {"rate", "Rate, N/mm", Column::Number, 1e3},
                              {"free", "Free length, mm", Column::Number, kMm},
                              {"length", "Length at start, mm", Column::Number, kMm, {}, "With both parts at 0."},
                              {"perA", "mm per mm or rad", Column::Number, 1, {}, "How much longer it gets as the part goes forwards by one: 1, -1 (shorter), or a lever arm."},
                              {"solid", "Solid length, mm", Column::Number, kMm},
                              {"damping", "Damping, N·s/m"},
                              {"pushOnly", "Only pushes", Column::Check}},
                             &dlg);
    auto* cams = new Rows({{"name", "Name", Column::Text},
                           {"a", "Part with the profile", Column::Part},
                           {"b", "Follower (pin, pawl)", Column::Part},
                           {"profile", "Profile, position:height in mm", Column::Profile, kMm, {}, "Where the profile's part is, and how low the follower can go there. A turning part: degrees:mm."},
                           {"period", "Repeats every, mm or °"},
                           {"radius", "Radius, mm", Column::Number, kMm, {}, "A turning part: where the follower meets it."},
                           {"friction", "Friction"}},
                          &dlg);
    auto* bolts = new Rows({{"name", "Name", Column::Text},
                            {"a", "Part", Column::Part},
                            {"b", "Against", Column::PartOrFrame},
                            {"size", "Size", Column::Text, 1, {}, "ISO metric: M3, M6, M8..."},
                            {"class", "Class", Column::Number, 1, {}, "8.8, 10.9, 12.9"},
                            {"grip", "Clamped length, mm", Column::Number, kMm},
                            {"torque", "Tightened, N·m"},
                            {"count", "How many"}},
                           &dlg);
    auto* drives = new Rows({{"axis", "Part", Column::Part},
                             {"kind", "Given", Column::Choice, 1, {{"speed", "speed (rpm or mm/s)"}, {"force", "force (N or N·m)"}, {"position", "position (mm or °)"}}},
                             {"value", "Value"},
                             {"ramp", "Reached in, s"},
                             {"limit", "At most, N or N·m"}},
                            &dlg);

    auto partNames = [&] {
        QStringList n;
        for (int r = 0; r < parts->rowCount(); ++r) n << parts->item(r, 0)->text();
        return n;
    };
    // mm, degrees and rpm on the screen; metres and radians in the machine
    const double kDeg = kPi / 180, kRpm = 2 * kPi / 60;
    auto scaleKeys = [](QJsonObject o, std::initializer_list<const char*> keys, double by) {
        for (const char* k : keys)
            if (const QJsonValue v = o.value(QLatin1String(k)); v.isDouble()) o[QLatin1String(k)] = v.toDouble() * by;
        return o;
    };
    auto slidesAt = [](const QJsonArray& axes, int i) { return i >= 0 && i < axes.size() && axes[i].toObject()["slides"].toBool(); };
    auto convert = [&](QJsonObject m, bool toScreen) {
        QJsonArray axes = m["axes"].toArray();
        auto unit = [&](int i) { const double u = slidesAt(axes, i) ? kMm : kDeg; return toScreen ? 1 / u : u; };
        QJsonArray cs, ds;
        for (const QJsonValue& v : m["cams"].toArray()) {
            QJsonObject o = scaleKeys(v.toObject(), {"period"}, unit(v.toObject()["a"].toInt()));
            // (the table shows positions in mm: a turning part's are degrees there)
            if (!slidesAt(axes, o["a"].toInt())) {
                QJsonArray p = o["profile"].toArray();
                for (int k = 0; k < p.size(); ++k) p[k] = QJsonArray{p[k].toArray().at(0).toDouble() * (toScreen ? kMm / kDeg : kDeg / kMm), p[k].toArray().at(1)};
                o["profile"] = p;
            }
            cs.append(o);
        }
        for (const QJsonValue& v : m["drives"].toArray()) {
            QJsonObject o = v.toObject();
            if (o.contains("rpm")) o["value"] = o["rpm"].toDouble() * kRpm, o["kind"] = "speed", o.remove("rpm");
            const bool s = slidesAt(axes, o["axis"].toInt());
            const QString kind = o["kind"].toString("force");
            o["kind"] = kind;
            const double u = kind == "force" ? 1 : kind == "speed" ? (s ? kMm : kRpm) : (s ? kMm : kDeg);
            ds.append(scaleKeys(o, {"value"}, toScreen ? 1 / u : u));
        }
        for (int i = 0; i < axes.size(); ++i) axes[i] = scaleKeys(axes[i].toObject(), {"x", "min", "max"}, unit(i));
        m["axes"] = axes, m["cams"] = cs, m["drives"] = ds;
        return m;
    };
    // names given by a script instead of numbers (a part without one: its component's)
    {
        QJsonArray axes = machine["axes"].toArray();
        for (int i = 0; i < axes.size(); ++i) {
            QJsonObject o = axes[i].toObject();
            const Id inst = o.value("instance").toInt(kNone);
            if (!o.value("name").toString().isEmpty() || inst < 0 || inst >= (Id)doc.state.instances.size()) continue;
            o["name"] = QString::fromStdString(doc.state.defs[doc.state.instances[inst].def].name);
            axes[i] = o;
        }
        if (!axes.isEmpty()) machine["axes"] = axes;
        for (const auto& [list, keys] : {std::pair<const char*, QStringList>{"springs", {"a", "b"}}, {"cams", {"a", "b"}}, {"bolts", {"a", "b"}}, {"drives", {"axis"}}}) {
            QJsonArray a = machine[QLatin1String(list)].toArray();
            for (int i = 0; i < a.size(); ++i) {
                QJsonObject o = a[i].toObject();
                for (const QString& k : keys)
                    if (o[k].isString()) {
                        int at = -1;
                        for (int n = 0; n < axes.size(); ++n)
                            if (axes[n].toObject()["name"] == o[k]) at = n;
                        o[k] = at;
                    }
                a[i] = o;
            }
            if (!a.isEmpty()) machine[QLatin1String(list)] = a;
        }
    }
    const QJsonObject shown = convert(machine, true);
    std::set<Id> there;
    for (const QJsonValue& v : shown["axes"].toArray()) {
        QJsonObject o = v.toObject();
        there.insert(o.value("instance").toInt(kNone));
        parts->add(o);
    }
    for (Id i : doc.selection.instances) {   // (what is selected and not in it yet)
        if (there.count(i) || i >= (Id)doc.state.instances.size() || !doc.state.instances[i].alive || doc.state.instances[i].parent != kNone) continue;
        const ComponentDef& d = doc.state.defs[doc.state.instances[i].def];
        GearParams g;
        QJsonObject o{{"instance", i}, {"slides", gearFromComponent(d.extra, d.name, g) && g.kind == GearKind::Rack}};
        QString name = QString::fromStdString(d.name);
        for (int n = 2; partNames().contains(name); ++n) name = QStringLiteral("%1 %2").arg(QString::fromStdString(d.name)).arg(n);
        o["name"] = name;
        parts->add(o);
    }
    for (Rows* r : {springs, cams, bolts, drives}) r->parts = partNames();
    for (const auto& [r, key] : {std::pair<Rows*, const char*>{springs, "springs"}, {cams, "cams"}, {bolts, "bolts"}, {drives, "drives"}})
        for (const QJsonValue& v : shown[QLatin1String(key)].toArray()) r->add(v.toObject());

    auto page = [&](Rows* rows, const QString& title, const QString& hint, const QJsonObject& fresh) {
        auto* w = new QWidget;
        auto* l = new QVBoxLayout(w);
        auto* h = new QLabel(hint);
        h->setWordWrap(true);
        l->addWidget(h);
        l->addWidget(rows);
        auto* line = new QHBoxLayout;
        if (!fresh.isEmpty()) {
            auto* add = new QPushButton(QStringLiteral("Add"));
            QObject::connect(add, &QPushButton::clicked, &dlg, [&, rows, fresh] {
                rows->parts = partNames();
                if (!rows->parts.isEmpty()) rows->add(fresh);
            });
            line->addWidget(add);
        }
        auto* del = new QPushButton(QStringLiteral("Remove"));
        QObject::connect(del, &QPushButton::clicked, &dlg, [&, rows] {
            // (the other tables name parts by their number: with those gone, the numbers are others)
            if (rows == parts && springs->rowCount() + cams->rowCount() + bolts->rowCount() + drives->rowCount() > 0) {
                QMessageBox::information(&dlg, QStringLiteral("Simulate Mechanism"), QStringLiteral("Remove the springs, latches, joints and motors first: they refer to the parts."));
                return;
            }
            rows->removeSelected();
        });
        line->addWidget(del);
        line->addStretch();
        l->addLayout(line);
        tabs->addTab(w, title);
    };
    page(parts, QStringLiteral("Parts"), QStringLiteral("A part's axis is its component's own Z axis (a rack: along its teeth)."), {});
    page(drives, QStringLiteral("Motors and Forces"), QStringLiteral("What moves it. At most: the motor's torque; empty, it goes as told whatever it takes."),
         {{"axis", 0}, {"kind", "speed"}, {"value", 60}, {"ramp", 0.05}});
    page(springs, QStringLiteral("Springs"), QStringLiteral("Between a part and the frame, or two parts."),
         {{"name", "Spring"}, {"a", 0}, {"b", -1}, {"rate", 1000}, {"free", 0.03}, {"length", 0.025}, {"perA", 1}, {"pushOnly", true}});
    page(cams, QStringLiteral("Cams and Latches"), QStringLiteral("A follower rides on a profile: a cam, a detent, a ratchet, a pin in a notch. A steep wall holds; a slope lets go when pushed hard enough."),
         {{"name", "Latch"}, {"a", 0}, {"b", 0}, {"friction", 0.12}});
    page(bolts, QStringLiteral("Screwed Joints"), QStringLiteral("Screws tightened between sliding parts, or a part and the frame: do they stay closed, does a screw yield?"),
         {{"name", "Joint"}, {"a", 0}, {"b", -1}, {"size", "M6"}, {"class", 8.8}, {"grip", 0.02}, {"torque", 10}, {"count", 1}});

    auto* line = new QHBoxLayout;
    auto spin = [&](const QString& label, double value, double least, double most, int decimals, const QString& suffix) {
        auto* s = new QDoubleSpinBox;
        s->setDecimals(decimals), s->setRange(least, most), s->setSuffix(suffix), s->setValue(value);
        line->addWidget(new QLabel(label)), line->addWidget(s);
        return s;
    };
    auto* duration = spin(QStringLiteral("Time:"), machine["duration"].toDouble(1), 1e-4, 600, 4, QStringLiteral(" s"));
    auto* density = spin(QStringLiteral("Density:"), machine["density"].toDouble(7850), 1, 30000, 0, QStringLiteral(" kg/m³"));
    auto* gravity = new QCheckBox(QStringLiteral("Gravity on sliding parts"));
    gravity->setChecked(machine["gravity"].toBool());
    line->addWidget(gravity);
    line->addStretch();
    auto* go = new QPushButton(QStringLiteral("Simulate"));
    go->setDefault(true);
    line->addWidget(go);
    all->addLayout(line);

    auto* results = new QHBoxLayout;
    auto* left = new QVBoxLayout;
    auto* what = new QComboBox;
    auto* plot = new Plot;
    left->addWidget(what), left->addWidget(plot, 1);
    results->addLayout(left, 3);
    auto* text = new QPlainTextEdit;
    text->setReadOnly(true);
    results->addWidget(text, 2);
    all->addLayout(results, 3);

    auto* box = new QDialogButtonBox(QDialogButtonBox::Close);
    auto* slow = new QDoubleSpinBox;
    slow->setRange(0.01, 100000), slow->setDecimals(2), slow->setValue(1), slow->setPrefix(i18n::tr(QStringLiteral("slowed "))), slow->setSuffix(QStringLiteral("×"));
    auto* animate = new QPushButton(QStringLiteral("Put on the Timeline"));
    box->addButton(animate, QDialogButtonBox::ActionRole);
    auto* foot = new QHBoxLayout;
    foot->addWidget(slow), foot->addWidget(box, 1);
    all->addLayout(foot);
    QObject::connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    QJsonObject last;
    auto read = [&](QString* wrong) {
        QJsonObject m = machine;
        m["axes"] = parts->read(wrong), m["springs"] = springs->read(wrong), m["cams"] = cams->read(wrong), m["bolts"] = bolts->read(wrong), m["drives"] = drives->read(wrong);
        m["duration"] = duration->value(), m["density"] = density->value(), m["gravity"] = gravity->isChecked();
        m = convert(m, false);
        for (const char* k : {"axes", "springs", "cams", "bolts", "drives"})
            if (m[QLatin1String(k)].toArray().isEmpty()) m.remove(QLatin1String(k));
        return m;
    };
    auto run = [&](double sample, MechanismSetup& s, MechResult& r) {
        QString wrong;
        const QJsonObject m = read(&wrong);
        bool ok = wrong.isEmpty() && mechanismFromJson(doc.state, m, s, &wrong);
        if (ok) {
            if (sample > 0) s.o.sample = sample;
            BusyWindow busy(&dlg, QStringLiteral("Simulate Mechanism"), false);
            QElapsedTimer clock;
            clock.start();
            s.o.progress = [&clock](double) { return clock.elapsed() < 60000; };
            std::string why;
            ok = busy.run([&] { return simulateMechanism(s.m, s.o, r, &why); });
            if (!ok) wrong = QString::fromStdString(why);
        }
        if (!ok) QMessageBox::warning(&dlg, QStringLiteral("Simulate Mechanism"), wrong);
        return ok;
    };
    auto draw = [&] {
        const QStringList at = what->currentData().toStringList();
        if (at.size() != 3) return plot->show({}, {}, {});
        const QJsonObject o = last[at[0]].toArray()[at[1].toInt()].toObject();
        const QJsonArray t = last["time"].toArray(), y = o[at[2]].toArray();
        const bool s = o["slides"].toBool();
        const double by = at[2] == "x" ? (s ? 1 / kMm : 1 / kDeg) : at[2] == "v" ? (s ? 1 : 1 / kRpm) : 1;
        std::vector<QPointF> p;
        for (int i = 0; i < std::min(t.size(), y.size()); ++i) p.emplace_back(t[i].toDouble(), y[i].toDouble() * by);
        plot->show(std::move(p), QStringLiteral("s"), at[2] == "x" ? (s ? "mm" : "°") : at[2] == "v" ? (s ? "m/s" : "rpm") : at[0] == "drives" ? "N | N·m" : "N");
    };
    QObject::connect(what, &QComboBox::currentIndexChanged, &dlg, draw);
    QObject::connect(go, &QPushButton::clicked, &dlg, [&] {
        MechanismSetup s;
        MechResult r;
        if (!run(0, s, r)) return;
        last = mechanismResult(s, r);
        const QString was = what->currentText();
        what->clear();
        auto list = [&](const char* key, const char* value, const QString& label) {
            const QJsonArray a = last[QLatin1String(key)].toArray();
            for (int i = 0; i < a.size(); ++i)
                what->addItem(label.arg(a[i].toObject()["name"].toString()), QStringList{QString::fromLatin1(key), QString::number(i), QString::fromLatin1(value)});
        };
        list("axes", "x", tr("%1: position")), list("axes", "v", tr("%1: speed")), list("meshes", "force", tr("%1: force on the teeth"));
        for (const char* k : {"springs", "cams", "bolts", "drives"}) list(k, "force", tr("%1: force"));
        if (const int i = what->findText(was); i >= 0) what->setCurrentIndex(i);
        QStringList out;
        for (const QJsonValue& v : last["meshes"].toArray()) {
            const QJsonObject o = v.toObject();
            out << o["name"].toString();
            if (o["kind"] == "gears")
                out << tr("  ratio %1, contact ratio %2, play %3 mm").arg(num(o["ratio"].toDouble()), num(o["contactRatio"].toDouble(), 3), num(o["backlash"].toDouble() * 1000, 3))
                    << tr("  peak %1 N: bending %2 MPa, contact %3 MPa").arg(num(o["peak"].toDouble()), num(o["bendingStress"].toDouble() / 1e6, 3), num(o["contactStress"].toDouble() / 1e6, 3));
            else
                out << tr("  ratio %1, peak %2 N").arg(num(o["ratio"].toDouble()), num(o["peak"].toDouble())) << (o["selfLocking"].toBool() ? tr("  self-locking") : tr("  not self-locking: it can be driven backwards"));
        }
        for (const char* k : {"springs", "cams", "bolts"})
            for (const QJsonValue& v : last[QLatin1String(k)].toArray()) {
                const QJsonObject o = v.toObject();
                out << tr("%1: peak %2 N").arg(o["name"].toString(), num(o["peak"].toDouble()));
                if (o["opened"].toBool()) out << tr("  the joint opened");
                if (o["yielded"].toBool()) out << tr("  a screw yielded");
            }
        out << tr("Work put in: %1 J; lost to friction: %2 J").arg(num(last["driveWork"].toDouble()), num(last["frictionLoss"].toDouble()));
        for (const QJsonValue& v : last["notes"].toArray()) out << v.toString();
        text->setPlainText(out.join('\n'));
        draw();
    });
    QObject::connect(animate, &QPushButton::clicked, &dlg, [&] {
        const double sample = timelineSample(doc.state, slow->value());
        if (duration->value() / sample > 5000) {
            QMessageBox::information(&dlg, QStringLiteral("Simulate Mechanism"), QStringLiteral("More than 5000 frames: a shorter time, or less slow motion."));
            return;
        }
        MechanismSetup s;
        MechResult r;
        if (!run(sample, s, r)) return;
        QString wrong;
        doc.beginOp("Simulate Mechanism");
        setModelMechanism(doc.state, read(&wrong));
        if (!mechanismToTimeline(doc.state, s, r, slow->value(), &wrong)) {
            doc.cancelOp();
            QMessageBox::warning(&dlg, QStringLiteral("Simulate Mechanism"), wrong);
            return;
        }
        if (!doc.commitOp()) return;
        doc.notifyChanged();
        if (said) *said = QStringLiteral("The mechanism's movement is on the timeline: play it in Window > Animator.");
        dlg.accept();
    });
    QString wrong;
    QJsonObject kept = read(&wrong);   // (as it opened; or as it was put on the timeline, with which it was kept)
    QObject::connect(&dlg, &QDialog::accepted, &dlg, [&] { kept = read(&wrong); });
    wrong.clear();
    dlg.exec();
    // what was set up stays with the model
    const QJsonObject now = read(&wrong);
    if (wrong.isEmpty() && now != kept) {
        doc.beginOp("Mechanism");
        setModelMechanism(doc.state, now);
        if (doc.commitOp()) doc.notifyChanged();
    }
}

void ballisticsDialog(QWidget* parent) {
    QDialog dlg(parent);
    dlg.setWindowTitle(QStringLiteral("Ballistics"));
    dlg.resize(860, 560);
    auto* all = new QHBoxLayout(&dlg);
    auto* form = new QFormLayout;
    all->addLayout(form, 0);
    auto spin = [&](const QString& label, double value, double least, double most, int decimals, const QString& suffix) {
        auto* s = new QDoubleSpinBox;
        s->setDecimals(decimals), s->setRange(least, most), s->setSuffix(suffix), s->setValue(value);
        form->addRow(label, s);
        return s;
    };
    auto* mass = spin(QStringLiteral("Mass:"), 100, 0.001, 1e6, 3, QStringLiteral(" g"));
    auto* across = spin(QStringLiteral("Diameter:"), 40, 0.1, 10000, 2, QStringLiteral(" mm"));
    auto* drag = new QComboBox;
    drag->addItem(QStringLiteral("Constant drag coefficient"), "constant");
    drag->addItem(QStringLiteral("G1 curve"), "G1");
    drag->addItem(QStringLiteral("G7 curve"), "G7");
    form->addRow(QStringLiteral("Drag:"), drag);
    auto* cd = spin(QStringLiteral("Coefficient:"), 0.47, 0, 10, 4, {});
    cd->setToolTip(QStringLiteral("Constant: Cd (a ball about 0.47). G1, G7: the ballistic coefficient in lb/in²; 0: from the mass and diameter."));
    auto* speed = spin(QStringLiteral("Speed:"), 50, 0.1, 3000, 2, QStringLiteral(" m/s"));
    auto* aimAt = new QCheckBox(QStringLiteral("Find the elevation that reaches"));
    form->addRow(aimAt);
    auto* up = spin(QStringLiteral("Elevation:"), 45, -90, 90, 4, QStringLiteral("°"));
    auto* range = spin(QStringLiteral("Range to reach:"), 100, 0.1, 100000, 2, QStringLiteral(" m"));
    auto* height = spin(QStringLiteral("Launch height:"), 1, 0, 30000, 2, QStringLiteral(" m"));
    auto* altitude = spin(QStringLiteral("Altitude above the sea:"), 0, -400, 9000, 0, QStringLiteral(" m"));
    auto* warm = spin(QStringLiteral("Temperature:"), 15, -80, 60, 1, QStringLiteral(" °C"));
    auto* tail = spin(QStringLiteral("Tail wind:"), 0, -100, 100, 1, QStringLiteral(" m/s"));
    auto* side = spin(QStringLiteral("Wind to the left:"), 0, -100, 100, 1, QStringLiteral(" m/s"));
    auto* right = new QVBoxLayout;
    all->addLayout(right, 1);
    auto* plot = new Plot;
    right->addWidget(plot, 2);
    auto* sum = new QLabel;
    sum->setWordWrap(true);
    right->addWidget(sum);
    auto* table = new QTableWidget(0, 6);
    table->setHorizontalHeaderLabels({tr("Range, m"), tr("Height, m"), tr("Aside, m"), tr("Time, s"), tr("Speed, m/s"), tr("Energy, J")});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->verticalHeader()->hide();
    right->addWidget(table, 2);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Close);
    QObject::connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    right->addWidget(box);
    auto work = [&] {
        up->setEnabled(!aimAt->isChecked()), range->setEnabled(aimAt->isChecked());
        QJsonObject j{{"mass", mass->value() / 1000}, {"diameter", across->value() * kMm}, {"drag", drag->currentData().toString()}, {"cd", cd->value()}, {"bc", cd->value()},
                      {"speed", speed->value()}, {"elevation", up->value()}, {"height", height->value()},
                      {"air", QJsonObject{{"altitude", altitude->value()}, {"temperature", warm->value()}}}, {"wind", QJsonArray{tail->value(), side->value(), 0}}};
        if (aimAt->isChecked()) j["reach"] = QJsonObject{{"range", range->value()}, {"height", 0}};
        QJsonObject r;
        QString wrong;
        table->setRowCount(0);
        if (!flightFromJson(j, r, &wrong)) {
            sum->setText(wrong);
            plot->show({}, {}, {});
            return;
        }
        sum->setText(tr("Elevation %1°: %2 m far in %3 s, %4 m high at most.")
                         .arg(num(r["elevation"].toDouble(), 5), num(r["range"].toDouble(), 5), num(r["time"].toDouble()), num(r["apex"].toDouble())));
        std::vector<QPointF> p;
        const QJsonArray pts = r["points"].toArray();
        const int step = std::max(1, int(pts.size() / 20));
        for (int i = 0; i < pts.size(); ++i) {
            const QJsonObject o = pts[i].toObject();
            const QJsonArray at = o["pos"].toArray();
            p.emplace_back(at[0].toDouble(), at[2].toDouble());
            if (i % step && i + 1 < pts.size()) continue;
            const int row = table->rowCount();
            table->insertRow(row);
            int c = 0;
            for (double v : {at[0].toDouble(), at[2].toDouble(), at[1].toDouble(), o["t"].toDouble(), o["speed"].toDouble(), o["energy"].toDouble()}) table->setItem(row, c++, new QTableWidgetItem(num(v)));
        }
        plot->show(std::move(p), tr("Range, m"), tr("Height, m"));
    };
    for (QDoubleSpinBox* s : dlg.findChildren<QDoubleSpinBox*>()) QObject::connect(s, &QDoubleSpinBox::valueChanged, &dlg, work);
    QObject::connect(drag, &QComboBox::currentIndexChanged, &dlg, [&] {
        cd->setValue(drag->currentData() == "constant" ? 0.47 : 0);
        work();
    });
    QObject::connect(aimAt, &QCheckBox::toggled, &dlg, work);
    work();
    dlg.exec();
}

} // namespace forma
