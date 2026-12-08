// SPDX-License-Identifier: AGPL-3.0-or-later
#include "BakeMaterialsDialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace forma {

namespace {

QString megabytes(double b) {
    return b < 0.05e6 ? QStringLiteral("< 0.1 MB") : QStringLiteral("%1 MB").arg(b / 1e6, 0, 'f', b < 10e6 ? 1 : 0);
}
QString triangles(size_t n) { return QLocale().toString(qulonglong(n)); }

} // namespace

BakeMaterialsDialog::BakeMaterialsDialog(const MaterialBakeReport::Estimate& est, double estimatedAt, QWidget* parent)
    : QDialog(parent), est_(est), at_(estimatedAt) {
    setWindowTitle(QStringLiteral("Bake Materials"));
    auto* lay = new QVBoxLayout(this);
    auto* intro = new QLabel(QStringLiteral(
        "Every face with a picture, maps, a shader, painted materials or a surface gets one combined set of pictures: "
        "nothing of its look is worked out again when the model is drawn (here and in Spatia). What the surfaces make "
        "can become faces in the file, or stay live: made again whenever the model is opened (a moment's work then, "
        "next to nothing in the file). Undo brings it all back."));
    intro->setWordWrap(true);
    lay->addWidget(intro);
    auto* form = new QFormLayout;
    texels_ = new QDoubleSpinBox;
    texels_->setRange(2, 512);
    texels_->setDecimals(0);
    texels_->setValue(estimatedAt);
    texels_->setSuffix(QStringLiteral(" texels a metre"));
    form->addRow(QStringLiteral("Pictures:"), texels_);
    pictures_ = new QLabel;
    form->addRow(QString(), pictures_);
    auto choice = [&](const QString& name, size_t n, QComboBox*& box, QLabel*& cost) {
        box = new QComboBox;
        box->addItem(QStringLiteral("Faces in the file"));
        box->addItem(QStringLiteral("Live (made when opened)"));
        cost = new QLabel;
        if (n == 0) return;   // (nothing of the kind: no row)
        form->addRow(name, box);
        form->addRow(QString(), cost);
        connect(box, &QComboBox::currentIndexChanged, this, [this] { update(); });
    };
    choice(QStringLiteral("Relief:"), est.relief, relief_, reliefCost_);
    choice(QStringLiteral("Strewn things:"), est.things, things_, thingsCost_);
    choice(QStringLiteral("Grass layers:"), est.layers, layers_, layersCost_);
    lay->addLayout(form);
    total_ = new QLabel;
    total_->setWordWrap(true);
    lay->addWidget(total_);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    bb->button(QDialogButtonBox::Ok)->setText(QStringLiteral("Bake"));
    connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    lay->addWidget(bb);
    connect(texels_, &QDoubleSpinBox::valueChanged, this, [this] { update(); });
    update();
}

void BakeMaterialsDialog::update() {
    const MaterialBakeCost c = MaterialBakeCost::of(est_, texels_->value(), at_);
    pictures_->setText(QStringLiteral("%1 page(s) of %2 px · ≈ %3").arg(c.pages).arg(c.pageSize).arg(megabytes(c.pictures)));
    // things and layers stand on the relief: with it live, they stay live too
    const bool reliefLive = est_.relief > 0 && relief_->currentIndex() == 1;
    for (QComboBox* b : {things_, layers_}) {
        if (reliefLive && b->currentIndex() != 1) {
            const QSignalBlocker block(b);
            b->setCurrentIndex(1);
        }
        b->setEnabled(!reliefLive);
        b->setToolTip(reliefLive ? QStringLiteral("On live relief: live too") : QString());
    }
    double file = c.pictures;
    size_t opened = 0;
    auto row = [&](QComboBox* box, QLabel* label, size_t n, size_t liveN, double bytes) {
        if (box->currentIndex() == 0) {
            label->setText(QStringLiteral("%1 triangles in the file · ≈ %2").arg(triangles(n), megabytes(bytes)));
            file += bytes;
        } else {
            label->setText(QStringLiteral("%1 triangles made when opened · nothing in the file").arg(triangles(liveN)));
            opened += liveN;
        }
    };
    row(relief_, reliefCost_, est_.relief, est_.relief, c.relief);
    row(things_, thingsCost_, est_.things, est_.things, c.things);
    const bool reliefFaces = est_.relief > 0 && relief_->currentIndex() == 0;
    row(layers_, layersCost_, est_.layers, reliefFaces ? est_.layersOnFacedRelief : est_.layers, c.layers);
    QString t = QStringLiteral("<b>≈ %1 added to the file</b>").arg(megabytes(file));
    if (opened) t += QStringLiteral("; %1 triangles made each time it is opened").arg(triangles(opened));
    if (est_.shadows) t += QStringLiteral(". Its shadows are baked again for the new faces.");
    total_->setText(t);
}

MaterialBakeSettings BakeMaterialsDialog::settings() const {
    MaterialBakeSettings s;
    s.texelsPerMeter = texels_->value();
    s.reliefFaces = relief_->currentIndex() == 0;
    s.thingFaces = things_->currentIndex() == 0;
    s.layerFaces = layers_->currentIndex() == 0;
    return s;
}

} // namespace forma
