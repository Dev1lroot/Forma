// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - the History panel: every step of the model's history, oldest first, each with who made it. The steps
// after the current one (undone) are greyed; clicking a step goes back or forward to it. In a LAN session it shows
// the shared model's history (the host's), with the name of the person, or API client, behind each step.
#pragma once

#include <QWidget>

class QAction;
class QListWidget;

namespace forma {

class Session;

class HistoryPanel : public QWidget {
    Q_OBJECT
public:
    HistoryPanel(Session& session, QAction* undo, QAction* redo, QWidget* parent = nullptr);
    void refresh();
    QListWidget* list() const { return list_; }

private:
    Session& session_;
    QListWidget* list_;
    QAction *first_, *last_;
    bool updating_ = false;
};

} // namespace forma
