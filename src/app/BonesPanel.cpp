// SPDX-License-Identifier: GPL-3.0-or-later
#include "BonesPanel.h"
#include "Viewport.h"
#include "core/Components.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <cmath>
#include <map>

namespace forma {

namespace {
QDoubleSpinBox* coord(QWidget* parent) {
    auto* s = new QDoubleSpinBox(parent);
    s->setRange(-1e6, 1e6);
    s->setDecimals(3);
    s->setSingleStep(0.01);
    s->setSuffix(QStringLiteral(" m"));
    return s;
}
} // namespace

BonesPanel::BonesPanel(Document* doc, Viewport* vp, QWidget* parent) : QWidget(parent), doc_(doc), vp_(vp) {
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(4, 4, 4, 4);

    tree_ = new QTreeWidget(this);
    tree_->setHeaderLabels({QStringLiteral("Bone"), QStringLiteral("Parts")});
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree_->setMinimumHeight(140);
    lay->addWidget(tree_, 1);

    auto* row = new QHBoxLayout;
    add_ = new QPushButton(QStringLiteral("Add Bone"), this);
    add_->setToolTip(QStringLiteral("A new bone: round the selection, or on from the picked bone's tail"));
    remove_ = new QPushButton(QStringLiteral("Remove"), this);
    avatar_ = new QPushButton(QStringLiteral("Avatar Bones"), this);
    avatar_->setToolTip(QStringLiteral("A whole humanoid skeleton, sized to the model: hips, spine, chest, neck, head, arms, hands with five fingers of three segments (thumb.01.L ... little.03.R), legs, feet, toes; named as Spatia knows them"));
    row->addWidget(add_);
    row->addWidget(remove_);
    lay->addLayout(row);
    lay->addWidget(avatar_);

    auto* form = new QFormLayout;
    name_ = new QLineEdit(this);
    form->addRow(QStringLiteral("Name"), name_);
    parent_ = new QComboBox(this);
    form->addRow(QStringLiteral("Parent"), parent_);
    auto xyz = [&](QDoubleSpinBox* (&box)[3]) {
        auto* w = new QWidget(this);
        auto* h = new QHBoxLayout(w);
        h->setContentsMargins(0, 0, 0, 0);
        for (auto*& b : box) h->addWidget(b = coord(w));
        return w;
    };
    form->addRow(QStringLiteral("Head"), xyz(head_));
    form->addRow(QStringLiteral("Tail"), xyz(tail_));
    roll_ = new QDoubleSpinBox(this);
    roll_->setRange(-180, 180);
    roll_->setSuffix(QStringLiteral("°"));
    form->addRow(QStringLiteral("Roll"), roll_);
    swings_ = new QCheckBox(QStringLiteral("Swings (a tail, ears, hair: physics in Spatia)"), this);
    form->addRow(swings_);
    auto unit = [&](double lo, double hi) {
        auto* s = new QDoubleSpinBox(this);
        s->setRange(lo, hi), s->setDecimals(2), s->setSingleStep(0.05);
        return s;
    };
    stiffness_ = unit(0, 1), damping_ = unit(0, 1), gravity_ = unit(-1, 1);
    stiffness_->setToolTip(QStringLiteral("0 limp .. 1 stiff: how hard it springs back to where it rests"));
    damping_->setToolTip(QStringLiteral("0 bouncy .. 1 dead: how soon it stops swinging"));
    gravity_->setToolTip(QStringLiteral("How much it hangs (negative: it floats up)"));
    form->addRow(QStringLiteral("Stiffness"), stiffness_);
    form->addRow(QStringLiteral("Damping"), damping_);
    form->addRow(QStringLiteral("Gravity"), gravity_);
    lay->addLayout(form);

    auto* row2 = new QHBoxLayout;
    bind_ = new QPushButton(QStringLiteral("Bind Selection"), this);
    bind_->setToolTip(QStringLiteral("The selected components follow the picked bone as rigid parts"));
    unbind_ = new QPushButton(QStringLiteral("Unbind"), this);
    weights_ = new QPushButton(QStringLiteral("Auto Weights"), this);
    weights_->setToolTip(QStringLiteral("Every loose vertex follows its nearest bone"));
    row2->addWidget(bind_);
    row2->addWidget(unbind_);
    row2->addWidget(weights_);
    lay->addLayout(row2);

    auto* row3 = new QHBoxLayout;
    row3->addWidget(new QLabel(QStringLiteral("Try pose"), this));
    pose_ = new QSlider(Qt::Horizontal, this);
    pose_->setRange(-90, 90);
    pose_->setToolTip(QStringLiteral("Drag to turn the picked bone; it springs back on release"));
    row3->addWidget(pose_, 1);
    lay->addLayout(row3);
    show_ = new QCheckBox(QStringLiteral("Show bones in the view"), this);
    show_->setChecked(vp_ ? vp_->showBones() : true);
    lay->addWidget(show_);
    info_ = new QLabel(this);
    info_->setWordWrap(true);
    lay->addWidget(info_);

    connect(tree_, &QTreeWidget::currentItemChanged, this, [this] {
        if (!updating_) showBone();
    });
    connect(add_, &QPushButton::clicked, this, &BonesPanel::addBone);
    connect(remove_, &QPushButton::clicked, this, &BonesPanel::removeBone);
    connect(avatar_, &QPushButton::clicked, this, &BonesPanel::addAvatarBones);
    connect(bind_, &QPushButton::clicked, this, [this] { bindSelection(true); });
    connect(unbind_, &QPushButton::clicked, this, [this] { bindSelection(false); });
    connect(weights_, &QPushButton::clicked, this, &BonesPanel::autoWeights);
    connect(name_, &QLineEdit::editingFinished, this, &BonesPanel::edited);
    connect(parent_, qOverload<int>(&QComboBox::activated), this, [this](int) { edited(); });
    for (auto* b : head_) connect(b, &QDoubleSpinBox::editingFinished, this, &BonesPanel::edited);
    for (auto* b : tail_) connect(b, &QDoubleSpinBox::editingFinished, this, &BonesPanel::edited);
    connect(roll_, &QDoubleSpinBox::editingFinished, this, &BonesPanel::edited);
    connect(swings_, &QCheckBox::toggled, this, [this](bool) { edited(); });
    for (auto* b : {stiffness_, damping_, gravity_}) connect(b, &QDoubleSpinBox::editingFinished, this, &BonesPanel::edited);
    if (vp_)
        connect(vp_, &Viewport::boneChosen, this, [this](Id b) {
            rebuild();
            for (QTreeWidgetItemIterator it(tree_); *it; ++it)
                if ((*it)->data(0, Qt::UserRole).toInt() == b) tree_->setCurrentItem(*it);
            if (b == kNone) tree_->setCurrentItem(nullptr);
        });
    connect(show_, &QCheckBox::toggled, this, [this](bool on) {
        if (vp_) vp_->setShowBones(on);
    });
    connect(pose_, &QSlider::sliderPressed, this, [this] {
        if (currentBone() == kNone || doc_->posing()) return;   // (Pose Mode poses for good: Rotate)
        poseBase_ = doc_->state;
        posing_ = true;
    });
    connect(pose_, &QSlider::valueChanged, this, &BonesPanel::posePreview);
    connect(pose_, &QSlider::sliderReleased, this, [this] {
        if (posing_) {
            doc_->state = poseBase_;
            posing_ = false;
            doc_->mesh().markGeometryMoved();
            doc_->notifyChanged();
        }
        QSignalBlocker b(pose_);
        pose_->setValue(0);
        if (vp_) vp_->update();
    });
    refresh();
}

Id BonesPanel::currentBone() const {
    QTreeWidgetItem* it = tree_->currentItem();
    if (!it) return kNone;
    const Id b = it->data(0, Qt::UserRole).toInt();
    const Skeleton& sk = doc_->state.skeleton;
    return b >= 0 && b < (Id)sk.bones.size() && sk.bones[b].alive ? b : kNone;
}

void BonesPanel::refresh() {
    if (posing_) return; // (our own pose preview: nothing to rebuild)
    rebuild();
}

void BonesPanel::rebuild() {
    // (the bone picked: the view's, when it has one, a tool may have picked it; else the list's)
    const Id keep = vp_ && vp_->activeBone() != kNone ? vp_->activeBone() : currentBone();
    updating_ = true;
    tree_->clear();
    const Skeleton& sk = doc_->state.skeleton;
    std::map<Id, int> parts;
    for (const BoneBinding& x : sk.bindings)
        if (x.instance >= 0 && x.instance < (Id)doc_->state.instances.size() && doc_->state.instances[x.instance].alive) ++parts[x.bone];
    std::map<Id, int> verts;
    for (const VertexWeights& w : sk.weights)
        for (int k = 0; k < 4; ++k)
            if (w.bone[k] != kNone) ++verts[w.bone[k]];
    std::map<Id, QTreeWidgetItem*> items;
    QTreeWidgetItem* current = nullptr;
    for (Id b : sk.order()) {
        const Bone& bn = sk.bones[b];
        auto pit = items.find(bn.parent);
        auto* it = pit != items.end() ? new QTreeWidgetItem(pit->second) : new QTreeWidgetItem(tree_);
        it->setText(0, QString::fromStdString(bn.name));
        QString p;
        if (parts[b]) p += QStringLiteral("%1 part%2").arg(parts[b]).arg(parts[b] == 1 ? "" : "s");
        if (verts[b]) p += (p.isEmpty() ? QString() : QStringLiteral(", ")) + QStringLiteral("%1 v").arg(verts[b]);
        it->setText(1, p);
        it->setData(0, Qt::UserRole, b);
        items[b] = it;
        if (b == keep) current = it;
    }
    tree_->expandAll();
    if (current) tree_->setCurrentItem(current);
    updating_ = false;
    showBone();
}

void BonesPanel::showBone() {
    const Id b = currentBone();
    const Skeleton& sk = doc_->state.skeleton;
    updating_ = true;
    parent_->clear();
    parent_->addItem(QStringLiteral("(none)"), -1);
    for (Id i = 0; i < (Id)sk.bones.size(); ++i)
        if (sk.bones[i].alive && i != b) parent_->addItem(QString::fromStdString(sk.bones[i].name), i);
    const bool on = b != kNone;
    for (QWidget* w : std::initializer_list<QWidget*>{name_, parent_, roll_, remove_, bind_, pose_, swings_}) w->setEnabled(on);
    for (auto* x : head_) x->setEnabled(on);
    for (auto* x : tail_) x->setEnabled(on);
    for (auto* x : {stiffness_, damping_, gravity_}) x->setEnabled(on && b != kNone && sk.bones[b].physics);
    unbind_->setEnabled(!doc_->selection.instances.empty());
    weights_->setEnabled(!sk.empty());
    if (on) {
        const Bone& bn = sk.bones[b];
        name_->setText(QString::fromStdString(bn.name));
        parent_->setCurrentIndex(std::max(0, parent_->findData(bn.parent)));
        for (int k = 0; k < 3; ++k) head_[k]->setValue(bn.head[k]), tail_[k]->setValue(bn.tail[k]);
        roll_->setValue(bn.roll * 180.0 / M_PI);
        swings_->setChecked(bn.physics);
        stiffness_->setValue(bn.stiffness), damping_->setValue(bn.damping), gravity_->setValue(bn.gravity);
    } else {
        name_->clear();
    }
    int alive = 0;
    for (const Bone& x : sk.bones) alive += x.alive;
    info_->setText(alive ? QStringLiteral("%1 bone%2, %3 bound part%4, %5 weighted vertices")
                               .arg(alive).arg(alive == 1 ? "" : "s").arg(sk.bindings.size()).arg(sk.bindings.size() == 1 ? "" : "s")
                               .arg(sk.weights.size())
                         : QStringLiteral("No bones yet. \"Avatar Bones\" sets up a whole humanoid (hands with five fingers each), named as Spatia knows them."));
    updating_ = false;
    if (vp_) vp_->setActiveBone(b);
}

void BonesPanel::selectionChanged() {
    if (!updating_) showBone();
}

void BonesPanel::addBone() {
    Skeleton& sk = doc_->state.skeleton;
    Bone b;
    const Id from = currentBone();
    if (from != kNone) { // on from the picked bone, as long as it
        const Bone& p = sk.bones[from];
        b.parent = from;
        b.head = p.tail;
        b.tail = p.tail + (p.tail - p.head);
        b.name = p.name;
    } else { // up through the middle of what is selected (or the model, or a metre at the origin)
        Vec3 mn, mx;
        bool any = false;
        for (Id i : doc_->selection.instances) {
            Vec3 a, c;
            if (instanceBounds(doc_->state, i, a, c)) {
                if (!any) mn = a, mx = c, any = true;
                for (int k = 0; k < 3; ++k) mn[k] = std::min(mn[k], a[k]), mx[k] = std::max(mx[k], c[k]);
            }
        }
        if (!any) modelBounds(doc_->state, mn, mx, any);
        if (!any) mn = Vec3(0, 0, 0), mx = Vec3(0, 0, 1);
        b.head = Vec3((mn.x + mx.x) / 2, (mn.y + mx.y) / 2, mn.z);
        b.tail = Vec3(b.head.x, b.head.y, std::max(mx.z, mn.z + 0.05));
        b.name = "bone";
    }
    doc_->beginOp("Add Bone");
    const Id id = sk.add(b);
    doc_->commitOp();
    doc_->notifyChanged();
    rebuild();
    for (QTreeWidgetItemIterator it(tree_); *it; ++it)
        if ((*it)->data(0, Qt::UserRole).toInt() == id) tree_->setCurrentItem(*it);
}

void BonesPanel::removeBone() {
    const Id b = currentBone();
    if (b == kNone) return;
    doc_->beginOp("Remove Bone");
    doc_->state.skeleton.remove(b);
    doc_->commitOp();
    doc_->notifyChanged();
    rebuild();
}

void BonesPanel::addAvatarBones() {
    // Where the head and hands are: components named so (head, hand.L / left hand ...), else a person 1.7 m tall
    ModelState& st = doc_->state;
    auto centreOf = [&](const char* const* names, Vec3& c, Id& inst) {
        for (Id i = 0; i < (Id)st.instances.size(); ++i) {
            const Instance& in = st.instances[i];
            if (!in.alive || in.parent != kNone || in.def < 0 || in.def >= (Id)st.defs.size()) continue;
            QString n = QString::fromStdString(st.defs[in.def].name).toLower();
            for (const char* const* k = names; *k; ++k)
                if (n == QLatin1String(*k)) {
                    Vec3 a, b;
                    if (!instanceBounds(st, i, a, b)) continue;
                    c = (a + b) * 0.5;
                    inst = i;
                    return true;
                }
        }
        return false;
    };
    static const char* headNames[] = {"head", nullptr};
    static const char* leftNames[] = {"hand.l", "hand_l", "left hand", "lefthand", "hand l", nullptr};
    static const char* rightNames[] = {"hand.r", "hand_r", "right hand", "righthand", "hand r", nullptr};
    Vec3 head(0, 0, 1.6), left(-0.25, 0.3, 1.2), right(0.25, 0.3, 1.2);
    Id headInst = kNone, leftInst = kNone, rightInst = kNone;
    centreOf(headNames, head, headInst);
    centreOf(leftNames, left, leftInst);
    centreOf(rightNames, right, rightInst);
    // the whole humanoid (fingers too), sized and stood on what the model is: its height, its feet, its middle
    Vec3 mn, mx;
    bool any = false;
    modelBounds(st, mn, mx, any);
    Vec3 base(0, 0, 0);
    double height = 1.75;
    if (any && mx.z - mn.z > 0.5 && mx.z - mn.z < 4) base = Vec3((mn.x + mx.x) / 2, (mn.y + mx.y) / 2, mn.z), height = mx.z - mn.z;
    doc_->beginOp("Avatar Bones");
    Skeleton& sk = st.skeleton;
    humanoid::addHumanoid(sk, base, height);
    // the components named head / hand.L / hand.R: bound to their bones
    for (const auto& [name, inst] : {std::pair<const char*, Id>{humanoid::kHead, headInst}, {humanoid::kHandL, leftInst}, {humanoid::kHandR, rightInst}}) {
        const Id b = sk.find(name);
        if (inst != kNone && b != kNone && sk.boneOf(inst) == kNone) sk.bind(inst, b);
    }
    (void)head, (void)left, (void)right;
    doc_->commitOp();
    doc_->notifyChanged();
    rebuild();
}

void BonesPanel::bindSelection(bool bind) {
    const Id b = currentBone();
    if (bind && b == kNone) return;
    if (doc_->selection.instances.empty()) return;
    doc_->beginOp(bind ? "Bind to Bone" : "Unbind");
    for (Id i : doc_->selection.instances) doc_->state.skeleton.bind(i, bind ? b : kNone);
    doc_->commitOp();
    doc_->notifyChanged();
    rebuild();
}

void BonesPanel::autoWeights() {
    doc_->beginOp("Auto Weights");
    doc_->state.skeleton.autoWeights(doc_->state.mesh);
    doc_->commitOp();
    doc_->notifyChanged();
    rebuild();
}

void BonesPanel::edited() {
    if (updating_) return;
    const Id b = currentBone();
    if (b == kNone) return;
    Skeleton& sk = doc_->state.skeleton;
    Bone nb = sk.bones[b];
    const std::string name = name_->text().trimmed().toStdString();
    if (!name.empty() && name != nb.name && sk.find(name) == kNone) nb.name = name;
    Id p = parent_->currentData().toInt();
    for (Id up = p; up != kNone && up >= 0 && up < (Id)sk.bones.size(); up = sk.bones[up].parent)
        if (up == b) { p = nb.parent; break; } // (no bone may hang from its own child)
    nb.parent = p;
    for (int k = 0; k < 3; ++k) nb.head[k] = head_[k]->value(), nb.tail[k] = tail_[k]->value();
    nb.roll = roll_->value() * M_PI / 180.0;
    nb.physics = swings_->isChecked();
    nb.stiffness = stiffness_->value(), nb.damping = damping_->value(), nb.gravity = gravity_->value();
    const Bone& ob = sk.bones[b];
    if (nb.name == ob.name && nb.parent == ob.parent && nb.roll == ob.roll && nb.head.nearlyEquals(ob.head, 1e-9) &&
        nb.tail.nearlyEquals(ob.tail, 1e-9) && nb.physics == ob.physics && nb.stiffness == ob.stiffness && nb.damping == ob.damping &&
        nb.gravity == ob.gravity)
        return;
    doc_->beginOp("Edit Bone");
    sk.bones[b] = nb;
    doc_->commitOp();
    doc_->notifyChanged();
    rebuild();
}

void BonesPanel::posePreview(int degrees) {
    if (!posing_) return;
    const Id b = currentBone();
    if (b == kNone) return;
    ModelState& st = doc_->state;
    st = poseBase_;
    const Skeleton& sk = st.skeleton;
    std::vector<BonePose> pose(sk.bones.size());
    pose[b].axis = Vec3(1, 0, 0); // (about the bone's own X: a bend)
    pose[b].angle = degrees * M_PI / 180.0;
    const std::vector<Mat4> m = sk.posed(pose);
    for (const BoneBinding& x : sk.bindings)
        if (x.instance >= 0 && x.instance < (Id)st.instances.size() && x.bone >= 0 && x.bone < (Id)m.size())
            st.instances[x.instance].xf = m[x.bone] * st.instances[x.instance].xf;
    for (const VertexWeights& w : sk.weights) {
        if (w.vertex < 0 || w.vertex >= (Id)st.mesh.vertices.size()) continue;
        const Vec3 p0 = poseBase_.mesh.vertices[w.vertex].p;
        Vec3 p;
        float sum = 0;
        for (int k = 0; k < 4; ++k)
            if (w.bone[k] >= 0 && w.bone[k] < (Id)m.size() && w.weight[k] > 0)
                p = p + m[w.bone[k]].transformPoint(p0) * w.weight[k], sum += w.weight[k];
        if (sum > 0) st.mesh.vertices[w.vertex].p = p / sum;
    }
    st.mesh.markGeometryMoved();
    if (vp_) vp_->update();
}

} // namespace forma
