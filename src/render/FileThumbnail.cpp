// SPDX-License-Identifier: AGPL-3.0-or-later
#include "FileThumbnail.h"
#include "io/ArchMaterials.h"
#include <QDir>

#include "OffscreenRenderer.h"
#include "io/NativeFormat.h"
#include "io/ObjIO.h"
#include "io/PrintImport.h"

#include <QBuffer>
#include <QFile>
#include <QJsonObject>
#include <QFileInfo>

namespace forma {

namespace {

QByteArray png(const QImage& img) {
    QByteArray bytes;
    if (img.isNull()) return bytes;
    QBuffer buf(&bytes);
    buf.open(QIODevice::WriteOnly);
    img.save(&buf, "PNG");
    return bytes;
}

} // namespace

QImage fileThumbnail(const QString& path, int size, QString* error, const QList<double>& view) {
    auto fail = [&](const QString& why) {
        if (error) *error = why;
        return QImage();
    };
    size = std::clamp(size, 16, 2048);
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return fail(f.errorString());
    if (f.size() > 2048LL * 1024 * 1024) return fail(QStringLiteral("too big"));
    const QByteArray bytes = f.readAll();
    QByteArray kept;
    if (view.size() != 6 && isPackage(bytes) && embeddedThumbnail(bytes, kept)) {   // (the picture saved with it)
        QImage img = QImage::fromData(kept);
        if (!img.isNull()) return img.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    OffscreenRenderer& r = OffscreenRenderer::instance();
    const QString ext = QFileInfo(path).suffix().toLower();
    if (ext == QLatin1String("materia")) {
        Material m;
        QString err;
        if (!materialFromMateria(bytes, m, &err)) return fail(err);
        MaterialView view;
        view.tiles = 2;
        return r.materialPreview(m, size, view);
    }
    Document doc;
    QString err;
    if (ext == QLatin1String("obj")) {
        if (importObj(doc, path, true, 1.0, &err) < 0) return fail(err);
    } else if (!printImportFormat(path).isEmpty()) {
        double unit = 0.001;
        printFileUnit(path, unit);
        PrintModel pm;
        if (!readPrintFile(path, unit, pm, &err)) return fail(err);
        if (importPrintModel(doc, pm, QFileInfo(path).completeBaseName().toStdString(), &err) == kNone) return fail(err);
    } else {
        QJsonObject v;
        if (!modelFromBytes(bytes, doc.state, &v, &err)) return fail(err);
        if (v.contains("style")) styleFromJson(v["style"].toObject(), doc.style);
    }
    QImage img = view.size() == 6 ? r.modelView(doc.state, Vec3(view[0], view[1], view[2]), Vec3(view[3], view[4], view[5]), size, &doc.style)
                                  : r.modelThumbnail(doc.state, size);
    if (img.isNull()) return fail(QStringLiteral("OpenGL is not available"));
    return img;
}

void keepThumbnailsInFiles() {
    setThumbnailMakers([](const ModelState& st) { return png(OffscreenRenderer::instance().modelThumbnail(st, 256)); },
                       [](const Material& m) {
                           MaterialView view;
                           view.tiles = 2;
                           return png(OffscreenRenderer::instance().materialPreview(m, 256, view));
                       });
}

int writeSurfaceSamples(const QString& dir, int size) {
    if (!QDir().mkpath(dir)) return -1;
    int n = 0;
    for (int i = 0; i < natureMaterialCount(); ++i) {
        const Material& lib = natureMaterial(i);
        if (!lib.surface.any()) continue;
        ModelState st;
        st.materials.push_back(lib);
        // a patch of ground, 6 m square, its top its front
        Mesh& m = st.mesh;
        const double h = 3;
        const Id a = m.addVertexRaw(Vec3(-h, -h, 0)), b = m.addVertexRaw(Vec3(h, -h, 0)), c = m.addVertexRaw(Vec3(h, h, 0)), d = m.addVertexRaw(Vec3(-h, h, 0));
        const Id f = m.addFaceRaw({a, b, c, d}, {}, Vec3(0, 0, 1));
        if (f == kNone) continue;
        m.faces[f].front.material = 0;
        m.touch();
        RenderStyle style;
        style.sky = true, style.ground = false, style.shadows = true;
        style.edges = style.profiles = false;
        style.sunAzimuth = 230, style.sunAltitude = 38;
        const QImage img = OffscreenRenderer::instance().modelView(st, Vec3(-2.6, -2.6, 1.15), Vec3(0.3, 0.3, 0), size, &style);
        const QString base = dir + "/" + QString::fromStdString(lib.name).replace(' ', '_');
        QFile mf(base + ".materia");
        if (img.isNull() || !img.save(base + ".png") || !mf.open(QIODevice::WriteOnly)) continue;
        mf.write(materialToMateria(lib));
        QFile sf(base + ".scena");   // (the patch itself, to open, bake and walk on)
        if (sf.open(QIODevice::WriteOnly)) sf.write(modelToScena(st, QJsonObject{{"style", styleToJson(style)}}));
        ++n;
    }
    return n;
}

} // namespace forma
