#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Builds Forma's language catalogs, i18n/<code>.json, from the tables in i18n/src/*.tsv.

Each table line: English, then French, Russian, German, Chinese and Spanish, separated by tabs (# starts a
comment line). %1, %2... stand for what the program fills in; a translation has the same ones, in any order.

  tools/i18n-build.py                  build the catalogs (and check them)
  tools/i18n-build.py --missing DUMP   list the texts in DUMP (from FORMA_I18N_DUMP=<file> forma) not in the tables
"""
import glob, json, os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LANGS = ["fr", "ru", "de", "zh", "es"]

def tables():
    rows, bad = {}, 0
    for path in sorted(glob.glob(os.path.join(ROOT, "i18n", "src", "*.tsv"))):
        for n, line in enumerate(open(path, encoding="utf-8"), 1):
            line = line.rstrip("\n")
            if not line.strip() or line.startswith("#"):
                continue
            cells = line.split("\t")
            where = f"{os.path.basename(path)}:{n}"
            if len(cells) != 1 + len(LANGS):
                print(f"{where}: {len(cells)} cells, not {1 + len(LANGS)}", file=sys.stderr); bad += 1; continue
            en = cells[0]
            want = sorted(set(re.findall(r"%\d", en)))
            for code, t in zip(LANGS, cells[1:]):
                if sorted(set(re.findall(r"%\d", t))) != want:
                    print(f"{where}: {code} has {re.findall(r'%[0-9]', t)}, English {want}", file=sys.stderr); bad += 1
            if en in rows and rows[en] != cells[1:]:
                print(f"{where}: \"{en}\" twice, differently", file=sys.stderr)
            rows[en] = cells[1:]
    return rows, bad

def main():
    rows, bad = tables()
    if len(sys.argv) > 2 and sys.argv[1] == "--missing":
        keys = re.compile(r"^(.+?)( \((?:[A-Z][A-Za-z0-9]*\+)*[A-Za-z0-9]{1,6}(?:,? (?:or )?(?:[A-Z][A-Za-z0-9]*\+)*[A-Za-z0-9]{1,6})*\))$")
        for s in sorted(json.load(open(sys.argv[2], encoding="utf-8"))):
            k = re.sub(r"&(?!&)", "", s).strip()
            m = keys.match(k)
            if m: k = m.group(1)
            if k not in rows and re.search(r"[A-Za-z]{2}", k):
                print(json.dumps(k, ensure_ascii=False))
        return 0
    for i, code in enumerate(LANGS):
        out = {"_language": code, "_note": "Built by tools/i18n-build.py from i18n/src/*.tsv: edit those."}
        for en in sorted(rows):
            out[en] = rows[en][i]
        with open(os.path.join(ROOT, "i18n", f"{code}.json"), "w", encoding="utf-8") as f:
            json.dump(out, f, ensure_ascii=False, indent=1)
            f.write("\n")
    print(f"{len(rows)} texts in {len(LANGS)} languages" + (f", {bad} problem(s)" if bad else ""))
    return 1 if bad else 0

sys.exit(main())
