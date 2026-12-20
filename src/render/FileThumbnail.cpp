// SPDX-License-Identifier: AGPL-3.0-or-later
#include "FileThumbnail.h"
#include "io/ArchMaterials.h"
#include <QDir>

#include <algorithm>

#include "OffscreenRenderer.h"
#include "io/NativeFormat.h"
#include "io/ObjIO.h"
#include "io/PrintImport.h"

#include <QBuffer>
#include <QFile>
#include <QJsonArray>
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

// thumbnail.png read straight from a zip that keeps it as it is (NativeFormat's zipOf: not compressed), without
// reading the rest: a world of many megabytes shows at once (empty: no such picture there)
QByteArray storedThumbnail(QFile& f) {
    const qint64 size = f.size();
    if (size < 22) return {};
    const qint64 tail = std::min<qint64>(size, 65557);
    if (!f.seek(size - tail)) return {};
    const QByteArray end = f.read(tail);
    auto u16 = [](const QByteArray& b, qint64 at) { return quint16(quint8(b[at]) | quint8(b[at + 1]) << 8); };
    auto u32 = [](const QByteArray& b, qint64 at) { return quint32(quint8(b[at])) | quint32(quint8(b[at + 1])) << 8 | quint32(quint8(b[at + 2])) << 16 | quint32(quint8(b[at + 3])) << 24; };
    qint64 eocd = -1;
    for (qint64 i = end.size() - 22; i >= 0; --i)
        if (u32(end, i) == 0x06054b50) {
            eocd = i;
            break;
        }
    if (eocd < 0) return {};
    const quint32 cdSize = u32(end, eocd + 12), cdAt = u32(end, eocd + 16);
    if (qint64(cdAt) + cdSize > size || cdSize > 64u * 1024 * 1024 || !f.seek(cdAt)) return {};
    const QByteArray cd = f.read(cdSize);
    if (cd.size() != qint64(cdSize)) return {};
    static const QByteArray kName("thumbnail.png");
    for (qint64 p = 0; p + 46 <= cd.size();) {
        if (u32(cd, p) != 0x02014b50) return {};
        const quint16 method = u16(cd, p + 10), nameLen = u16(cd, p + 28), extraLen = u16(cd, p + 30), commentLen = u16(cd, p + 32);
        const quint32 packed = u32(cd, p + 20), unpacked = u32(cd, p + 24), local = u32(cd, p + 42);
        if (p + 46 + nameLen > cd.size()) return {};
        if (cd.mid(p + 46, nameLen) == kName) {
            if (method != 0 || packed != unpacked || packed == 0 || packed > 64u * 1024 * 1024 || !f.seek(local)) return {};
            const QByteArray lh = f.read(30);
            if (lh.size() != 30 || u32(lh, 0) != 0x04034b50) return {};
            const qint64 at = qint64(local) + 30 + u16(lh, 26) + u16(lh, 28);
            if (at + packed > size || !f.seek(at)) return {};
            const QByteArray png = f.read(packed);
            return png.size() == qint64(packed) ? png : QByteArray();
        }
        p += 46 + qint64(nameLen) + extraLen + commentLen;
    }
    return {};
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
    if (view.size() != 6) {   // (the picture saved with it, read alone)
        const QImage img = QImage::fromData(storedThumbnail(f));
        if (!img.isNull()) return img.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    if (!f.seek(0)) return fail(f.errorString());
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
        return r.materialSphere(m, size);
    }
    Document doc;
    QString err;
    QJsonObject saved;   // (the view it was saved with)
    if (ext == QLatin1String("obj")) {
        if (importObj(doc, path, true, 1.0, &err) < 0) return fail(err);
    } else if (!printImportFormat(path).isEmpty()) {
        double unit = 0.001;
        printFileUnit(path, unit);
        PrintModel pm;
        if (!readPrintFile(path, unit, pm, &err)) return fail(err);
        if (importPrintModel(doc, pm, QFileInfo(path).completeBaseName().toStdString(), &err) == kNone) return fail(err);
    } else {
        if (!modelFromBytes(bytes, doc.state, &saved, &err)) return fail(err);
        if (saved.contains("style")) styleFromJson(saved["style"].toObject(), doc.style);
    }
    QImage img;
    if (view.size() == 6) {
        img = r.modelView(doc.state, Vec3(view[0], view[1], view[2]), Vec3(view[3], view[4], view[5]), size, &doc.style);
    } else if (const QJsonObject c = saved["camera"].toObject(); c["eye"].toArray().size() == 3 && c["target"].toArray().size() == 3) {
        // (no picture kept: drawn as it was last seen, from the camera it was saved with)
        auto vec = [](const QJsonValue& v) { const QJsonArray a = v.toArray(); return Vec3(a[0].toDouble(), a[1].toDouble(), a[2].toDouble()); };
        Camera cam;
        cam.eye = vec(c["eye"]), cam.target = vec(c["target"]);
        cam.fovY = std::clamp(c["fov"].toDouble(35), 1.0, 170.0);
        cam.perspective = c["perspective"].toBool(true);
        cam.setViewport(size, size);
        if ((cam.eye - cam.target).length() > 1e-9) img = r.modelSeen(doc.state, cam, doc.style, size);
    }
    if (img.isNull()) img = r.modelThumbnail(doc.state, size);
    if (img.isNull()) return fail(QStringLiteral("OpenGL is not available"));
    return img;
}

void keepThumbnailsInFiles() {
    // (a model saved from a window keeps what its view shows instead: MainWindow::save)
    setThumbnailMakers([](const ModelState& st) { return png(OffscreenRenderer::instance().modelThumbnail(st, kThumbnailSize)); },
                       [](const Material& m) { return png(OffscreenRenderer::instance().materialSphere(m, kThumbnailSize)); });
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
