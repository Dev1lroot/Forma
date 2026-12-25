// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - scenes protected by a password (FORMATS.md: Protected scenes).
//
// The whole .scena, its zip with everything in it (names, materials, thumbnail), is one AES-256-GCM message: without
// the password nothing of it can be read, and a changed byte anywhere is noticed. The key comes from the password by
// scrypt, which takes 128 MB and a noticeable moment for every guess. The cryptography is OpenSSL's. There is no way
// back in without the password.
#pragma once

#include <QByteArray>
#include <QString>

#include <memory>

namespace forma {

struct SceneKey;                                     // a key and the salt it was made with (wiped when let go)
using SceneKeyPtr = std::shared_ptr<const SceneKey>;

// What opening a file may need, and what it found.
struct SceneAccess {
    QString password;          // tried on a protected file
    SceneKeyPtr key;           // out: the file's key, to save it again the same way (null: not protected)
    bool needsPassword = false; // out: protected, and the password was wrong (or there was none)
};

SceneKeyPtr makeSceneKey(const QString& password, QString* error = nullptr);   // (a moment: scrypt)
bool isSealedScene(const QByteArray& bytes);
bool isSealedFile(const QString& path);
// Each time under a fresh nonce. Empty: it could not be (error says why).
QByteArray sealScene(const QByteArray& scena, const SceneKey& key, QString* error = nullptr);
bool openSealedScene(const QByteArray& bytes, SceneAccess& access, QByteArray& scena, QString* error = nullptr);

} // namespace forma
