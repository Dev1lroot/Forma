// SPDX-License-Identifier: AGPL-3.0-or-later
// Game Creator Companion: levels made in Forma and a HUD made in HTML, CSS and JavaScript, packed into a game of one
// file, a Windows .exe or a Linux .AppImage. A program of its own, started from Forma's Build menu.
//
//   forma-game-creator [GAME.formagame] [--level FILE]...     the window (with a level to add)
//   forma-game-creator --build GAME.formagame [--windows FILE] [--linux FILE] [--pack FILE]     no window (scripts, CI)
//   forma-game-creator --create FOLDER NAME                   a new project's folder, no window
#include "CompanionWindow.h"

#include "app/I18n.h"
#include "app/Theme.h"

#include <QApplication>
#include <QIcon>
#include <QTemporaryDir>

#include <cstdio>
#include <cstring>

using namespace forma;

static int complain(const QString& s) { return std::fprintf(stderr, "%s\n", qPrintable(s)), 1; }

static int buildOnly(const QStringList& args) {
    GameProject p;
    QString error, windows, linux_, pack;
    if (args.isEmpty() || !p.load(args[0], &error)) return complain(args.isEmpty() ? QStringLiteral("--build: which game?") : error);
    for (int i = 1; i < args.size(); ++i) {
        QString* to = args[i] == QLatin1String("--windows") ? &windows : args[i] == QLatin1String("--linux") ? &linux_ : args[i] == QLatin1String("--pack") ? &pack : nullptr;
        if (!to || i + 1 >= args.size()) return complain(QStringLiteral("--build: not understood: %1").arg(args[i]));
        *to = args[++i];
    }
    PackJob job;
    job.say = [](const QString& s) { std::printf("%s\n", qPrintable(s)); };
    QTemporaryDir dir;
    const QString file = pack.isEmpty() ? dir.filePath(QStringLiteral("game.pack")) : pack;
    if (!makePack(p, file, job, &error)) return complain(error);
    for (const QString& n : job.notes) std::printf("note: %s\n", qPrintable(n));
    if (!windows.isEmpty() && !exportGame(p, GameTarget::Windows, file, windows, &error)) return complain(error);
    if (!linux_.isEmpty() && !exportGame(p, GameTarget::Linux, file, linux_, &error)) return complain(error);
    return 0;
}

int main(int argc, char** argv) {
    // (Forma's settings: its theme and language)
    QCoreApplication::setOrganizationName(QStringLiteral("Dev1lroot Software"));
    QCoreApplication::setApplicationName(QStringLiteral("Forma"));
    if (argc > 1 && (!std::strcmp(argv[1], "--build") || !std::strcmp(argv[1], "--create"))) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
        QGuiApplication app(argc, argv);
        const QStringList args = app.arguments().mid(2);
        if (!std::strcmp(argv[1], "--build")) return buildOnly(args);
        GameProject p;
        QString error;
        if (args.size() != 2) return complain(QStringLiteral("--create FOLDER NAME"));
        return GameProject::create(args[0], args[1], p, &error) ? (std::printf("%s\n", qPrintable(p.file)), 0) : complain(error);
    }
    QApplication app(argc, argv);
    app.setApplicationDisplayName(QStringLiteral("Game Creator Companion"));
    app.setDesktopFileName(QStringLiteral("forma-game-creator"));
    app.setWindowIcon(QIcon(QStringLiteral(":/forma.png")));
    i18n::install(app);
    Theme::applyStored();
    CompanionWindow w;
    static_cast<QWidget&>(w).show();
    const QStringList args = app.arguments().mid(1);
    for (int i = 0; i < args.size(); ++i) {
        if (args[i] == QLatin1String("--level") && i + 1 < args.size()) w.offerLevel(args[++i]);
        else if (!args[i].startsWith('-')) w.open(args[i]);
    }
    return app.exec();
}
