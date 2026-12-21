// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - interface languages.
//
// Forma's interface is written in English. A language is a catalog: English text -> its translation, in
// i18n/<code>.json (built in; a file of the same name in the user's data folder, i18n/, overrides it, for
// translators to try their work without building Forma). Texts with %1, %2... are patterns: "Made %1 gears"
// translates "Made 3 gears", the parts that fill it in translated too when the catalog has them.
//
// Nothing in the program has to ask for a translation: once installed, every window, menu and action is
// translated as it is shown (labels, buttons, titles, tooltips, combo box items, tabs, headers, spin box
// suffixes...). Code that builds text on the fly can call i18n::tr() itself. What the catalog does not have
// stays English.
#pragma once

#include <QList>
#include <QString>

class QApplication;
class QWidget;
class QAction;

namespace forma::i18n {

struct Language {
    QString code; // "" (the system's), "en", "fr", "ru", "de", "zh", "es"
    QString name; // in that language
};
// The languages offered in Settings, the system's first.
const QList<Language>& languages();

// The language chosen in Settings ("" = the system's), and choosing one (it applies when Forma starts again).
QString chosen();
void choose(const QString& code);
// The language in use: the chosen one, or the system's if Forma has it, else English.
QString current();

// Loads the catalog of `code` (current() if empty) and translates the interface from now on. English: nothing.
void install(QApplication& app, const QString& code = QString());

// The translation of an English text (itself when there is none).
QString tr(const QString& english);
// Translates a widget and everything in it, and an action, now (done by itself as they are shown).
void translate(QWidget* w);
void translate(QAction* a);
// How many texts the catalog in use has.
int catalogSize();

} // namespace forma::i18n
