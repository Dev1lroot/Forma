// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - checkpoints: the model as it was at chosen moments, kept on disk beside its file, in
// <name>.checkpoints/: 0001.scena, 0002.scena, ... and index.json (their names, authors and times). Unlike the undo
// history they stay when the window is closed. Going back to one is an undo step like any other.
#pragma once

#include "core/Document.h"

#include <QDateTime>
#include <QString>

#include <vector>

namespace forma {
using namespace animus;

struct Checkpoint {
    int number = 0;
    QString name, author;
    QDateTime time;
    QString path;
};

QString checkpointFolder(const QString& modelPath);
std::vector<Checkpoint> checkpoints(const QString& modelPath);   // (oldest first; those whose file is there)
// Keeps the model as it is now. The model must have a file. False, with a message, when it cannot be written.
bool saveCheckpoint(const Document& doc, const QString& name, const QString& author, Checkpoint* made, QString* error);
// Puts the model back as it was then, as one undo step.
// password: a protected model's.
bool restoreCheckpoint(Document& doc, int number, QString* error, const QString& password = {});

} // namespace forma
