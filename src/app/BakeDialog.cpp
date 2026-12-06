// SPDX-License-Identifier: AGPL-3.0-or-later
#include "BakeDialog.h"

#include "core/Bake.h"
#include "core/Document.h"

#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFormLayout>
#include <QLabel>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QVBoxLayout>

namespace forma {

namespace {
struct Preset { const char* name; double density; int sunRays, skyRays; };
const Preset kPresets[] = {{"Draft (fast)", 4, 4, 12}, {"Normal", 8, 12, 24}, {"Fine", 16, 24, 48}, {"Very fine (slow)", 32, 32, 64}};
}

BakeDialog::BakeDialog(Document* doc, QWidget* parent) : QDialog(parent), doc_(doc) {
    setWindowTitle(QStringLiteral("Bake Shadows"));
    auto* lay = new QVBoxLayout(this);
    auto* about = new QLabel(QStringLiteral("Works out once how much of the sun and of the sky reaches every part of every face, and keeps it "
                                            "with the model (saved in its .forma). Spatia shows these soft shadows and darkened creases "
                                            "without working them out each frame, lit by this sun (Window > Environment)."),
                             this);
    about->setWordWrap(true);
    lay->addWidget(about);
    auto* form = new QFormLayout();
    quality_ = new QComboBox(this);
    for (const Preset& p : kPresets) quality_->addItem(QString::fromLatin1(p.name));
    quality_->setCurrentIndex(1);
    form->addRow(QStringLiteral("Quality:"), quality_);
    density_ = new QDoubleSpinBox(this);
    density_->setRange(0.5, 128), density_->setSuffix(QStringLiteral(" texels/m")), density_->setValue(8);
    density_->setToolTip(QStringLiteral("How finely: more is sharper shadows and a bigger file"));
    form->addRow(QStringLiteral("Detail:"), density_);
    softness_ = new QDoubleSpinBox(this);
    softness_->setRange(0, 15), softness_->setSuffix(QStringLiteral("°")), softness_->setValue(1.5), softness_->setSingleStep(0.5);
    softness_->setToolTip(QStringLiteral("The sun's size as seen: bigger is softer shadow edges"));
    form->addRow(QStringLiteral("Shadow softness:"), softness_);
    reach_ = new QDoubleSpinBox(this);
    reach_->setRange(0.1, 50), reach_->setSuffix(QStringLiteral(" m")), reach_->setValue(3);
    reach_->setToolTip(QStringLiteral("How far round a crease the sky's darkening (ambient occlusion) looks"));
    form->addRow(QStringLiteral("Crease reach:"), reach_);
    lay->addLayout(form);
    connect(quality_, &QComboBox::currentIndexChanged, this, [this](int i) { density_->setValue(kPresets[std::clamp(i, 0, 3)].density); });
    state_ = new QLabel(this);
    state_->setWordWrap(true);
    lay->addWidget(state_);
    auto* box = new QDialogButtonBox(this);
    QPushButton* bakeB = box->addButton(QStringLiteral("Bake"), QDialogButtonBox::AcceptRole);
    QPushButton* clearB = box->addButton(QStringLiteral("Clear"), QDialogButtonBox::DestructiveRole);
    box->addButton(QDialogButtonBox::Close);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(bakeB, &QPushButton::clicked, this, [this] {
        QString err;
        if (!bake(&err) && err != QLatin1String("stopped")) QMessageBox::warning(this, windowTitle(), err);
    });
    connect(clearB, &QPushButton::clicked, this, [this] { clear(); });
    refresh();
}

QString BakeDialog::state() const {
    const auto& b = doc_->state.bake;
    if (!b) return QStringLiteral("Not baked.");
    if (b->signature != bakeSignature(doc_->state))
        return QStringLiteral("Baked, but the model has changed since: bake again (a stale bake isn't saved).");
    return QStringLiteral("Baked: %1 faces on %2 page(s) of %3 px, %4 texels/m.")
        .arg(b->charts.size())
        .arg(b->pages.size())
        .arg(b->pageSize)
        .arg(b->texelsPerMeter, 0, 'g', 3);
}

void BakeDialog::refresh() { state_->setText(state()); }

bool BakeDialog::bake(QString* error) {
    if (doc_->state.editing != kNone) {
        if (error) *error = QStringLiteral("Close the component being edited first.");
        return false;
    }
    const Preset& p = kPresets[std::clamp(quality_->currentIndex(), 0, 3)];
    BakeSettings s;
    s.sun = doc_->style.sunDirection();
    s.texelsPerMeter = density_->value(), s.sunRays = p.sunRays, s.skyRays = p.skyRays;
    s.sunSoftness = softness_->value(), s.skyDistance = reach_->value();
    QProgressDialog progress(QStringLiteral("Baking shadows..."), QStringLiteral("Cancel"), 0, 1000, this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(300);
    auto out = std::make_shared<BakeData>();
    std::string err;
    QElapsedTimer t;
    t.start();
    const bool ok = bakeShadows(doc_->state, s, *out,
                                [&](double f) {
                                    progress.setValue(int(f * 1000));
                                    QApplication::processEvents();
                                    return !progress.wasCanceled();
                                },
                                &err);
    progress.setValue(1000);
    if (!ok) {
        if (error) *error = QString::fromStdString(err);
        return false;
    }
    doc_->state.bake = out;
    doc_->modified = true;
    refresh();
    state_->setText(state() + QStringLiteral(" (%1 s)").arg(t.elapsed() / 1000.0, 0, 'f', 1));
    emit baked();
    return true;
}

void BakeDialog::clear() {
    if (!doc_->state.bake) return;
    doc_->state.bake.reset();
    doc_->modified = true;
    refresh();
}

} // namespace forma
