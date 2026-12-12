// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma plugin: SketchUp (.skp) files through OpenSKP (SkpFormat.h).
//
// OpenSKP (https://github.com/iamahsanmehmood/openskp) is a third-party library under the MIT license, by
// Ahsan Mehmood and its contributors, who made it by reverse engineering SketchUp's file format. Forma
// does not reverse engineer anything: this plugin only calls OpenSKP's public API. SketchUp is a trademark
// of Trimble Inc.; neither Forma nor OpenSKP is affiliated with or endorsed by Trimble.
#include "SkpFormat.h"
#include "plugin/FormatPlugin.h"

#include <QObject>

class SkpPlugin : public QObject, public forma::FormatPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID FORMA_FORMAT_PLUGIN_IID FILE "skp.json")
    Q_INTERFACES(forma::FormatPlugin)

public:
    QString formatName() const override { return QStringLiteral("SketchUp"); }
    QStringList extensions() const override { return {QStringLiteral("skp")}; }
    QString description() const override {
        return QStringLiteral("SketchUp .skp files, read and written by OpenSKP, a third-party MIT library "
                              "(github.com/iamahsanmehmood/openskp) whose authors reverse engineered the format. "
                              "Components, groups, nested placements, faces with holes, soft and hidden edges, "
                              "materials and textures. Not affiliated with Trimble.");
    }
    bool canImport() const override { return true; }
    bool canExport() const override { return true; }
    bool importFile(forma::Document& doc, const QString& path, QStringList* messages) override {
        return forma::skp::importSkp(doc, path, messages);
    }
    bool exportFile(const forma::Document& doc, const QString& path, QStringList* messages) override {
        return forma::skp::exportSkp(doc, path, messages);
    }
};

#include "SkpPlugin.moc"
