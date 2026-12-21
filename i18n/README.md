# Translating Forma

Forma's interface is written in English. A language is a catalog of English text and its translation. The
built-in languages are French, Russian, German, Chinese (simplified) and Spanish; choose one in
**Window → Settings → Language**. It applies when Forma starts again, and the dialog offers to restart at once.

## Where the translations are

- `i18n/src/*.tsv`: the tables, one text a line. Columns, separated by tabs: English, French, Russian, German,
  Chinese, Spanish. A line starting with `#` is a comment. **Edit these.**
- `i18n/<code>.json` (`fr`, `ru`, `de`, `zh`, `es`): the catalogs Forma reads, built from the tables by
  `tools/i18n-build.py`. Do not edit these by hand.

After editing a table, run:

```sh
tools/i18n-build.py     # writes i18n/*.json and checks every line
```

It reports a line with a missing column, and a translation without a `%1`, `%2`, … that its English text has.

## What a line can be

| English | Matches |
|---|---|
| `Save` | exactly that text; also `&Save` (a menu mnemonic) and `Save (Ctrl+S)` (the shortcut is kept) |
| `Undo %1` | `Undo Move`, `Undo Push/Pull`, …; what fills `%1` is translated too when the catalog has it |
| `%1 teeth, %2 across` | `50 teeth, 25 mm across`: numbers and names stay as they are |

A translation may put `%1`, `%2`, … in any order (`%2 个轮廓上 %1 个齿`). Rich text (`<b>Part</b>`) is
translated between its tags. Texts with several lines are translated line by line when the whole isn't in the
catalog. What the catalog does not have stays in English.

Names the user gives (components, materials, bones, files) are never translated.

## Finding what is not translated yet

```sh
FORMA_I18N_DUMP=/tmp/shown.json forma            # use Forma; every text shown is written there on exit
tools/i18n-build.py --missing /tmp/shown.json    # the ones not in the tables
```

The self-test opens most windows, so it collects most texts:
`FORMA_I18N_DUMP=/tmp/shown.json tools/headless-selftest.sh build`.

## Trying a translation without building Forma

Put a catalog in Forma's data folder: `~/.local/share/Dev1lroot Software/Forma/i18n/<code>.json` on Linux,
`%APPDATA%\Dev1lroot Software\Forma\i18n\<code>.json` on Windows. Its texts take the place of the built-in
ones; a JSON object of `"English": "translation"`. To start Forma in a language once:
`FORMA_LANGUAGE=de forma`.

## For developers

Every window, menu, action, label, button, combo box item, tab, tooltip, header and spin box suffix is translated
as it is shown, and a label or button the program changes while it is shown is translated just before it is
drawn. Nothing in the code has to ask, but **text built from pieces** should be translated before the pieces go
in, so that names stay theirs and the word order can change:

```cpp
#include "I18n.h"
label->setText(i18n::tr(QStringLiteral("%1 teeth, %2 across")).arg(teeth).arg(size));
```

To keep a widget's text as it is (a part's name, a value), set `widget->setProperty("i18nSkip", true)`. Status
bar messages go through `MainWindow::say()`, which translates them.
