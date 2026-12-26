// SPDX-License-Identifier: AGPL-3.0-or-later
#include "BusyWindow.h"

#include "io/NativeFormat.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QLocale>
#include <QTimer>

#include <atomic>
#include <exception>
#include <thread>

namespace forma {

BusyWindow::BusyWindow(QWidget* parent, const QString& title, bool saving) : dlg_(parent), saving_(saving) {
    dlg_.setWindowTitle(title);
    dlg_.setCancelButton(nullptr);
    dlg_.setRange(0, 0);
    dlg_.setAutoClose(false);
    dlg_.setAutoReset(false);
    dlg_.setMinimumDuration(1 << 30);   // (shown by hand)
    dlg_.setWindowModality(Qt::ApplicationModal);
    dlg_.setMinimumWidth(360);
    dlg_.hide();
}

void BusyWindow::say(const QString& text) {
    dlg_.setRange(0, 0);
    dlg_.setLabelText(text);
    if (!dlg_.isVisible()) dlg_.show();
    for (int i = 0; i < 3; ++i) QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
}

bool BusyWindow::run(const std::function<bool()>& work) {
    IoProgress progress;
    setIoProgress(&progress);
    std::atomic<bool> done{false};
    bool result = false;
    std::exception_ptr thrown;
    std::thread worker([&] {
        try {
            result = work();
        } catch (...) {   // (no memory for it ...: this thread's end would be the program's)
            thrown = std::current_exception();
        }
        done = true;
    });
    QEventLoop loop;
    QTimer tick;
    QElapsedTimer clock;
    clock.start();
    QObject::connect(&tick, &QTimer::timeout, [&] {
        if (done) return loop.quit();
        if (!dlg_.isVisible() && clock.elapsed() < 400) return;
        show(progress);
    });
    tick.start(50);
    loop.exec(QEventLoop::ExcludeUserInputEvents);
    worker.join();
    setIoProgress(nullptr);
    if (thrown) std::rethrow_exception(thrown);
    return result;
}

void BusyWindow::close() { dlg_.hide(); }

void BusyWindow::show(const IoProgress& p) {
    const int total = p.total, doneN = std::min<int>(p.done, total);
    QString text;
    switch (IoStage(p.stage.load())) {
    case IoStage::Reading: text = QStringLiteral("Reading the file…"); break;
    case IoStage::Model: text = saving_ ? QStringLiteral("Writing the model…") : QStringLiteral("Reading the model…"); break;
    case IoStage::Paint:
        text = (saving_ ? QStringLiteral("Writing the painted materials: %1 of %2 faces") : QStringLiteral("Reading the painted materials: %1 of %2 faces"))
                   .arg(QLocale().toString(doneN), QLocale().toString(total));
        break;
    case IoStage::Compressing: text = QStringLiteral("Compressing…"); break;
    case IoStage::Writing: text = QStringLiteral("Writing the file…"); break;
    }
    if (total > 0) dlg_.setRange(0, total), dlg_.setValue(doneN);
    else dlg_.setRange(0, 0);
    dlg_.setLabelText(text);
    if (!dlg_.isVisible()) dlg_.show();
}

} // namespace forma
