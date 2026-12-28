// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - entry point.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <new>
#include "io/NativeFormat.h"
#include "io/AssetLibrary.h"
#include "core/Bake.h"
#include "render/FileThumbnail.h"
#include "render/MaterialBake.h"
#include "app/GameMode.h"
#include "app/Log.h"
#include "app/I18n.h"
#include "app/MainWindow.h"
#include "app/Plugins.h"
#include "app/SurfacePlanting.h"
#include "io/ArchMaterials.h"
#include "io/SurfaceLibrary.h"
#include "app/SelfTest.h"
#include "app/Theme.h"

#include <QTemporaryDir>
#include <QApplication>
#include <QIcon>
#include <QDateTime>
#include <QDesktopServices>
#include <QFileInfo>
#include <QSaveFile>
#include <QMessageBox>
#include <QPushButton>
#include <QUrl>
#include <QCommandLineParser>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QSettings>
#include <QStandardPaths>
#include <QSurfaceFormat>
#include <QTimer>
#include <QElapsedTimer>

namespace {

// Copies the files under `from` that `to` does not have yet.
void copyMissing(const QString& from, const QString& to) {
    const QDir src(from);
    if (!src.exists()) return;
    QDirIterator it(from, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString file = it.next();
        const QString dest = QDir(to).filePath(src.relativeFilePath(file));
        if (QFile::exists(dest)) continue;
        QDir().mkpath(QFileInfo(dest).absolutePath());
        QFile::copy(file, dest);
    }
}

// Carries over what GNUSketch (the name before Forma) kept: settings, and the
// user's prefabs, materials, textures, scripts and plugins. Runs once; the old
// files stay where they are.
void migrateFromGNUSketch() {
    QSettings now;
    if (now.value(QStringLiteral("migratedFromGNUSketch")).toBool()) return;
    QSettings old(QStringLiteral("GNUSketch"), QStringLiteral("GNUSketch"));
    if (now.allKeys().isEmpty())
        for (const QString& k : old.allKeys()) now.setValue(k, old.value(k));
    if (!qEnvironmentVariableIsSet("FORMA_DATA_DIR")) {
        const QDir data(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation));
        const QString oldRoot = data.filePath(QStringLiteral("GNUSketch"));
        for (const char* kind : {"prefabs", "materials", "textures", "scripts"})
            copyMissing(QDir(oldRoot).filePath(QLatin1String(kind)), data.filePath(QStringLiteral("Forma/") + QLatin1String(kind)));
        copyMissing(QDir(oldRoot).filePath(QStringLiteral("GNUSketch/plugins")),
                    QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/plugins"));
    }
    now.setValue(QStringLiteral("migratedFromGNUSketch"), true);
}

} // namespace

// KDE's file previews (Dolphin, the file dialogs) are made by the plugins named in [PreviewSettings] Plugins=: every
// one installed while that list is not written, only those in it once it is (Dolphin writes it when its settings are
// saved), so a list written before Forma was installed leaves Forma's previews (forma.thumbnailer: its id "forma")
// out. Forma adds itself to such a list, once for each file: taken out again by hand, it stays out.
static void enableFilePreviews() {
#if defined(__linux__)
    QSettings done;
    QStringList added = done.value(QStringLiteral("shell/previewsEnabledIn")).toStringList();
    const QString config = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    for (const QString& name : {QStringLiteral("dolphinrc"), QStringLiteral("kdeglobals")}) {
        if (added.contains(name)) continue;
        QFile f(QDir(config).filePath(name));
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) continue;
        QList<QByteArray> lines = f.readAll().split('\n');
        f.close();
        bool inSection = false, changed = false, listed = false;
        for (QByteArray& line : lines) {
            const QByteArray t = line.trimmed();
            if (t.startsWith('[')) {
                inSection = t == "[PreviewSettings]";
                continue;
            }
            if (!inSection || !t.startsWith("Plugins=")) continue;
            listed = true;
            QList<QByteArray> ids = t.mid(8).split(',');
            ids.removeAll(QByteArray());
            if (!ids.contains("forma")) {
                ids.append("forma");
                line = "Plugins=" + ids.join(',');
                changed = true;
            }
        }
        if (changed) {
            QSaveFile out(f.fileName());
            if (!out.open(QIODevice::WriteOnly | QIODevice::Text) || out.write(lines.join('\n')) < 0 || !out.commit()) continue;
            qInfo("file previews: Forma's turned on in %s", qPrintable(f.fileName()));
        }
        if (changed || listed) added << name;   // (no list: every plugin is on, Forma's too, until one is written)
    }
    done.setValue(QStringLiteral("shell/previewsEnabledIn"), added);
#endif
}

// What an event's handler throws and nobody catches would end the program: a step there is no memory for is undone,
// and said, instead.
class FormaApplication : public QApplication {
public:
    using QApplication::QApplication;
    std::function<void(const QString&, bool memory)> onFailed;
    bool notify(QObject* to, QEvent* e) override {
        QString what;
        bool memory = false;
        try {
            return QApplication::notify(to, e);
        } catch (const std::bad_alloc& x) {
            what = QString::fromUtf8(x.what()), memory = true;
        } catch (const std::exception& x) {
            what = QString::fromUtf8(x.what());
        }
        if (!onFailed || telling_) {
            qCritical("failed: %s", qPrintable(what));
            return false;
        }
        // (once it has unwound: not in the middle of the event)
        telling_ = true;
        QTimer::singleShot(0, this, [this, what, memory] {
            onFailed(what, memory);
            telling_ = false;
        });
        return false;
    }

private:
    bool telling_ = false;
};

int main(int argc, char** argv) {
    // a file preview (the system's thumbnailer) needs no window, nor a log of its own each time
    bool thumbnailRun = false, preview = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--thumbnail") == 0 || std::strcmp(argv[i], "-thumbnail") == 0) preview = true;
        if (preview || std::strcmp(argv[i], "--surface-samples") == 0 || std::strcmp(argv[i], "--generate") == 0 || std::strcmp(argv[i], "--plant-surfaces") == 0 || std::strcmp(argv[i], "--materia-from-images") == 0) thumbnailRun = true;
    }
#ifndef Q_OS_WIN   // (Windows' own platform shows nothing either, and it has OpenGL, which "offscreen" there has not)
    // (a file manager's preview: off-screen whatever the session asks of its windows, "wayland;xcb" ...: no display
    // to talk to, as quick as can be)
    if (preview || (thumbnailRun && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))) qputenv("QT_QPA_PLATFORM", "offscreen");
#endif
    QSurfaceFormat fmt;
    // Desktop OpenGL must be requested explicitly: on Wayland/EGL Qt otherwise
    // assumes OpenGL ES, and "GLES 3.3 core" fails with EGL_BAD_MATCH (3009).
    fmt.setRenderableType(QSurfaceFormat::OpenGL);
    fmt.setVersion(3, 3);
    fmt.setProfile(QSurfaceFormat::CoreProfile);
    fmt.setDepthBufferSize(24);
    fmt.setStencilBufferSize(8);
    QSurfaceFormat::setDefaultFormat(fmt); // MSAA is requested by the viewport's own framebuffer


    QApplication::setApplicationName("Forma");
    QApplication::setOrganizationName("Dev1lroot Software");
    QApplication::setApplicationVersion(QStringLiteral(FORMA_VERSION));
    if (!thumbnailRun) forma::Log::start();   // (before the QApplication: what Qt says while starting is in the log too)
    FormaApplication app(argc, argv);
    QApplication::setDesktopFileName(QStringLiteral("forma"));
    migrateFromGNUSketch();
    forma::Theme::applyStored();
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/forma.png")));

    QCommandLineParser parser;
    parser.setApplicationDescription("Dev1lroot Software: Forma, a native 3D sketching tool");
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption selfTest("selftest", "Initialise the renderer, draw a few frames and exit (for CI; use with QT_QPA_PLATFORM=offscreen).");
    parser.addOption(selfTest);
    QCommandLineOption glProbe("gl-probe", "Create an offscreen OpenGL context, render one frame with the real renderer and exit (no window).");
    parser.addOption(glProbe);
    QCommandLineOption bench("render-bench", "Time off-screen frames of a model with each render setting and exit (no window).", "model");
    parser.addOption(bench);
    QCommandLineOption gameBench("game-bench", "Time what Game Mode draws of a model from --spawn towards --yaw, and what each part of it costs, and exit (no window).", "model");
    parser.addOption(gameBench);
    QCommandLineOption ibench("interact-bench", "Time mouse moves with each tool over the model given as the file, then exit.");
    parser.addOption(ibench);
    QCommandLineOption shots("screenshots", "Render the README pictures into a folder and exit (use tools/readme-media.sh).", "dir");
    parser.addOption(shots);
    QCommandLineOption game("game", "Walk around a saved model in the Game Mode window.", "model");
    parser.addOption(game);
    QCommandLineOption spawn("spawn", "Game Mode: where the character stands (x,y,z in meters).", "point", "0,0,0");
    parser.addOption(spawn);
    QCommandLineOption yaw("yaw", "Game Mode: direction the character looks (radians).", "angle", "0");
    parser.addOption(yaw);
    QCommandLineOption bakeOpt("bake", "Bake the model's shadows (with its own saved sun) into it, save it, and exit (no window).", "model");
    parser.addOption(bakeOpt);
    QCommandLineOption bakeDetail("bake-detail", "--bake: texels a metre (default 8).", "texels", "8");
    parser.addOption(bakeDetail);
    QCommandLineOption bakeMats("bake-materials", "Bake the model's materials (one set of pictures for its surfaces; relief, grass layers and strewn things as faces), save it and exit (no window).", "model");
    parser.addOption(bakeMats);
    QCommandLineOption bakeTexels("bake-texels", "--bake-materials: texels a metre (default 32).", "texels", "32");
    parser.addOption(bakeTexels);
    QCommandLineOption bakeLive("bake-live", "--bake-materials: what the surfaces make that stays live (made when opened), not faces: any of relief,things,layers.", "parts");
    parser.addOption(bakeLive);
    QCommandLineOption generateOpt("generate", "Run a generator plugin (\"Tree Generator\" ...) with its last settings, save what it made to --out as a scene and exit (no window).", "generator");
    parser.addOption(generateOpt);
    QCommandLineOption plantOpt("plant-surfaces", "Plant the props (trees, bushes, rocks, crystals) of every surface painted on the model's loose geometry, where it is painted, save (to --out, or over it) and exit (no window).", "model");
    parser.addOption(plantOpt);
    QCommandLineOption libraryOpt("from-library", "--plant-surfaces: first make every material and surface named as one of the library's that one (its pictures, its surface).");
    parser.addOption(libraryOpt);
    QCommandLineOption bakeEstimate("bake-estimate", "--bake-materials: only say what each part would cost, bake nothing.");
    parser.addOption(bakeEstimate);
    QCommandLineOption outOpt("out", "--bake, --bake-materials: save to this file instead of over the model.", "file");
    parser.addOption(outOpt);
    QCommandLineOption thumbOpt("thumbnail", "Write a picture of a model, scene or material file to the PNG file given after it and exit (the system's file previews).", "file");
    parser.addOption(thumbOpt);
    QCommandLineOption thumbView("view", "--thumbnail: draw the model from eye x,y,z towards x,y,z (six numbers, metres).", "numbers");
    parser.addOption(thumbView);
    QCommandLineOption samples("surface-samples", "Write the library's surface materials (.materia) and a picture of each into a folder and exit.", "dir");
    parser.addOption(samples);
    QCommandLineOption thumbSize("size", "--thumbnail: pixels across (default 256).", "px", "256");
    parser.addOption(thumbSize);
    QCommandLineOption fromImages("materia-from-images", "Make a material (.materia, the file given after it) from the pictures given as files (its base colour, normal, roughness, metalness, ambient occlusion, height, opacity: each known by its name) and exit.", "file");
    parser.addOption(fromImages);
    QCommandLineOption materiaName("name", "--materia-from-images: the material's name.", "name");
    parser.addOption(materiaName);
    QCommandLineOption materiaTile("tile", "--materia-from-images: metres one tile of its pictures covers (default 1).", "metres", "1");
    parser.addOption(materiaTile);
    parser.addPositionalArgument("file", "Model to open (.scena, .forma or .obj); with --thumbnail, the picture to write");
    parser.process(app);
    // (the self-test changes settings and the asset library: never the user's own; Qt's test locations, ~/.qttest)
    QTemporaryDir selfTestSettings;   // (a fresh one each run: the test starts from Forma's defaults)
    if (parser.isSet(selfTest)) {
        QStandardPaths::setTestModeEnabled(true);
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, selfTestSettings.path());
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, selfTestSettings.path());
    }

    auto ended = [](int code) { forma::Log::finish(); return code; };
    if (parser.isSet(glProbe)) return ended(forma::runGlProbe());
    if (parser.isSet(gameBench)) {
        const QStringList p = parser.value(spawn).split(',');
        const forma::Vec3 at = p.size() == 3 ? forma::Vec3(p[0].toDouble(), p[1].toDouble(), p[2].toDouble()) : forma::Vec3();
        return ended(forma::runGameBench(parser.value(gameBench), at, parser.value(yaw).toDouble(), 80));
    }
    if (parser.isSet(bench)) return ended(forma::runRenderBench(parser.value(bench), 120));

    if (parser.isSet(samples)) {
        const int n = forma::writeSurfaceSamples(parser.value(samples));
        std::printf("surface samples: %d written to %s\n", n, qPrintable(parser.value(samples)));
        return n > 0 ? 0 : 1;
    }
    if (parser.isSet(fromImages)) {   // (headless: the materials Forma ships are made this way, tools/make_materials.sh)
        forma::Material m;
        QString err;
        if (!forma::materialFromImages(parser.positionalArguments(), m, &err)) return std::fprintf(stderr, "materia: %s\n", qPrintable(err)), 1;
        if (parser.isSet(materiaName)) m.name = parser.value(materiaName).toStdString();
        const double tile = std::clamp(parser.value(materiaTile).toDouble(), 0.01, 1000.0);
        m.setTileSize(tile, tile);
        QFile f(parser.value(fromImages));
        if (!f.open(QIODevice::WriteOnly) || f.write(forma::materialToMateria(m)) <= 0) return std::fprintf(stderr, "materia: can't write %s\n", qPrintable(f.fileName())), 1;
        std::printf("materia: %s (%s)\n", qPrintable(f.fileName()), m.name.c_str());
        return 0;
    }
    if (parser.isSet(thumbOpt)) {
        const QStringList pos = parser.positionalArguments();
        if (pos.isEmpty()) return std::fprintf(stderr, "thumbnail: where to write the picture?\n"), 2;
        QString err;
        QList<double> view;
        for (const QString& n : parser.value(thumbView).split(',', Qt::SkipEmptyParts)) view << n.toDouble();
        const QImage img = forma::fileThumbnail(parser.value(thumbOpt), parser.value(thumbSize).toInt(), &err, view);
        if (img.isNull() || !img.save(pos.first(), "PNG")) return std::fprintf(stderr, "thumbnail: %s\n", qPrintable(err.isEmpty() ? QStringLiteral("could not write it") : err)), 1;
        return 0;
    }
    forma::keepThumbnailsInFiles();   // (.scena and .materia saved from now on keep a picture of themselves)
    if (parser.isSet(plantOpt)) {   // (headless: worlds made by scripts get their trees this way)
        forma::Document doc;
        QJsonObject view;
        QString err;
        const QString path = parser.value(plantOpt);
        const QString out = parser.isSet(outOpt) ? parser.value(outOpt) : path;
        if (!forma::loadNative(doc, path, &view, &err)) return std::fprintf(stderr, "plant-surfaces: %s\n", qPrintable(err)), ended(1);
        if (parser.isSet(libraryOpt)) {
            int n = 0;
            for (forma::Material& m : doc.state.materials) {
                forma::Material lib;
                if (forma::surfaceLibraryMaterial(m.name, lib)) {
                    m = lib, ++n;
                    continue;
                }
                bool found = false;
                for (int i = 0; i < forma::natureMaterialCount() && !found; ++i)
                    if (forma::natureMaterialName(i) == m.name) lib = forma::natureMaterial(i), found = true;
                for (int i = 0; i < forma::architecturalMaterialCount() && !found; ++i)
                    if (forma::architecturalMaterialName(i) == m.name) lib = forma::architecturalMaterial(i), found = true;
                if (found) {
                    const bool keepBlend = m.blend;
                    const float keepOpacity = m.opacity;
                    m = lib, ++n;
                    if (keepBlend) m.blend = true, m.opacity = std::min(m.opacity, keepOpacity);
                }
            }
            std::printf("%d materials and surfaces from the library\n", n);
        }
        int planted = 0;
        for (forma::Id s : forma::plantingSurfaces(doc)) {
            const forma::PlantResult r = forma::plantSurface(doc, s, doc.state.mesh);
            if (!r.ok) return std::fprintf(stderr, "plant-surfaces: %s\n", qPrintable(r.error)), ended(1);
            std::printf("%s: %d planted\n", doc.state.materials[s].name.c_str(), r.planted);
            planted += r.planted;
        }
        // (the dead ones, those planted before and taken away: dropped)
        if (!forma::saveNative(doc, out, view, &err)) return std::fprintf(stderr, "plant-surfaces: %s\n", qPrintable(err)), ended(1);
        std::printf("%d props planted, saved %s\n", planted, qPrintable(out));
        return ended(0);
    }
    if (parser.isSet(generateOpt)) {   // (headless: a generator's result as a scene of its own)
        const QString name = parser.value(generateOpt);
        if (!parser.isSet(outOpt)) return std::fprintf(stderr, "generate: where to save it? (--out)\n"), ended(2);
        forma::GeneratorPlugin* gen = nullptr;
        QStringList names;
        for (const forma::LoadedPlugin& p : forma::Plugins::all())
            if (p.generator) {
                names << p.generator->commandName();
                if (p.generator->commandName().compare(name, Qt::CaseInsensitive) == 0) gen = p.generator;
            }
        if (!gen) return std::fprintf(stderr, "generate: no generator \"%s\" (there are: %s)\n", qPrintable(name), qPrintable(names.join(", "))), ended(1);
        forma::Generated made;
        QString why;
        if (!gen->generate(made, &why)) return std::fprintf(stderr, "generate: %s\n", qPrintable(why)), ended(1);
        forma::Document doc;
        std::vector<forma::Id> to;
        for (forma::Material& m : made.materials) doc.state.materials.push_back(std::move(m)), to.push_back(forma::Id(doc.state.materials.size()) - 1);
        auto remap = [&](forma::Id& m) { m = m >= 0 && m < (forma::Id)to.size() ? to[m] : forma::kNone; };
        for (forma::Face& f : made.mesh.faces) remap(f.front.material), remap(f.back.material);
        for (forma::Vertex& v : made.mesh.vertices)
            for (forma::PaintWeight& w : v.paint) remap(w.material);
        forma::ComponentDef def;
        def.name = made.name.empty() ? name.toStdString() : made.name;
        def.uid = forma::newComponentUid();
        def.mesh = std::move(made.mesh);
        def.mesh.touch();
        const size_t faces = def.mesh.aliveFaceCount();
        doc.state.defs.push_back(std::move(def));
        forma::Instance in;
        in.def = 0;
        doc.state.instances.push_back(in);
        QString err;
        if (!forma::saveNative(doc, parser.value(outOpt), QJsonObject(), &err)) return std::fprintf(stderr, "generate: %s\n", qPrintable(err)), ended(1);
        std::printf("generated %s: %zu faces, %zu materials, saved %s\n", doc.state.defs[0].name.c_str(), faces, doc.state.materials.size(), qPrintable(parser.value(outOpt)));
        return ended(0);
    }
    if (parser.isSet(bakeMats)) {   // (headless: the lobby and other worlds are baked this way)
        forma::Document doc;
        QJsonObject view;
        QString err;
        const QString path = parser.value(bakeMats);
        const QString out = parser.isSet(outOpt) ? parser.value(outOpt) : path;
        if (!forma::loadNative(doc, path, &view, &err)) return std::fprintf(stderr, "bake-materials: %s\n", qPrintable(err)), ended(1);
        if (view.contains("style")) forma::styleFromJson(view["style"].toObject(), doc.style);
        const std::shared_ptr<const forma::BakeData> shadows = doc.state.bake;
        forma::MaterialBakeSettings s;
        s.texelsPerMeter = parser.value(bakeTexels).toDouble();
        const QStringList live = parser.value(bakeLive).split(',', Qt::SkipEmptyParts);
        s.reliefFaces = !live.contains("relief"), s.thingFaces = !live.contains("things"), s.layerFaces = !live.contains("layers");
        if (parser.isSet(bakeEstimate)) {
            forma::MaterialBakeSettings probe = s;
            probe.estimateOnly = true;
            forma::MaterialBakeReport r;
            std::string e;
            if (!forma::bakeMaterials(doc.state, doc.style, probe, &r, &e)) return std::fprintf(stderr, "bake-materials: %s\n", e.c_str()), ended(1);
            const auto& est = r.estimate;
            const forma::MaterialBakeCost c = forma::MaterialBakeCost::of(est, s.texelsPerMeter, s.texelsPerMeter);
            std::printf("pictures: %d page(s) of %d px, ~%.1f MB\n", c.pages, c.pageSize, c.pictures / 1e6);
            std::printf("relief:   %zu triangles, ~%.1f MB as faces\n", est.relief, c.relief / 1e6);
            std::printf("things:   %zu triangles, ~%.1f MB as faces\n", est.things, c.things / 1e6);
            std::printf("layers:   %zu triangles, ~%.1f MB as faces (%zu triangles made when opened over relief faces)\n", est.layers, c.layers / 1e6,
                        est.layersOnFacedRelief);
            return ended(0);
        }
        forma::MaterialBakeReport rep;
        std::string berr;
        QElapsedTimer clock;
        clock.start();
        auto said = std::make_shared<int>(-1);
        auto progress = [&clock, said](double f) {
            const int pc = int(f * 100);
            if (pc / 5 != *said / 5) std::fprintf(stderr, "  %3d%%  %.1f s\n", pc, clock.elapsed() / 1000.0), *said = pc;
            return true;
        };
        if (!forma::bakeMaterials(doc.state, doc.style, s, &rep, &berr, progress)) return std::fprintf(stderr, "bake-materials: %s\n", berr.c_str()), ended(1);
        std::printf("baked materials of %s: %s\n", qPrintable(path), rep.text().c_str());
        if (shadows) {   // (it had baked shadows: baked again, for the new geometry, as they were baked)
            forma::BakeSettings bs;
            bs.sun = shadows->sun, bs.texelsPerMeter = shadows->texelsPerMeter, bs.pageSize = shadows->pageSize;
            auto sh = std::make_shared<forma::BakeData>();
            if (!forma::bakeShadows(doc.state, bs, *sh, {}, &berr)) return std::fprintf(stderr, "bake-materials: shadows: %s\n", berr.c_str()), ended(1);
            doc.state.bake = sh;
            std::printf("shadows baked again: %zu faces on %zu page(s)\n", sh->charts.size(), sh->pages.size());
        }
        if (!forma::saveNative(doc, out, view, &err)) return std::fprintf(stderr, "bake-materials: %s\n", qPrintable(err)), ended(1);
        std::printf("saved %s\n", qPrintable(out));
        return ended(0);
    }
    if (parser.isSet(bakeOpt)) {   // (headless: for builds; the sun as the model's view keeps it)
        forma::Document doc;
        QJsonObject view;
        QString err;
        const QString path = parser.value(bakeOpt);
        if (!forma::loadNative(doc, path, &view, &err)) return std::fprintf(stderr, "bake: %s\n", qPrintable(err)), ended(1);
        if (view.contains("style")) forma::styleFromJson(view["style"].toObject(), doc.style);
        forma::BakeSettings s;
        s.sun = doc.style.sunDirection(), s.texelsPerMeter = parser.value(bakeDetail).toDouble();
        auto out = std::make_shared<forma::BakeData>();
        std::string berr;
        if (!forma::bakeShadows(doc.state, s, *out, {}, &berr)) return std::fprintf(stderr, "bake: %s\n", berr.c_str()), ended(1);
        doc.state.bake = out;
        if (!forma::saveNative(doc, parser.isSet(outOpt) ? parser.value(outOpt) : path, view, &err)) return std::fprintf(stderr, "bake: %s\n", qPrintable(err)), ended(1);
        std::printf("baked %s: %zu faces on %zu page(s) of %d px, %.3g texels/m\n", qPrintable(path), out->charts.size(), out->pages.size(),
                    out->pageSize, out->texelsPerMeter);
        return ended(0);
    }
    if (parser.isSet(game)) {
        const QStringList p = parser.value(spawn).split(',');
        const forma::Vec3 feet = p.size() == 3 ? forma::Vec3(p[0].toDouble(), p[1].toDouble(), p[2].toDouble()) : forma::Vec3();
        return ended(forma::runGameWindow(parser.value(game), feet, parser.value(yaw).toDouble()));
    }

    if (!parser.isSet(selfTest) && !parser.isSet(shots) && !parser.isSet(ibench)) enableFilePreviews();
    // The interface language (tests and pictures stay in English unless FORMA_LANGUAGE says otherwise).
    if (parser.isSet(selfTest) || parser.isSet(shots) || parser.isSet(ibench))
        forma::i18n::install(app, qEnvironmentVariable("FORMA_LANGUAGE", QStringLiteral("en")));
    else
        forma::i18n::install(app);
    forma::MainWindow w;
    if (!parser.positionalArguments().isEmpty()) w.openFile(parser.positionalArguments().first());
    app.onFailed = [&w](const QString& what, bool memory) { w.failed(what, memory); };
    w.show();

    if (parser.isSet(shots)) {
        const QString dir = parser.value(shots);
        QTimer::singleShot(300, &w, [&w, dir] { QApplication::exit(forma::runScreenshots(w, dir)); });
    }
    if (parser.isSet(ibench)) {
        QTimer::singleShot(300, &w, [&w] { QApplication::exit(forma::runInteractBench(w)); });
    }
    if (parser.isSet(selfTest)) {
        QTimer::singleShot(300, &w, [&w] { QApplication::exit(forma::runSelfTest(w)); });
    }
    // The run before crashed: say where its log is (not in the scripted runs)
    const bool scripted = parser.isSet(selfTest) || parser.isSet(shots) || parser.isSet(ibench);
    if (!scripted && !forma::Log::crashedRun().isEmpty())
        QTimer::singleShot(800, &w, [&w] {
            QMessageBox box(QMessageBox::Warning, QStringLiteral("Forma"),
                            (forma::Log::crashedForMemory()
                                 ? QStringLiteral("The computer ran out of memory last time, and Forma was closed for it. What it was doing is in its log:\n%1")
                                 : QStringLiteral("Forma closed unexpectedly last time. What it was doing, and where it crashed, is in its log:\n%1"))
                                .arg(forma::Log::crashedRun()),
                            QMessageBox::Ok, &w);
            QPushButton* open = box.addButton(QStringLiteral("Open Log Folder"), QMessageBox::ActionRole);
            // (what it autosaved last, if anything)
            const QString autosaved = forma::MainWindow::newestAutosave();
            QPushButton* recover = nullptr;
            if (!autosaved.isEmpty()) {
                box.setInformativeText(QStringLiteral("Its last autosave, of %1, can be recovered.")
                                           .arg(QFileInfo(autosaved).lastModified().toString(QStringLiteral("HH:mm, d MMM"))));
                recover = box.addButton(QStringLiteral("Recover Autosave"), QMessageBox::AcceptRole);
            }
            box.exec();
            if (box.clickedButton() == open) QDesktopServices::openUrl(QUrl::fromLocalFile(forma::Log::crashFolder()));
            else if (recover && box.clickedButton() == recover) w.recoverAutosave(autosaved);
        });
    return ended(app.exec());
}
