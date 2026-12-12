// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - the Render menu: pictures of the model.
//   Capture View          the 3D view as it is, as an image
//   Capture from Camera   what a camera placed in the model sees
//   Vector Picture        a parallel projection's edges (hidden ones dashed,
//                         faces filled if wanted) as SVG, DXF, PDF or PNG
//   Selection > Create Blueprint
//                         a dimensioned technical drawing (core/Blueprint.h)
// The vector picture and the blueprint open in a preview with a Save button.
#include "MainWindow.h"
#include "Viewport.h"

#include "core/Blueprint.h"
#include "io/DrawingExport.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDate>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QSettings>
#include <QStatusBar>
#include <QVBoxLayout>

#include <functional>

namespace forma {

namespace {

// The sheet, kept in proportion, on a grey desk.
class DrawingPreview : public QWidget {
public:
    explicit DrawingPreview(QWidget* parent = nullptr) : QWidget(parent) {
        setMinimumSize(420, 300);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }
    void setDrawing(Drawing d) {
        d_ = std::move(d);
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), QColor(0x6b, 0x6f, 0x76));
        if (d_.lines.empty() && d_.fills.empty()) {
            p.setPen(Qt::white);
            p.drawText(rect(), Qt::AlignCenter, QStringLiteral("Nothing to draw"));
            return;
        }
        const QRectF r = QRectF(rect()).adjusted(12, 12, -12, -12);
        const double k = std::min(r.width() / d_.width, r.height() / d_.height);
        const QRectF sheet(r.x() + (r.width() - d_.width * k) / 2, r.y() + (r.height() - d_.height * k) / 2, d_.width * k, d_.height * k);
        p.fillRect(sheet.translated(3, 3), QColor(0, 0, 0, 70));
        paintDrawing(p, d_, sheet);
    }

private:
    Drawing d_;
};

// Options above, the preview below (a sheet at a time, ◀ ▶ through them), Save and Close: what to draw is
// asked of `make` again whenever an option changes.
class DrawingDialog : public QDialog {
public:
    DrawingDialog(QWidget* parent, const QString& title, const QString& fileBase) : QDialog(parent), fileBase_(fileBase) {
        setWindowTitle(title);
        auto* lay = new QVBoxLayout(this);
        options_ = new QWidget;
        lay->addWidget(options_);
        preview_ = new DrawingPreview;
        lay->addWidget(preview_, 1);
        auto* pager = new QHBoxLayout;
        prev_ = new QPushButton(QStringLiteral("◀"));
        next_ = new QPushButton(QStringLiteral("▶"));
        prev_->setObjectName("sheetPrev");
        next_->setObjectName("sheetNext");
        for (QPushButton* b : {prev_, next_}) b->setFixedWidth(36);
        page_ = new QLabel;
        page_->setObjectName("sheetLabel");
        pager->addWidget(prev_);
        pager->addWidget(page_, 1, Qt::AlignCenter);
        pager->addWidget(next_);
        lay->addLayout(pager);
        info_ = new QLabel;
        info_->setWordWrap(true);
        lay->addWidget(info_);
        auto* buttons = new QDialogButtonBox;
        save_ = buttons->addButton(QStringLiteral("Save…"), QDialogButtonBox::AcceptRole);
        buttons->addButton(QDialogButtonBox::Close);
        save_->setDefault(true);
        lay->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(save_, &QPushButton::clicked, this, &DrawingDialog::save);
        connect(prev_, &QPushButton::clicked, this, [this] { show(current_ - 1); });
        connect(next_, &QPushButton::clicked, this, [this] { show(current_ + 1); });
        resize(900, 700);
    }
    QWidget* options() { return options_; }
    // The sheets, what is on each ("Front view"), and a line about them.
    std::function<std::vector<Drawing>(QString* info, QStringList* names)> make;
    void refresh() {
        QString info;
        names_.clear();
        sheets_ = make ? make(&info, &names_) : std::vector<Drawing>();
        info_->setText(info);
        bool any = false;
        for (const Drawing& d : sheets_) any |= !d.lines.empty() || !d.fills.empty();
        save_->setEnabled(any);
        show(std::min(current_, (int)sheets_.size() - 1));
    }
    const std::vector<Drawing>& sheets() const { return sheets_; }

private:
    void show(int i) {
        current_ = std::max(0, std::min(i, (int)sheets_.size() - 1));
        preview_->setDrawing(sheets_.empty() ? Drawing() : sheets_[current_]);
        const int n = (int)sheets_.size();
        page_->setText(n > 1 ? QStringLiteral("Sheet %1 of %2 — %3").arg(current_ + 1).arg(n).arg(names_.value(current_)) : names_.value(0));
        prev_->setVisible(n > 1);
        next_->setVisible(n > 1);
        prev_->setEnabled(current_ > 0);
        next_->setEnabled(current_ + 1 < n);
    }
    void save() {
        QSettings s;
        const QString filters = QStringLiteral("PDF (*.pdf);;DXF for CAD (*.dxf);;SVG (*.svg);;PNG image (*.png)");
        QString chosen = s.value("render/drawingFilter", QStringLiteral("PDF (*.pdf)")).toString();
        const QString start = QDir(s.value("files/lastDir").toString()).filePath(fileBase_);
        QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Save Drawing"), start, filters, &chosen);
        if (path.isEmpty()) return;
        DrawingFormat f;
        if (!drawingFormatFor(path, f)) {
            const int a = chosen.indexOf("*."), b = chosen.indexOf(')', a);
            path += chosen.mid(a + 1, b - a - 1);
        }
        s.setValue("files/lastDir", QFileInfo(path).absolutePath());
        s.setValue("render/drawingFilter", chosen);
        QString err;
        QStringList written;
        if (!saveDrawings(sheets_, path, &err, &written)) {
            QMessageBox::warning(this, windowTitle(), QStringLiteral("Could not save the drawing:\n%1").arg(err));
            return;
        }
        const QString pages = sheets_.size() > 1 && (path.endsWith(".pdf", Qt::CaseInsensitive))
                                  ? QStringLiteral(" (%1 pages)").arg(sheets_.size())
                                  : sheets_.size() > 1 && path.endsWith(".dxf", Qt::CaseInsensitive) ? QStringLiteral(" (the sheets side by side)")
                                                                                                     : QString();
        QStringList shown;
        for (const QString& w : written) shown << QDir::toNativeSeparators(w);
        info_->setText(QStringLiteral("Saved %1%2").arg(shown.join(QStringLiteral(", ")), pages));
    }

    QWidget* options_ = nullptr;
    DrawingPreview* preview_ = nullptr;
    QLabel *info_ = nullptr, *page_ = nullptr;
    QPushButton *save_ = nullptr, *prev_ = nullptr, *next_ = nullptr;
    QString fileBase_;
    std::vector<Drawing> sheets_;
    QStringList names_;
    int current_ = 0;
};

QComboBox* scaleCombo(const QString& automatic) {
    auto* c = new QComboBox;
    c->addItem(automatic, 0.0);
    for (double r : standardScales()) c->addItem(QString::fromStdString(scaleText(r)), r);
    return c;
}

} // namespace

QString MainWindow::drawingName() const {
    // One component selected: its name; else the file's.
    const Selection& sel = doc_.selection;
    if (sel.instances.size() == 1 && sel.faces.empty() && sel.edges.empty()) {
        const Id i = *sel.instances.begin();
        const ModelState& st = doc_.state;
        if (i >= 0 && i < (Id)st.instances.size() && st.instances[i].def >= 0 && st.instances[i].def < (Id)st.defs.size()) {
            const std::string& n = st.defs[st.instances[i].def].name;
            if (!n.empty()) return QString::fromStdString(n);
        }
    }
    return doc_.filePath.empty() ? QStringLiteral("Untitled") : QFileInfo(QString::fromStdString(doc_.filePath)).completeBaseName();
}

void MainWindow::buildRenderMenu() {
    QMenu* m = menuBar()->addMenu(QStringLiteral("&Render"));
    QAction* cap = m->addAction(QStringLiteral("&Capture View…"), this, [this] { captureView(-1); });
    cap->setObjectName("render_capture");
    cap->setStatusTip(QStringLiteral("Saves the 3D view, as you see it, as an image"));
    QMenu* fromCam = m->addMenu(QStringLiteral("Capture from Ca&mera"));
    connect(fromCam, &QMenu::aboutToShow, this, [this, fromCam] {
        fromCam->clear();
        const auto& objs = doc_.state.objects;
        for (Id i = 0; i < (Id)objs.size(); ++i)
            if (objs[i].alive && objs[i].isCamera()) {
                QAction* a = fromCam->addAction(QString::fromStdString(objs[i].name), this, [this, i] { captureView(i); });
                if (doc_.selection.objects.count(i)) a->setText(a->text() + QStringLiteral("  (selected)"));
            }
        if (fromCam->isEmpty()) fromCam->addAction(QStringLiteral("No cameras in the model (Camera > Add Camera)"))->setEnabled(false);
    });
    m->addSeparator();
    QAction* vec = m->addAction(QStringLiteral("&Vector Picture…"), this, [this] { vectorPicture(false); });
    vec->setObjectName("render_vector");
    vec->setStatusTip(QStringLiteral("The model's edges in parallel projection, hidden ones dashed: SVG, DXF, PDF or PNG"));
    QAction* bpAll = m->addAction(QStringLiteral("&Blueprint of the Model…"), this, [this] { createBlueprint(true); });
    bpAll->setObjectName("render_blueprint_model");
    QMenu* sel = m->addMenu(QStringLiteral("&Selection"));
    QAction* bp = sel->addAction(QStringLiteral("Create &Blueprint…"), this, [this] { createBlueprint(false); });
    bp->setObjectName("render_blueprint");
    bp->setStatusTip(QStringLiteral("A dimensioned technical drawing of the selection (ISO first angle projection)"));
    QAction* vsel = sel->addAction(QStringLiteral("&Vector Picture…"), this, [this] { vectorPicture(true); });
    vsel->setObjectName("render_vector_selection");
    connect(sel, &QMenu::aboutToShow, this, [this, bp, vsel] {
        const Selection& s = doc_.selection;
        const bool any = !s.faces.empty() || !s.edges.empty() || !s.instances.empty();
        bp->setEnabled(any);
        vsel->setEnabled(any);
    });
}

bool MainWindow::captureView(Id camera, const QString& pathIn, QImage* out) {
    // Through a camera of the model: the view looks through it for the picture, then comes back.
    const Camera saved = viewport_->camera();
    if (camera != kNone) {
        if (camera < 0 || camera >= (Id)doc_.state.objects.size() || !doc_.state.objects[camera].alive || !doc_.state.objects[camera].isCamera())
            return false;
        viewport_->lookThrough(camera);
    }
    const QImage img = viewport_->grabFramebuffer();
    if (camera != kNone) {
        viewport_->camera() = saved;
        viewport_->cameraChanged();
        viewport_->update();
    }
    if (img.isNull()) return false;
    if (out) {
        *out = img;
        if (pathIn.isEmpty()) return true;
    }
    QString path = pathIn;
    if (path.isEmpty()) {
        QSettings s;
        QString name = drawingName();
        if (camera != kNone) name += " - " + QString::fromStdString(doc_.state.objects[camera].name);
        path = QFileDialog::getSaveFileName(this, QStringLiteral("Capture View"), QDir(s.value("files/lastDir").toString()).filePath(name + ".png"),
                                            QStringLiteral("PNG (*.png);;JPEG (*.jpg *.jpeg);;WebP (*.webp)"));
        if (path.isEmpty()) return false;
        if (QFileInfo(path).suffix().isEmpty()) path += ".png";
        s.setValue("files/lastDir", QFileInfo(path).absolutePath());
    }
    if (!img.save(path)) {
        if (pathIn.isEmpty()) QMessageBox::warning(this, QStringLiteral("Capture View"), QStringLiteral("Could not write %1").arg(path));
        return false;
    }
    statusBar()->showMessage(QStringLiteral("Saved %1 (%2 × %3)").arg(QDir::toNativeSeparators(path)).arg(img.width()).arg(img.height()), 6000);
    return true;
}

void MainWindow::vectorPicture(bool selectionOnly) {
    DrawingDialog dlg(this, selectionOnly ? QStringLiteral("Vector Picture of the Selection") : QStringLiteral("Vector Picture"),
                      drawingName() + QStringLiteral(" - picture"));
    auto* form = new QFormLayout(dlg.options());
    form->setContentsMargins(0, 0, 0, 0);
    auto* view = new QComboBox;
    view->addItem(QStringLiteral("As the view looks now"), QString());
    for (const char* v : {"Front", "Back", "Left", "Right", "Top", "Bottom", "Iso"}) view->addItem(QString::fromLatin1(v), QString::fromLatin1(v).toLower());
    form->addRow(QStringLiteral("Looking"), view);
    auto* scale = scaleCombo(QStringLiteral("Fit 200 mm"));
    form->addRow(QStringLiteral("Scale"), scale);
    auto* row = new QHBoxLayout;
    auto* hidden = new QCheckBox(QStringLiteral("Hidden edges (dashed)"));
    auto* faces = new QCheckBox(QStringLiteral("Faces filled"));
    auto* onlySel = new QCheckBox(QStringLiteral("Selection only"));
    const Selection& s = doc_.selection;
    const bool any = !s.faces.empty() || !s.edges.empty() || !s.instances.empty();
    onlySel->setEnabled(any);
    onlySel->setChecked(selectionOnly && any);
    row->addWidget(hidden);
    row->addWidget(faces);
    row->addWidget(onlySel);
    row->addStretch();
    form->addRow(QString(), row);
    const Camera cam = viewport_->camera();
    dlg.make = [&, cam](QString* info, QStringList* names) -> std::vector<Drawing> {
        ProjectionOptions po;
        const QString v = view->currentData().toString();
        if (v.isEmpty()) po.dir = cam.target - cam.eye, po.up = cam.up;
        else namedView(v.toStdString(), po.dir, po.up);
        po.hidden = hidden->isChecked();
        po.faces = faces->isChecked();
        const Projection p = projectHiddenLines(doc_, projectionParts(doc_, !onlySel->isChecked()), po);
        const double ratio = scale->currentData().toDouble();
        Drawing d = projectionDrawing(p, ratio * 1000, 5, 200);
        d.title = drawingName().toStdString();
        *info = QStringLiteral("%1 × %2 mm sheet; %3 edge pieces%4")
                    .arg(QString::number(d.width, 'f', 0), QString::number(d.height, 'f', 0))
                    .arg(p.segments.size())
                    .arg(v.isEmpty() && cam.perspective ? QStringLiteral(" (the view's perspective drawn as a parallel projection)") : QString());
        *names << view->currentText();
        return {d};
    };
    for (QCheckBox* c : {hidden, faces, onlySel}) connect(c, &QCheckBox::toggled, &dlg, [&dlg] { dlg.refresh(); });
    for (QComboBox* c : {view, scale}) connect(c, &QComboBox::currentIndexChanged, &dlg, [&dlg] { dlg.refresh(); });
    dlg.refresh();
    dlg.exec();
}

void MainWindow::createBlueprint(bool wholeModel) {
    DrawingDialog dlg(this, QStringLiteral("Blueprint"), drawingName() + QStringLiteral(" - blueprint"));
    auto* outer = new QHBoxLayout(dlg.options());
    outer->setContentsMargins(0, 0, 0, 0);
    auto* left = new QFormLayout;
    auto* right = new QFormLayout;
    outer->addLayout(left, 3);
    outer->addLayout(right, 2);
    QSettings s;
    auto* title = new QLineEdit(drawingName());
    auto* number = new QLineEdit;
    number->setPlaceholderText(QStringLiteral("e.g. FRM-0001"));
    auto* owner = new QLineEdit(s.value("render/blueprintOwner").toString());
    auto* author = new QLineEdit(s.value("render/blueprintAuthor").toString());
    left->addRow(QStringLiteral("Title"), title);
    left->addRow(QStringLiteral("Number"), number);
    left->addRow(QStringLiteral("Owner"), owner);
    left->addRow(QStringLiteral("Drawn by"), author);
    auto* sheet = new QComboBox;
    sheet->addItem(QStringLiteral("Smallest that reads well"), -1);
    for (int i = 0; i < 5; ++i) sheet->addItem(QString::fromLatin1(sheetName(i)), i);
    auto* scale = scaleCombo(QStringLiteral("Largest that fits"));
    auto* layout = new QComboBox;
    layout->setObjectName("blueprintLayout");
    layout->addItem(QStringLiteral("One sheet, else a sheet per view"), (int)BlueprintOptions::Automatic);
    layout->addItem(QStringLiteral("All views on one sheet"), (int)BlueprintOptions::Single);
    layout->addItem(QStringLiteral("A sheet for each view"), (int)BlueprintOptions::PerView);
    right->addRow(QStringLiteral("Sheet"), sheet);
    right->addRow(QStringLiteral("Scale"), scale);
    right->addRow(QStringLiteral("Layout"), layout);
    auto* hidden = new QCheckBox(QStringLiteral("Hidden edges"));
    auto* dims = new QCheckBox(QStringLiteral("Dimensions"));
    auto* iso = new QCheckBox(QStringLiteral("Isometric view"));
    for (QCheckBox* c : {hidden, dims, iso}) c->setChecked(true);
    auto* checks = new QHBoxLayout;
    checks->addWidget(hidden);
    checks->addWidget(dims);
    checks->addWidget(iso);
    right->addRow(QString(), checks);
    const std::vector<ProjectionPart> parts = projectionParts(doc_, wholeModel);
    dlg.make = [&](QString* info, QStringList* names) -> std::vector<Drawing> {
        BlueprintOptions o;
        o.title = title->text().toStdString();
        o.number = number->text().toStdString();
        o.owner = owner->text().toStdString();
        o.author = author->text().toStdString();
        o.date = QDate::currentDate().toString(Qt::ISODate).toStdString();
        o.sheet = sheet->currentData().toInt();
        o.ratio = scale->currentData().toDouble();
        o.hidden = hidden->isChecked();
        o.dimensions = dims->isChecked();
        o.iso = iso->isChecked();
        o.layout = (BlueprintOptions::Layout)layout->currentData().toInt();
        const Blueprint bp = makeBlueprint(doc_, parts, o);
        for (const std::string& n : bp.names) *names << QString::fromStdString(n);
        *info = QStringLiteral("%1%2 at %3 — %4 × %5 × %6 mm (width × depth × height). First angle projection, dimensions in mm.%7")
                    .arg(bp.sheets.size() > 1 ? QStringLiteral("%1 sheets ").arg(bp.sheets.size()) : QString(),
                         QString::fromLatin1(sheetName(bp.sheet)), QString::fromStdString(scaleText(bp.ratio)),
                         QString::fromStdString(dimensionText(bp.size.x)), QString::fromStdString(dimensionText(bp.size.y)),
                         QString::fromStdString(dimensionText(bp.size.z)),
                         bp.fits ? QString() : QStringLiteral("  It does not fit this sheet at this scale: choose a bigger sheet or a smaller scale."));
        return bp.sheets;
    };
    for (QLineEdit* e : {title, number, owner, author}) connect(e, &QLineEdit::editingFinished, &dlg, [&dlg] { dlg.refresh(); });
    for (QCheckBox* c : {hidden, dims, iso}) connect(c, &QCheckBox::toggled, &dlg, [&dlg] { dlg.refresh(); });
    for (QComboBox* c : {sheet, scale, layout}) connect(c, &QComboBox::currentIndexChanged, &dlg, [&dlg] { dlg.refresh(); });
    dlg.refresh();
    dlg.exec();
    s.setValue("render/blueprintOwner", owner->text());
    s.setValue("render/blueprintAuthor", author->text());
}

} // namespace forma
