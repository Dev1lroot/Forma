// SPDX-License-Identifier: AGPL-3.0-or-later
// Game Creator Companion - a project made into a game: its levels as the player reads them, its HUD, sounds and licences
// in one pack, and the pack at the end of a copy of the player (player/, built for each system beforehand and shipped
// with the Companion). So neither a compiler nor any other tool is needed to make a game, for either system from either.
#pragma once

#include "GameProject.h"

#include <QByteArray>
#include <QStringList>

#include <atomic>
#include <functional>

namespace forma {

enum class GameTarget { Windows, Linux };

struct PackJob {
    std::function<void(const QString&)> say;             // what is being done now (from the thread that packs)
    std::function<QString(const QString& level)> password;   // a protected level's (empty: given up)
    std::atomic<bool> cancel{false};
    QStringList notes;                                   // what the author should know of (a level with no spawn point...)
};

// The player for a system ("": not here); from share/Forma/players beside the program, or $FORMA_PLAYERS.
QString playerFor(GameTarget t);
// One level as the player reads it. Pictures the player cannot read are written as PNG.
bool cookLevel(const QString& file, QByteArray& out, PackJob& job, QString* error);
// The whole pack, as written to a file.
bool makePack(const GameProject& p, const QString& path, PackJob& job, QString* error);
// player + pack: one file that is the game.
bool exportGame(const GameProject& p, GameTarget t, const QString& pack, const QString& path, QString* error);
QString gameFileName(const GameProject& p, GameTarget t);

// A PNG of exactly this many bytes (padded within; made smaller until it fits). Empty: not a picture.
QByteArray iconOfSize(const QString& file, int side, int bytes);

} // namespace forma
