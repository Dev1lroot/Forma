// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SurfaceEditor.h"

#include "Plugins.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QFileDialog>
#include <QFileInfo>
#include <QSettings>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

#include <random>

namespace forma {

namespace {

// What a row can be: one of SurfaceGen's shapes, the moss layers, or a generator's kind.
struct Choice {
    QString label;
    int shape = -1;            // a SurfaceScatter shape
    bool moss = false;         // the layers
    QString generator, kind;   // a generator's prop
    QString component;         // a component's prop (its uid; "file:" and a path: a model file)
    bool pickFile = false;     // "Model file…": asks for one
    bool prop() const { return !generator.isEmpty() || !component.isEmpty() || pickFile; }
};

std::vector<Choice> choices(const ModelState& model) {
    std::vector<Choice> c;
    c.push_back({QStringLiteral("Grass"), SurfaceScatter::Grass, false, {}, {}});
    c.push_back({QStringLiteral("Tufts"), SurfaceScatter::Tuft, false, {}, {}});
    c.push_back({QStringLiteral("Pebbles"), SurfaceScatter::Pebble, false, {}, {}});
    c.push_back({QStringLiteral("Stones"), SurfaceScatter::Rock, false, {}, {}});
    c.push_back({QStringLiteral("Moss (layers)"), -1, true, {}, {}});
    Plugins::load();
    for (const LoadedPlugin& p : Plugins::all()) {
        if (!p.generator) continue;
        QString short_ = p.generator->commandName();
        short_.remove(QStringLiteral(" Generator"));
        for (const QString& k : p.generator->kinds()) c.push_back({short_ + QStringLiteral(": ") + k, -1, false, p.generator->commandName(), k, {}, false});
    }
    // the model's own components (not those a generator made for planting, nor what Bake Materials made)
    for (const ComponentDef& d : model.defs) {
        if (d.uid.empty() || d.baked || d.extra.find("surfaceProp") != std::string::npos) continue;
        c.push_back({QStringLiteral("Component: ") + QString::fromStdString(d.name), -1, false, {}, {}, QString::fromStdString(d.uid), false});
    }
    c.push_back({QStringLiteral("Model file…"), -1, false, {}, {}, {}, true});
    return c;
}

enum Col { What, Density, SizeFrom, SizeTo, Patches, Variants, TurnX, TurnY, TurnZ, Ground, Solid, Cols };

// a turn's cell: random (up to ± so many degrees) or exactly so many degrees
struct Turn : QWidget {
    QComboBox* mode = new QComboBox(this);
    QDoubleSpinBox* deg = new QDoubleSpinBox(this);
    Turn(bool random, double angle) {
        auto* h = new QHBoxLayout(this);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(2);
        mode->addItem(QStringLiteral("random ±"));
        mode->addItem(QStringLiteral("exactly"));
        mode->setCurrentIndex(random ? 0 : 1);
        mode->setToolTip(QStringLiteral("Random: turned any way up to this many degrees either side. Exactly: always this many degrees."));
        deg->setRange(-360, 360);
        deg->setDecimals(0);
        deg->setSuffix(QStringLiteral("°"));
        deg->setValue(angle);
        deg->setFrame(false);
        h->addWidget(mode);
        h->addWidget(deg);
    }
    bool random() const { return mode->currentIndex() == 0; }
};

QDoubleSpinBox* number(double lo, double hi, int decimals, double v, const QString& suffix = {}) {
    auto* s = new QDoubleSpinBox();
    s->setRange(lo, hi);
    s->setDecimals(decimals);
    s->setValue(v);
    s->setSuffix(suffix);
    s->setFrame(false);
    return s;
}

} // namespace

bool editSurface(QWidget* parent, Material& surface, const ModelState& model) {
    std::vector<Choice> all = choices(model);
    QDialog dlg(parent);
    dlg.setWindowTitle(QStringLiteral("Surface: %1").arg(QString::fromStdString(surface.name)));
    dlg.resize(1180, 440);
    auto* lay = new QVBoxLayout(&dlg);
    auto* form = new QFormLayout();
    auto* name = new QLineEdit(QString::fromStdString(surface.name), &dlg);
    form->addRow(QStringLiteral("Name:"), name);
    QColor colour = QColor::fromRgbF(surface.color.r, surface.color.g, surface.color.b);
    auto* colourBtn = new QPushButton(&dlg);
    auto showColour = [&] {
        colourBtn->setText(surface.hasTexture() ? QStringLiteral("%1 (times its picture)").arg(colour.name()) : colour.name());
        colourBtn->setStyleSheet(QStringLiteral("background:%1; color:%2").arg(colour.name(), colour.lightness() > 128 ? "black" : "white"));
    };
    showColour();
    QObject::connect(colourBtn, &QPushButton::clicked, &dlg, [&] {
        const QColor c = QColorDialog::getColor(colour, &dlg, QStringLiteral("Colour of its grass and stones"));
        if (c.isValid()) colour = c, showColour();
    });
    form->addRow(QStringLiteral("Colour:"), colourBtn);
    lay->addLayout(form);
    auto* note = new QLabel(QStringLiteral("Grass, tufts, pebbles, stones and moss are made live (Density: a square metre; Size: metres). "
                                           "Trees, bushes, rocks, crystals, your own components and model files are planted as components when you paint "
                                           "(Density: a hundred square metres; Size: times their own). Each is turned about X, Y and Z (Z up) at "
                                           "random or exactly: a tree random about Z only, so it stands up; a rock random about all three."), &dlg);
    note->setWordWrap(true);
    lay->addWidget(note);

    auto* table = new QTableWidget(0, Cols, &dlg);
    table->setHorizontalHeaderLabels({QStringLiteral("What"), QStringLiteral("Density"), QStringLiteral("Size from"), QStringLiteral("Size to"),
                                      QStringLiteral("In patches"), QStringLiteral("Variants"), QStringLiteral("Turn X"), QStringLiteral("Turn Y"),
                                      QStringLiteral("Turn Z"), QStringLiteral("Slope"), QStringLiteral("Solid")});
    table->horizontalHeaderItem(Ground)->setToolTip(QStringLiteral("Stood square to the slope, not upright"));
    table->horizontalHeaderItem(Solid)->setToolTip(QStringLiteral("Walked on and into (rocks); else only seen (trees, grass)"));
    table->horizontalHeader()->setSectionResizeMode(What, QHeaderView::Stretch);
    table->verticalHeader()->hide();
    lay->addWidget(table, 1);

    // a row: what it is, and its numbers (those that don't apply to it greyed out)
    std::mt19937 seeds(std::random_device{}());
    std::vector<uint32_t> rowSeed;
    const SurfaceProp plain;
    auto addRow = [&](int choice, double density, double lo, double hi, double clump, int variants, uint32_t seed, const SurfaceProp& turns) {
        const int r = table->rowCount();
        table->insertRow(r);
        rowSeed.push_back(seed ? seed : seeds() % 100000 + 1);
        auto* what = new QComboBox();
        for (const Choice& c : all) what->addItem(c.label);
        what->setCurrentIndex(std::max(0, choice));
        table->setCellWidget(r, What, what);
        table->setCellWidget(r, Density, number(0, 1000, 2, density));
        table->setCellWidget(r, SizeFrom, number(0.001, 100, 3, lo));
        table->setCellWidget(r, SizeTo, number(0.001, 100, 3, hi));
        table->setCellWidget(r, Patches, number(0, 1, 2, clump));
        auto* vars = new QSpinBox();
        vars->setRange(1, 32);
        vars->setValue(variants);
        vars->setFrame(false);
        table->setCellWidget(r, Variants, vars);
        for (int a = 0; a < 3; ++a) table->setCellWidget(r, TurnX + a, new Turn(turns.random[a], turns.angle[a]));
        auto check = [](bool on) {
            auto* box = new QCheckBox();
            box->setChecked(on);
            return box;
        };
        table->setCellWidget(r, Ground, check(turns.followGround));
        table->setCellWidget(r, Solid, check(turns.collides));
        auto applies = [=, &all] {
            const Choice& c = all[size_t(std::max(0, what->currentIndex()))];
            const bool prop = c.prop();
            table->cellWidget(r, Patches)->setEnabled(!prop && !c.moss);
            table->cellWidget(r, Variants)->setEnabled(!c.generator.isEmpty());
            for (int col : {int(TurnX), int(TurnY), int(TurnZ), int(Ground), int(Solid)}) table->cellWidget(r, col)->setEnabled(prop);
            table->cellWidget(r, SizeTo)->setEnabled(!c.moss);
            static_cast<QDoubleSpinBox*>(table->cellWidget(r, Density))->setSuffix(prop ? QStringLiteral(" /100 m²") : c.moss ? QStringLiteral(" /m") : QStringLiteral(" /m²"));
            static_cast<QDoubleSpinBox*>(table->cellWidget(r, SizeFrom))->setSuffix(prop ? QStringLiteral("×") : QStringLiteral(" m"));
            static_cast<QDoubleSpinBox*>(table->cellWidget(r, SizeTo))->setSuffix(prop ? QStringLiteral("×") : QStringLiteral(" m"));
        };
        QObject::connect(what, &QComboBox::currentIndexChanged, table, [=, &all, &dlg](int index) {
            if (index >= 0 && all[size_t(index)].pickFile) {   // (a model file: asked for, then a choice of its own)
                QSettings st;
                const QString path = QFileDialog::getOpenFileName(&dlg, QStringLiteral("Model to Plant"), st.value("files/lastDir").toString(),
                                                                  QStringLiteral("Models (*.scena *.forma *.obj *.stl *.3mf *.ply);;All files (*)"));
                QSignalBlocker quiet(what);
                if (path.isEmpty()) {
                    what->setCurrentIndex(0);
                } else {
                    st.setValue("files/lastDir", QFileInfo(path).absolutePath());
                    Choice file{QStringLiteral("Model: ") + QFileInfo(path).fileName(), -1, false, {}, {}, QStringLiteral("file:") + path, false};
                    what->setItemText(index, file.label);
                    what->setItemData(index, file.component);
                }
            }
            applies();
        });
        applies();
    };
    auto choiceOfShape = [&](int shape) {
        for (size_t i = 0; i < all.size(); ++i)
            if (all[i].shape == shape) return int(i);
        return 0;
    };
    auto choiceOfProp = [&](const SurfaceProp& p) {
        if (!p.component.empty()) {
            for (size_t i = 0; i < all.size(); ++i)
                if (all[i].component.toStdString() == p.component) return int(i);
            return -1;
        }
        for (size_t i = 0; i < all.size(); ++i)
            if (all[i].generator.toStdString() == p.generator && (all[i].kind.toStdString() == p.kind || p.kind.empty())) return int(i);
        return -1;
    };
    const SurfaceSpec& s = surface.surface;
    for (const SurfaceScatter& t : s.scatter) addRow(choiceOfShape(t.shape), t.density, t.sizeMin, t.sizeMax, t.clump, 1, t.seed, plain);
    if (s.layers > 0) {
        int moss = 0;
        for (size_t i = 0; i < all.size(); ++i)
            if (all[i].moss) moss = int(i);
        addRow(moss, s.layerDensity, s.layerHeight, s.layerHeight, 0, 1, s.seed, plain);
    }
    std::vector<SurfaceProp> unknown;   // (props of a generator not loaded: kept as they are)
    for (const SurfaceProp& p : s.props) {
        const int c = choiceOfProp(p);
        if (c < 0) unknown.push_back(p);
        else addRow(c, p.density, p.sizeMin, p.sizeMax, 0, p.variants, p.seed, p);
    }

    auto* rowBtns = new QHBoxLayout();
    auto* add = new QPushButton(QStringLiteral("Add"), &dlg);
    auto* remove = new QPushButton(QStringLiteral("Remove"), &dlg);
    rowBtns->addWidget(add);
    rowBtns->addWidget(remove);
    rowBtns->addStretch(1);
    lay->addLayout(rowBtns);
    QObject::connect(add, &QPushButton::clicked, &dlg, [&] { addRow(0, 10, 0.1, 0.25, 0.2, 4, 0, plain); });
    QObject::connect(remove, &QPushButton::clicked, &dlg, [&] {
        const int r = table->currentRow() >= 0 ? table->currentRow() : table->rowCount() - 1;
        if (r < 0) return;
        table->removeRow(r);
        rowSeed.erase(rowSeed.begin() + r);
    });
    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    QObject::connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(box);
    if (dlg.exec() != QDialog::Accepted) return false;

    // what was chosen, back into the surface
    if (!name->text().trimmed().isEmpty()) surface.name = name->text().trimmed().toStdString();
    surface.color = Color(float(colour.redF()), float(colour.greenF()), float(colour.blueF()));
    SurfaceSpec out = surface.surface;
    out.scatter.clear();
    out.props = unknown;
    out.layers = 0;
    auto num = [&](int r, int c) { return static_cast<QDoubleSpinBox*>(table->cellWidget(r, c))->value(); };
    for (int r = 0; r < table->rowCount(); ++r) {
        auto* whatBox = static_cast<QComboBox*>(table->cellWidget(r, What));
        const Choice& c = all[size_t(std::max(0, whatBox->currentIndex()))];
        const QString file = whatBox->currentData().toString();   // (a model file chosen in this row)
        if (c.moss) {
            out.layers = 6, out.layerDensity = std::max(1.0, num(r, Density)), out.layerHeight = num(r, SizeFrom);
        } else if (c.prop()) {
            if (c.pickFile && file.isEmpty()) continue;
            SurfaceProp p;
            p.generator = c.generator.toStdString(), p.kind = c.kind.toStdString();
            p.component = c.pickFile ? file.toStdString() : c.component.toStdString();
            for (int a = 0; a < 3; ++a) {
                const auto* t = static_cast<const Turn*>(table->cellWidget(r, TurnX + a));
                p.random[a] = t->random(), p.angle[a] = t->deg->value();
            }
            p.followGround = static_cast<QCheckBox*>(table->cellWidget(r, Ground))->isChecked();
            p.collides = static_cast<QCheckBox*>(table->cellWidget(r, Solid))->isChecked();
            p.density = num(r, Density), p.sizeMin = num(r, SizeFrom), p.sizeMax = std::max(num(r, SizeTo), p.sizeMin);
            p.variants = static_cast<QSpinBox*>(table->cellWidget(r, Variants))->value();
            p.seed = rowSeed[size_t(r)];
            out.props.push_back(p);
        } else if (out.scatter.size() < 8) {
            SurfaceScatter t;
            for (const SurfaceScatter& old : surface.surface.scatter)
                if (old.seed == rowSeed[size_t(r)]) t = old;   // (what the table doesn't show: as it was)
            t.shape = c.shape;
            t.density = num(r, Density), t.sizeMin = num(r, SizeFrom), t.sizeMax = std::max(num(r, SizeTo), t.sizeMin);
            t.clump = num(r, Patches);
            t.seed = rowSeed[size_t(r)];
            if (t.shape == SurfaceScatter::Grass || t.shape == SurfaceScatter::Tuft) t.sink = 0;
            out.scatter.push_back(t);
        }
    }
    surface.surface = out;
    surface.surfaceOnly = true;
    return true;
}

} // namespace forma
