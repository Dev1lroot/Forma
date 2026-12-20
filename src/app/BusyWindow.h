// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - a window saying what opening or saving a model (or starting Game Mode) is doing, while the work runs on a
// thread of its own: a big world takes seconds, and the program is seen busy, not stuck. Shown after a moment (a
// small model never shows it), or at once by say().
#pragma once

#include <QProgressDialog>
#include <QString>

#include <functional>

class QWidget;

namespace forma {

struct IoProgress;

class BusyWindow {
public:
    // saving: the stages are named as writing (else reading)
    BusyWindow(QWidget* parent, const QString& title, bool saving);
    // Work done on the GUI thread: says so at once.
    void say(const QString& text);
    // work on a thread of its own (it must not touch the document the view draws, nor the GUI), the window showing
    // how it goes (NativeFormat's IoProgress); its result
    bool run(const std::function<bool()>& work);
    void close();

private:
    void show(const IoProgress& p);
    QProgressDialog dlg_;
    bool saving_;
};

} // namespace forma
