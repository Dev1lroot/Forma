// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - the small window of a component's game behaviour: its class, its
// name and target as in Valve Hammer, its animation states and its script.
#pragma once

#include "core/Document.h"

#include <QWidget>

#include <functional>
#include <optional>
#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;
class QTabWidget;
class QToolButton;

namespace forma {

class FormatPlugin;
class Viewport;

class EntityProperties : public QWidget {
    Q_OBJECT
public:
    EntityProperties(Document* doc, Viewport* vp, QWidget* parent = nullptr);
    void setInstance(Id instance);
    void refresh();
    // Stores the text of the script editor if it changed.
    void applyScript();
    // func_water: stores the underwater shader's text if it changed (empty: Spatia's default, Strata's look).
    void applyShader();
    // Sets the class as the combo box does, giving it a script if it has none.
    void setClass(const QString& classname);
    void choosePreset(const QString& name);
    void setPhysics(bool on, double mass);
    void setCollides(bool on);   // walked on and bumped into (Game Mode, Spatia), or only seen
    QPlainTextEdit* scriptEdit() const { return script_; }
    QPlainTextEdit* shaderEdit() const { return shader_; }
    // The underwater shader shown when a func_water has none of its own: Strata's look, written out.
    static const QString& underwaterTemplate();
    QString message() const;
    // Targets tab.
    void addTarget(const std::string& name, double delay);
    void setTarget(int row, const std::string& name, double delay);
    void removeTarget(int row);
    // Sources tab: another entity starts or stops firing this one.
    void addSource(Id instance);
    void removeSource(Id instance);
    // The entities that fire this one.
    std::vector<Id> sources();
    int targetRows() const;
    int sourceRows() const;

signals:
    void recordRequested();

protected:
    void closeEvent(QCloseEvent* e) override;

private:
    Instance* instance();
    ComponentDef* definition();
    void edit(const char* op, const std::function<void(EntityProps&)>& fn);
    void fillPresets();
    void refreshTargets();
    void refreshSources();
    QStringList otherNames();
    Document* doc_;
    Viewport* vp_;
    Id inst_ = kNone;
    QLabel* title_;
    QComboBox* class_;
    QLineEdit* name_;
    QTabWidget* tabs_;
    QTableWidget* targets_;
    QTableWidget* sources_;
    QComboBox* addSource_;
    QLabel* sourcesHint_;
    QComboBox* start_;
    QListWidget* states_;
    QCheckBox* physics_;
    QCheckBox* collides_;
    QDoubleSpinBox* mass_;
    QDoubleSpinBox* friction_;
    QDoubleSpinBox* bounce_;
    QPushButton* record_;
    QPushButton* goTo_;
    QPushButton* rename_;
    QPushButton* remove_;
    QComboBox* preset_;
    QPlainTextEdit* script_;
    QWidget* physicsPage_;
    QWidget* animationPage_;    // (hidden for what doesn't move: water, detail)
    QWidget* scriptsPage_;
    QWidget* targetsPage_;
    QWidget* sourcesPage_;
    QWidget* waterPage_;        // (the Water tab: only for func_water)
    QCheckBox* waterTinted_;
    QToolButton* waterColor_;
    QDoubleSpinBox* visibility_;
    QPlainTextEdit* shader_;
    std::optional<std::string> lastShader_;   // the stored shader the editor last showed
    QLabel* message_;
    // tabs of plugins (plugin/FormatPlugin.h): each its own page, hidden when it has nothing to show
    struct PluginTab { FormatPlugin* plugin; QWidget* page; };
    std::vector<PluginTab> pluginTabs_;
    void refreshPluginTabs();
    bool updating_ = false;
};

} // namespace forma
