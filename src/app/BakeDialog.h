// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - Tools > Bake Shadows: the sun's shadows and the sky's darkening in creases, worked out once (core/Bake.h)
// and saved with the model for a game (Spatia) to show. How fine, how soft, how far the creases reach; Bake, Clear.
#pragma once

#include <QDialog>

class QComboBox;
class QDoubleSpinBox;
class QLabel;

#include "core/Animus.h"

namespace animus {
class Document; // (core/Document.h)
}

namespace forma {


class BakeDialog : public QDialog {
    Q_OBJECT
public:
    BakeDialog(Document* doc, QWidget* parent = nullptr);
    // bakes as set (progress shown, Cancel stops it); false: stopped or failed (why in error)
    bool bake(QString* error = nullptr);
    void clear();
    QString state() const;   // "not baked", "baked: ...", "baked, but the model has changed since"

signals:
    void baked();

private:
    Document* doc_;
    QComboBox* quality_;
    QDoubleSpinBox *density_, *softness_, *reach_;
    QLabel* state_;
    void refresh();
};

} // namespace forma
