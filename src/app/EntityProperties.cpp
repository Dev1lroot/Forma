// SPDX-License-Identifier: AGPL-3.0-or-later
#include "EntityProperties.h"
#include "Plugins.h"

#include "Viewport.h"
#include "core/Animation.h"
#include "core/Components.h"
#include "core/EntityClass.h"
#include "io/EntityScript.h"

#include <QCloseEvent>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHeaderView>
#include <QTableWidget>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QFontDatabase>
#include <QFile>
#include <QFileDialog>
#include <QCheckBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShortcut>
#include <QVBoxLayout>

#include <algorithm>
#include <set>

namespace forma {

const QString& EntityProperties::underwaterTemplate() {
    // Strata's underwater look, written out: what Spatia draws when the shader is left as it is (stored as empty).
    static const QString t = QStringLiteral(
        "// Underwater: how Spatia draws the world while the eye is in this water.\n"
        "void main() {\n"
        "    // the picture, wavering a little as light does through water\n"
        "    vec2 wobble = vec2(sin(vUV.y * 24.0 + uTime * 1.7), cos(vUV.x * 21.0 + uTime * 1.3)) * 0.0025;\n"
        "    vec2 uv = clamp(vUV + wobble, uTexel, 1.0 - uTexel);\n"
        "    vec3 col = texture(uScene, uv).rgb;\n"
        "\n"
        "    // what is far off fades into the water's colour\n"
        "    float fog = 1.0 - exp(-sceneDistance(uv) * 3.0 / max(uVisibility, 0.1));\n"
        "\n"
        "    // deeper down, less light: the water darkens the further the surface is over the eye\n"
        "    float light = exp(-max(uSurface, 0.0) * 0.12);\n"
        "    vec3 water = uWaterColor * mix(0.35, 1.0, light);\n"
        "\n"
        "    // red goes first, then green: what is seen takes on the water's hue\n"
        "    col *= mix(vec3(1.0), uWaterColor * 1.6, 0.5);\n"
        "\n"
        "    // faint ripples of light from the surface\n"
        "    vec3 p = worldPos(uv);\n"
        "    float caustic = pow(0.5 + 0.5 * sin(p.x * 3.1 + uTime * 1.2) * sin(p.y * 2.7 - uTime * 0.9), 6.0);\n"
        "    col += caustic * 0.08 * light * (1.0 - fog);\n"
        "\n"
        "    frag = vec4(mix(col, water, fog), 1.0);\n"
        "}\n");
    return t;
}

Instance* EntityProperties::instance() {
    auto& insts = doc_->state.instances;
    return inst_ >= 0 && inst_ < (Id)insts.size() && insts[inst_].alive ? &insts[inst_] : nullptr;
}

ComponentDef* EntityProperties::definition() {
    Instance* in = instance();
    return in && in->def >= 0 && in->def < (Id)doc_->state.defs.size() ? &doc_->state.defs[in->def] : nullptr;
}

void EntityProperties::edit(const char* op, const std::function<void(EntityProps&)>& fn) {
    if (updating_ || !instance()) return;
    doc_->beginOp(op);
    fn(instance()->entity);
    doc_->commitOp();
}

EntityProperties::EntityProperties(Document* doc, Viewport* vp, QWidget* parent) : QWidget(parent, Qt::Tool), doc_(doc), vp_(vp) {
    setWindowTitle(QStringLiteral("Properties"));
    resize(460, 620);
    auto* lay = new QVBoxLayout(this);
    title_ = new QLabel(this);
    QFont bold = title_->font();
    bold.setBold(true);
    title_->setFont(bold);
    lay->addWidget(title_);

    tabs_ = new QTabWidget(this);
    tabs_->setDocumentMode(true);
    lay->addWidget(tabs_, 1);
    auto page = [this](const QString& title) {
        auto* w = new QWidget(tabs_);
        auto* l = new QVBoxLayout(w);
        l->setContentsMargins(0, 8, 0, 0);
        tabs_->addTab(w, title);
        return std::pair<QWidget*, QVBoxLayout*>{w, l};
    };

    // --- General: what it is and what it is called.
    auto [general, generalLay] = page(QStringLiteral("General"));
    auto* form = new QFormLayout();
    class_ = new QComboBox(general);
    class_->addItem(QStringLiteral("Plain geometry"), QString());
    // The classes, and what each one is, come from the one table (core/EntityClass.h): a class added there shows up
    // here, with its own settings and its summary, without a line of code in this file.
    QString classHelp;
    for (const EntityClass& c : animus::entityClasses()) {
        if (c.point) continue;   // (point entities are put down with the entity tool, not made out of a component)
        const QString name = QString::fromStdString(c.name);
        class_->addItem(name, name);
        class_->setItemData(class_->count() - 1, QString::fromStdString(c.summary), Qt::ToolTipRole);
        classHelp += name + QStringLiteral(": ") + QString::fromStdString(c.summary) + QStringLiteral("\n");
    }
    class_->setToolTip(classHelp.trimmed());
    form->addRow(QStringLiteral("Class:"), class_);
    name_ = new QLineEdit(general);
    name_->setPlaceholderText(QStringLiteral("what targets call it; a group's name is a namespace"));
    name_->setToolTip(QStringLiteral("A target finds the nearest of this name: inside the same group or component first, then in the whole model. \"front/door\" means the door inside the component named front."));
    form->addRow(QStringLiteral("Name:"), name_);
    generalLay->addLayout(form);
    generalLay->addStretch(1);

    // --- Flags: how it is drawn.
    auto [flagsPage, flagsLay] = page(QStringLiteral("Flags"));
    flagsPage_ = flagsPage;
    doubleSided_ = new QCheckBox(QStringLiteral("Double-sided: its faces are seen from behind too"), flagsPage);
    doubleSided_->setToolTip(QStringLiteral("For what is thin and seen from both sides: a flag, a curtain, a leaf. Off, only the fronts are drawn, in Game Mode, in Spatia and with Backface Culling: half the work. What is inside it goes with it."));
    flagsLay->addWidget(doubleSided_);
    flagsLay->addStretch(1);
    connect(doubleSided_, &QCheckBox::toggled, this, [this](bool on) { setDoubleSided(on); });

    // --- Physics: how it is walked on, bumped into, and how it falls.
    auto [physicsPage, physLay] = page(QStringLiteral("Physics"));
    physicsPage_ = physicsPage;
    collides_ = new QCheckBox(QStringLiteral("Collides: walked on and bumped into"), physicsPage);
    collides_->setToolTip(QStringLiteral("Off for what is only seen (grass, leaves, a sculpture overhead): players walk through it, in Game Mode and in Spatia. What is inside it goes with it."));
    physLay->addWidget(collides_);
    physics_ = new QCheckBox(QStringLiteral("Falls and slides in Game Mode"), physicsPage);
    physics_->setToolTip(QStringLiteral("A rigid body: it falls, slides, tumbles, and the character can push it. Plain geometry can have it too."));
    physLay->addWidget(physics_);
    auto number = [physicsPage](double lo, double hi, double step, const QString& suffix) {
        auto* b = new QDoubleSpinBox(physicsPage);
        b->setRange(lo, hi);
        b->setSingleStep(step);
        b->setDecimals(2);
        b->setSuffix(suffix);
        b->setKeyboardTracking(false);
        return b;
    };
    auto* physForm = new QFormLayout();
    mass_ = number(0.01, 1000000, 5, QStringLiteral(" kg"));
    mass_->setToolTip(QStringLiteral("Heavy things resist being pushed and shove light ones aside; what they fall like does not change."));
    friction_ = number(0, 2, 0.05, QString());
    friction_->setToolTip(QStringLiteral("0 slides like ice; 1 grips like rubber"));
    bounce_ = number(0, 1, 0.05, QString());
    bounce_->setToolTip(QStringLiteral("0 lands dead; 1 bounces back as high as it fell"));
    physForm->addRow(QStringLiteral("Mass:"), mass_);
    physForm->addRow(QStringLiteral("Friction:"), friction_);
    physForm->addRow(QStringLiteral("Bounce:"), bounce_);
    physLay->addLayout(physForm);
    physLay->addStretch(1);
    connect(physics_, &QCheckBox::toggled, this, [this](bool on) { edit("Physics", [&](EntityProps& e) { e.physics = on; }); });
    connect(collides_, &QCheckBox::toggled, this, [this](bool on) { setCollides(on); });
    connect(mass_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit("Mass", [&](EntityProps& e) { e.mass = v; }); });
    connect(friction_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit("Friction", [&](EntityProps& e) { e.friction = v; }); });
    connect(bounce_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit("Bounce", [&](EntityProps& e) { e.bounce = v; }); });

    // --- Animation: the states its geometry moves between.
    auto [animPage, animLay] = page(QStringLiteral("Animation"));
    animationPage_ = animPage;
    auto* animForm = new QFormLayout();
    start_ = new QComboBox(animPage);
    animForm->addRow(QStringLiteral("Starts in:"), start_);
    animLay->addLayout(animForm);
    auto* row = new QHBoxLayout();
    states_ = new QListWidget(animPage);
    row->addWidget(states_, 1);
    auto* col = new QVBoxLayout();
    record_ = new QPushButton(QStringLiteral("Record (F5)"), animPage);
    record_->setToolTip(QStringLiteral("Saves the geometry of the open component as a state"));
    goTo_ = new QPushButton(QStringLiteral("Go To"), animPage);
    goTo_->setToolTip(QStringLiteral("Puts the geometry in the selected state (also double-click)"));
    rename_ = new QPushButton(QStringLiteral("Rename…"), animPage);
    remove_ = new QPushButton(QStringLiteral("Delete"), animPage);
    for (QPushButton* b : {record_, goTo_, rename_, remove_}) col->addWidget(b);
    col->addStretch(1);
    row->addLayout(col);
    animLay->addLayout(row, 1);

    // --- Scripts: what it does in Game Mode and Spatia.
    auto [scriptsPage, scriptLay] = page(QStringLiteral("Scripts"));
    scriptsPage_ = scriptsPage;
    auto* pre = new QHBoxLayout();
    preset_ = new QComboBox(scriptsPage);
    pre->addWidget(preset_, 1);
    auto* savePreset = new QPushButton(QStringLiteral("Save as Preset…"), scriptsPage);
    pre->addWidget(savePreset);
    auto* check = new QPushButton(QStringLiteral("Check"), scriptsPage);
    check->setToolTip(QStringLiteral("Looks for syntax errors (Ctrl+Return); also applies the script"));
    pre->addWidget(check);
    scriptLay->addLayout(pre);
    script_ = new QPlainTextEdit(scriptsPage);
    script_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    script_->setLineWrapMode(QPlainTextEdit::NoWrap);
    script_->setTabStopDistance(script_->fontMetrics().horizontalAdvance(' ') * 4);
    scriptLay->addWidget(script_, 1);

    // --- Targets: what firing this entity sets off, and when.
    auto* targetsPage = targetsPage_ = new QWidget(tabs_);
    auto* tl = new QVBoxLayout(targetsPage);
    tl->setContentsMargins(0, 8, 0, 0);
    auto* targetsHint = new QLabel(QStringLiteral("self.fire() triggers each of these, after its delay. A name means the nearest: in the same group first, then the whole model; \"front/door\" reaches into the component named front. A door a target names opens only that way."), targetsPage);
    targetsHint->setWordWrap(true);
    tl->addWidget(targetsHint);
    targets_ = new QTableWidget(0, 3, targetsPage);
    targets_->setHorizontalHeaderLabels({QStringLiteral("Target name"), QStringLiteral("Delay"), QString()});
    targets_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    targets_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    targets_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    targets_->verticalHeader()->hide();
    targets_->setSelectionMode(QAbstractItemView::NoSelection);
    tl->addWidget(targets_, 1);
    auto* addTargetBtn = new QPushButton(QStringLiteral("Add Target"), targetsPage);
    tl->addWidget(addTargetBtn);
    tabs_->addTab(targetsPage, QStringLiteral("Targets"));
    connect(addTargetBtn, &QPushButton::clicked, this, [this] {
        const QStringList names = otherNames();
        addTarget(names.isEmpty() ? std::string() : names.first().toStdString(), 0);
    });

    // --- Sources: who fires this entity.
    auto* sourcesPage = sourcesPage_ = new QWidget(tabs_);
    auto* sl = new QVBoxLayout(sourcesPage);
    sl->setContentsMargins(0, 8, 0, 0);
    sourcesHint_ = new QLabel(sourcesPage);
    sourcesHint_->setWordWrap(true);
    sl->addWidget(sourcesHint_);
    sources_ = new QTableWidget(0, 4, sourcesPage);
    sources_->setHorizontalHeaderLabels({QStringLiteral("Source"), QStringLiteral("Class"), QStringLiteral("Delay"), QString()});
    sources_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    sources_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    sources_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    sources_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    sources_->verticalHeader()->hide();
    sources_->setSelectionMode(QAbstractItemView::NoSelection);
    sources_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    sl->addWidget(sources_, 1);
    auto* addRow = new QHBoxLayout();
    addSource_ = new QComboBox(sourcesPage);
    addRow->addWidget(addSource_, 1);
    auto* addSourceBtn = new QPushButton(QStringLiteral("Add Source"), sourcesPage);
    addRow->addWidget(addSourceBtn);
    sl->addLayout(addRow);
    tabs_->addTab(sourcesPage, QStringLiteral("Sources"));
    // --- Settings (the class's own): built from what core/EntityClass.h says the class carries, so a new class
    // needs no new tab here. buildClassTab() makes the widgets when the class changes, refreshClassTab() fills them.
    classPage_ = new QWidget(tabs_);
    classLayout_ = new QVBoxLayout(classPage_);
    classLayout_->setContentsMargins(0, 8, 0, 0);
    tabs_->addTab(classPage_, QStringLiteral("Settings"));

    for (const LoadedPlugin& lp : Plugins::all()) // (a format's own: an Open Block Model's tags)
        if (const QString title = lp.format ? lp.format->propertiesTabTitle() : QString(); !title.isEmpty())
            if (QWidget* page = lp.format->createPropertiesTab(*doc_, tabs_)) {
                tabs_->addTab(page, title);
                pluginTabs_.push_back({lp.format, page});
            }
    connect(addSourceBtn, &QPushButton::clicked, this, [this] {
        if (addSource_->currentIndex() >= 0) addSource(addSource_->currentData().toInt());
    });

    message_ = new QLabel(this);
    message_->setWordWrap(true);
    message_->setText(QStringLiteral("self.tween(state, seconds), self.play([states], {duration, loop}), self.fire(), on(\"use\" | \"touch\" | \"trigger\" | \"start\" | \"tick\", fn), after(seconds, fn)"));
    message_->setProperty("hint", true);
    lay->addWidget(message_);

    connect(class_, &QComboBox::activated, this, [this] { setClass(class_->currentData().toString()); });
    connect(name_, &QLineEdit::editingFinished, this, [this] {
        const std::string n = name_->text().trimmed().toStdString();
        if (instance() && n != instance()->entity.targetname) edit("Entity Name", [&](EntityProps& e) { e.targetname = n; });
    });
    connect(start_, &QComboBox::activated, this, [this] {
        const std::string n = start_->currentText().toStdString();
        edit("Start State", [&](EntityProps& e) { e.startState = n; });
    });
    connect(record_, &QPushButton::clicked, this, [this] { emit recordRequested(); });
    auto goTo = [this] {
        const auto* it = states_->currentItem();
        ComponentDef* def = definition();
        if (!it || !def) return;
        doc_->beginOp("Go To State");
        applyState(doc_->state, instance()->def, it->text().toStdString());
        doc_->commitOp();
        vp_->update();
    };
    connect(goTo_, &QPushButton::clicked, this, goTo);
    connect(states_, &QListWidget::itemDoubleClicked, this, goTo);
    connect(states_, &QListWidget::currentRowChanged, this, [this](int r) {
        goTo_->setEnabled(r >= 0);
        rename_->setEnabled(r >= 0);
        remove_->setEnabled(r >= 0);
    });
    connect(rename_, &QPushButton::clicked, this, [this] {
        const auto* it = states_->currentItem();
        ComponentDef* def = definition();
        if (!it || !def) return;
        const QString old = it->text();
        bool ok = false;
        const QString name = QInputDialog::getText(this, QStringLiteral("Rename State"), QStringLiteral("Name:"), QLineEdit::Normal, old, &ok).trimmed();
        if (!ok || name.isEmpty() || name == old || findState(*def, name.toStdString()) >= 0) return;
        const int i = findState(*def, old.toStdString());
        doc_->beginOp("Rename State");
        definition()->states[i].name = name.toStdString();
        if (instance()->entity.startState == old.toStdString()) instance()->entity.startState = name.toStdString();
        doc_->commitOp();
    });
    connect(remove_, &QPushButton::clicked, this, [this] {
        const auto* it = states_->currentItem();
        ComponentDef* def = definition();
        if (!it || !def) return;
        const int i = findState(*def, it->text().toStdString());
        doc_->beginOp("Delete State");
        definition()->states.erase(definition()->states.begin() + i);
        doc_->commitOp();
    });
    connect(preset_, &QComboBox::activated, this, [this] {
        if (preset_->currentIndex() > 0) choosePreset(preset_->currentText());
        preset_->setCurrentIndex(0);
    });
    connect(savePreset, &QPushButton::clicked, this, [this] {
        applyScript();
        bool ok = false;
        const QString name = QInputDialog::getText(this, QStringLiteral("Save as Preset"), QStringLiteral("Preset name:"), QLineEdit::Normal, QString(), &ok);
        if (!ok || name.trimmed().isEmpty()) return;
        const QString path = saveScriptPreset(name, class_->currentData().toString(), script_->toPlainText());
        message_->setText(path.isEmpty() ? QStringLiteral("Could not save the preset.") : QStringLiteral("Saved to %1").arg(path));
        fillPresets();
    });
    auto doCheck = [this] {
        applyScript();
        QString err;
        message_->setText(checkEntityScript(script_->toPlainText(), &err) ? QStringLiteral("No syntax errors.") : err);
    };
    connect(check, &QPushButton::clicked, this, doCheck);
    auto* run = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return), script_);
    run->setContext(Qt::WidgetWithChildrenShortcut);
    connect(run, &QShortcut::activated, this, doCheck);
}

QString EntityProperties::message() const { return message_->text(); }

void EntityProperties::setInstance(Id instance) {
    if (instance != inst_) applyScript(), applyShader();
    inst_ = instance;
    script_->clear();
    if (shader_) shader_->clear();   // (there is one only while a class with a shader is shown)
    lastShader_.reset();
    refresh();
}

void EntityProperties::applyScript() {
    if (updating_ || !instance() || !instance()->entity.isEntity()) return;
    const std::string text = script_->toPlainText().toStdString();
    if (text != instance()->entity.script) edit("Edit Script", [&](EntityProps& e) { e.script = text; });
}

void EntityProperties::applyShader() {
    if (updating_ || !instance() || !shader_ || shaderKey_.empty()) return;
    // Empty or the template as it is: Spatia's own (Strata's) look, which keeps up with it.
    const QString typed = shader_->toPlainText();
    const bool own = !typed.trimmed().isEmpty() && typed.trimmed() != underwaterTemplate().trimmed();
    const std::string text = own ? typed.toStdString() : std::string();
    if (text != instance()->entity.text(shaderKey_)) {
        const std::string key = shaderKey_;
        edit("Underwater Shader", [&](EntityProps& e) {
            if (text.empty()) e.clearSetting(key);
            else e.setText(key, text);
        });
    }
}

// ---- the Settings tab, made from what the class says it carries (core/EntityClass.h) ----

void EntityProperties::buildClassTab(const std::string& classname) {
    if (classBuiltFor_ == classname && !classWidgets_.empty()) return;
    if (classBuiltFor_ == classname && entityClass(classname) == nullptr) return;
    classBuiltFor_ = classname;
    classWidgets_.clear();
    shader_ = nullptr;
    shaderKey_.clear();
    lastShader_.reset();
    // everything in the page goes, so the next class starts from nothing
    QLayoutItem* item = nullptr;
    while ((item = classLayout_->takeAt(0)) != nullptr) {
        if (QWidget* w = item->widget()) w->deleteLater();
        if (QLayout* l = item->layout()) {
            QLayoutItem* sub = nullptr;
            while ((sub = l->takeAt(0)) != nullptr) {
                if (QWidget* w = sub->widget()) w->deleteLater();
                delete sub;
            }
        }
        delete item;
    }
    const EntityClass* cls = entityClass(classname);
    if (!cls || cls->properties.empty()) {
        tabs_->setTabVisible(tabs_->indexOf(classPage_), false);
        return;
    }
    tabs_->setTabVisible(tabs_->indexOf(classPage_), true);
    auto* summary = new QLabel(QString::fromStdString(cls->summary), classPage_);
    summary->setWordWrap(true);
    summary->setProperty("hint", true);
    classLayout_->addWidget(summary);

    auto* form = new QFormLayout();
    classLayout_->addLayout(form);
    for (const ClassProperty& p : cls->properties) {
        const std::string key = p.key;
        const QString label = QString::fromStdString(p.label);
        const QString help = QString::fromStdString(p.help);
        switch (p.kind) {
        case ClassProperty::Number: {
            auto* box = new QDoubleSpinBox(classPage_);
            box->setRange(p.max > p.min ? p.min : -1e9, p.max > p.min ? p.max : 1e9);
            box->setDecimals(std::clamp(p.decimals, 0, 6));
            box->setKeyboardTracking(false);
            box->setToolTip(help);
            connect(box, &QDoubleSpinBox::valueChanged, this, [this, key](double v) {
                edit("Entity Setting", [&](EntityProps& e) { e.setNumber(key, v); });
            });
            form->addRow(label + QStringLiteral(":"), box);
            classWidgets_[key] = box;
            break;
        }
        case ClassProperty::Flag: {
            auto* check = new QCheckBox(label, classPage_);
            check->setToolTip(help);
            connect(check, &QCheckBox::toggled, this, [this, key](bool on) {
                edit("Entity Setting", [&](EntityProps& e) { e.setFlag(key, on); });
            });
            form->addRow(QString(), check);
            classWidgets_[key] = check;
            break;
        }
        case ClassProperty::Colour: {
            auto* button = new QToolButton(classPage_);
            button->setFixedWidth(48);
            button->setToolTip(help);
            connect(button, &QToolButton::clicked, this, [this, key] {
                if (!instance()) return;
                const Color c = instance()->entity.colour(key);
                const QColor q = QColorDialog::getColor(QColor::fromRgbF(c.r, c.g, c.b), this, QStringLiteral("Colour"));
                if (!q.isValid()) return;
                edit("Entity Setting", [&](EntityProps& e) {
                    e.setColour(key, Color(float(q.redF()), float(q.greenF()), float(q.blueF())));
                });
            });
            form->addRow(label + QStringLiteral(":"), button);
            classWidgets_[key] = button;
            break;
        }
        case ClassProperty::Choice: {
            auto* combo = new QComboBox(classPage_);
            for (const std::string& c : p.choices) combo->addItem(QString::fromStdString(c), QString::fromStdString(c));
            combo->setToolTip(help);
            connect(combo, &QComboBox::activated, this, [this, key, combo](int) {
                const std::string v = combo->currentData().toString().toStdString();
                edit("Entity Setting", [&](EntityProps& e) { e.setText(key, v); });
            });
            form->addRow(label + QStringLiteral(":"), combo);
            classWidgets_[key] = combo;
            break;
        }
        case ClassProperty::Text: {
            auto* line = new QLineEdit(classPage_);
            line->setToolTip(help);
            connect(line, &QLineEdit::editingFinished, this, [this, key, line] {
                const std::string v = line->text().toStdString();
                if (!instance() || instance()->entity.text(key) == v) return;
                edit("Entity Setting", [&](EntityProps& e) { e.setText(key, v); });
            });
            form->addRow(label + QStringLiteral(":"), line);
            classWidgets_[key] = line;
            break;
        }
        case ClassProperty::Multiline: {
            auto* heading = new QLabel(label, classPage_);
            QFont bold = heading->font();
            bold.setBold(true);
            heading->setFont(bold);
            classLayout_->addWidget(heading);
            if (!help.isEmpty()) {
                auto* hint = new QLabel(help, classPage_);
                hint->setWordWrap(true);
                hint->setProperty("hint", true);
                classLayout_->addWidget(hint);
            }
            auto* editor = new QPlainTextEdit(classPage_);
            editor->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
            editor->setLineWrapMode(QPlainTextEdit::NoWrap);
            editor->setTabStopDistance(editor->fontMetrics().horizontalAdvance(' ') * 4);
            auto* row = new QHBoxLayout();
            auto* load = new QPushButton(QStringLiteral("Load…"), classPage_);
            auto* reset = new QPushButton(QStringLiteral("Reset to Template"), classPage_);
            auto* apply = new QPushButton(QStringLiteral("Apply"), classPage_);
            row->addWidget(load);
            row->addWidget(reset);
            row->addStretch(1);
            row->addWidget(apply);
            classLayout_->addLayout(row);
            classLayout_->addWidget(editor, 1);
            // The underwater shader is the one with a template to start from; another Multiline starts empty.
            const bool templated = key == "shader";
            reset->setVisible(templated);
            if (templated) {
                shader_ = editor;
                shaderKey_ = key;
                editor->setPlainText(underwaterTemplate());
                connect(apply, &QPushButton::clicked, this, [this] { applyShader(); });
                connect(reset, &QPushButton::clicked, this, [this, editor] {
                    editor->setPlainText(underwaterTemplate());
                    applyShader();
                });
                auto* applyKey = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return), editor);
                applyKey->setContext(Qt::WidgetWithChildrenShortcut);
                connect(applyKey, &QShortcut::activated, this, [this] { applyShader(); });
            } else {
                connect(apply, &QPushButton::clicked, this, [this, key, editor] {
                    const std::string v = editor->toPlainText().toStdString();
                    edit("Entity Setting", [&](EntityProps& e) {
                        if (v.empty()) e.clearSetting(key);
                        else e.setText(key, v);
                    });
                });
            }
            connect(load, &QPushButton::clicked, this, [this, editor] {
                const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Open"), QString(),
                                                                  QStringLiteral("Text (*.frag *.glsl *.fs *.txt *.js);;All files (*)"));
                if (path.isEmpty()) return;
                QFile f(path);
                if (!f.open(QIODevice::ReadOnly) || f.size() > 64 * 1024) {
                    message_->setText(QStringLiteral("Couldn't read %1 (at most 64 KB).").arg(path));
                    return;
                }
                editor->setPlainText(QString::fromUtf8(f.readAll()));
            });
            classWidgets_[key] = editor;
            break;
        }
        }
    }
}

void EntityProperties::refreshClassTab(const EntityProps& e) {
    buildClassTab(e.classname);
    const EntityClass* cls = entityClass(e.classname);
    if (!cls) return;
    for (const ClassProperty& p : cls->properties) {
        const auto it = classWidgets_.find(p.key);
        if (it == classWidgets_.end()) continue;
        QWidget* w = it->second;
        switch (p.kind) {
        case ClassProperty::Number:
            if (auto* box = qobject_cast<QDoubleSpinBox*>(w); box && !box->hasFocus()) box->setValue(e.number(p.key));
            break;
        case ClassProperty::Flag:
            if (auto* check = qobject_cast<QCheckBox*>(w)) check->setChecked(e.flag(p.key));
            break;
        case ClassProperty::Colour:
            if (auto* button = qobject_cast<QToolButton*>(w)) {
                const Color c = e.colour(p.key);
                button->setStyleSheet(QStringLiteral("background-color: %1;").arg(QColor::fromRgbF(c.r, c.g, c.b).name()));
            }
            break;
        case ClassProperty::Choice:
            if (auto* combo = qobject_cast<QComboBox*>(w)) {
                const int at = combo->findData(QString::fromStdString(e.text(p.key)));
                combo->setCurrentIndex(std::max(0, at));
            }
            break;
        case ClassProperty::Text:
            if (auto* line = qobject_cast<QLineEdit*>(w); line && !line->hasFocus())
                line->setText(QString::fromStdString(e.text(p.key)));
            break;
        case ClassProperty::Multiline:
            if (auto* editor = qobject_cast<QPlainTextEdit*>(w)) {
                const std::string stored = e.text(p.key);
                if (p.key == shaderKey_) {
                    // The template when it has none of its own, so there is always something to start from; text
                    // being typed stays as it is until the stored one itself changes (undo, another window).
                    if (!lastShader_ || *lastShader_ != stored) {
                        const QString shown = stored.empty() ? underwaterTemplate() : QString::fromStdString(stored);
                        if (editor->toPlainText() != shown) editor->setPlainText(shown);
                        lastShader_ = stored;
                    }
                } else if (!editor->hasFocus() && editor->toPlainText().toStdString() != stored) {
                    editor->setPlainText(QString::fromStdString(stored));
                }
            }
            break;
        }
    }
}

void EntityProperties::setClass(const QString& classname) {
    const std::string c = classname.toStdString();
    if (!instance() || c == instance()->entity.classname) return;
    const QString oldDefault = defaultScript(instance()->entity.classname);
    edit("Entity Class", [&](EntityProps& e) {
        // A script nobody touched follows the class; one's own work stays.
        if (e.script.empty() || QString::fromStdString(e.script) == oldDefault) e.script = defaultScript(c).toStdString();
        e.classname = c;
    });
    // a class with settings of its own: show them, since that is what wants filling in next
    if (const EntityClass* cls = entityClass(c); cls && !cls->properties.empty()) tabs_->setCurrentWidget(classPage_);
}

void EntityProperties::setCollides(bool on) {
    if (updating_ || !instance() || instance()->collides == on) return;
    doc_->beginOp(on ? "Collides" : "Doesn't Collide");
    instance()->collides = on;
    doc_->commitOp();
}

void EntityProperties::setDoubleSided(bool on) {
    if (updating_ || !instance() || instance()->doubleSided == on) return;
    doc_->beginOp(on ? "Double-Sided" : "One-Sided");
    instance()->doubleSided = on;
    doc_->commitOp();
}

void EntityProperties::setPhysics(bool on, double mass) {
    edit("Physics", [&](EntityProps& e) {
        e.physics = on;
        e.mass = mass;
    });
}

void EntityProperties::choosePreset(const QString& name) {
    for (const ScriptPreset& p : scriptPresets())
        if (p.name == name) {
            edit("Choose Preset", [&](EntityProps& e) { e.script = p.code.toStdString(); });
            return;
        }
}

void EntityProperties::fillPresets() {
    const QString cls = class_->currentData().toString();
    preset_->clear();
    preset_->addItem(QStringLiteral("Use a preset…"));
    for (const ScriptPreset& p : scriptPresets())
        if (p.classname.isEmpty() || p.classname == cls) preset_->addItem(p.name);
}

void EntityProperties::refreshPluginTabs() {
    for (const PluginTab& t : pluginTabs_) {
        const bool shown = t.plugin->showInPropertiesTab(t.page, *doc_, inst_);
        tabs_->setTabVisible(tabs_->indexOf(t.page), shown);
    }
}

void EntityProperties::refresh() {
    if (doc_->inOp()) return;
    updating_ = true;
    Instance* in = instance();
    ComponentDef* def = definition();
    setEnabled(in != nullptr);
    const bool point = in && isPointInstance(doc_->state, inst_);   // (no component: no geometry, states or physics)
    if (!in || (!def && !point)) {
        title_->setText(QStringLiteral("The component is gone."));
        updating_ = false;
        return;
    }
    title_->setText(QString::fromStdString(point ? instanceName(doc_->state, inst_) : def->name));
    refreshPluginTabs();
    const EntityProps& e = in->entity;
    // (the list offers what geometry can become; a point entity stays what it was put down as)
    if (const int extra = class_->findData(QStringLiteral("point"), Qt::UserRole + 1); extra >= 0) class_->removeItem(extra);
    if (point) {
        class_->addItem(QString::fromStdString(e.classname), QString::fromStdString(e.classname));
        class_->setItemData(class_->count() - 1, QStringLiteral("point"), Qt::UserRole + 1);
    }
    class_->setEnabled(!point);
    class_->setCurrentIndex(std::max(0, class_->findData(QString::fromStdString(e.classname))));
    if (!name_->hasFocus()) name_->setText(QString::fromStdString(e.targetname));
    const bool isEntity = e.isEntity();
    // What a class does is the class table's business (core/EntityClass.h): a func_hinge has no recorded states but
    // does run a script, while water and detail have neither.
    const EntityClass* cls = entityClass(e.classname);
    const bool scriptable = !cls || cls->scriptable;
    for (QWidget* w : std::initializer_list<QWidget*>{start_, preset_, script_}) w->setEnabled(isEntity && scriptable);
    tabs_->setTabVisible(tabs_->indexOf(animationPage_), e.hasStates() && !point);
    tabs_->setTabVisible(tabs_->indexOf(physicsPage_), !point);
    tabs_->setTabVisible(tabs_->indexOf(flagsPage_), !point);
    tabs_->setTabVisible(tabs_->indexOf(scriptsPage_), scriptable);
    refreshClassTab(e);
    physics_->setChecked(e.physics);
    collides_->setChecked(in->collides);
    doubleSided_->setChecked(in->doubleSided);
    mass_->setValue(e.mass);
    friction_->setValue(e.friction);
    bounce_->setValue(e.bounce);
    for (QWidget* w : std::initializer_list<QWidget*>{mass_, friction_, bounce_}) w->setEnabled(e.physics);

    refreshTargets();
    refreshSources();
    start_->clear();
    states_->blockSignals(true);
    const QString currentState = states_->currentItem() ? states_->currentItem()->text() : QString();
    states_->clear();
    static const std::vector<AnimState> kNoStates;
    const std::vector<AnimState>& states = def ? def->states : kNoStates;
    for (const AnimState& s : states) {
        const QString n = QString::fromStdString(s.name);
        start_->addItem(n);
        states_->addItem(n);
        if (n == currentState) states_->setCurrentRow(states_->count() - 1);
    }
    states_->blockSignals(false);
    const bool sel = states_->currentRow() >= 0;
    goTo_->setEnabled(sel);
    rename_->setEnabled(sel);
    remove_->setEnabled(sel);
    start_->setCurrentText(QString::fromStdString(e.startState));
    if (e.startState.empty()) start_->setCurrentIndex(0);
    const bool open = doc_->state.editing != kNone && doc_->state.instances[doc_->state.editing].def == in->def;
    record_->setEnabled(open);
    record_->setToolTip(open ? QStringLiteral("Saves the geometry of the open component as a state")
                             : QStringLiteral("Open the component first: double-click it in the model"));
    fillPresets();
    if (point || (isEntity && !e.hasStates()))
        message_->clear();
    else if (isEntity && states.size() < 2)
        message_->setText(open ? QStringLiteral("Press F5 to save this state, move or rotate the geometry, press F5 again.")
                               : QStringLiteral("It needs two states to move: double-click the component, press F5, move or rotate the geometry, press F5 again."));
    else if (message_->text().startsWith(QStringLiteral("Press F5")) || message_->text().startsWith(QStringLiteral("It needs")))
        message_->setText(QStringLiteral("Ready: try it in Game Mode (Ctrl+G)."));
    if (!script_->hasFocus() && script_->toPlainText().toStdString() != e.script) script_->setPlainText(QString::fromStdString(e.script));
    updating_ = false;
}

QStringList EntityProperties::otherNames() {
    QStringList names;
    for (Id i = 0; i < (Id)doc_->state.instances.size(); ++i) {
        const Instance& o = doc_->state.instances[i];
        const QString n = QString::fromStdString(o.entity.targetname);
        if (i != inst_ && o.alive && !n.isEmpty() && !names.contains(n)) names << n;
    }
    names.sort();
    return names;
}

void EntityProperties::addTarget(const std::string& name, double delay) {
    edit("Add Target", [&](EntityProps& e) { e.targets.push_back({name, std::max(delay, 0.0)}); });
}

void EntityProperties::setTarget(int row, const std::string& name, double delay) {
    Instance* in = instance();
    if (!in || row < 0 || row >= (int)in->entity.targets.size()) return;
    const EntityTarget next{name, std::max(delay, 0.0)};
    if (in->entity.targets[row] == next) return;
    edit("Edit Target", [&](EntityProps& e) { e.targets[row] = next; });
}

void EntityProperties::removeTarget(int row) {
    Instance* in = instance();
    if (!in || row < 0 || row >= (int)in->entity.targets.size()) return;
    edit("Remove Target", [&](EntityProps& e) { e.targets.erase(e.targets.begin() + row); });
}

std::vector<Id> EntityProperties::sources() {
    std::vector<Id> out;
    Instance* in = instance();
    if (!in || in->entity.targetname.empty()) return out;
    for (Id i = 0; i < (Id)doc_->state.instances.size(); ++i) {
        const Instance& o = doc_->state.instances[i];
        if (i == inst_ || !o.alive) continue;
        for (const EntityTarget& t : o.entity.targets)
            if (t.name == in->entity.targetname) {
                out.push_back(i);
                break;
            }
    }
    return out;
}

void EntityProperties::addSource(Id source) {
    Instance* in = instance();
    if (!in || source < 0 || source >= (Id)doc_->state.instances.size() || source == inst_) return;
    doc_->beginOp("Add Source");
    // A source refers to this one by name, so it needs one.
    if (instance()->entity.targetname.empty()) {
        std::set<std::string> taken;
        for (const Instance& o : doc_->state.instances) taken.insert(o.entity.targetname);
        std::string base = instance()->entity.classname.empty() ? std::string("entity") : instance()->entity.classname;
        std::string name;
        for (int k = 1; name.empty() || taken.count(name); ++k) name = base + std::to_string(k);
        instance()->entity.targetname = name;
    }
    EntityProps& from = doc_->state.instances[source].entity;
    bool has = false;
    for (const EntityTarget& t : from.targets) has = has || t.name == instance()->entity.targetname;
    if (!has) from.targets.push_back({instance()->entity.targetname, 0});
    doc_->commitOp();
}

void EntityProperties::removeSource(Id source) {
    Instance* in = instance();
    if (!in || source < 0 || source >= (Id)doc_->state.instances.size()) return;
    const std::string name = in->entity.targetname;
    doc_->beginOp("Remove Source");
    std::erase_if(doc_->state.instances[source].entity.targets, [&](const EntityTarget& t) { return t.name == name; });
    doc_->commitOp();
}

int EntityProperties::targetRows() const { return targets_->rowCount(); }
int EntityProperties::sourceRows() const { return sources_->rowCount(); }

void EntityProperties::refreshTargets() {
    Instance* in = instance();
    // Not under the cursor of someone typing in it.
    QWidget* focus = focusWidget();
    if (focus && targets_->isAncestorOf(focus) && in && targets_->rowCount() == (int)in->entity.targets.size()) return;
    targets_->setRowCount(0);
    if (!in) return;
    const QStringList names = otherNames();
    for (int r = 0; r < (int)in->entity.targets.size(); ++r) {
        const EntityTarget& t = in->entity.targets[r];
        targets_->insertRow(r);
        auto* name = new QComboBox(targets_);
        name->setEditable(true);
        name->setInsertPolicy(QComboBox::NoInsert);
        name->addItems(names);
        name->setCurrentText(QString::fromStdString(t.name));
        auto* delay = new QDoubleSpinBox(targets_);
        delay->setRange(0, 3600);
        delay->setDecimals(2);
        delay->setSingleStep(0.25);
        delay->setSuffix(QStringLiteral(" s"));
        delay->setKeyboardTracking(false);
        delay->setValue(t.delay);
        auto* remove = new QToolButton(targets_);
        remove->setText(QStringLiteral("✕"));
        remove->setToolTip(QStringLiteral("Remove this target"));
        targets_->setCellWidget(r, 0, name);
        targets_->setCellWidget(r, 1, delay);
        targets_->setCellWidget(r, 2, remove);
        auto commit = [this, r, name, delay] { setTarget(r, name->currentText().trimmed().toStdString(), delay->value()); };
        connect(name, &QComboBox::activated, this, commit);
        connect(name->lineEdit(), &QLineEdit::editingFinished, this, commit);
        connect(delay, &QDoubleSpinBox::valueChanged, this, commit);
        // Later: the table is rebuilt by what this does.
        connect(remove, &QToolButton::clicked, this, [this, r] { QTimer::singleShot(0, this, [this, r] { removeTarget(r); }); });
    }
    tabs_->setTabText(tabs_->indexOf(targetsPage_), in->entity.targets.empty() ? QStringLiteral("Targets") : QStringLiteral("Targets (%1)").arg(in->entity.targets.size()));
}

void EntityProperties::refreshSources() {
    Instance* in = instance();
    sources_->setRowCount(0);
    addSource_->clear();
    if (!in) return;
    auto label = [&](Id i) {
        return QString::fromStdString(instanceName(doc_->state, i));
    };
    const std::vector<Id> list = sources();
    for (Id s : list) {
        const Instance& o = doc_->state.instances[s];
        for (const EntityTarget& t : o.entity.targets) {
            if (t.name != in->entity.targetname) continue;
            const int r = sources_->rowCount();
            sources_->insertRow(r);
            sources_->setItem(r, 0, new QTableWidgetItem(label(s)));
            sources_->setItem(r, 1, new QTableWidgetItem(QString::fromStdString(o.entity.classname)));
            sources_->setItem(r, 2, new QTableWidgetItem(QStringLiteral("%1 s").arg(t.delay)));
            auto* remove = new QToolButton(sources_);
            remove->setText(QStringLiteral("✕"));
            remove->setToolTip(QStringLiteral("This one no longer fires it"));
            sources_->setCellWidget(r, 3, remove);
            connect(remove, &QToolButton::clicked, this, [this, s] { QTimer::singleShot(0, this, [this, s] { removeSource(s); }); });
        }
    }
    for (Id i = 0; i < (Id)doc_->state.instances.size(); ++i) {
        const Instance& o = doc_->state.instances[i];
        if (i != inst_ && o.alive && o.entity.isEntity() && std::find(list.begin(), list.end(), i) == list.end())
            addSource_->addItem(QStringLiteral("%1 (%2)").arg(label(i), QString::fromStdString(o.entity.classname)), i);
    }
    sourcesHint_->setText(list.empty() ? QStringLiteral("Nothing fires this entity. Add a source to have, say, a button fire it; it then needs a name, which is given if missing.")
                                       : QStringLiteral("These fire this entity; it no longer reacts to touch or a press of its own unless it is a button."));
    tabs_->setTabText(tabs_->indexOf(sourcesPage_), list.empty() ? QStringLiteral("Sources") : QStringLiteral("Sources (%1)").arg(list.size()));
}

void EntityProperties::closeEvent(QCloseEvent* e) {
    applyScript();
    applyShader();
    QWidget::closeEvent(e);
}

} // namespace forma
