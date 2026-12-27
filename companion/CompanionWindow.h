// SPDX-License-Identifier: AGPL-3.0-or-later
// Game Creator Companion - its window: a game's levels, HUD, sounds, player and look, Play, and Build Game.
#pragma once

#include "GameProject.h"
#include "Packager.h"

#include <QMainWindow>
#include <QProcess>
#include <QTemporaryDir>

#include <memory>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QSpinBox;
class QStackedWidget;
class QTableWidget;

namespace forma {

class CompanionWindow : public QMainWindow {
    Q_OBJECT
public:
    CompanionWindow();
    ~CompanionWindow() override;
    bool open(const QString& project);
    // A model Forma has open: a level of the game (asked for when a project is there or made).
    void offerLevel(const QString& file);
    void addLevels(const QStringList& files);
    const GameProject& project() const { return project_; }
    bool isDirty() const { return dirty_; }
    bool play();
    bool build(const QString& folder, bool windows, bool linux_);   // (also what the tests call)

protected:
    void closeEvent(QCloseEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    QWidget* makeStart();
    QWidget* makeEditor();
    void show(const GameProject& p);   // the project into the fields
    void take();                       // the fields into the project
    void touched();
    void retitle();
    void newProject();
    void openDialog();
    bool save();
    bool keep();                       // before the project goes: saved, thrown away, or (false) stay
    void buildDialog();
    void fillLevels();
    void say(const QString& text);
    bool work(const QString& title, const std::function<bool(PackJob&, QString*)>& f);   // on a thread, a window saying how it goes
    void remember(const QString& file);

    GameProject project_;
    bool open_ = false, dirty_ = false, filling_ = false;
    QStringList offered_;
    QStackedWidget* pages_;
    QTableWidget* levels_;
    QLineEdit *name_, *version_, *author_, *ui_, *page_, *sounds_, *icon_;
    QLabel* iconView_;
    QComboBox *start_, *quality_;
    QCheckBox *fullscreen_, *menuFirst_;
    QSpinBox *width_, *height_;
    QVector<QPair<QDoubleSpinBox*, double GameProject::*>> body_;
    QPlainTextEdit* log_;
    QList<QAction*> needProject_;
    QTemporaryDir temp_;
    QProcess* game_ = nullptr;
};

} // namespace forma
