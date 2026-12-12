#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""make-view-icons: the Camera > Standard Views icons, drawn by a running Forma.

  tools/make-view-icons.py MODEL.scena [--out DIR] [--apply] [--paint KINDS]

Through the API only (see API.md): opens the model (doc.open), turns the camera
around it (view.standard, view.orbit around the model's centre) and takes a
vector picture of each side (render.vector, faces filled, no hidden edges).
--paint colours the open copy first (component.open, mesh.get, material.paint;
the file is not saved): KINDS names what each instance is, in instance order,
e.g. shell,window,window,shell,door,base,base (SmallHouse.scena); the sloping
faces of a shell are its roof.
Each picture becomes a 24x24 icon: DIR/view_<name>.svg, and with --apply the
view_* entries of src/app/Icons.cpp are replaced.

Forma must be running with its local API on ($FORMA_API, else
$XDG_RUNTIME_DIR/forma-api.sock).
"""
import argparse, math, os, re, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from forma_api import Forma  # noqa: E402

SIZE, PAD = 24.0, 1.0
PALETTE = {"wall": "#efe3cb", "roof": "#c9553f", "window": "#86bdee", "door": "#9b5a2c", "base": "#a9a9a9"}


def paint(f, kinds):
    ids = {}
    for name, color in PALETTE.items():
        ids[name] = f.call("material.add", {"name": "icon " + name, "color": color})
    for inst, kind in enumerate(kinds):
        f.call("component.open", {"instance": inst})
        groups = {}
        for face in f.call("mesh.get", {})["faces"]:
            k = kind
            if kind == "shell":
                k = "roof" if 0.2 < abs(face["normal"][2]) < 0.99 else "wall"
            groups.setdefault(k, []).append(face["id"])
        for k, faces in groups.items():
            f.call("material.paint", {"faces": faces, "material": ids[k], "side": "both"})
        f.call("component.close", {})


def icon_from_svg(svg):
    """A render.vector SVG (mm, y down) -> the body of a 24x24 icon."""
    m = re.search(r'viewBox="0 0 ([\d.]+) ([\d.]+)"', svg)
    w, h = float(m.group(1)), float(m.group(2))
    fills = re.findall(r'<path d="([^"]+)" style="fill:(#[0-9a-f]{6});stroke:none"', svg)
    lines = re.findall(r'<line class="VISIBLE" x1="([-\d.]+)" y1="([-\d.]+)" x2="([-\d.]+)" y2="([-\d.]+)"/>', svg)
    # The picture's own bounds (the sheet has a margin around it).
    xs, ys = [], []
    for d, _ in fills:
        nums = [float(v) for v in re.findall(r'[-\d.]+', d)]
        xs += nums[0::2]
        ys += nums[1::2]
    for x1, y1, x2, y2 in lines:
        xs += [float(x1), float(x2)]
        ys += [float(y1), float(y2)]
    x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
    k = (SIZE - 2 * PAD) / max(x1 - x0, y1 - y0)
    ox = (SIZE - (x1 - x0) * k) / 2 - x0 * k
    oy = (SIZE - (y1 - y0) * k) / 2 - y0 * k

    def P(x, y):
        return f"{round(float(x) * k + ox, 2):g} {round(float(y) * k + oy, 2):g}"

    out = []
    for d, color in fills:
        toks = re.findall(r'[MLZ]|[-\d.]+', d)
        path, i = [], 0
        while i < len(toks):
            t = toks[i]
            if t in "ML":
                path.append(t + P(toks[i + 1], toks[i + 2]))
                i += 3
            else:
                path.append("Z")
                i += 1
        out.append(f'<path d="{" ".join(path)}" fill="{color}" fill-rule="evenodd"/>')
    # The edges in one path, thin and dark: crisp at 16..24 px.
    segs = " ".join(f"M{P(a, b)} L{P(c, d)}" for a, b, c, d in lines)
    out.append(f'<path d="{segs}" fill="none" stroke="#222" stroke-width=".6" stroke-linecap="round" stroke-linejoin="round"/>')
    return "".join(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("model")
    ap.add_argument("--out", default="view-icons")
    ap.add_argument("--apply", action="store_true", help="replace the view_* icons in src/app/Icons.cpp")
    ap.add_argument("--paint", help="what each instance is (shell, window, door, base), comma separated")
    a = ap.parse_args()
    f = Forma()
    f.call("doc.open", {"path": os.path.abspath(a.model)})
    f.call("view.style", {"colors": True, "textures": False})
    if a.paint:
        paint(f, a.paint.split(","))

    def picture():
        cam = f.call("view.camera", {})
        look = [t - e for t, e in zip(cam["target"], cam["eye"])]
        r = f.call("render.vector", {"dir": look, "up": cam["up"], "faces": True, "hidden": False, "format": "svg"})
        return icon_from_svg(r["svg"])

    icons = {}
    # Around the house: front, then the camera turned about the model's centre a quarter at a time.
    f.call("view.standard", {"view": "front"})
    for name in ("front", "right", "back", "left"):
        icons[name] = picture()
        f.call("view.orbit", {"degrees": 90, "axis": "z", "around": "model"})
    for name in ("top", "bottom", "iso"):
        f.call("view.standard", {"view": name})
        icons[name] = picture()

    os.makedirs(a.out, exist_ok=True)
    for name, body in icons.items():
        with open(os.path.join(a.out, f"view_{name}.svg"), "w") as fh:
            fh.write(f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">{body}</svg>\n')
    print(f"{len(icons)} icons in {a.out}")

    if a.apply:
        src = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "app", "Icons.cpp")
        text = open(src).read()
        for name, body in icons.items():
            key = f"view_{name}"
            pat = re.compile(r'(\{"' + key + r'", R"svg\().*?(\)svg"\},)', re.S)
            if not pat.search(text):
                print(f"{key}: not in Icons.cpp, left out")
                continue
            text = pat.sub(lambda m: m.group(1) + body + m.group(2), text)
        open(src, "w").write(text)
        print("Icons.cpp updated")


if __name__ == "__main__":
    main()
