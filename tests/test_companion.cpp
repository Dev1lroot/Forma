// SPDX-License-Identifier: AGPL-3.0-or-later
// The Game Creator Companion: its project file, its icons, and its window (on whatever Qt platform it is given):
//   forma_companion_tests [SCREENSHOT.png]
#include "CompanionWindow.h"

#include "app/Theme.h"
#include "core/LevelFile.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTemporaryDir>

#include <cstdio>

using namespace forma;

static int failed = 0;
#define CHECK(x) ((x) ? void(std::printf("ok   %s\n", #x)) : (++failed, void(std::printf("FAIL %s (line %d)\n", #x, __LINE__))))

int main(int argc, char** argv) {
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName(QStringLiteral("Forma tests"));
    QCoreApplication::setApplicationName(QStringLiteral("companion"));
    QApplication app(argc, argv);
    Theme::applyStored();
    QTemporaryDir dir;
    const QString examples = QStringLiteral(FORMA_SOURCE_DIR "/examples/scripting/");
    QString error;

    // a new project, saved and read back
    GameProject p;
    CHECK(GameProject::create(dir.filePath(QStringLiteral("a")), QStringLiteral("Ünder the Hill!"), p, &error));
    CHECK(p.id == QStringLiteral("under-the-hill") || p.id == QStringLiteral("u-nder-the-hill"));
    CHECK(QFile::exists(p.folder() + QStringLiteral("/ui/hud.js")));
    CHECK(!p.problem().isEmpty());   // (no level yet)
    GameProject again;
    CHECK(!GameProject::create(p.folder(), QStringLiteral("Ünder the Hill!"), again, &error));   // (never over another)
    CHECK(GameProject::idFrom(QStringLiteral("Игра")) != GameProject::idFrom(QStringLiteral("Мир")) && !GameProject::idFrom(QStringLiteral("Игра")).isEmpty());
    CHECK(GameProject::idFrom(QStringLiteral("../../x")) == QStringLiteral("x"));   // (it names a folder of saves)

    // the window: levels added once, renamed, the first one following its name
    CompanionWindow w;
    w.offerLevel(examples + QStringLiteral("lift.scena"));   // (before any project is open: kept for it)
    CHECK(w.open(p.file));
    CHECK(w.project().levels.size() == 1 && w.project().levels[0].name == QStringLiteral("lift"));
    w.addLevels({examples + QStringLiteral("door-and-button.scena"), examples + QStringLiteral("lift.scena"), QStringLiteral("/no/picture.png")});
    CHECK(w.project().levels.size() == 2 && w.isDirty());
    auto* levels = w.findChild<QTableWidget*>(QStringLiteral("levels"));
    levels->item(0, 0)->setText(QStringLiteral("tower"));
    CHECK(w.project().levels[0].name == QStringLiteral("tower") && w.project().problem().isEmpty());
    static_cast<QWidget&>(w).show();
    app.processEvents();
    if (argc > 1) CHECK(w.grab().save(QString::fromLocal8Bit(argv[1])));

    p = w.project();
    p.playerHeight = 2.5;
    CHECK(p.save(p.file, &error) && again.load(p.file, &error));
    CHECK(again.toJson(again.folder()) == p.toJson(p.folder()));
    CHECK(!p.toJson(p.folder()).contains(QDir::homePath().toUtf8() + "/Desktop\"") && again.levels[0].file == p.levels[0].file);

    // levels as the player reads them
    PackJob job;
    for (const GameLevel& l : again.levels) {
        QByteArray bytes;
        ModelState st;
        RenderStyle style;
        CHECK(cookLevel(l.file, bytes, job, &error));
        CHECK(readLevel({bytes.constData(), size_t(bytes.size())}, st, style) && !st.instances.empty());
    }
    QByteArray none;
    CHECK(!cookLevel(QStringLiteral("/no/such.scena"), none, job, &error) && !error.isEmpty());

    // icons: exactly as long as their place, and still pictures
    for (const auto& [side, bytes] : {std::pair{256, 300000}, {48, 12000}, {32, 6000}, {16, 2000}}) {
        const QByteArray png = iconOfSize(QStringLiteral(FORMA_SOURCE_DIR "/icon.png"), side, bytes);
        CHECK(png.size() == bytes && QImage::fromData(png, "PNG").width() == side);
    }
    CHECK(iconOfSize(QStringLiteral(FORMA_SOURCE_DIR "/README.md"), 48, 12000).isEmpty());

    // Build Game, and with a screen to play on (FORMA_TEST_PLAY), Play
    if (!playerFor(GameTarget::Windows).isEmpty() && !playerFor(GameTarget::Linux).isEmpty()) {
        CHECK(w.build(dir.path(), true, true));
        CHECK(QFileInfo(dir.filePath(gameFileName(w.project(), GameTarget::Windows))).size() > 20'000'000);
#ifdef Q_OS_WIN   // (Windows' file systems keep no such permission)
        CHECK(QFileInfo(dir.filePath(gameFileName(w.project(), GameTarget::Linux))).size() > 5'000'000);
#else
        CHECK(QFileInfo(dir.filePath(gameFileName(w.project(), GameTarget::Linux))).isExecutable());
#endif
        if (qEnvironmentVariableIsSet("FORMA_TEST_PLAY")) {
            CHECK(w.play());
            auto* log = w.findChild<QPlainTextEdit*>();
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < 15000 && !log->toPlainText().contains(QStringLiteral("game: "))) app.processEvents(QEventLoop::AllEvents, 100);
            CHECK(log->toPlainText().contains(QStringLiteral("game: ")) && !log->toPlainText().contains(QStringLiteral("error")));
            std::printf("%s\n", qPrintable(log->toPlainText()));
        }
    }

    std::printf("%s\n", failed ? "FAILED" : "all passed");
    return failed ? 1 : 0;
}
