// SPDX-License-Identifier: AGPL-3.0-or-later
#include "GameProject.h"


#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace forma {

namespace {
struct Number {
    const char* key;
    double GameProject::* value;
    double lo, hi;
};
const Number kNumbers[] = {
    {"height", &GameProject::playerHeight, 0.3, 4},   {"eyeHeight", &GameProject::eyeHeight, 0.2, 4}, {"radius", &GameProject::radius, 0.05, 1},
    {"walkSpeed", &GameProject::walkSpeed, 0, 50},    {"runSpeed", &GameProject::runSpeed, 0, 100},   {"jumpSpeed", &GameProject::jumpSpeed, 0, 30},
    {"stepHeight", &GameProject::stepHeight, 0, 2},   {"maxSlope", &GameProject::maxSlope, 0, 89},    {"fov", &GameProject::fov, 20, 120},
    {"mouseSensitivity", &GameProject::sensitivity, 0.1, 5},
};
bool fail(QString* error, const QString& why) {
    if (error) *error = why;
    return false;
}
} // namespace

QString GameProject::folder() const { return file.isEmpty() ? QString() : QFileInfo(file).absolutePath(); }

QByteArray GameProject::toJson(const QString& relativeTo) const {
    const QDir dir(relativeTo);
    auto rel = [&](const QString& p) { return p.isEmpty() || relativeTo.isEmpty() ? p : dir.relativeFilePath(p); };
    QJsonArray list;
    for (const GameLevel& l : levels) {
        QJsonObject o{{"name", l.name}, {"file", rel(l.file)}};
        if (!l.title.isEmpty()) o["title"] = l.title;
        list.append(o);
    }
    QJsonObject player;
    for (const Number& n : kNumbers) player[QLatin1String(n.key)] = this->*n.value;
    const QJsonObject o{{"formagame", 1}, {"name", name}, {"id", id}, {"version", version}, {"author", author}, {"levels", list}, {"start", start},
                        {"ui", rel(uiFolder)}, {"page", uiPage}, {"sounds", rel(soundFolder)}, {"icon", rel(icon)}, {"quality", quality},
                        {"menuFirst", menuFirst}, {"window", QJsonObject{{"width", width}, {"height", height}, {"fullscreen", fullscreen}}}, {"player", player}};
    return QJsonDocument(o).toJson();
}

bool GameProject::load(const QString& path, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return fail(error, QStringLiteral("Cannot read %1: %2").arg(path, f.errorString()));
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    if (o["formagame"].toInt() < 1) return fail(error, QStringLiteral("%1 is not a game project.").arg(path));
    if (o["formagame"].toInt() > 1) return fail(error, QStringLiteral("%1 was made by a newer version of the Game Creator Companion.").arg(path));
    GameProject p;
    p.file = QFileInfo(path).absoluteFilePath();
    const QDir dir(p.folder());
    auto abs = [&](const QJsonValue& v) { return v.toString().isEmpty() ? QString() : QDir::cleanPath(dir.absoluteFilePath(v.toString())); };
    p.name = o["name"].toString(p.name), p.id = idFrom(o["id"].toString()), p.version = o["version"].toString(p.version), p.author = o["author"].toString();
    for (const QJsonValue& v : o["levels"].toArray()) {
        GameLevel l{v["name"].toString(), v["title"].toString(), abs(v["file"])};
        if (!l.file.isEmpty()) p.levels.append(l);
    }
    p.start = o["start"].toString();
    p.uiFolder = abs(o["ui"]), p.uiPage = o["page"].toString(p.uiPage), p.soundFolder = abs(o["sounds"]), p.icon = abs(o["icon"]);
    p.quality = o["quality"].toString(p.quality), p.menuFirst = o["menuFirst"].toBool();
    const QJsonObject w = o["window"].toObject(), body = o["player"].toObject();
    p.width = std::clamp(w["width"].toInt(p.width), 320, 16384), p.height = std::clamp(w["height"].toInt(p.height), 200, 16384), p.fullscreen = w["fullscreen"].toBool();
    for (const Number& n : kNumbers) p.*n.value = std::clamp(body[QLatin1String(n.key)].toDouble(p.*n.value), n.lo, n.hi);
    *this = p;
    return true;
}

bool GameProject::save(const QString& path, QString* error) {
    if (id.isEmpty()) id = idFrom(name);   // (kept from now on: a game renamed still finds its players' saves)
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(toJson(QFileInfo(path).absolutePath())) < 0 || !f.commit())
        return fail(error, QStringLiteral("Cannot write %1: %2").arg(path, f.errorString()));
    file = QFileInfo(path).absoluteFilePath();
    return true;
}

QString GameProject::idFrom(const QString& name) {
    QString s = name.toLower().normalized(QString::NormalizationForm_KD);
    s.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("-"));
    while (s.startsWith('-')) s.remove(0, 1);
    s = s.left(48);
    while (s.endsWith('-')) s.chop(1);
    // (a name with no Latin letter in it still needs one of its own)
    if (s.isEmpty() && !name.isEmpty()) s = QStringLiteral("game-%1").arg(qHash(name, 0) & 0xffffffffu, 8, 16, QLatin1Char('0'));
    return s;
}

QString GameProject::nameForLevel(const QString& file, const QVector<GameLevel>& others) {
    const QString base = QFileInfo(file).completeBaseName();
    auto taken = [&](const QString& n) { return std::any_of(others.begin(), others.end(), [&](const GameLevel& l) { return l.name == n; }); };
    QString n = base;
    for (int k = 2; taken(n); ++k) n = QStringLiteral("%1-%2").arg(base).arg(k);
    return n;
}

QString GameProject::problem() const {
    if (name.trimmed().isEmpty()) return QStringLiteral("The game needs a name.");
    if (levels.isEmpty()) return QStringLiteral("Add at least one level.");
    QSet<QString> names;
    for (const GameLevel& l : levels) {
        if (l.name.isEmpty()) return QStringLiteral("A level needs a name: %1").arg(l.file);
        if (names.contains(l.name)) return QStringLiteral("Two levels are called \"%1\".").arg(l.name);
        names.insert(l.name);
        if (!QFileInfo(l.file).isFile()) return QStringLiteral("The level \"%1\" is gone: %2").arg(l.name, l.file);
    }
    if (!start.isEmpty() && !names.contains(start)) return QStringLiteral("The first level, \"%1\", is not one of the levels.").arg(start);
    if (!uiFolder.isEmpty() && !QFileInfo(QDir(uiFolder).filePath(uiPage)).isFile()) return QStringLiteral("The HUD's page is not there: %1").arg(QDir(uiFolder).filePath(uiPage));
    if (!soundFolder.isEmpty() && !QFileInfo(soundFolder).isDir()) return QStringLiteral("The folder of sounds is gone: %1").arg(soundFolder);
    if (!icon.isEmpty() && !QFileInfo(icon).isFile()) return QStringLiteral("The icon is gone: %1").arg(icon);
    return {};
}

bool GameProject::create(const QString& folder, const QString& name, GameProject& out, QString* error) {
    const QDir dir(folder);
    const QString file = dir.filePath((idFrom(name).isEmpty() ? QStringLiteral("game") : idFrom(name)) + QStringLiteral(".formagame"));
    if (QFileInfo::exists(file)) return fail(error, QStringLiteral("There is a game here already: %1").arg(file));
    if (!dir.mkpath(QStringLiteral("ui")) || !dir.mkpath(QStringLiteral("sounds")) || !dir.mkpath(QStringLiteral("levels")))
        return fail(error, QStringLiteral("Cannot make the project's folders in %1.").arg(folder));
    for (const char* n : {"index.html", "style.css", "hud.js"}) {
        const QString to = dir.filePath(QStringLiteral("ui/") + QLatin1String(n));
        if (QFileInfo::exists(to)) continue;   // (never over someone's own)
        QFile from(QStringLiteral(":/template/ui/") + QLatin1String(n));
        QSaveFile f(to);
        if (!from.open(QIODevice::ReadOnly) || !f.open(QIODevice::WriteOnly) || f.write(from.readAll()) < 0 || !f.commit())
            return fail(error, QStringLiteral("Cannot write %1.").arg(to));
    }
    GameProject p;
    p.name = name;
    p.uiFolder = dir.absoluteFilePath(QStringLiteral("ui"));
    p.soundFolder = dir.absoluteFilePath(QStringLiteral("sounds"));
    if (!p.save(file, error)) return false;
    out = p;
    return true;
}

} // namespace forma
