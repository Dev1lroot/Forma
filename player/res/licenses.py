#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""The licences of all that is in the player, as every game carries them:  licenses.py FORMA RACCOON DEPS OUT"""
import glob, json, os, re, shutil, subprocess, sys

forma, raccoon, deps, out = sys.argv[1:5]
shutil.rmtree(out, ignore_errors=True)
os.makedirs(out)
read = lambda f: open(f, encoding="utf-8", errors="replace").read().strip()

shutil.copy(forma + "/LICENSE", out + "/AGPL-3.0.txt")
def commit(root):   # (which source, exactly)
    r = subprocess.run(["git", "-C", root, "rev-parse", "HEAD"], capture_output=True, text=True)
    return r.stdout.strip() or "main"

open(out + "/README.txt", "w").write(f"""The program that runs this game is the Forma game player: Forma, Animus and Raccoon, by Dev1lroot.
They are free software under the GNU Affero General Public License, version 3 or later (AGPL-3.0.txt). Their source:

  https://github.com/Dev1lroot/Forma/tree/{commit(forma)}    (the player: player/)
  https://github.com/Dev1lroot/Animus/tree/{commit(forma + "/../Animus")}
  https://github.com/Dev1lroot/Raccoon/tree/{commit(raccoon)}

The other files here are the licences of the libraries inside it. The game's own levels, pages, pictures and sounds
belong to whoever made them, under the terms that they give.
""")
libraries = {"GLFW": "glfw-src/LICENSE*", "miniaudio": "miniaudio-src/LICENSE*", "stb": "stb-src/LICENSE*", "miniz": "miniz-src/LICENSE*",
             "nlohmann-json": "json-src/LICENSE*", "JoltPhysics": "joltphysics-src/LICENSE*", "Manifold": "manifoldsrc-src/LICENSE*"}
for name, pattern in libraries.items():
    found = sorted(glob.glob(f"{deps}/{pattern}"))
    if found:
        shutil.copy(found[0], f"{out}/{name}.txt")
        continue
    # (some come with it in their header alone)
    head = {"nlohmann-json": "json-src/include/nlohmann/json.hpp"}.get(name)
    text = read(f"{deps}/{head}")[:4000] if head else sys.exit(f"no licence for {name}")
    open(f"{out}/{name}.txt", "w").write("JSON for Modern C++, https://github.com/nlohmann/json, Copyright (c) 2013-2023 Niels Lohmann. MIT:\n\n" + read(forma + "/player/res/MIT.txt") + "\n")

shutil.copy(raccoon + "/embed/font/LICENSE-LiberationSans.txt", out + "/LiberationSans-font.txt")

# Raccoon's crates (QuickJS among them), for both systems
wanted = set()
for target in ("x86_64-unknown-linux-gnu", "x86_64-pc-windows-gnu"):
    tree = subprocess.run(["cargo", "tree", "-p", "raccoon-embed", "-e", "normal", "--prefix", "none", "--target", target, "-f", "{p}"],
                          cwd=raccoon, check=True, capture_output=True, text=True).stdout
    wanted |= {tuple(m.groups()) for m in re.finditer(r"^(\S+) v(\S+)", tree, re.M)}
packages = json.loads(subprocess.run(["cargo", "metadata", "--format-version", "1"], cwd=raccoon, check=True, capture_output=True, text=True).stdout)["packages"]
texts, without = {}, []
for p in sorted(packages, key=lambda p: p["name"]):
    if (p["name"], p["version"]) not in wanted or p["name"].startswith("raccoon"): continue
    root = os.path.dirname(p["manifest_path"])
    files = sorted(f for f in glob.glob(root + "/**/*", recursive=True)
                   if re.match(r"(LICEN[CS]E|COPYING|NOTICE|UNLICENSE)", os.path.basename(f), re.I) and os.path.isfile(f) and "/target/" not in f)
    label = f"{p['name']} {p['version']} ({p['license'] or 'see below'})"
    if not files: without.append(label + "  " + (p.get("repository") or "") + "  " + ", ".join(p["authors"]))
    for f in files: texts.setdefault(read(f), []).append(label)
with open(out + "/rust-crates.txt", "w") as f:
    for text, who in texts.items(): f.write("=" * 100 + "\n" + "\n".join(sorted(set(who))) + "\n" + "-" * 100 + "\n" + text + "\n\n")
    if without: f.write("=" * 100 + "\nThese say their licence by name alone:\n" + "\n".join(without) + "\n")
print(f"licences: {len(libraries)} libraries, {len(wanted)} crates ({len(without)} by name alone)")
