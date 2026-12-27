// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Packager.h"

#include "core/Document.h"
#include "core/LevelFile.h"
#include "io/NativeFormat.h"
#include "io/PrintExport.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QSaveFile>
#include <QtEndian>

#include <algorithm>
#include <cstring>

namespace forma {

namespace {

constexpr char kMagic[17] = "FORMA-GAME-PACK\n";   // (player/src/pack.h)
constexpr qint64 kMost = qint64(3) << 30;          // of files: a pack is a plain zip, under 4 GB

bool fail(QString* error, const QString& why) {
    if (error) *error = why;
    return false;
}

// What the player's stb_image reads.
bool playable(const std::vector<uint8_t>& b) {
    auto starts = [&](const char* m, size_t n) { return b.size() > n && std::memcmp(b.data(), m, n) == 0; };
    return starts("\x89PNG", 4) || starts("\xFF\xD8\xFF", 3) || starts("BM", 2) || starts("GIF8", 4);
}

bool cookPicture(Texture& t) {
    if (!t.valid() || playable(*t.data)) return true;
    QImage img;
    if (!img.loadFromData(t.data->data(), int(t.data->size()))) return false;
    QByteArray png;
    QBuffer buf(&png);
    buf.open(QIODevice::WriteOnly);
    if (!img.save(&buf, "PNG")) return false;
    t.data = std::make_shared<const std::vector<uint8_t>>(png.begin(), png.end());
    t.mime = "image/png";
    return true;
}

bool addFolder(std::vector<std::pair<QString, QByteArray>>& files, const QString& folder, const QString& as, qint64& total, PackJob& job, QString* error) {
    if (folder.isEmpty()) return true;
    const QDir dir(folder);
    QDirIterator it(folder, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);   // (hidden files stay home; links to folders are not followed)
    std::vector<QString> names;
    while (it.hasNext()) names.push_back(it.next());
    std::sort(names.begin(), names.end());
    for (const QString& n : names) {
        if (job.cancel) return fail(error, QStringLiteral("Stopped."));
        const QString rel = dir.relativeFilePath(n);
        if (rel.contains(QStringLiteral("/.")) || rel.startsWith('.')) continue;
        QFile f(n);
        if (!f.open(QIODevice::ReadOnly)) return fail(error, QStringLiteral("Cannot read %1: %2").arg(n, f.errorString()));
        total += f.size();
        if (total > kMost) return fail(error, QStringLiteral("The game is too big: its files must stay under 3 GB."));
        files.emplace_back(as + rel, f.readAll());
    }
    return true;
}

quint32 crc(const QByteArray& b) {
    quint32 c = 0xffffffffu;
    for (const char ch : b) {
        c ^= quint8(ch);
        for (int k = 0; k < 8; ++k) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
    }
    return ~c;
}

// Puts `value` over the slot that starts with `mark` in the player; false: this player has none.
bool patch(QByteArray& program, const QByteArray& mark, qint64 markAt, const QByteArray& value) {
    const qsizetype at = program.indexOf(mark);
    if (at < markAt || at - markAt + value.size() > program.size()) return false;
    std::memcpy(program.data() + (at - markAt), value.constData(), size_t(value.size()));
    return true;
}

QByteArray utf16(const QString& s, int units) {   // zeros to the end
    QByteArray b(units * 2, '\0');
    const QString t = s.left(units - 1);
    for (int k = 0; k < t.size(); ++k) qToLittleEndian(quint16(t[k].unicode()), b.data() + 2 * k);
    return b;
}

} // namespace

QString playerFor(GameTarget t) {
    const QString name = t == GameTarget::Windows ? QStringLiteral("player-windows-x86_64.exe") : QStringLiteral("player-linux-x86_64.AppImage");
    const QString app = QCoreApplication::applicationDirPath();
    for (const QString& dir : {qEnvironmentVariable("FORMA_PLAYERS"), app + QStringLiteral("/../share/Forma/players"), app + QStringLiteral("/share/Forma/players")})
        if (!dir.isEmpty() && QFileInfo(dir + '/' + name).isFile()) return QDir::cleanPath(dir + '/' + name);
    return {};
}

QString gameFileName(const GameProject& p, GameTarget t) {
    QString n;
    for (const QChar c : p.name.trimmed()) n += c.isLetterOrNumber() || QStringLiteral(" -_.").contains(c) ? c : QChar('_');
    while (n.startsWith('.')) n.remove(0, 1);
    if (n.isEmpty()) n = QStringLiteral("Game");
    return n + (t == GameTarget::Windows ? QStringLiteral(".exe") : QStringLiteral(".AppImage"));
}

bool cookLevel(const QString& file, QByteArray& out, PackJob& job, QString* error) {
    const QString name = QFileInfo(file).fileName();
    ModelState state;
    QJsonObject view;
    SceneAccess access;
    QString why;
    while (!readModelFile(file, state, &view, &why, &access)) {
        if (!access.needsPassword) return fail(error, QStringLiteral("%1: %2").arg(name, why));
        const QString password = job.password ? job.password(file) : QString();
        if (password.isEmpty()) return fail(error, QStringLiteral("%1 is protected by a password.").arg(name));
        access = SceneAccess();
        access.password = password;
        state = ModelState();
    }
    if (access.key) job.notes << QStringLiteral("%1 is protected by a password; in the game it is not.").arg(name);
    RenderStyle style;
    styleFromJson(view[QStringLiteral("style")].toObject(), style);
    for (Material& m : state.materials) {
        bool ok = cookPicture(m.texture);
        for (auto& map : m.maps) ok = cookPicture(map.tex) && ok;
        if (!ok) job.notes << QStringLiteral("%1: a picture of the material \"%2\" cannot be read, and will not show.").arg(name, QString::fromStdString(m.name));
    }
    if (std::none_of(state.objects.begin(), state.objects.end(), [](const SceneObject& o) { return o.alive && o.kind == SceneObject::SpawnPoint; }))
        job.notes << QStringLiteral("%1 has no spawn point: the player starts in the middle of it.").arg(name);
    const std::string bytes = writeLevel(state, style);
    // Read back, so that a level the player could not open is found now.
    ModelState again;
    RenderStyle s;
    std::string bad;
    if (!readLevel(bytes, again, s, &bad)) return fail(error, QStringLiteral("%1 cannot be made into a level: %2").arg(name, QString::fromStdString(bad)));
    out = QByteArray(bytes.data(), qsizetype(bytes.size()));
    return true;
}

bool makePack(const GameProject& p, const QString& path, PackJob& job, QString* error) {
    if (const QString why = p.problem(); !why.isEmpty()) return fail(error, why);
    auto say = [&](const QString& s) {
        if (job.say) job.say(s);
    };
    std::vector<std::pair<QString, QByteArray>> files;
    qint64 total = 0;
    QJsonArray levels;
    for (int i = 0; i < p.levels.size(); ++i) {
        if (job.cancel) return fail(error, QStringLiteral("Stopped."));
        const GameLevel& l = p.levels[i];
        say(QStringLiteral("Preparing the level \"%1\"…").arg(l.name));
        QByteArray bytes;
        if (!cookLevel(l.file, bytes, job, error)) return false;
        const QString as = QStringLiteral("levels/%1.level").arg(i);
        levels.append(QJsonObject{{"name", l.name}, {"title", l.title.isEmpty() ? l.name : l.title}, {"file", as}});
        total += bytes.size();
        files.emplace_back(as, bytes);
    }
    say(QStringLiteral("Collecting the HUD and the sounds…"));
    if (!addFolder(files, p.uiFolder, QStringLiteral("ui/"), total, job, error) || !addFolder(files, p.soundFolder, QStringLiteral("sounds/"), total, job, error)) return false;
    // The licences of all that is in the player go with every copy of it.
    const QString player = playerFor(GameTarget::Linux).isEmpty() ? playerFor(GameTarget::Windows) : playerFor(GameTarget::Linux);
    const QString licenses = QFileInfo(player).absolutePath() + QStringLiteral("/licenses");
    if (player.isEmpty() || !QFileInfo(licenses).isDir()) return fail(error, QStringLiteral("The game player and its licences are not installed beside the Game Creator Companion."));
    if (!addFolder(files, licenses, QStringLiteral("licenses/"), total, job, error)) return false;
    if (!p.icon.isEmpty()) {
        const QByteArray png = iconOfSize(p.icon, 128, 0);
        if (png.isEmpty()) return fail(error, QStringLiteral("The icon is not a picture: %1").arg(p.icon));
        files.emplace_back(QStringLiteral("icon.png"), png);
    }
    QJsonObject info = QJsonDocument::fromJson(p.toJson(QString())).object();
    for (const char* key : {"formagame", "sounds", "icon", "page"}) info.remove(QLatin1String(key));   // (nothing of the author's disk)
    info["format"] = 1;
    info["id"] = p.id.isEmpty() ? GameProject::idFrom(p.name) : p.id;
    info["levels"] = levels;
    info["start"] = p.start.isEmpty() ? p.levels.front().name : p.start;
    info["ui"] = p.uiFolder.isEmpty() ? QString() : p.uiPage;
    files.emplace_back(QStringLiteral("game.json"), QJsonDocument(info).toJson());

    say(QStringLiteral("Packing…"));
    QStringList stored;   // (compressed already)
    for (const auto& [n, b] : files)
        for (const char* ext : {".png", ".jpg", ".jpeg", ".webp", ".mp3", ".flac", ".woff2"})
            if (n.endsWith(QLatin1String(ext), Qt::CaseInsensitive)) stored << n;
    const QByteArray zip = makeZip(files, stored);
    if (zip.isEmpty()) return fail(error, QStringLiteral("The game could not be packed."));
    QByteArray footer(32, '\0');
    std::memcpy(footer.data(), kMagic, 16);
    qToLittleEndian(quint64(zip.size()), footer.data() + 16);
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(zip) != zip.size() || f.write(footer) != footer.size() || !f.commit())
        return fail(error, QStringLiteral("Cannot write %1: %2").arg(path, f.errorString()));
    return true;
}

QByteArray iconOfSize(const QString& file, int side, int bytes) {
    QImageReader reader(file);
    reader.setAutoTransform(true);
    if (reader.supportsOption(QImageIOHandler::ScaledSize) && file.endsWith(QLatin1String(".svg"), Qt::CaseInsensitive)) reader.setScaledSize(QSize(side, side));
    const QImage in = reader.read();
    if (in.isNull()) return {};
    QImage out(side, side, QImage::Format_ARGB32);
    out.fill(Qt::transparent);
    {
        const QImage s = in.convertToFormat(QImage::Format_ARGB32_Premultiplied).scaled(side, side, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        QPainter(&out).drawImage((side - s.width()) / 2, (side - s.height()) / 2, s);
    }
    QByteArray png;
    for (int bits = 8; bits >= 4; --bits) {   // (a slot holds any picture uncompressed; still, if ever not: coarser)
        const uchar mask = uchar(0xff << (8 - bits));
        QImage q = out;
        for (int y = 0; bits < 8 && y < side; ++y)
            for (int x = 0; x < side * 4; ++x) q.scanLine(y)[x] &= mask;
        png.clear();
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        q.save(&buf, "PNG", 0);   // (0: smallest)
        if (!bytes || png.size() + 12 <= bytes) break;
    }
    if (!bytes) return png;
    if (png.size() + 12 > bytes) return {};
    // Padded by a chunk of its own before IEND, which readers pass over.
    QByteArray chunk = "fgPd" + QByteArray(bytes - png.size() - 12, '\0');
    QByteArray head(4, '\0'), tail(4, '\0');
    qToBigEndian(quint32(chunk.size() - 4), head.data());
    qToBigEndian(crc(chunk), tail.data());
    return png.insert(png.size() - 12, head + chunk + tail);
}

bool exportGame(const GameProject& p, GameTarget t, const QString& pack, const QString& path, QString* error) {
    const QString player = playerFor(t);
    if (player.isEmpty()) return fail(error, QStringLiteral("The game player for %1 is not installed beside the Game Creator Companion.").arg(t == GameTarget::Windows ? QStringLiteral("Windows") : QStringLiteral("Linux")));
    QFile in(player), data(pack);
    if (!in.open(QIODevice::ReadOnly)) return fail(error, QStringLiteral("Cannot read %1: %2").arg(player, in.errorString()));
    if (!data.open(QIODevice::ReadOnly)) return fail(error, QStringLiteral("Cannot read %1: %2").arg(pack, data.errorString()));
    if (t == GameTarget::Windows && in.size() + data.size() > (qint64(4) << 30) - 65536) return fail(error, QStringLiteral("The game is too big for Windows: a program must stay under 4 GB."));
    QByteArray program = in.readAll();

    // The icon's slots (player/res/make-res.py): a PNG with a mark in the chunk after its header.
    if (!p.icon.isEmpty()) {
        const struct {
            int side, bytes;
        } windows[] = {{256, 300000}, {48, 12000}, {32, 6000}, {16, 2000}}, linux_[] = {{256, 300000}};
        const auto* slot = t == GameTarget::Windows ? windows : linux_;
        for (int k = 0; k < (t == GameTarget::Windows ? 4 : 1); ++k) {
            const QByteArray png = iconOfSize(p.icon, slot[k].side, slot[k].bytes);
            if (png.isEmpty()) return fail(error, QStringLiteral("The icon is not a picture: %1").arg(p.icon));
            if (!patch(program, "FORMA-ICON-SLOT-" + QByteArray::number(slot[k].side) + ";", 41, png)) return fail(error, QStringLiteral("This game player has no place for an icon."));
        }
    }
    // Its name, where the system shows it.
    bool named = true;
    const QString version = p.version.isEmpty() ? QStringLiteral("1.0") : p.version;
    if (t == GameTarget::Windows) {
        for (int k = 0; k < 2; ++k) named = patch(program, utf16(QStringLiteral("@@FORMA-GAME-NAME-%1@@").arg(k), 32).left(42), 0, utf16(p.name, 96)) && named;
        named = patch(program, utf16(QStringLiteral("@@FORMA-GAME-AUTHOR@@"), 32).left(42), 0, utf16(p.author, 96)) && named;
        named = patch(program, utf16(QStringLiteral("@@FORMA-GAME-VERSION@@"), 32).left(44), 0, utf16(version, 32)) && named;
    } else {
        QByteArray name = p.name.simplified().toUtf8();
        name.replace('\\', "\\\\");
        QByteArray d = "[Desktop Entry]\nType=Application\nName=" + name + "\nExec=AppRun\nIcon=game\nCategories=Game;\nTerminal=false\nX-AppImage-Version=" +
                       version.simplified().toUtf8() + "\n";
        if (d.size() > 4096) return fail(error, QStringLiteral("The game's name is too long."));
        d += QByteArray(4096 - d.size(), '\n');
        named = patch(program, "#FORMA-GAME-DESKTOP-SLOT", 0, d);
    }
    if (!named) return fail(error, QStringLiteral("This game player has no place for a name."));

    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) return fail(error, QStringLiteral("Cannot write %1: %2").arg(path, out.errorString()));
    bool ok = out.write(program) == program.size();
    while (ok && !data.atEnd()) {
        const QByteArray b = data.read(8 << 20);
        ok = !b.isEmpty() && out.write(b) == b.size();
    }
    if (t == GameTarget::Linux) out.setPermissions(QFileDevice::Permissions(0x7755));
    if (!ok || !out.commit()) return fail(error, QStringLiteral("Cannot write %1: %2").arg(path, out.errorString()));
    return true;
}

} // namespace forma
