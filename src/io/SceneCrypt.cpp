// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SceneCrypt.h"

#include <QFile>
#include <QtEndian>

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <algorithm>
#include <cstring>

namespace forma {

// The header, all of it authenticated:
//   0  8  89 'S' 'C' 'X' 0D 0A 1A 0A
//   8  4  u32 version (1)
//  12  4  u8 kdf (1: scrypt), u8 log2 N, u8 r, u8 p
//  16  4  u8 cipher (1: AES-256-GCM), three zeros
//  20 16  salt
//  36 12  nonce
//  48     the zip, encrypted, then the 16 byte tag
namespace {
constexpr char kMagic[9] = "\x89SCX\r\n\x1a\n";
constexpr int kHeader = 48, kSalt = 16, kNonce = 12, kTag = 16, kKey = 32;
constexpr int kLogN = 17, kR = 8, kP = 1;   // 128 MB
constexpr quint64 kMaxKdfMemory = 1024ull * 1024 * 1024;

using Ctx = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;

bool fail(QString* error, const QString& why) {
    if (error) *error = why;
    return false;
}
const unsigned char* u(const char* p) { return reinterpret_cast<const unsigned char*>(p); }
unsigned char* u(char* p) { return reinterpret_cast<unsigned char*>(p); }
} // namespace

struct SceneKey {
    unsigned char key[kKey] = {}, salt[kSalt] = {};
    int logN = kLogN, r = kR, p = kP;
    SceneKey() = default;
    SceneKey(const SceneKey&) = delete;
    SceneKey& operator=(const SceneKey&) = delete;
    ~SceneKey() { OPENSSL_cleanse(key, sizeof key); }
};

namespace {
bool derive(const QString& password, SceneKey& k, QString* error) {
    // (one spelling of an accented letter, whatever keyboard typed it)
    QByteArray pw = password.normalized(QString::NormalizationForm_C).toUtf8();
    const int ok = EVP_PBE_scrypt(pw.constData(), size_t(pw.size()), k.salt, sizeof k.salt, 1ull << k.logN, quint64(k.r), quint64(k.p),
                                  kMaxKdfMemory + (64ull << 20), k.key, sizeof k.key);
    OPENSSL_cleanse(pw.data(), size_t(pw.size()));
    return ok == 1 || fail(error, QStringLiteral("Could not make a key from the password (not enough memory?)"));
}

// OpenSSL counts in int: a big scene goes through in pieces.
template <class Update> bool inPieces(const char* in, qsizetype n, char* out, Update update) {
    constexpr qsizetype kPiece = 1 << 26;
    for (qsizetype at = 0; at < n;) {
        const int len = int(std::min(kPiece, n - at));
        int got = 0;
        if (update(u(out + at), &got, u(in + at), len) != 1 || got != len) return false;
        at += len;
    }
    return true;
}
} // namespace

SceneKeyPtr makeSceneKey(const QString& password, QString* error) {
    if (password.isEmpty()) return fail(error, QStringLiteral("The password is empty")), nullptr;
    auto k = std::make_shared<SceneKey>();
    if (RAND_bytes(k->salt, sizeof k->salt) != 1) return fail(error, QStringLiteral("The system gave no random numbers")), nullptr;
    if (!derive(password, *k, error)) return nullptr;
    return k;
}

bool isSealedScene(const QByteArray& b) { return b.size() >= 8 && std::memcmp(b.constData(), kMagic, 8) == 0; }

bool isSealedFile(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) && isSealedScene(f.read(8));
}

QByteArray sealScene(const QByteArray& scena, const SceneKey& k, QString* error) {
    QByteArray out(kHeader + scena.size() + kTag, '\0');
    char* h = out.data();
    std::memcpy(h, kMagic, 8);
    qToLittleEndian<quint32>(1, h + 8);
    h[12] = 1, h[13] = char(k.logN), h[14] = char(k.r), h[15] = char(k.p);
    h[16] = 1;
    std::memcpy(h + 20, k.salt, kSalt);
    Ctx c(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    int n = 0;
    const bool ok = c && RAND_bytes(u(h + 36), kNonce) == 1 &&
                    EVP_EncryptInit_ex(c.get(), EVP_aes_256_gcm(), nullptr, k.key, u(h + 36)) == 1 &&   // (GCM's own nonce: 12 bytes)
                    EVP_EncryptUpdate(c.get(), nullptr, &n, u(h), kHeader) == 1 &&
                    inPieces(scena.constData(), scena.size(), h + kHeader,
                             [&](unsigned char* o, int* got, const unsigned char* i, int len) { return EVP_EncryptUpdate(c.get(), o, got, i, len); }) &&
                    EVP_EncryptFinal_ex(c.get(), u(h + kHeader + scena.size()), &n) == 1 &&
                    EVP_CIPHER_CTX_ctrl(c.get(), EVP_CTRL_GCM_GET_TAG, kTag, h + kHeader + scena.size()) == 1;
    if (!ok) return fail(error, QStringLiteral("Could not encrypt the scene")), QByteArray();
    return out;
}

bool openSealedScene(const QByteArray& b, SceneAccess& access, QByteArray& scena, QString* error) {
    access.key = nullptr;
    access.needsPassword = false;
    if (!isSealedScene(b) || b.size() < kHeader + kTag) return fail(error, QStringLiteral("Invalid file: a protected scene cut short"));
    const char* h = b.constData();
    if (qFromLittleEndian<quint32>(h + 8) != 1 || h[12] != 1 || h[16] != 1 || h[17] || h[18] || h[19])
        return fail(error, QStringLiteral("This scene was protected by a newer Forma"));
    auto k = std::make_shared<SceneKey>();
    k->logN = quint8(h[13]), k->r = quint8(h[14]), k->p = quint8(h[15]);
    // (a file is never trusted: neither to take all the memory, nor to ask for a key that is easily guessed, which
    // the scene would then be saved with again)
    if (k->logN < 14 || k->logN > 20 || k->r != 8 || k->p < 1 || k->p > 4 || 128ull * quint64(k->r) << k->logN > kMaxKdfMemory)
        return fail(error, QStringLiteral("Invalid file: its protection makes no sense"));
    if (access.password.isEmpty()) {
        access.needsPassword = true;
        return fail(error, QStringLiteral("This scene is protected by a password"));
    }
    std::memcpy(k->salt, h + 20, kSalt);
    if (!derive(access.password, *k, error)) return false;
    const qsizetype size = b.size() - kHeader - kTag;
    QByteArray out(size, '\0'), tag = b.right(kTag);
    Ctx c(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    int n = 0;
    unsigned char none[16];
    const bool ok = c && EVP_DecryptInit_ex(c.get(), EVP_aes_256_gcm(), nullptr, k->key, u(h + 36)) == 1 &&
                    EVP_DecryptUpdate(c.get(), nullptr, &n, u(h), kHeader) == 1 &&
                    inPieces(h + kHeader, size, out.data(),
                             [&](unsigned char* o, int* got, const unsigned char* i, int len) { return EVP_DecryptUpdate(c.get(), o, got, i, len); }) &&
                    EVP_CIPHER_CTX_ctrl(c.get(), EVP_CTRL_GCM_SET_TAG, kTag, tag.data()) == 1 && EVP_DecryptFinal_ex(c.get(), none, &n) == 1;
    if (!ok) {
        access.needsPassword = true;
        return fail(error, QStringLiteral("Wrong password, or the file is damaged"));
    }
    scena = std::move(out);
    access.key = std::move(k);
    return true;
}

} // namespace forma
