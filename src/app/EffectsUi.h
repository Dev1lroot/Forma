// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - the Effects menu: a list of effects and their settings dialog
// with live preview.
#pragma once

#include "core/Effects.h"

#include <QDialog>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>

#include <functional>
#include <string>
#include <vector>

class QLabel;
class QDialogButtonBox;

namespace forma {

struct EffectParam {
    enum Type { Double, Int, Bool, Choice, Seed };
    QString key, label;
    Type type = Double;
    double min = 0, max = 100, def = 0;
    int decimals = 0;
    QString suffix;
    bool logScale = false; // slider moves in ratios (for ranges over several decades)
    QStringList choices;
    QString tip;
    // Shown only while the Choice parameter `showKey` is one of `showWhen`
    // (empty key: always).
    QString showKey;
    QList<int> showWhen;
};

struct EffectDef {
    QString name, menuText;
    QString submenu; // groups entries in the menu
    QString icon;
    QString tip;
    std::vector<EffectParam> params; // none: runs without a dialog
    std::function<bool(Mesh&, const std::set<Id>&, const QVariantMap&, EffectResult*, std::string*)> apply;
    // Instead of `apply`, for effects on lines as well as faces: works on the
    // selected faces and edges of the mesh being edited, sets `sel` to the
    // result and `message` to what to show.
    std::function<bool(Mesh&, Selection& sel, const QVariantMap&, QString& message, std::string*)> applyLines;
    // Instead of `apply`, for effects that make components: works on the
    // selected faces and components of the model.
    std::function<bool(ModelState&, Selection& sel, const QVariantMap&, QString& message, std::string*)> applyModel;
    QString key() const; // object name of the menu action, settings key
};

const std::vector<EffectDef>& effectRegistry();

// Calls `preview` shortly after a setting changes; it applies the effect and
// returns the text to show. `setOk` of the same call enables the OK button.
class EffectDialog : public QDialog {
    Q_OBJECT
public:
    using Preview = std::function<QString(const QVariantMap& values, bool& ok)>;
    EffectDialog(const EffectDef& def, const QVariantMap& values, Preview preview, QWidget* parent);
    const QVariantMap& values() const { return values_; }

private:
    void runPreview();
    QVariantMap values_;
    Preview preview_;
    QTimer timer_;
    QLabel* message_ = nullptr;
    QDialogButtonBox* buttons_ = nullptr;
};

} // namespace forma
