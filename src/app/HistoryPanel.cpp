// SPDX-License-Identifier: AGPL-3.0-or-later
#include "HistoryPanel.h"

#include "Icons.h"
#include "io/Session.h"

#include <QAction>
#include <QApplication>
#include <QListWidget>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QVBoxLayout>

namespace forma {

namespace {

constexpr int kAuthorRole = Qt::UserRole + 1;
constexpr int kUndoneRole = Qt::UserRole + 2;

// One colour a name, the same in every Forma of the session.
QColor authorColor(const QString& name) {
    static const QColor c[] = {QColor(200, 60, 60), QColor(40, 120, 210), QColor(210, 130, 10), QColor(130, 70, 200),
                               QColor(30, 150, 100), QColor(200, 70, 150), QColor(90, 120, 140)};
    uint h = 0;
    for (QChar ch : name) h = h * 31 + ch.unicode();
    return c[h % 7];
}

// The step's name on the left, who made it on the right (a tag in their colour).
class StepDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& idx) const override {
        const QString author = idx.data(kAuthorRole).toString();
        QStyleOptionViewItem o = opt;
        initStyleOption(&o, idx);
        int tagW = 0;
        if (!author.isEmpty()) {
            tagW = o.fontMetrics.horizontalAdvance(author) + 12;
            o.rect.setRight(o.rect.right() - tagW - 4);   // (the name gives way to the tag)
        }
        // the row's background across the whole width, then the name in what is left
        QStyleOptionViewItem bg = opt;
        initStyleOption(&bg, idx);
        bg.text.clear();
        bg.icon = QIcon();
        QApplication::style()->drawControl(QStyle::CE_ItemViewItem, &bg, p, opt.widget);
        o.state &= ~(QStyle::State_Selected | QStyle::State_HasFocus | QStyle::State_MouseOver);
        o.backgroundBrush = Qt::NoBrush;
        if (opt.state & QStyle::State_Selected) o.palette.setColor(QPalette::Text, opt.palette.color(QPalette::HighlightedText));
        QApplication::style()->drawControl(QStyle::CE_ItemViewItem, &o, p, opt.widget);
        if (author.isEmpty()) return;
        const bool undone = idx.data(kUndoneRole).toBool();
        QColor col = authorColor(author);
        if (undone) col.setAlpha(110);
        const QRect tag(opt.rect.right() - tagW - 2, opt.rect.top() + 2, tagW, opt.rect.height() - 4);
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        p->setPen(Qt::NoPen);
        p->setBrush(col);
        p->drawRoundedRect(tag, 4, 4);
        p->setPen(undone ? QColor(255, 255, 255, 170) : QColor(Qt::white));
        p->drawText(tag, Qt::AlignCenter, author);
        p->restore();
    }
};

} // namespace

HistoryPanel::HistoryPanel(Session& session, QAction* undo, QAction* redo, QWidget* parent)
    : QWidget(parent), session_(session) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(2, 2, 2, 2);
    v->setSpacing(2);
    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("HistoryList"));
    list_->setIconSize(QSize(16, 16));
    list_->setUniformItemSizes(true);
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setItemDelegate(new StepDelegate(list_));
    v->addWidget(list_, 1);

    first_ = new QAction(Icons::get("history_first"), QStringLiteral("Back to the Start"), this);
    last_ = new QAction(Icons::get("history_last"), QStringLiteral("Forward to the Last Step"), this);
    connect(first_, &QAction::triggered, this, [this] { session_.requestHistoryJump(0); });
    connect(last_, &QAction::triggered, this, [this] { session_.requestHistoryJump((int)session_.history().size()); });
    auto* row = new QHBoxLayout;
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(1);
    for (QAction* a : {first_, undo, redo, last_}) {
        auto* b = new QToolButton(this);
        b->setDefaultAction(a);
        b->setAutoRaise(true);
        b->setToolButtonStyle(Qt::ToolButtonIconOnly);
        b->setIconSize(QSize(18, 18));
        row->addWidget(b);
    }
    row->addStretch(1);
    v->addLayout(row);

    // row 0 is the start; row i is after step i
    connect(list_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (updating_ || row < 0 || row == session_.historyIndex()) return;
        session_.requestHistoryJump(row);
    });
    connect(&session_, &Session::historyChanged, this, &HistoryPanel::refresh);
    connect(&session_, &Session::modeChanged, this, &HistoryPanel::refresh);
    refresh();
}

void HistoryPanel::refresh() {
    const auto steps = session_.history();
    const int cur = session_.historyIndex();
    updating_ = true;
    // Rebuilt only when the steps differ (refresh comes with every change, and most leave history alone).
    bool same = list_->count() == (int)steps.size() + 1;
    for (int i = 0; same && i < (int)steps.size(); ++i)
        same = list_->item(i + 1)->text() == QString::fromStdString(steps[i].name) &&
               list_->item(i + 1)->data(kAuthorRole).toString() == QString::fromStdString(steps[i].author);
    if (!same) {
        list_->clear();
        auto* start = new QListWidgetItem(Icons::get("history"),
                                          session_.mode() == Session::Joined ? QStringLiteral("Start of the shared model")
                                                                             : QStringLiteral("Start"));
        list_->addItem(start);
        for (const auto& s : steps) {
            auto* it = new QListWidgetItem(QString::fromStdString(s.name));
            it->setData(kAuthorRole, QString::fromStdString(s.author));
            it->setToolTip(s.author.empty() ? QString::fromStdString(s.name)
                                            : QStringLiteral("%1 — by %2").arg(QString::fromStdString(s.name), QString::fromStdString(s.author)));
            list_->addItem(it);
        }
    }
    const QColor greyed = palette().color(QPalette::Disabled, QPalette::Text);
    for (int i = 1; i < list_->count(); ++i) {
        QListWidgetItem* it = list_->item(i);
        const bool undone = i > cur;
        it->setData(kUndoneRole, undone);
        it->setForeground(undone ? QBrush(greyed) : QBrush());
    }
    list_->setCurrentRow(cur);
    if (QListWidgetItem* it = list_->item(cur)) list_->scrollToItem(it);
    first_->setEnabled(cur > 0);
    last_->setEnabled(cur < (int)steps.size());
    updating_ = false;
}

} // namespace forma
