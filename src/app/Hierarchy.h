// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - everything in the model as a tree: select, group, hide, lock, rename.
// The skeleton's bones are a branch of it too. Rows are dragged onto others to
// restructure: a component into a component or group (or out, onto the empty
// space or between top-level rows), the loose geometry into a component, a bone
// onto a bone (it hangs from it) or onto Skeleton (it hangs from nothing). Locked things are drawn as ever,
// but selecting (in the view or here) passes them by.
#pragma once

#include "core/Document.h"

#include <QWidget>

class QAction;
class QLineEdit;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace forma {

class Viewport;

class HierarchyPanel : public QWidget {
    Q_OBJECT
public:
    HierarchyPanel(Document* doc, Viewport* vp, QAction* ungroup, QAction* erase, QAction* properties, QWidget* parent = nullptr);
    void refresh();
    QTreeWidget* tree() const { return tree_; }
    // Puts what is selected at the level being edited into a new group.
    Id groupSelection(const QString& name = QStringLiteral("Group"));
    // The row of an instance at this path, or null.
    QTreeWidgetItem* findInstance(Id instance) const;
    QTreeWidgetItem* findObject(Id object) const;
    QTreeWidgetItem* geometryRow() const;
    QTreeWidgetItem* findBone(Id bone) const;   // (of the model's own skeleton)
    QTreeWidgetItem* skeletonRow() const;
    // A row as the drag and drop sees it (kept apart from the tree, which is rebuilt after).
    struct RowRef {
        int kind = -1, id = -1;
        QList<int> path;   // the instances above it
        bool locked = false;
        bool hasParentRow = false;
        int parentKind = -1, parentId = -1;
        QList<int> parentPath;
        bool parentLocked = false;
        int skel = -2, parentSkel = -2;   // bones and Skeleton rows: whose skeleton (-1 the model's, else the definition)
    };
    static RowRef refOf(QTreeWidgetItem* it);
    // Would (apply = false) / does (apply = true) dropping these rows on the target row (null: the empty space)
    // change the model? pos: QAbstractItemView::DropIndicatorPosition.
    bool drop(const QList<RowRef>& rows, const RowRef* target, int pos, bool apply);

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void rebuild();
    void syncSelection();
    void applyFilter();
    void treeSelectionChanged();
    void itemChanged(QTreeWidgetItem* it, int column);
    void itemDoubleClicked(QTreeWidgetItem* it);
    void contextMenu(const QPoint& pos);
    // Opens the components around the row, so that it can be selected.
    void openPathOf(const QList<int>& path);
    QString structure() const;
    Skeleton& skeletonOf(int def);   // the definition's skeleton, or the model's own (-1)

    Document* doc_;
    Viewport* vp_;
    QLineEdit* search_;
    QTreeWidget* tree_;
    QPushButton* group_;
    QAction* ungroup_;
    QAction* erase_;
    QAction* properties_;
    QString shown_;
    bool updating_ = false;
    // While a row's own event is being handled (its tick clicked, it renamed, rows selected), the tree is not
    // rebuilt: that would delete the row Qt is still working on. It is rebuilt right after.
    bool deferRebuild_ = false, refreshQueued_ = false;
    void scheduleRefresh();
    struct DeferRebuild {
        HierarchyPanel* p;
        bool outer;
        explicit DeferRebuild(HierarchyPanel* panel) : p(panel), outer(!panel->deferRebuild_) { p->deferRebuild_ = true; }
        ~DeferRebuild() {
            if (!outer) return;
            p->deferRebuild_ = false;
            p->scheduleRefresh();
        }
    };
};

} // namespace forma
