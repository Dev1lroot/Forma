// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DockTitle.h"

#include <QLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QGuiApplication>
#include <QTimer>
#include <QMainWindow>
#include <QToolBar>
#include <cstdio>
#include <QDockWidget>
#include <QHBoxLayout>
#include <QLabel>
#include <QStyle>
#include <QToolButton>

#include <algorithm>

namespace forma {

namespace {
const char* kMinimized = "formaMinimized";
const char* kHeight = "formaOpenHeight";

QToolButton* titleButton(QWidget* parent, QStyle::StandardPixmap icon, const QString& tip, const char* name) {
    auto* b = new QToolButton(parent);
    b->setObjectName(QString::fromLatin1(name));
    b->setIcon(parent->style()->standardIcon(icon));
    b->setToolTip(tip);
    b->setAutoRaise(true);
    b->setIconSize(QSize(12, 12));
    b->setFocusPolicy(Qt::NoFocus);
    return b;
}
} // namespace

bool dockMinimized(const QDockWidget* dock) { return dock && dock->property(kMinimized).toBool(); }

void setDockMinimized(QDockWidget* dock, bool minimized) {
    if (!dock || dockMinimized(dock) == minimized) return;
    QWidget* content = dock->widget();
    QWidget* bar = dock->titleBarWidget();
    // (its content stays shown, squeezed to no height: hidden, a panel's width limits would come from its title alone,
    // narrowing it and holding the whole side's width where it was)
    if (minimized) {
        dock->setProperty(kHeight, dock->height());
        if (content) {
            content->setProperty("formaMinH", content->minimumHeight());
            content->setMinimumHeight(0);
            content->setMaximumHeight(0);
        }
        const int h = (bar ? bar->sizeHint().height() : 24) + 2;
        dock->setMinimumHeight(h);
        dock->setMaximumHeight(h);
        if (dock->isFloating()) dock->resize(dock->width(), h);
    } else {
        if (content) {
            content->setMaximumHeight(QWIDGETSIZE_MAX);
            content->setMinimumHeight(content->property("formaMinH").toInt());
        }
        dock->setMinimumHeight(0);
        dock->setMaximumHeight(QWIDGETSIZE_MAX);
        if (dock->isFloating()) dock->resize(dock->width(), std::max(120, dock->property(kHeight).toInt()));
    }
    dock->setProperty(kMinimized, minimized);
    if (bar)
        if (auto* b = bar->findChild<QToolButton*>(QStringLiteral("DockMinimize"))) {
            b->setIcon(bar->style()->standardIcon(minimized ? QStyle::SP_TitleBarUnshadeButton : QStyle::SP_TitleBarMinButton));
            b->setToolTip(minimized ? QStringLiteral("Open it again") : QStringLiteral("Minimize: only its title stays"));
        }
}

void giveDockTitleBar(QDockWidget* dock) {
    auto* bar = new QWidget(dock);
    bar->setObjectName(QStringLiteral("DockTitleBar"));
    auto* lay = new QHBoxLayout(bar);
    lay->setContentsMargins(6, 2, 2, 2);
    lay->setSpacing(1);
    auto* title = new QLabel(dock->windowTitle(), bar);
    title->setObjectName(QStringLiteral("DockTitle"));
    QFont f = title->font();
    f.setBold(true);
    title->setFont(f);
    lay->addWidget(title, 1);
    auto* minimize = titleButton(bar, QStyle::SP_TitleBarMinButton, QStringLiteral("Minimize: only its title stays"), "DockMinimize");
    auto* detach = titleButton(bar, QStyle::SP_TitleBarNormalButton, QStringLiteral("Detach: a window of its own (again: put it back)"), "DockFloat");
    auto* close = titleButton(bar, QStyle::SP_TitleBarCloseButton, QStringLiteral("Close (Window menu: open it again)"), "DockClose");
    lay->addWidget(minimize);
    lay->addWidget(detach);
    lay->addWidget(close);
    QObject::connect(minimize, &QToolButton::clicked, dock, [dock] { setDockMinimized(dock, !dockMinimized(dock)); });
    QObject::connect(detach, &QToolButton::clicked, dock, [dock] { dock->setFloating(!dock->isFloating()); });
    QObject::connect(close, &QToolButton::clicked, dock, [dock] { dock->close(); });
    QObject::connect(dock, &QDockWidget::windowTitleChanged, title, &QLabel::setText);
    // (closed and opened again from the Window menu: open, not folded)
    QObject::connect(dock, &QDockWidget::visibilityChanged, dock, [dock](bool visible) {
        if (!visible && !dock->isVisible()) setDockMinimized(dock, false);
    });
    dock->setTitleBarWidget(bar);
}

namespace {
// An undocked toolbar's title strip: a narrow window of its own glued to the toolbar's top edge (a toolbar lays its
// tools from its own top, so the strip can't be inside it), as wide as it, with its name and a close button. It
// follows the toolbar: where it is, how wide, whether it is shown and floating. Dragged, it moves the toolbar;
// double-clicked, the toolbar docks where it was made.
class ToolbarTitle : public QWidget {
public:
    explicit ToolbarTitle(QToolBar* bar)
        : QWidget(bar->parentWidget(), Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus), bar_(bar) {
        setObjectName(QStringLiteral("ToolbarTitle"));
        setAttribute(Qt::WA_ShowWithoutActivating, true);
        setCursor(Qt::SizeAllCursor);
        auto* l = new QHBoxLayout(this);
        l->setContentsMargins(6, 1, 1, 1);
        l->setSpacing(4);
        label_ = new QLabel(this);
        label_->setObjectName(QStringLiteral("ToolbarTitleLabel"));
        QFont f = label_->font();
        f.setBold(true);
        f.setPointSizeF(f.pointSizeF() * 0.9);
        label_->setFont(f);
        label_->setMinimumWidth(0);
        close_ = new QToolButton(this);
        close_->setObjectName(QStringLiteral("ToolbarClose"));
        close_->setAutoRaise(true);
        close_->setIcon(style()->standardIcon(QStyle::SP_TitleBarCloseButton));
        close_->setIconSize(QSize(12, 12));
        close_->setCursor(Qt::ArrowCursor);
        close_->setToolTip(QStringLiteral("Close (Window > Toolbars brings it back)"));
        QObject::connect(close_, &QToolButton::clicked, bar, &QWidget::hide);   // (its Window > Toolbars entry follows)
        l->addWidget(label_, 1);
        l->addWidget(close_);
        bar->installEventFilter(this);
        QObject::connect(bar, &QToolBar::topLevelChanged, this, [this] { follow(); });
        QObject::connect(bar, &QObject::destroyed, this, &QObject::deleteLater);
    }
    QToolBar* bar() const { return bar_; }
    // where the toolbar is now: shown above it while it floats and is shown, else hidden
    void follow() {
        const bool want = bar_->isFloating() && bar_->isVisible() && !dragging_;
        if (!want) {
            if (isVisible() && !dragging_) hide();
            if (!dragging_) return;
        }
        const int h = std::max(close_->sizeHint().height(), label_->sizeHint().height()) + 2;
        const QRect g = bar_->frameGeometry();
        setGeometry(g.x(), g.y() - h, g.width(), h);
        label_->setText(label_->fontMetrics().elidedText(bar_->windowTitle(), Qt::ElideRight, std::max(0, g.width() - close_->sizeHint().width() - 14)));
        if (!isVisible()) show();
        raise();
    }

protected:
    bool eventFilter(QObject* o, QEvent* e) override {
        if (o == bar_)
            switch (e->type()) {
            case QEvent::Move: case QEvent::Resize: case QEvent::Show: case QEvent::Hide: case QEvent::ParentChange:
            case QEvent::WindowTitleChange: case QEvent::WindowActivate:
                QTimer::singleShot(0, this, [this] { follow(); });   // (after Qt has settled it)
                break;
            default: break;
            }
        return false;
    }
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton) grab_ = e->globalPosition().toPoint() - bar_->pos(), dragging_ = true;
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (dragging_ && bar_->isWindow()) bar_->move(e->globalPosition().toPoint() - grab_);
    }
    void mouseReleaseEvent(QMouseEvent*) override {
        dragging_ = false;
        follow();
    }
    void mouseDoubleClickEvent(QMouseEvent*) override {
        dragging_ = false;
        if (auto* win = qobject_cast<QMainWindow*>(bar_->parentWidget())) dockToolbarHome(win, bar_);
        follow();
    }
    void paintEvent(QPaintEvent*) override {   // (in the window's own colours, framed)
        QPainter p(this);
        p.fillRect(rect(), palette().color(QPalette::Window).darker(118));
        p.setPen(palette().color(QPalette::Dark));
        p.drawRect(rect().adjusted(0, 0, -1, 0));
    }

private:
    QToolBar* bar_;
    QLabel* label_;
    QToolButton* close_;
    QPoint grab_;
    bool dragging_ = false;
};
} // namespace

void giveToolbarFrame(QToolBar* bar) {
    if (bar->property("formaTitled").toBool()) return;
    bar->setProperty("formaTitled", true);
    auto* t = new ToolbarTitle(bar);
    t->setProperty("formaFor", QVariant::fromValue(static_cast<QObject*>(bar)));
    t->follow();
}

QWidget* toolbarTitle(QToolBar* bar) {
    if (!bar->parentWidget()) return nullptr;
    for (QWidget* w : bar->parentWidget()->findChildren<QWidget*>(QStringLiteral("ToolbarTitle"), Qt::FindDirectChildrenOnly))
        if (w->property("formaFor").value<QObject*>() == bar) return w;
    return nullptr;
}

void dockToolbarHome(QMainWindow* win, QToolBar* bar) {
    if (!bar->isFloating()) return void(bar->show());
    const Qt::ToolBarArea area = Qt::ToolBarArea(bar->property("formaHomeArea").toInt() ? bar->property("formaHomeArea").toInt() : Qt::TopToolBarArea);
    win->addToolBar(area, bar);
    bar->show();
}

} // namespace forma
