// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - a side panel's title bar: its name, then minimize (folded to its title, again to open it), detach (a
// window of its own, again to put it back) and close. Dragging it and double-clicking it work as Qt's own do.
#pragma once

class QDockWidget;
class QToolBar;
class QWidget;
class QMainWindow;

namespace forma {

void giveDockTitleBar(QDockWidget* dock);
// Folded to its title (true) or open again; the title bar's first button does it.
void setDockMinimized(QDockWidget* dock, bool minimized);
bool dockMinimized(const QDockWidget* dock);

// A toolbar undocked: a title strip glued to its top edge, its name and a close button (closing it hides it:
// Window > Toolbars brings it back). Dragged by the strip it moves; by its handle it docks again as Qt's do; the
// strip double-clicked docks it where it was made.
void giveToolbarFrame(QToolBar* bar);
void dockToolbarHome(QMainWindow* win, QToolBar* bar);
QWidget* toolbarTitle(QToolBar* bar);   // (its strip, for the self-test)   // (back where it was made: its area when it was added)

} // namespace forma
