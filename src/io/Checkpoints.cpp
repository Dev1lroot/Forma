// SPDX-License-Identifier: AGPL-3.0-or-later
#include "io/Checkpoints.h"

#include "io/NativeFormat.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <algorithm>

namespace forma {

QString checkpointFolder(const QString& modelPath) {
    const QFileInfo f(modelPath);
    return f.absoluteDir().filePath(f.completeBaseName() + QStringLiteral(".checkpoints"));
}

std::vector<Checkpoint> checkpoints(const QString& modelPath) {
    std::vector<Checkpoint> out;
    if (modelPath.isEmpty()) return out;
    const QDir dir(checkpointFolder(modelPath));
    QFile f(dir.filePath(QStringLiteral("index.json")));
    QJsonArray known;
    if (f.open(QIODevice::ReadOnly)) known = QJsonDocument::fromJson(f.readAll()).array();
    // The files are what counts: one the index does not know (it was lost, or copied in) is listed by its number.
    for (const QString& n : dir.entryList({QStringLiteral("*.scena")}, QDir::Files, QDir::Name)) {
        bool ok = false;
        Checkpoint c;
        c.number = QFileInfo(n).completeBaseName().toInt(&ok);
        if (!ok || c.number <= 0) continue;
        c.path = dir.filePath(n);
        c.name = QStringLiteral("Checkpoint %1").arg(c.number);
        c.time = QFileInfo(c.path).lastModified();
        for (const QJsonValue& v : known) {
            const QJsonObject o = v.toObject();
            if (o["number"].toInt() != c.number) continue;
            c.name = o["name"].toString(c.name);
            c.author = o["author"].toString();
            const QDateTime t = QDateTime::fromString(o["time"].toString(), Qt::ISODate);
            if (t.isValid()) c.time = t.toLocalTime();
        }
        out.push_back(c);
    }
    std::sort(out.begin(), out.end(), [](const Checkpoint& a, const Checkpoint& b) { return a.number < b.number; });
    return out;
}

bool saveCheckpoint(const Document& doc, const QString& name, const QString& author, Checkpoint* made, QString* error) {
    const QString model = QString::fromStdString(doc.filePath);
    if (model.isEmpty()) {
        if (error) *error = QStringLiteral("save the model first: checkpoints are kept beside its file");
        return false;
    }
    std::vector<Checkpoint> all = checkpoints(model);
    QDir dir(checkpointFolder(model));
    if (!dir.mkpath(QStringLiteral("."))) {
        if (error) *error = QStringLiteral("cannot make the folder %1").arg(dir.path());
        return false;
    }
    Checkpoint c;
    c.number = all.empty() ? 1 : all.back().number + 1;
    c.name = name.trimmed().isEmpty() ? QStringLiteral("Checkpoint %1").arg(c.number) : name.trimmed();
    c.author = author;
    c.time = QDateTime::currentDateTime();
    c.path = dir.filePath(QStringLiteral("%1.scena").arg(c.number, 4, 10, QLatin1Char('0')));
    if (!saveNative(doc, c.path, {}, error)) return false;
    all.push_back(c);
    QJsonArray a;
    for (const Checkpoint& k : all)
        a.append(QJsonObject{{"number", k.number}, {"name", k.name}, {"author", k.author}, {"time", k.time.toUTC().toString(Qt::ISODate)}});
    QSaveFile f(dir.filePath(QStringLiteral("index.json")));
    const QByteArray json = QJsonDocument(a).toJson();
    if (!f.open(QIODevice::WriteOnly) || f.write(json) != json.size() || !f.commit()) {
        if (error) *error = QStringLiteral("cannot write %1").arg(f.fileName());
        return false;
    }
    if (made) *made = c;
    return true;
}

bool restoreCheckpoint(Document& doc, int number, QString* error, const QString& password) {
    if (doc.inOp()) {
        if (error) *error = QStringLiteral("a step is open: finish it first");
        return false;
    }
    for (const Checkpoint& c : checkpoints(QString::fromStdString(doc.filePath))) {
        if (c.number != number) continue;
        ModelState state;
        SceneAccess access;
        access.password = password;
        if (!readModelFile(c.path, state, nullptr, error, &access)) return false;
        doc.beginOp(QStringLiteral("Back to checkpoint: %1").arg(c.name).toStdString());
        doc.state = std::move(state);
        doc.selection.clear();
        ++doc.materialsRevision;
        if (doc.commitOp()) return true;
        if (error) *error = QStringLiteral("something locked would change: unlock it first");
        return false;
    }
    if (error) *error = QStringLiteral("no such checkpoint");
    return false;
}

} // namespace forma
