// SPDX-License-Identifier: AGPL-3.0-or-later
// Game Creator Companion - a game's project: a .formagame file (JSON) in a folder of its own, beside the folder of its
// HUD (web pages) and its sounds. The levels stay where they are, .scena and .forma files that Forma edits.
#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

namespace forma {

struct GameLevel {
    QString name;    // what game.level("...") calls it
    QString title;   // what a player reads ("": the name)
    QString file;    // absolute here, relative to the project in its file
};

struct GameProject {
    QString file;    // the .formagame ("": not saved yet)
    QString name = QStringLiteral("My Game"), id, version = QStringLiteral("1.0"), author;
    QVector<GameLevel> levels;
    QString start;               // the first level's name ("": the first one)
    QString uiFolder, uiPage = QStringLiteral("index.html");   // ("" folder: no HUD)
    QString soundFolder, icon;   // ("": none)
    QString quality = QStringLiteral("high");
    bool menuFirst = false, fullscreen = false;
    int width = 1280, height = 720;
    // the player's body: metres and metres a second
    double playerHeight = 1.8, eyeHeight = 1.66, radius = 0.15, walkSpeed = 3.0, runSpeed = 6.0, jumpSpeed = 4.2, stepHeight = 0.35, maxSlope = 50, fov = 60,
           sensitivity = 1;

    QString folder() const;
    bool load(const QString& path, QString* error);
    bool save(const QString& path, QString* error);
    QByteArray toJson(const QString& relativeTo) const;
    // The id a game keeps its saves under, from its name when it has none: letters, digits, '-'.
    static QString idFrom(const QString& name);
    static QString nameForLevel(const QString& file, const QVector<GameLevel>& others);
    // What stands in the way of building it ("" : nothing).
    QString problem() const;
    // A new project's folder: the .formagame, ui/ with a HUD to start from, sounds/.
    static bool create(const QString& folder, const QString& name, GameProject& out, QString* error);
};

} // namespace forma
