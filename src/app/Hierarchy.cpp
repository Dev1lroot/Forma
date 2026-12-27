// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Hierarchy.h"

#include "Icons.h"
#include "Tool.h"
#include "Viewport.h"
#include "core/Components.h"
#include "core/EntityClass.h"
#include "core/Solids.h"

#include <QAction>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QTimer>
#include <QBrush>
#include <QColor>
#include <QEvent>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QSet>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <functional>
#include <map>

namespace forma {

namespace {
enum Role { KindRole = Qt::UserRole, IdRole, PathRole, KeyRole, SkelRole };
// SkelRole (bone and Skeleton rows): whose skeleton, the component definition's (-1: the model's own). Their
// PathRole is the level the skeleton is edited at: the instances down to (and with) the component holding it.
enum Kind { GeometryKind, InstanceKind, ObjectKind, SkeletonKind, BoneKind };
enum Column { NameCol, ShowCol, LockCol };

// The tree: rows dragged onto rows restructure the model (HierarchyPanel::drop); Qt itself moves no row, the
// tree is rebuilt from the model after.
class HierarchyTree : public QTreeWidget {
public:
    HierarchyTree(HierarchyPanel* panel, QWidget* parent) : QTreeWidget(parent), panel_(panel) {
        setDragEnabled(true);
        setAcceptDrops(true);
        setDropIndicatorShown(true);
        setDragDropMode(QAbstractItemView::InternalMove);
        setDefaultDropAction(Qt::MoveAction);
    }

protected:
    QList<HierarchyPanel::RowRef> dragged() const {
        QList<HierarchyPanel::RowRef> out;
        for (QTreeWidgetItem* it : selectedItems()) out << HierarchyPanel::refOf(it);
        return out;
    }
    void dragMoveEvent(QDragMoveEvent* e) override {
        QTreeWidget::dragMoveEvent(e);   // (works out where it would go: on a row, above, below)
        if (e->source() != this) return e->ignore();
        QTreeWidgetItem* t = itemAt(e->position().toPoint());
        const HierarchyPanel::RowRef target = t ? HierarchyPanel::refOf(t) : HierarchyPanel::RowRef();
        if (panel_->drop(dragged(), t ? &target : nullptr, int(dropIndicatorPosition()), false)) e->acceptProposedAction();
        else e->ignore();
    }
    void dropEvent(QDropEvent* e) override {
        QTreeWidgetItem* t = itemAt(e->position().toPoint());
        const QList<HierarchyPanel::RowRef> rows = dragged();
        const bool hasTarget = t != nullptr;
        const HierarchyPanel::RowRef target = t ? HierarchyPanel::refOf(t) : HierarchyPanel::RowRef();
        const int pos = int(dropIndicatorPosition());
        e->setDropAction(Qt::IgnoreAction);
        e->accept();
        // (after the drag is over: the tree is rebuilt)
        QTimer::singleShot(0, panel_, [p = panel_, rows, hasTarget, target, pos] { p->drop(rows, hasTarget ? &target : nullptr, pos, true); });
    }

private:
    HierarchyPanel* panel_;
};

QString instanceLabel(const ModelState& st, Id i) {
    const Instance& I = st.instances[i];
    QString s = QString::fromStdString(instanceName(st, i));
    QStringList tags;
    if (I.entity.isEntity()) tags << QString::fromStdString(I.entity.classname);
    if (I.entity.physics) tags << QStringLiteral("physics");
    if (hasDefinition(st, i) && !st.defs[I.def].prefab.empty()) tags << QStringLiteral("prefab");
    if (!tags.isEmpty()) s += QStringLiteral("  [%1]").arg(tags.join(QStringLiteral(", ")));
    return s;
}
} // namespace

HierarchyPanel::HierarchyPanel(Document* doc, Viewport* vp, QAction* ungroup, QAction* erase, QAction* properties, QWidget* parent)
    : QWidget(parent), doc_(doc), vp_(vp), ungroup_(ungroup), erase_(erase), properties_(properties) {
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(4, 4, 4, 4);
    lay->setSpacing(4);
    search_ = new QLineEdit(this);
    search_->setPlaceholderText(QStringLiteral("Search…"));
    search_->setClearButtonEnabled(true);
    lay->addWidget(search_);
    tree_ = new HierarchyTree(this, this);
    tree_->setColumnCount(3);
    tree_->setHeaderLabels({QStringLiteral("Name"), QStringLiteral("Show"), QStringLiteral("Lock")});
    tree_->headerItem()->setToolTip(LockCol, QStringLiteral("Locked: still shown, but selecting passes it by"));
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(NameCol, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(ShowCol, QHeaderView::ResizeToContents);
    tree_->header()->setSectionResizeMode(LockCol, QHeaderView::ResizeToContents);
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree_->setEditTriggers(QAbstractItemView::EditKeyPressed);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    tree_->setExpandsOnDoubleClick(false);
    tree_->installEventFilter(this);
    lay->addWidget(tree_, 1);
    auto* row = new QHBoxLayout();
    row->setSpacing(3);
    group_ = new QPushButton(QStringLiteral("Group"), this);
    group_->setToolTip(QStringLiteral("Put the selected things into a new group, which is a namespace for the names inside it"));
    auto* ungroupBtn = new QPushButton(QStringLiteral("Ungroup"), this);
    ungroupBtn->setToolTip(QStringLiteral("Take the selected group or component apart"));
    auto* propsBtn = new QPushButton(QStringLiteral("Properties"), this);
    row->addWidget(group_);
    row->addWidget(ungroupBtn);
    row->addWidget(propsBtn);
    lay->addLayout(row);

    connect(search_, &QLineEdit::textChanged, this, [this] { applyFilter(); });
    connect(tree_, &QTreeWidget::itemSelectionChanged, this, [this] { treeSelectionChanged(); });
    connect(tree_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* it, int c) { itemChanged(it, c); });
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it, int) { itemDoubleClicked(it); });
    connect(tree_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& p) { contextMenu(p); });
    connect(group_, &QPushButton::clicked, this, [this] { groupSelection(); });
    connect(ungroupBtn, &QPushButton::clicked, ungroup_, &QAction::trigger);
    connect(propsBtn, &QPushButton::clicked, properties_, &QAction::trigger);
    refresh();
}

QString HierarchyPanel::structure() const {
    // All a row shows. Unchanged, the tree stays as it is, expanded parts and all.
    const ModelState& st = doc_->state;
    QString s = QStringLiteral("%1,%2;").arg(st.mesh.aliveFaceCount()).arg(st.mesh.aliveEdgeCount());
    for (Id i = 0; i < (Id)st.instances.size(); ++i) {
        const Instance& I = st.instances[i];
        if (I.alive)
            s += QStringLiteral("%1:%2:%3:%4:%5:%6:%7;").arg(i).arg(I.def).arg(I.parent).arg(I.hidden).arg(instanceLabel(st, i))
                     .arg(I.def >= 0 && I.def < (Id)st.defs.size() && isSolidCached(st.defs[I.def].mesh)).arg(I.locked);
    }
    for (Id i = 0; i < (Id)st.objects.size(); ++i) {
        const SceneObject& o = st.objects[i];
        if (o.alive) s += QStringLiteral("o%1:%2:%3:%4;").arg(i).arg(QString::fromStdString(o.name)).arg(o.hidden).arg(o.locked);
    }
    auto bonesOf = [&](const Skeleton& sk, int def) {
        for (Id b = 0; b < (Id)sk.bones.size(); ++b)
            if (sk.bones[b].alive)
                s += QStringLiteral("b%1.%2:%3:%4:%5:%6;").arg(def).arg(b).arg(sk.bones[b].parent).arg(QString::fromStdString(sk.bones[b].name))
                         .arg(sk.bones[b].hidden).arg(sk.bones[b].locked);
    };
    bonesOf(st.skeleton, -1);
    for (Id d = 0; d < (Id)st.defs.size(); ++d) bonesOf(st.defs[d].skeleton, d);
    s += st.geometryLocked ? QStringLiteral("L") : QStringLiteral("U");
    bool anyVisible = false;
    for (const Face& f : st.mesh.faces) anyVisible = anyVisible || (f.alive && !f.hidden);
    for (const Edge& e : st.mesh.edges) anyVisible = anyVisible || (e.alive && !e.hidden);
    return s + (anyVisible ? QStringLiteral("v") : QStringLiteral("h"));
}

void HierarchyPanel::rebuild() {
    const ModelState& st = doc_->state;
    // Keep what was expanded; new groups start open.
    QSet<QString> collapsed;
    std::function<void(QTreeWidgetItem*)> note = [&](QTreeWidgetItem* it) {
        if (!it->isExpanded() && it->childCount() > 0) collapsed.insert(it->data(0, KeyRole).toString());
        for (int k = 0; k < it->childCount(); ++k) note(it->child(k));
    };
    for (int k = 0; k < tree_->topLevelItemCount(); ++k) note(tree_->topLevelItem(k));
    tree_->clear();

    std::map<Id, std::vector<Id>> kids;
    for (Id i = 0; i < (Id)st.instances.size(); ++i) {
        const Instance& I = st.instances[i];
        if (hasDefinition(st, i) || isPointInstance(st, i)) kids[I.parent].push_back(i);
    }
    auto fill = [](QTreeWidgetItem* it, const QString& name, bool visible, Kind kind, int id, const QString& key, const QList<int>& path,
                   bool locked = false) {
        it->setText(0, name);
        it->setFlags(it->flags() | Qt::ItemIsEditable | Qt::ItemIsUserCheckable);
        it->setCheckState(ShowCol, visible ? Qt::Checked : Qt::Unchecked);
        it->setCheckState(LockCol, locked ? Qt::Checked : Qt::Unchecked);
        if (locked) it->setForeground(NameCol, QBrush(QColor(128, 128, 128)));
        it->setData(0, KindRole, kind);
        it->setData(0, IdRole, id);
        it->setData(0, KeyRole, key);
        QVariantList p;
        for (int v : path) p << v;
        it->setData(0, PathRole, p);
    };
    // a skeleton: its bones as they hang from each other (the Bones panel edits the one picked)
    auto addSkeleton = [&](QTreeWidgetItem* parent, const Skeleton& sk, int def, const QList<int>& level, const QString& keyIn) {
        bool anyBone = false, allShown = true, allLocked = true;
        for (const Bone& b : sk.bones)
            if (b.alive) anyBone = true, allShown = allShown && !b.hidden, allLocked = allLocked && b.locked;
        if (!anyBone) return;
        const QString key = keyIn + QStringLiteral("/s");
        auto* root = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(tree_);
        fill(root, QStringLiteral("Skeleton"), allShown, SkeletonKind, -1, key, level, allLocked);
        root->setData(0, SkelRole, def);
        root->setFlags(root->flags() & ~Qt::ItemIsEditable);
        root->setIcon(0, Icons::get("bone"));
        if (def >= 0) root->setToolTip(0, QStringLiteral("This component's own bones: every copy of it has them"));
        std::map<Id, QTreeWidgetItem*> rows;
        for (Id b : sk.order()) {
            const Bone& bn = sk.bones[b];
            auto pit = rows.find(bn.parent);
            auto* it = new QTreeWidgetItem(pit != rows.end() ? pit->second : root);
            fill(it, QString::fromStdString(bn.name), !bn.hidden, BoneKind, b, key + QStringLiteral("/%1").arg(b), level, bn.locked);
            it->setData(0, SkelRole, def);
            rows[b] = it;
        }
        std::function<void(QTreeWidgetItem*)> open = [&](QTreeWidgetItem* it) {
            it->setExpanded(!collapsed.contains(it->data(0, KeyRole).toString()));
            for (int k = 0; k < it->childCount(); ++k) open(it->child(k));
        };
        open(root);
    };
    std::function<void(QTreeWidgetItem*, Id, QList<int>, QString, int)> addInst = [&](QTreeWidgetItem* parent, Id i, QList<int> path, QString key, int depth) {
        const Instance& I = st.instances[i];
        auto* it = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(tree_);
        key += QStringLiteral("/%1").arg(i);
        fill(it, instanceLabel(st, i), !I.hidden, InstanceKind, i, key, path, I.locked);
        if (isPointInstance(st, i)) {   // (no component: nothing in it, and nothing to be solid)
            it->setIcon(0, Icons::get(Icons::entityIconName(I.entity.classname)));
            if (const EntityClass* c = entityClass(I.entity.classname)) it->setToolTip(0, QString::fromStdString(c->summary));
            return;
        }
        // a solid: a box with its faces; anything else: a box's edges
        it->setIcon(0, Icons::get(isSolidCached(st.defs[I.def].mesh) ? "hier_solid" : "hier_wire"));
        if (isSolidCached(st.defs[I.def].mesh))
            it->setToolTip(0, QStringLiteral("Solid: its faces close up with no holes, so the Solid Tools work on it"));
        if (depth > 32) return;
        path << i;
        for (Id c : kids[I.def]) addInst(it, c, path, key, depth + 1);
        addSkeleton(it, st.defs[I.def].skeleton, I.def, path, key);
        it->setExpanded(!collapsed.contains(key));
    };
    if (st.mesh.aliveFaceCount() > 0 || st.mesh.aliveEdgeCount() > 0) {
        auto* g = new QTreeWidgetItem(tree_);
        bool visible = false;
        for (const Face& f : st.mesh.faces) visible = visible || (f.alive && !f.hidden);
        for (const Edge& e : st.mesh.edges) visible = visible || (e.alive && !e.hidden);
        fill(g, QStringLiteral("Geometry (%1 faces)").arg(st.mesh.aliveFaceCount()), visible, GeometryKind, -1, QStringLiteral("g"), {},
             st.geometryLocked);
        g->setFlags(g->flags() & ~Qt::ItemIsEditable);
        g->setIcon(0, Icons::get("hier_polygon"));
    }
    for (Id i : kids[kNone]) addInst(nullptr, i, {}, QString(), 0);
    for (Id i = 0; i < (Id)st.objects.size(); ++i) {
        const SceneObject& o = st.objects[i];
        if (!o.alive) continue;
        auto* it = new QTreeWidgetItem(tree_);
        fill(it, QString::fromStdString(o.name), !o.hidden, ObjectKind, i, QStringLiteral("o%1").arg(i), {}, o.locked);
        const ToolId tool = placeToolFor(o.kind);
        it->setIcon(0, Icons::get(Icons::toolIconName(tool)));
    }
    addSkeleton(nullptr, st.skeleton, -1, {}, QString());
    applyFilter();
}

void HierarchyPanel::applyFilter() {
    const QString text = search_->text().trimmed();
    std::function<bool(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* it) {
        bool show = text.isEmpty() || it->text(0).contains(text, Qt::CaseInsensitive);
        for (int k = 0; k < it->childCount(); ++k) show = walk(it->child(k)) || show;
        it->setHidden(!show);
        return show;
    };
    for (int k = 0; k < tree_->topLevelItemCount(); ++k) walk(tree_->topLevelItem(k));
}

void HierarchyPanel::syncSelection() {
    // The rows of what is selected, at the level being edited.
    QList<int> open;
    for (Id o : doc_->state.outerOpen) open << o;
    if (doc_->state.editing != kNone) open << doc_->state.editing;
    const Selection& s = doc_->selection;
    std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* it) {
        const int kind = it->data(0, KindRole).toInt(), id = it->data(0, IdRole).toInt();
        bool on = false;
        if (kind == ObjectKind) {
            on = s.objects.count(id) > 0;
        } else if (kind == BoneKind) {
            QList<int> path;
            for (const QVariant& v : it->data(0, PathRole).toList()) path << v.toInt();
            on = s.bones.count(id) > 0 && path == open;
        } else if (kind == InstanceKind) {
            QList<int> path;
            for (const QVariant& v : it->data(0, PathRole).toList()) path << v.toInt();
            on = s.instances.count(id) > 0 && path == open;
        }
        if (it->isSelected() != on && kind != GeometryKind && kind != SkeletonKind) it->setSelected(on);
        if (on) tree_->scrollToItem(it);
        for (int k = 0; k < it->childCount(); ++k) walk(it->child(k));
    };
    for (int k = 0; k < tree_->topLevelItemCount(); ++k) walk(tree_->topLevelItem(k));
}

void HierarchyPanel::scheduleRefresh() {
    if (refreshQueued_) return;
    refreshQueued_ = true;
    QTimer::singleShot(0, this, [this] {
        refreshQueued_ = false;
        refresh();
    });
}

void HierarchyPanel::refresh() {
    if (deferRebuild_) return scheduleRefresh();
    if (updating_ || doc_->inOp()) return;
    updating_ = true;
    {
        const QSignalBlocker block(tree_);
        const QString now = structure();
        if (now != shown_) {
            shown_ = now;
            rebuild();
        }
        syncSelection();
    }
    updating_ = false;
    group_->setEnabled(doc_->selection.count() > doc_->selection.bones.size() && doc_->selection.objects.empty());
}

void HierarchyPanel::openPathOf(const QList<int>& path) {
    QList<int> open;
    for (Id o : doc_->state.outerOpen) open << o;
    if (doc_->state.editing != kNone) open << doc_->state.editing;
    if (open == path) return;
    // Out to what the two share, then in.
    int same = 0;
    while (same < open.size() && same < path.size() && open[same] == path[same]) ++same;
    for (int k = (int)open.size(); k > same; --k) doc_->closeComponent();
    for (int k = same; k < path.size(); ++k) doc_->openComponent(path[k]);
}

void HierarchyPanel::treeSelectionChanged() {
    if (updating_ || doc_->inOp()) return;
    const DeferRebuild defer(this);
    const QList<QTreeWidgetItem*> items = tree_->selectedItems();
    updating_ = true;
    if (vp_->tool() && vp_->tool()->busy()) vp_->cancelTool();
    Selection s;
    QList<int> level;
    bool haveLevel = false;
    Mesh* top = nullptr;
    for (QTreeWidgetItem* it : items) {
        const int kind = it->data(0, KindRole).toInt(), id = it->data(0, IdRole).toInt();
        QList<int> path;
        for (const QVariant& v : it->data(0, PathRole).toList()) path << v.toInt();
        if (!haveLevel) {
            // The first row decides the level; a selection cannot span levels.
            haveLevel = true;
            level = path;
            openPathOf(path);
            top = &doc_->state.activeMesh();
        }
        if (path != level) continue;
        // (bones: of the skeleton at that level, the component opened for them)
        if (kind == BoneKind) {
            s.bones.insert(id);
            continue;
        }
        if (kind == SkeletonKind) {
            const Skeleton& sk = doc_->state.activeSkeleton();
            for (Id b = 0; b < (Id)sk.bones.size(); ++b)
                if (sk.bones[b].alive && !sk.bones[b].hidden) s.bones.insert(b);
            continue;
        }
        if (kind == InstanceKind) s.instances.insert(id);
        else if (kind == ObjectKind && level.isEmpty()) s.objects.insert(id);
        else if (kind == GeometryKind && top) {
            for (Id f = 0; f < (Id)top->faces.size(); ++f)
                if (top->faces[f].alive && !top->faces[f].hidden) s.faces.insert(f);
            for (Id e = 0; e < (Id)top->edges.size(); ++e)
                if (top->edges[e].alive && !top->edges[e].hidden) s.edges.insert(e);
        }
    }
    doc_->dropLocked(s);   // (locked rows: passed by, as in the view)
    doc_->selection = s;
    if (s.bones.size() == 1) {   // the bone the Bones panel edits
        vp_->setActiveBone(*s.bones.begin());
        emit vp_->boneChosen(*s.bones.begin());
    }
    doc_->notifySelection();
    updating_ = false;
    const QSignalBlocker block(tree_);
    updating_ = true;
    syncSelection();
    updating_ = false;
    group_->setEnabled(doc_->selection.count() > doc_->selection.bones.size() && doc_->selection.objects.empty());
    vp_->update();
}

void HierarchyPanel::itemChanged(QTreeWidgetItem* it, int column) {
    if (updating_) return;
    const DeferRebuild defer(this);
    shown_.clear();   // (the row now says what it was changed to, whatever the model ends up as: rebuilt next time)
    const int kind = it->data(0, KindRole).toInt(), id = it->data(0, IdRole).toInt();
    ModelState& st = doc_->state;
    if (column == LockCol) {
        const bool locked = it->checkState(LockCol) == Qt::Checked;
        doc_->beginOp(locked ? "Lock" : "Unlock");
        if (kind == InstanceKind) st.instances[id].locked = locked;
        else if (kind == ObjectKind) st.objects[id].locked = locked;
        else if (kind == BoneKind) skeletonOf(it->data(0, SkelRole).toInt()).bones[id].locked = locked;
        else if (kind == SkeletonKind) for (Bone& b : skeletonOf(it->data(0, SkelRole).toInt()).bones) b.locked = locked;
        else st.geometryLocked = locked;
        if (locked) doc_->dropLocked(doc_->selection);   // (not left selected: it could be moved)
        doc_->commitOp();
        doc_->notifySelection();
        shown_.clear();
        refresh();
        vp_->update();
        return;
    }
    if (column == ShowCol) {
        const bool visible = it->checkState(ShowCol) == Qt::Checked;
        doc_->beginOp(visible ? "Show" : "Hide");
        if (kind == InstanceKind) {
            st.instances[id].hidden = !visible;
        } else if (kind == ObjectKind) {
            st.objects[id].hidden = !visible;
        } else if (kind == BoneKind) {
            skeletonOf(it->data(0, SkelRole).toInt()).bones[id].hidden = !visible;
        } else if (kind == SkeletonKind) {
            for (Bone& b : skeletonOf(it->data(0, SkelRole).toInt()).bones) b.hidden = !visible;
        } else {
            for (Face& f : st.mesh.faces) f.hidden = !visible;
            for (Edge& e : st.mesh.edges) e.hidden = !visible;
            st.mesh.touch();
        }
        // Not left selected while out of sight.
        if (!visible) {
            if (kind == InstanceKind) doc_->selection.instances.erase(id);
            if (kind == ObjectKind) doc_->selection.objects.erase(id);
            if (kind == BoneKind) doc_->selection.bones.erase(id);
            if (kind == SkeletonKind) doc_->selection.bones.clear();
            if (kind == GeometryKind && st.editing == kNone) {
                doc_->selection.faces.clear();
                doc_->selection.edges.clear();
            }
        }
        doc_->commitOp();
        doc_->notifySelection();
        vp_->update();
        return;
    }
    // Renamed.
    QString text = it->text(0).trimmed();
    const int tag = text.indexOf(QStringLiteral("  ["));
    if (tag >= 0) text = text.left(tag);
    const std::string name = text.toStdString();
    if (name.empty() || kind == GeometryKind || kind == SkeletonKind) {
        shown_.clear();
        refresh();
        return;
    }
    if (kind == BoneKind) {   // (bone names are unique: Spatia drives bones by name)
        Skeleton& sk = skeletonOf(it->data(0, SkelRole).toInt());
        if (sk.find(name) == kNone) {
            doc_->beginOp("Rename Bone");
            sk.bones[id].name = name;
            doc_->commitOp();
            doc_->notifyChanged();
        }
        shown_.clear();
        refresh();
        return;
    }
    doc_->beginOp("Rename");
    if (kind == ObjectKind) {
        st.objects[id].name = name;
    } else {
        Instance& I = st.instances[id];
        // What targets call it, if it has that; or else the component's own name.
        if (!I.entity.targetname.empty() || I.entity.isEntity()) I.entity.targetname = name;
        else if (hasDefinition(st, id)) st.defs[I.def].name = name;
    }
    doc_->commitOp();
    shown_.clear();
    refresh();
}

void HierarchyPanel::itemDoubleClicked(QTreeWidgetItem* it) {
    const DeferRebuild defer(this);
    const int kind = it->data(0, KindRole).toInt(), id = it->data(0, IdRole).toInt();
    if (kind == ObjectKind) {
        vp_->lookThrough(id);
    } else if (kind == InstanceKind && !doc_->state.instances[id].locked) {   // (locked: not opened either)
        doc_->openComponent(id);
        vp_->refreshToolStatus();
    }
}

Id HierarchyPanel::groupSelection(const QString& name) {
    Selection s = doc_->selection;
    s.objects.clear();
    if (s.empty()) return kNone;
    vp_->cancelTool();
    doc_->beginOp("Group");
    const Id group = makeComponent(doc_->state, s, name.toStdString());
    if (group == kNone) {
        doc_->cancelOp();
        return kNone;
    }
    doc_->selection.clear();
    doc_->selection.instances.insert(group);
    doc_->commitOp();
    doc_->notifySelection();
    return group;
}

QTreeWidgetItem* HierarchyPanel::findInstance(Id instance) const {
    QTreeWidgetItem* found = nullptr;
    std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* it) {
        if (!found && it->data(0, KindRole).toInt() == InstanceKind && it->data(0, IdRole).toInt() == instance) found = it;
        for (int k = 0; k < it->childCount(); ++k) walk(it->child(k));
    };
    for (int k = 0; k < tree_->topLevelItemCount(); ++k) walk(tree_->topLevelItem(k));
    return found;
}

QTreeWidgetItem* HierarchyPanel::findObject(Id object) const {
    for (int k = 0; k < tree_->topLevelItemCount(); ++k) {
        QTreeWidgetItem* it = tree_->topLevelItem(k);
        if (it->data(0, KindRole).toInt() == ObjectKind && it->data(0, IdRole).toInt() == object) return it;
    }
    return nullptr;
}

QTreeWidgetItem* HierarchyPanel::findBone(Id bone) const {
    QTreeWidgetItem* found = nullptr;
    std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* it) {
        if (!found && it->data(0, KindRole).toInt() == BoneKind && it->data(0, IdRole).toInt() == bone && it->data(0, SkelRole).toInt() == -1)
            found = it;
        for (int k = 0; k < it->childCount(); ++k) walk(it->child(k));
    };
    for (int k = 0; k < tree_->topLevelItemCount(); ++k) walk(tree_->topLevelItem(k));
    return found;
}

QTreeWidgetItem* HierarchyPanel::skeletonRow() const {
    for (int k = 0; k < tree_->topLevelItemCount(); ++k)
        if (tree_->topLevelItem(k)->data(0, KindRole).toInt() == SkeletonKind) return tree_->topLevelItem(k);
    return nullptr;
}

QTreeWidgetItem* HierarchyPanel::geometryRow() const {
    for (int k = 0; k < tree_->topLevelItemCount(); ++k)
        if (tree_->topLevelItem(k)->data(0, KindRole).toInt() == GeometryKind) return tree_->topLevelItem(k);
    return nullptr;
}

void HierarchyPanel::contextMenu(const QPoint& pos) {
    QTreeWidgetItem* it = tree_->itemAt(pos);
    QMenu menu(this);
    menu.addAction(QStringLiteral("Group"), this, [this] { groupSelection(); });
    if (it && it->data(0, KindRole).toInt() == InstanceKind) {
        menu.addAction(ungroup_);
        menu.addAction(properties_);
        menu.addAction(QStringLiteral("Open"), this, [this, it] { itemDoubleClicked(it); });
    }
    if (it && (it->flags() & Qt::ItemIsEditable)) menu.addAction(QStringLiteral("Rename"), this, [this, it] { tree_->editItem(it, 0); });
    if (it) menu.addAction(erase_);
    menu.addSeparator();
    menu.addAction(QStringLiteral("Show Everything"), this, [this] {
        doc_->beginOp("Unhide All");
        for (Instance& i : doc_->state.instances) i.hidden = false;
        for (SceneObject& o : doc_->state.objects) o.hidden = false;
        for (Face& f : doc_->state.mesh.faces) f.hidden = false;
        for (Edge& e : doc_->state.mesh.edges) e.hidden = false;
        for (Bone& b : doc_->state.skeleton.bones) b.hidden = false;
        for (ComponentDef& d : doc_->state.defs)
            for (Bone& b : d.skeleton.bones) b.hidden = false;
        doc_->state.mesh.touch();
        doc_->commitOp();
    });
    menu.addAction(QStringLiteral("Unlock Everything"), this, [this] {
        doc_->beginOp("Unlock All");
        for (Instance& i : doc_->state.instances) i.locked = false;
        for (SceneObject& o : doc_->state.objects) o.locked = false;
        for (Bone& b : doc_->state.skeleton.bones) b.locked = false;
        for (ComponentDef& d : doc_->state.defs)
            for (Bone& b : d.skeleton.bones) b.locked = false;
        doc_->state.geometryLocked = false;
        doc_->commitOp();
        shown_.clear();
        refresh();
    });
    menu.exec(tree_->viewport()->mapToGlobal(pos));
}

bool HierarchyPanel::eventFilter(QObject* o, QEvent* e) {
    if (o == tree_ && e->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Delete) {
        erase_->trigger();
        return true;
    }
    return QWidget::eventFilter(o, e);
}

Skeleton& HierarchyPanel::skeletonOf(int def) {
    ModelState& st = doc_->state;
    return def >= 0 && def < (int)st.defs.size() ? st.defs[def].skeleton : st.skeleton;
}

HierarchyPanel::RowRef HierarchyPanel::refOf(QTreeWidgetItem* it) {
    RowRef r;
    if (!it) return r;
    auto pathOf = [](QTreeWidgetItem* x) {
        QList<int> p;
        for (const QVariant& v : x->data(0, PathRole).toList()) p << v.toInt();
        return p;
    };
    r.kind = it->data(0, KindRole).toInt();
    r.id = it->data(0, IdRole).toInt();
    r.path = pathOf(it);
    r.locked = it->checkState(LockCol) == Qt::Checked;
    r.skel = it->data(0, SkelRole).isValid() ? it->data(0, SkelRole).toInt() : -2;
    if (QTreeWidgetItem* up = it->parent()) {
        r.hasParentRow = true;
        r.parentKind = up->data(0, KindRole).toInt();
        r.parentId = up->data(0, IdRole).toInt();
        r.parentPath = pathOf(up);
        r.parentLocked = up->checkState(LockCol) == Qt::Checked;
        r.parentSkel = up->data(0, SkelRole).isValid() ? up->data(0, SkelRole).toInt() : -2;
    }
    return r;
}

bool HierarchyPanel::drop(const QList<RowRef>& rows, const RowRef* target, int pos, bool apply) {
    if (doc_->inOp() || rows.isEmpty()) return false;
    // Where it goes: onto a row, into it; above or below one, beside it (into the row it is in); onto the empty
    // space, the model itself (and, for the model's bones, hanging from nothing)
    bool top = true, intoInstance = false, intoBone = false;
    QList<int> into;      // the instance path it goes into (empty: the model)
    Id bone = kNone;      // the bone it hangs from
    int skel = -1;        // ...in whose skeleton (-1 the model's, else the definition's)
    QList<int> instLevel; // (onto a component: the level it is at)
    Id onInstance = kNone;
    if (target) {
        int kind = target->kind, id = target->id, tskel = target->skel;
        QList<int> path = target->path;
        bool locked = target->locked;
        if (pos == 3) kind = -1;   // (pos 0: on the row; 1 above it, 2 below it: beside it; 3 the empty space)
        else if (pos != 0) {
            if (!target->hasParentRow) kind = -1;
            else kind = target->parentKind, id = target->parentId, path = target->parentPath, locked = target->parentLocked, tskel = target->parentSkel;
        }
        if (locked && (kind == InstanceKind || kind == BoneKind)) return false;   // (a locked one takes nothing in)
        if (kind == InstanceKind) top = false, intoInstance = true, into = path, into << id, instLevel = path, onInstance = id;
        else if (kind == BoneKind) top = false, intoBone = true, bone = id, skel = tskel;
        else if (kind == SkeletonKind) top = false, intoBone = true, skel = tskel;
    }
    const bool takesInstances = top || intoInstance, takesBones = top || intoBone;
    const ModelState& st = doc_->state;
    // the skeleton at a level (the instances down to the component holding it): the model's, or that component's
    auto skelAt = [&](const QList<int>& level) {
        return level.isEmpty() ? -1 : (level.back() >= 0 && level.back() < (int)st.instances.size() ? (int)st.instances[level.back()].def : -3);
    };
    // what is dragged: a row whose row above is dragged too goes along with it
    QSet<int> draggedInstances;
    for (const RowRef& r : rows)
        if (r.kind == InstanceKind) draggedInstances.insert(r.id);
    QList<RowRef> moves;
    std::set<Id> pack;   // bones dropped onto a component at their level: packed into it, its geometry skinned
    for (const RowRef& r : rows) {
        if (r.locked) continue;
        if (r.kind == InstanceKind) {
            bool under = false;
            for (int p : r.path) under = under || draggedInstances.contains(p);
            if (under || !takesInstances || r.id < 0 || r.id >= (int)st.instances.size()) continue;
            const Instance& I = st.instances[r.id];
            const Id def = into.isEmpty() ? kNone : st.instances[into.back()].def;
            if (into.contains(r.id) || (def != kNone && (def == I.def || definitionContains(st, I.def, def)))) continue;   // (into itself)
            if (r.path == into) continue;   // (already there)
            moves << r;
        } else if (r.kind == GeometryKind) {
            if (intoInstance) moves << r;
        } else if ((r.kind == BoneKind || r.kind == SkeletonKind) && intoInstance) {
            if (r.path != instLevel || r.skel != skelAt(instLevel)) continue;   // (bones of the component's own level only)
            const Skeleton& sk = skeletonOf(r.skel);
            if (r.kind == BoneKind && r.id >= 0 && r.id < (int)sk.bones.size() && sk.bones[r.id].alive) pack.insert(r.id);
            if (r.kind == SkeletonKind)
                for (Id b = 0; b < (Id)sk.bones.size(); ++b)
                    if (sk.bones[b].alive) pack.insert(b);
        } else if (r.kind == BoneKind) {
            if (!takesBones || r.skel != skel) continue;   // (bones move within their own skeleton)
            const Skeleton& sk = skeletonOf(r.skel);
            if (r.id < 0 || r.id >= (int)sk.bones.size() || sk.bones[r.id].parent == bone) continue;
            bool loop = false;
            for (Id up = bone; up >= 0 && up < (Id)sk.bones.size() && !loop; up = sk.bones[up].parent) loop = up == r.id;
            if (!loop) moves << r;
        }
    }
    if (moves.isEmpty() && pack.empty()) return false;
    if (!apply) return true;

    if (vp_->tool() && vp_->tool()->busy()) vp_->cancelTool();
    if (doc_->posing()) doc_->exitPose();
    while (doc_->editingComponent()) doc_->closeComponent();   // (paths are the closed model's)
    bool changed = false;
    if (!pack.empty()) {   // (at the component's level: open what is around it)
        for (int i : instLevel) doc_->openComponent(i);
        doc_->beginOp("Skin to Bones");
        changed = packRigInto(doc_->state, onInstance, pack);
    } else {
        doc_->beginOp("Move Into");
        ModelState& ms = doc_->state;
        const std::vector<Id> intoV(into.begin(), into.end());
        for (const RowRef& r : moves) {
            if (r.kind == InstanceKind) changed = moveInstanceInto(ms, r.id, std::vector<Id>(r.path.begin(), r.path.end()), intoV) || changed;
            else if (r.kind == GeometryKind) changed = moveLooseGeometryInto(ms, intoV) || changed;
            else if (r.kind == BoneKind) changed = skeletonOf(r.skel).setParent(r.id, bone) || changed;
        }
        ms.mesh.touch();
    }
    if (!changed) {
        doc_->cancelOp();
        return false;
    }
    doc_->selection.clear();
    doc_->commitOp();
    doc_->notifySelection();
    doc_->notifyChanged();
    if (!pack.empty()) vp_->setActiveBone(kNone);
    shown_.clear();
    refresh();
    vp_->update();
    return true;
}

} // namespace forma
