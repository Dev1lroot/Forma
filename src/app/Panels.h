// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - "Default Tray" panels: Entity Info, Materials, Styles, Instructor.
#pragma once

#include "Tool.h"
#include "core/Document.h"

#include <QWidget>

class QLabel;
class QLineEdit;
class QCheckBox;
class QPushButton;
class QToolButton;
class QListWidget;
class QListWidgetItem;
class QComboBox;
class QSlider;
class QStackedWidget;
class QTextBrowser;
class QDoubleSpinBox;
class QVBoxLayout;
class QButtonGroup;
class QTimer;

namespace forma {

class Viewport;
class MaterialEditor;

class EntityInfoPanel : public QWidget {
    Q_OBJECT
public:
    EntityInfoPanel(Document* doc, Viewport* vp, QWidget* parent = nullptr);
    void refresh();

private:
    void applyEdgeFlags();
    Document* doc_;
    Viewport* vp_;
    QLabel* title_;
    QLabel* swatch_;
    QLabel* matName_;
    QLabel* measureLabel_;
    QLabel* measure_;
    QCheckBox* soft_;
    QCheckBox* smooth_;
    QCheckBox* hidden_;
    QPushButton* reverse_;
    QWidget* edgeBox_;
    QWidget* faceBox_;
    bool updating_ = false;
};

class MaterialsPanel : public QWidget {
    Q_OBJECT
public:
    MaterialsPanel(Document* doc, Viewport* vp, QWidget* parent = nullptr);
    void refresh();
    // Adds a texture material from an image file. Returns its id or kNone.
    Id addImageMaterial(const QString& path);
    // Makes a new PBR material the current one and opens it for editing.
    Id createMaterial();
    MaterialEditor* editor() const { return editor_; }
    QListWidget* list() const { return list_; }
    void chooseRow(int row);
    void showLibrary(int index);
    // The categories of the Select page.
    // (Standard: the materials in the materials folders, the ones Forma ships and those saved there: AssetLibrary)
    enum Library { InModel, Architectural, Nature, Standard, Colors, Textures };

    const std::vector<Material>& colorLibrary() const { return colorLib_; }
    const std::vector<Material>& textureLibrary() const { return textureLib_; }

signals:
    void materialChosen();
    void browserRequested();
    void editorRequested();

protected:
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    void rebuildList();
    void chooseItem(QListWidgetItem* item);
    void showTab(int page);
    void fillGlobes();
    QPixmap swatch(const Material* m, int size) const;
    Id ensureInModel(const Material& m);

    Document* doc_;
    Viewport* vp_;
    QLabel* preview_;
    QLineEdit* name_;
    QComboBox* library_;
    QListWidget* list_;
    QStackedWidget* pages_;
    QToolButton* selectTab_;
    QToolButton* editTab_;
    MaterialEditor* editor_;
    QTimer* globeTimer_;
    std::vector<Material> colorLib_, textureLib_;
    std::vector<Material> standardLib_;   // (read when first shown, again when its files change)
    QStringList standardFiles_;
    void loadStandard();
    uint64_t listRevision_ = 0;
    bool updating_ = false;
};

// Direction and strength of the sunlight.
class SunPanel : public QWidget {
    Q_OBJECT
public:
    SunPanel(Document* doc, Viewport* vp, QWidget* parent = nullptr);
    void refresh();

signals:
    void styleChanged();

private:
    void apply();
    Document* doc_;
    Viewport* vp_;
    QCheckBox* sun_;
    QCheckBox* shadows_;
    QCheckBox* cinematic_;
    QDoubleSpinBox* rays_;
    QDoubleSpinBox* azimuth_;
    QDoubleSpinBox* altitude_;
    QDoubleSpinBox* intensity_;
    bool updating_ = false;
};

class StylesPanel : public QWidget {
    Q_OBJECT
public:
    StylesPanel(Document* doc, Viewport* vp, QWidget* parent = nullptr);
    void refresh();

signals:
    void styleChanged();

private:
    void apply();
    Document* doc_;
    Viewport* vp_;
    QToolButton* toggles_[7];   // StyleToggles: X-ray .. Shaders
    QToolButton* hiddenLine_;
    QCheckBox* edges_;
    QCheckBox* backEdges_;
    QCheckBox* profiles_;
    QDoubleSpinBox* profileW_;
    QCheckBox* sky_;
    QCheckBox* ground_;
    QCheckBox* axes_;
    QCheckBox* guides_;
    QCheckBox* hiddenGeom_;
    QPushButton* skyColor_;
    QPushButton* groundColor_;
    QPushButton* bgColor_;
    QPushButton* frontColor_;
    QPushButton* backColor_;
    bool updating_ = false;
};

// Brush settings of the Terraform tools (Mountain, Pit, Flatten).
class TerrainPanel : public QWidget {
    Q_OBJECT
public:
    TerrainPanel(Document* doc, Viewport* vp, const std::vector<QAction*>& tools, QWidget* parent = nullptr);
    void refresh();
    // The tool shown: the Surface Painter and the Water brush have settings of their own.
    void setTool(ToolId id);

private:
    void apply();
    void fillSurfaces();
    void editSurfaceChosen(bool asNew);
    Document* doc_;
    Viewport* vp_;
    ToolId tool_ = ToolId::Mountain;
    QLineEdit* radius_;
    QLabel* forceLabel_;
    QDoubleSpinBox* force_;
    QWidget* surfaceBox_;
    QComboBox* surface_;
    QSlider* surfDensity_;
    QLabel* surfDensityValue_;
    QDoubleSpinBox* surfScale_;
    QWidget* waterBox_;
    QDoubleSpinBox* waterDepth_;
    QLabel* densityLabel_;
    QWidget* paintBox_;        // the Texture Brush: the material chosen, or a colour
    QComboBox* paintKind_;
    QPushButton* paintColor_;
    uint64_t surfacesRevision_ = 0;
    QSlider* hardness_;
    QLabel* hardnessValue_;
    QDoubleSpinBox* density_;
    bool updating_ = false;
};

class InstructorPanel : public QWidget {
    Q_OBJECT
public:
    explicit InstructorPanel(QWidget* parent = nullptr);
    void showTool(ToolId id);

private:
    QTextBrowser* text_;
};

} // namespace forma
