// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - the live preview of the dialogs that make parametric geometry (Draw > Primitive, the screws, nuts, washers,
// gears, racks, bevel gears, propellers and impellers): what Place would put in the model, shown in the model itself,
// where Place puts it, while the dialog is open, and built again a moment after each change on a thread of its own (a
// big gear or a fine thread takes a fifth of a second: typing stays smooth). The shape before stays till the new one
// is there.
#pragma once

#include "core/Mesh.h"

#include <QObject>
#include <QRect>
#include <QSize>
#include <QTimer>

#include <functional>
#include <memory>
#include <optional>
#include <string>

class QDialog;
class QDialogButtonBox;
class QThread;

namespace forma {

// Where a dialog's shape is shown while it is open (MainWindow: in the model, in the view).
class ShapeView {
public:
    virtual ~ShapeView() = default;
    // The shape as built, at `at` (none: where Place puts a new part); null: nothing to show (it cannot be built).
    virtual void showShape(const Mesh* mesh, const std::optional<Mat4>& at) = 0;
    // Where the dialog goes (global coordinates) so that it leaves the shape in sight; null rect: where it would.
    virtual QRect dialogPlace(const QSize& size) const = 0;
};

class ShapePreview : public QObject {
    Q_OBJECT
public:
    // Makes the shape (false, and why, when it cannot). Runs on a thread of its own: it may touch no widget, nor
    // anything the dialog changes later (take the parameters by value).
    using Build = std::function<bool(Mesh& out, std::string& error)>;
    // Told on the GUI thread when that build is done (only the latest asked for: older ones are let go).
    using Done = std::function<void(bool ok, const std::string& error, const Mesh& mesh)>;

    // A child of the dialog, showing in `view` (null: built still, for what the dialog says, but shown nowhere).
    ShapePreview(QDialog& dlg, ShapeView* view);
    ~ShapePreview() override;

    // Builds it shortly (once typing pauses), to be shown at `at` (none: where Place puts a new part); what is asked
    // for last wins.
    void request(Build build, Done done = {}, std::optional<Mat4> at = {});
    // Whatever is asked for built now (waits for it): Place takes the fields as they are.
    void finish();
    bool upToDate() const { return !next_ && !worker_; }
    bool ok() const { return ok_; }   // the last shape built (finish() first to have the latest)
    // Place (the box's Ok) builds what the fields say first, and closes the dialog only if that builds.
    void guardAccept(QDialogButtonBox* box);

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    struct Job {
        Build build;
        Done done;
        std::optional<Mat4> at;
        bool ok = false;
        Mesh mesh;
        std::string error;
    };
    void start();                          // the next job, on the worker
    void collect();                        // the worker's job done
    void show(Job& job);                   // its shape shown (or taken away), the dialog told

    QDialog& dlg_;
    ShapeView* view_;
    QTimer delay_;
    std::shared_ptr<Job> next_;            // asked for, not started yet
    std::shared_ptr<Job> running_;         // on the worker
    QThread* worker_ = nullptr;
    bool ok_ = false, placed_ = false;
};

} // namespace forma
