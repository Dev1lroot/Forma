// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ShapePreview.h"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEvent>
#include <QThread>

namespace forma {

ShapePreview::ShapePreview(QDialog& dlg, ShapeView* view) : QObject(&dlg), dlg_(dlg), view_(view) {
    setObjectName(QStringLiteral("shapePreview"));
    delay_.setSingleShot(true);
    delay_.setInterval(120);
    connect(&delay_, &QTimer::timeout, this, &ShapePreview::start);
    dlg.installEventFilter(this);   // (put aside when shown: the shape in the view stays in sight)
}

ShapePreview::~ShapePreview() {
    // A build still going finishes on its own, unseen (it touches nothing of the dialog), and goes.
    if (worker_) {
        worker_->disconnect(this);
        connect(worker_, &QThread::finished, worker_, &QObject::deleteLater);
    }
    if (view_) view_->showShape(nullptr, {});
}

bool ShapePreview::eventFilter(QObject* o, QEvent* e) {
    if (o == &dlg_ && e->type() == QEvent::Show && view_ && !placed_) {
        placed_ = true;
        const QRect r = view_->dialogPlace(dlg_.size());
        if (!r.isNull()) dlg_.move(r.topLeft());
    }
    return QObject::eventFilter(o, e);
}

void ShapePreview::guardAccept(QDialogButtonBox* box) {
    box->disconnect(&dlg_);
    connect(box, &QDialogButtonBox::accepted, &dlg_, [this] {
        finish();
        if (ok_) dlg_.accept();
    });
    connect(box, &QDialogButtonBox::rejected, &dlg_, &QDialog::reject);
}

void ShapePreview::request(Build build, Done done, std::optional<Mat4> at) {
    next_ = std::make_shared<Job>();
    next_->build = std::move(build);
    next_->done = std::move(done);
    next_->at = at;
    delay_.start();
}

void ShapePreview::start() {
    if (worker_ || !next_) return;   // (one at a time: the next starts when this one is done)
    running_ = std::move(next_);
    next_.reset();
    std::shared_ptr<Job> job = running_;
    worker_ = QThread::create([job] { job->ok = job->build(job->mesh, job->error); });
    QThread* t = worker_;
    connect(t, &QThread::finished, this, [this, t] {
        if (worker_ == t) collect();
    });
    t->start();
}

void ShapePreview::collect() {
    worker_->deleteLater();
    worker_ = nullptr;
    std::shared_ptr<Job> job = std::move(running_);
    running_.reset();
    if (next_) {   // (asked for again meanwhile: this one is old already)
        if (!delay_.isActive()) start();
        return;
    }
    show(*job);
}

void ShapePreview::finish() {
    delay_.stop();
    if (worker_) {
        worker_->wait();
        if (!next_) {
            collect();
            return;
        }
        worker_->disconnect(this);
        worker_->deleteLater();
        worker_ = nullptr;
        running_.reset();
    }
    if (!next_) return;
    std::shared_ptr<Job> job = std::move(next_);
    next_.reset();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    job->ok = job->build(job->mesh, job->error);
    QApplication::restoreOverrideCursor();
    show(*job);
}

void ShapePreview::show(Job& job) {
    ok_ = job.ok;
    if (view_) view_->showShape(job.ok ? &job.mesh : nullptr, job.at);
    if (job.done) job.done(job.ok, job.error, job.mesh);
}

} // namespace forma
