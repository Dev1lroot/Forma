// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - generator plugins: things made from a few numbers and a seed (trees, rocks, crystals ...).
//
// A generator plugin is a shared library (a Qt plugin) that adds a command to the Draw menu, in a submenu of its
// choosing (Draw > Nature > Tree Generator). Chosen, it asks for its settings, makes a shape and its materials, and
// Forma puts the shape in the model as a new component that follows the cursor until it is clicked down (as the
// primitives and the parts do). The plugin never touches the model itself: one undo step adds it all.
//
//   class MyGenerator : public QObject, public forma::GeneratorPlugin {
//       Q_OBJECT
//       Q_PLUGIN_METADATA(IID FORMA_GENERATOR_PLUGIN_IID FILE "mygenerator.json")
//       Q_INTERFACES(forma::GeneratorPlugin)
//   public:
//       QString commandName() const override { return "Tree Generator"; }
//       QString menuPath() const override { return "Nature"; }
//       bool configure(QWidget* parent) override;   // its dialog: false when cancelled
//       bool generate(forma::Generated& out, QString* error) override;
//   };
//
// It is built and found as the other plugins are (see FormatPlugin.h).
#pragma once

#include "core/Material.h"
#include "core/Mesh.h"

#include <QString>
#include <QStringList>
#include <QtPlugin>

#include <cstdint>
#include <string>
#include <vector>

class QWidget;

namespace forma {

// What a generator made: in meters, Z up, standing on Z = 0 round the origin (where it is put down).
struct Generated {
    std::string name;                  // the component's name ("Oak 7.4 m")
    Mesh mesh;                         // its faces' materials: places in `materials` (0, 1 ...), or kNone
    std::vector<Material> materials;   // added to the model's (one already there and the same is used instead)
};

class GeneratorPlugin {
public:
    virtual ~GeneratorPlugin() = default;

    // The menu entry: "Tree Generator". ("…" is added, since it asks first.)
    virtual QString commandName() const = 0;
    // The submenu of Draw it goes in ("Nature"; "A/B" for one inside another). Empty: Draw itself.
    virtual QString menuPath() const { return QStringLiteral("Nature"); }
    // One line about it: the menu's status tip and Help > Plugins.
    virtual QString description() const { return {}; }
    // Asks for its settings (a dialog over parent; the last ones remembered). False: cancelled.
    virtual bool configure(QWidget* parent) = 0;
    // Makes it, with the settings asked for. False, and why, when it cannot.
    virtual bool generate(Generated& out, QString* error) = 0;

    // The kinds it makes without asking (the Surface Painter plants them by the hundred: "Broadleaf", "Bush",
    // "Boulder" ...). None: it can't be planted.
    virtual QStringList kinds() const { return {}; }
    // Makes one of those kinds as `seed` says: its own usual size and look, light (as few faces as still look
    // right: many are planted), the same for the same seed. The same kind should give materials of the same names
    // and looks whatever the seed, so all that are planted share them.
    virtual bool generateKind(const QString& kind, uint32_t seed, Generated& out, QString* error) {
        (void)kind, (void)seed, (void)out;
        if (error) *error = QStringLiteral("it makes nothing without asking first");
        return false;
    }
};

} // namespace forma

#define FORMA_GENERATOR_PLUGIN_IID "software.dev1lroot.Forma.GeneratorPlugin/1"
Q_DECLARE_INTERFACE(forma::GeneratorPlugin, FORMA_GENERATOR_PLUGIN_IID)
