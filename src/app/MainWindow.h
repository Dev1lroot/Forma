// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - main application window.
#pragma once

#include <functional>

#include "Inference.h"
#include "Tool.h"
#include "core/Document.h"

#include <QJsonObject>
#include <QImage>
#include <QMainWindow>

#include <map>
#include <memory>
#include <optional>

class QGridLayout;
class QJsonObject;
class QAction;
class QActionGroup;
class QLabel;
class QMimeData;
class QLineEdit;
class QDockWidget;
class QProcess;
class QTemporaryDir;

#include "core/Animus.h"

namespace animus {
struct PrimitiveParams; // (core/Primitives.h)
}

namespace forma {

class Api;
class Session;
class FormatPlugin;
class ToolPlugin;
class GeneratorPlugin;
struct PartChoice;
struct GearRef;
enum class PartFamily;

class Viewport;
class EntityInfoPanel;
class MaterialsPanel;
class StylesPanel;
class InstructorPanel;
class TerrainPanel;
class SunPanel;
class ScenePanel;
class EntityProperties;
class HierarchyPanel;
class MaterialEditor;
class MaterialBrowser;
class PrefabBrowser;
struct EffectDef;
class PropertiesPanel;
class PlacementSettings;
class AnimatorPanel;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow();
    ~MainWindow() override;
    bool openFile(const QString& path);
    // A message in the status bar, in the interface's language (for ms milliseconds; 0: until the next).
    void say(const QString& message, int ms = 0);
    // Writes a prefab file of the instance's component; returns its path, or
    // empty with a message in the status bar.
    QString savePrefabOf(Id instance, const QString& name);
    // Attaches a prefab to the cursor; the next click places it.
    bool startPrefabPlacement(const QString& path);
    // Builds a primitive as a new component and attaches it to the cursor.
    bool startPrimitivePlacement(const PrimitiveParams& params);
    // Builds a standard part (screw, nut, washer, gear, rack) as a new
    // component and attaches it to the cursor.
    bool startPartPlacement(const PartChoice& part);
    // Records the open component's geometry as a state. False if none is open.
    bool recordState(const QString& name);
    // Autosave (every 5 minutes, while the model has unsaved changes): a copy in <app data>/autosave, never over
    // the model's own file. The newest one there (empty if none), and opening it as the model it was saved from.
    static QString newestAutosave();
    bool recoverAutosave(const QString& path);
    // Something threw (no memory for it, mostly) where nobody caught it: the step begun is undone, and it is said.
    void failed(const QString& what, bool memory);
    EntityProperties* entityProperties();
    MaterialBrowser* materialBrowser();
    PrefabBrowser* prefabBrowser();
    MaterialEditor* materialEditor();

protected:
    void closeEvent(QCloseEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    void buildActions();
    void buildMenus();
    void buildToolbars();
    void buildTray();
    void buildStatusBar();
    QAction* toolAction(ToolId id, const QString& text, const QString& shortcut);
    void onDocChanged();
    void onSelectionChanged();
    void updateTitle();
    void updateUndoActions();
    void syncStyleActions();

    bool maybeSave();
    void passwordProtection();   // File > Password Protection
    // readModelFile in a busy window, asking for a protected scene's password until it is right or given up (then err
    // is empty)
    bool readAsking(class BusyWindow& busy, const QString& path, animus::ModelState& read, QJsonObject* view, QString* err,
                    struct SceneAccess& access);
    void autosave();
    void clearAutosave();   // (its copy is not needed: saved, or the changes discarded)
    void waitForAutosave();
    // A part from a dialog goes here (its base centre) instead of following the cursor: where it was shown
    std::optional<Vec3> placeAt_;
    QByteArray viewThumbnail();   // the file's picture: the model as the main view shows it (PNG)
    // An opened .scena (or zipped .forma) without a picture gets one (on a thread of its own: the file rewritten)
    void giveFileThumbnail(const QString& path);
    class QThread* thumbnailThread_ = nullptr;
    class QTimer* autosaveTimer_ = nullptr;
    // Every few seconds: how much memory is held (logged when it grew), and when the computer runs out of it the
    // undo history is let go, before the system stops the program for it.
    void watchMemory();
    long loggedMemory_ = 0;
    class QThread* autosaveThread_ = nullptr;
    QString autosaveFile_;   // what this window's last autosave wrote
    void newFile();
    void open();
    bool save();
    bool saveAs();
    void importObj(QString path = {});   // (as loose geometry of the open model)
    // File > Import > Files… and drag and drop: any number of files (and folders) at
    // once. One file goes in as it always has; several model files each become a
    // component, laid side by side, in one undo step (FORMATS.md: Mass import).
    void importFilesDialog();
    void importFiles(const QStringList& paths);
    void exportObj();
    void exportPart(const QString& ext);        // (the body alone, .forma, or the bones, .spina: FORMATS.md)
    void importSpina(QString path = {});
    void importMateria(QString path = {});
    void exportGltf();
    void exportStl();
    // 3D printing exports (io/PrintExport.h); asks for the unit, defaulting to the model's.
    void exportForPrint(int format);
    // 3D printing files (io/PrintImport.h): asks for the unit when the file has none.
    void importForPrint(const QString& ext);
    bool importPrintFile(const QString& path, bool intoEmpty);
    // Which unit the numbers of a unitless print file are in; false if cancelled.
    bool askPrintUnit(const QString& title, double& metersPerUnit);
    void showSettings();
public:
    // Open Recent: most recent first, missing files dropped.
    QStringList recentFiles() const;
    void addRecentFile(const QString& path);
    void clearRecentFiles();
private:
    void rebuildRecentMenu();
    void fillCheckpointMenu(QMenu* menu);
    class QMenu* recentMenu_ = nullptr;
    // file format plugins (Plugins.h): File > Import / Export entries, Help > Plugins
    // With `report`, what went wrong (or what the plugin had to say) is added to it instead of shown.
    bool importWithPlugin(FormatPlugin* f, const QString& path, bool intoEmpty, QStringList* report = nullptr);
    void importPlugin(FormatPlugin* f);
    void exportPlugin(FormatPlugin* f);
    void showPlugins();
    void runGeneratorPlugin(GeneratorPlugin* g);
    void runToolPlugin(ToolPlugin* t); // Extensions > (a tool plugin's command)
public:
    // File > Export Selection: runs an export (a File > Export entry, or
    // saving as .forma when empty) on a model holding only the selection.
    // Returns false when nothing is selected.
    bool exportSelection(const std::function<void()>& exportFn = {});
    // What the exports write: the document, or the selection while
    // exportSelection runs one.
    const Document& exportDoc() const { return exportSource_ ? *exportSource_ : doc_; }
private:
    QString exportTitle(const QString& format) const;
    const Document* exportSource_ = nullptr;
    class QMenu* exportSelMenu_ = nullptr;

    void copySelection(bool cut);
    void paste();
    void deleteSelection();
    void selectAll();
    void hideSelection();
    void unhideAll();
    void reverseFaces();
    void softenSelection(bool soft);
    void textureFitSelection(bool fit);
    void shareTextureSelection(); // Texture > Shared UV Map: the selected faces mapped as one surface
    void deleteGuides();
    void modelInfo();
    void repairGeometry();
    void roundCorners();
    void insertPrimitive();
    void insertPart(PartFamily family);
    // The model's gears (selected placements first) that a new gear can fit.
    std::vector<GearRef> gearsInModel() const;
    // A new component of the mesh, following the cursor; one undo step.
    // A new component of the mesh on the cursor (or, with `at`, put right
    // there and selected); `extra` is kept with its definition.
    // materials: the mesh's faces name them by place (0, 1 ...); added with it (or the model's own when the same)
    bool startMeshPlacement(Mesh mesh, const std::string& name, const std::string& extra = {}, const Mat4* at = nullptr,
                            std::vector<Material> materials = {});
    // The new instance (inside an open operation) follows the cursor until a
    // click places it; commits or cancels the operation.
    bool attachToCursor(Id inst);
    void makeComponent();
    void saveAsPrefab();
    void promptRecordState();
    void showEntityProperties();
    void addCameraFromView();
    void makeUnique();
    void insertStairs();            // Draw > Stairs > Stairs (StairsDialog.h)
    void stairsFromRamp();          // ... > Stairs from Ramp: in the place of the selected ramp
    void makeGearsFromSelected();   // Draw > Mechanical > Make Gears from Selected (GearUpDialog.h)
    void explode();
    void editComponent();
    void traceImage();
    void runEffect(const EffectDef& def, bool repeat);
    void openGameCreator();   // Build menu: the Game Creator Companion, with the open model as a level
    void launchGame(const Vec3& feet, double yaw, bool native = false);
    void about();
    void showShortcuts();
    void contextMenu(const QPoint& globalPos, const PickResult& pick);
    QJsonObject viewState() const;
    void applyViewState(const QJsonObject& o);

    Document doc_;
    Viewport* viewport_ = nullptr;        // the view being worked in (the menus, the tools' box act on it)
    // the views: the main one (3D), with Top, Front and Left beside it when split in four, and any opened in windows
    Viewport* mainView_ = nullptr;
    QWidget* viewArea_ = nullptr;
    QGridLayout* viewGrid_ = nullptr;
    std::vector<Viewport*> views_;
    std::vector<Viewport*> fourViews_;    // (Top, Front, Left: while split)
    bool syncingViews_ = false;
    qint64 othersPaintedAt_ = 0;
    void wireView(Viewport* v);           // its signals to the window (every view's alike)
    void setFourViews(bool on);
    Viewport* newViewWindow();            // a 3D view in a window of its own
    void dropView(Viewport* v);
    QAction* fourViewsAct_ = nullptr;
    QAction* poseModeAct_ = nullptr;
    QAction* restPoseAct_ = nullptr;
    EntityInfoPanel* entityInfo_ = nullptr;
    MaterialsPanel* materials_ = nullptr;
    StylesPanel* styles_ = nullptr;
    InstructorPanel* instructor_ = nullptr;
    TerrainPanel* terrain_ = nullptr;
    SunPanel* sun_ = nullptr;
    ScenePanel* scene_ = nullptr;
    EntityProperties* entityProps_ = nullptr;
    HierarchyPanel* hierarchy_ = nullptr;
    class BonesPanel* bones_ = nullptr;
    QDockWidget* hierarchyDock_ = nullptr;
    QAction* sceneAct_ = nullptr;      // Scene toolbar: shows the Properties panel
    PropertiesPanel* properties_ = nullptr;
    PlacementSettings* placement_ = nullptr;
    AnimatorPanel* animator_ = nullptr;
    QDockWidget *propertiesDock_ = nullptr, *materialsDock_ = nullptr, *instructorDock_ = nullptr, *environmentDock_ = nullptr,
                *animatorDock_ = nullptr;
    void applyUiSizes(); // icon size from Window > Settings
    MaterialEditor* materialEditor_ = nullptr;
    MaterialBrowser* materialBrowser_ = nullptr;
    PrefabBrowser* prefabBrowser_ = nullptr;
    const EffectDef* lastEffect_ = nullptr;
    QProcess* game_ = nullptr;
    std::unique_ptr<QTemporaryDir> gameDir_;

    QLabel* statusLabel_ = nullptr;
    QLabel* vcbLabel_ = nullptr;
    QLineEdit* vcbEdit_ = nullptr;

    std::map<ToolId, QAction*> toolActions_;
    QActionGroup* toolGroup_ = nullptr;
    QAction *undoAct_ = nullptr, *redoAct_ = nullptr;
    QAction *perspectiveAct_ = nullptr, *parallelAct_ = nullptr;
    QAction *xrayAct_ = nullptr, *backEdgesAct_ = nullptr, *axesAct_ = nullptr, *guidesAct_ = nullptr,
            *hiddenAct_ = nullptr, *edgesAct_ = nullptr, *profilesAct_ = nullptr, *shadowsAct_ = nullptr, *cinematicAct_ = nullptr, *aoAct_ = nullptr,
            *antialiasAct_ = nullptr, *sunAct_ = nullptr, *cullAct_ = nullptr, *objectsAct_ = nullptr, *solidsAct_ = nullptr;
    std::map<int, QAction*> faceStyleActs_; // the exclusive ones left: Hidden Line, Bone Weight Paint
    QAction* styleToggleActs_[7] = {};      // StyleToggles: X-ray .. Shaders, each on its own
    std::map<QString, QAction*> acts_;

    // Pastes images from the clipboard (image data or image files) as planes.
    bool pasteImages(const QMimeData* md);

    // The Render menu: captures, vector pictures and blueprints (RenderMenu.cpp)
public:
    // The 3D view (or, camera != kNone, what that camera of the model sees) as an image: saved to path
    // (asked for when empty and out is null), or answered in out. False when it could not be made.
    bool captureView(Id camera, const QString& path = {}, QImage* out = nullptr);
    void vectorPicture(bool selectionOnly);
    void createBlueprint(bool wholeModel);
    void mapTextureDialog(); // Texture > Map Texture…: one surface or projected, turned in 3D, previewed (modal)
    QString drawingName() const; // a selected component's name, else the file's
private:
    void buildRenderMenu();

    // Collaborate menu, the command API and the Script Console (Collab.cpp)
public:
    Api& api() { return *api_; }
    Session& session() { return *session_; }
private:
    void buildCollab();
    void addViewMethods();
    void hostSession();
    void joinSession();
    void updateCollabUi();
    void showScriptConsole();
    std::unique_ptr<Api> api_;
    Session* session_ = nullptr;
    class QMenu* collabMenu_ = nullptr;
    QLabel* collabLabel_ = nullptr;
    QDockWidget* scriptDock_ = nullptr;
    class HistoryPanel* history_ = nullptr;
    QDockWidget* historyDock_ = nullptr;
    class QTimer* presenceTimer_ = nullptr;
    QJsonObject lastPresence_;
};

} // namespace forma
