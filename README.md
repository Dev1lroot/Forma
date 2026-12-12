# Dev1lroot Software: Forma

[![CI](https://github.com/Dev1lroot/Forma/actions/workflows/ci.yml/badge.svg)](https://github.com/Dev1lroot/Forma/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/Dev1lroot/Forma?include_prereleases&sort=semver)](https://github.com/Dev1lroot/Forma/releases)
[![License: AGPL v3+](https://img.shields.io/badge/License-AGPLv3%2B-blue.svg)](LICENSE)
![Platforms](https://img.shields.io/badge/platforms-Linux%20%7C%20Windows-informational)
![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus)
![Qt 6](https://img.shields.io/badge/Qt-6-41CD52?logo=qt)
![OpenGL 3.3](https://img.shields.io/badge/OpenGL-3.3-5586A4?logo=opengl)
![Status: alpha](https://img.shields.io/badge/status-alpha-orange)

**Forma** was formerly known as GNUSketch. Models saved as `.gsketch` (and library
materials saved as `.gsmat`) still open; Forma saves scenes as `.scena` and materials as `.materia` (older `.forma` and `.fmat` still open; see
[docs/FORMATS.md](docs/FORMATS.md)). Settings,
prefabs, materials and plugins from GNUSketch are carried over on first start.

**Forma is a free and open-source 3D modeller built around direct drawing and
push/pull**: draw edges, faces appear by themselves, pull them into solids. It is
made for architectural and engineering models, and goes further than sketching:
physically based materials, components with animations and scripts, a first-person
**Game Mode** to walk through buildings and levels, and 3D printing files (3MF, AMF,
STL, PLY, OFF) in and out in real units.

Written from scratch in C++20 with Qt 6 and OpenGL 3.3, clean-room (no proprietary
code, formats or artwork); models are stored as open, documented JSON.

![A house, bent stairs, a terraformed lawn, a Follow Me pipe, a voxelated sphere, a rounded box and primitives in soft ray traced shadows](docs/media/hero.png)

**[Documentation: every tool with a moving picture →](DOCUMENTATION.md)** ·
**[Animation tutorial →](ANIMATION.md)** ·
**[Gears: meshing gears, racks and bevel pairs →](GEARS.md)** ·
**[Downloads (Linux AppImage, Windows) →](https://github.com/Dev1lroot/Forma/releases)**

## What it does

| | |
|---|---|
| ![Push/Pull](docs/media/pushpull.gif) | **Direct modelling.** Lines split and close into faces; faces are true n-gons with holes. Push/Pull, Move, Rotate, Scale with grips, Offset, Follow Me, Round Corners, Bend, Solid Tools (union, subtract, intersect, trim, split, and a Knife that cuts any model along a flat face). Inference snaps to endpoints, midpoints, edges, faces, axes, parallels and intersections; lengths can snap to steps, and typed values are exact. |
| ![Bend](docs/media/bend.gif) | **Shapes beyond boxes.** Bend anything around an axis, ten parametric primitives, standard parts (ISO metric screws, nuts and washers with real threads, involute spur gears, racks and bevel gears that mesh, see [GEARS.md](GEARS.md)), terrain sculpting with brushes, and effects: Noise, Blur, Decimate, Remesh to quads/hexagons/triangles, Voxelate, De-triangulate, Gear Notches, Screw Thread, Thicken, Hollow and Solidify. |
| ![Animator](docs/media/animator.gif) | **Alive models.** Components with animation states, an Animator timeline with keyframes and motion tweens, entities scripted in JavaScript (doors, buttons, actors), rigid-body physics, and Game Mode to walk around in first person. |
| ![PBR materials](docs/media/pbr.png) | **Look and light.** PBR materials with maps and custom GLSL surface shaders, sun with shadows, point, spot and directional lights, ambient occlusion, and optional cinematic lighting: ray traced soft shadows and light rays. |
| ![Hollow](docs/media/hollow.png) | **Made to be built.** Real units with chosen precision, 3D printing export and import (3MF, AMF, STL, PLY, OFF), Hollow with an exact wall thickness, Solidify for clean printable solids, the Slicer to cut a large model into parts that fit the build plate (with pegs, keys or ribs to glue them), OBJ (n-gons) and glTF 2.0 export. |

![The interface: Hierarchy, Properties, Materials, Instructor and the Animator](docs/media/window.png)

## Build

Quick way: `./build.sh` (add `test`, `install`, `run`, `clean` or `debug`; see `./build.sh --help`).
Or by hand:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build -j
./build/forma            # or: ./build/forma model.scena
```

Requirements: a C++20 compiler, CMake ≥ 3.21, Qt ≥ 6.4 (Core, Gui, Widgets, OpenGL,
OpenGLWidgets, Svg) and an OpenGL 3.3 capable driver. Works on Wayland and X11.
The SketchUp plugin also needs Git, a C compiler and network access the first time
CMake configures (it fetches OpenSKP); `-DFORMA_SKP_PLUGIN=OFF` builds without it.

Ubuntu 26.04 / Debian packages (the project is developed and released on Ubuntu 26.04.1):

```sh
sudo apt install build-essential cmake ninja-build zlib1g-dev qt6-base-dev qt6-declarative-dev qt6-svg-dev libqt6opengl6-dev qt6-image-formats-plugins
```

Fedora: `sudo dnf install gcc-c++ cmake qt6-qtbase-devel qt6-qtsvg-devel qt6-qtimageformats`
Arch: `sudo pacman -S cmake qt6-base qt6-svg qt6-imageformats`

Install system-wide with `sudo cmake --install build`.

**Windows** (MSYS2, UCRT64 shell):

```sh
pacman -S mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,zlib,qt6-base,qt6-svg,qt6-declarative,qt6-imageformats,qt6-tools}
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build
```

Ready-made builds (a Linux AppImage, a Windows installer and zip) are on the
[releases page](https://github.com/Dev1lroot/Forma/releases).

Tests (none of them open a window on your desktop):

```sh
cd build && ctest                 # geometry kernel + file format tests
tools/headless-selftest.sh        # drives the real UI with synthetic input on Xvfb
./build/forma --gl-probe      # renders one frame offscreen on your GPU, prints driver info
```

AppImage of your build (needs `xvfb-run` and `kwin_wayland` or `weston`; it is checked
on an off-screen X11 and Wayland display before it is kept):

```sh
cmake --build build --target appimage   # -> build/Forma-<version>-x86_64.AppImage
```

If the window does not open, run `./build/forma --gl-probe` from a terminal and
include its output in the bug report.

## Plugins

File formats can come as plugins: shared libraries Forma loads at start from
`FORMA_PLUGIN_PATH`, `~/.local/share/Dev1lroot Software/Forma/plugins`,
`<prefix>/lib/forma/plugins` and `plugins/` beside the executable (Help > Plugins
lists what was found). A plugin adds File > Open / Import / Export entries for its
format, and may add a tab of its own to a component's Properties. See
`src/plugin/FormatPlugin.h`.

Help → Plugins is a plugin browser: each plugin's vendor, license, version, formats
and credits, with a switch to turn it off or on (from the next start).

**Valve Source** (`plugins/valve`): **Hammer maps (.vmf)** and **studio models
(.smd + .qc)** for Half-Life 2, Portal, Team Fortress 2, Left 4 Dead and other Source
games. Every closed, convex piece becomes a brush; components named after an entity
class (`info_player_start`, `light`, `npc_zombie`, `weapon_ar2`, also `ENT.npc_zombie`)
become point entities where they stand; Forma's lights and the sun become light
entities; material names like `tools-toolsnodraw` become `tools/toolsnodraw`; units are
inches. Options: skybox, material for unpainted faces, a sealing skybox box for test
maps; the .qc's static prop and surface. The behaviour follows Valve's SketchUp Source
Tools (MIT); the code is Forma's own.

**SketchUp** (`plugins/skp`, `.skp`): opens, imports and exports SketchUp files
through [OpenSKP](https://github.com/iamahsanmehmood/openskp), a third-party library
(MIT, by Ahsan Mehmood and contributors). Components and groups become components,
nested placements keep their transformations, faces keep their holes and both sides'
paint, edges stay soft, smooth or hidden, materials keep their colour, opacity and
texture. Export writes the SketchUp 2017 format that OpenSKP writes; Forma's bones,
animations, lights and shader materials have no place in a `.skp`, and a placement
painted as a whole in SketchUp keeps only its faces' own paint.

*Where it comes from:* OpenSKP's authors built it by reverse engineering SketchUp's
format, as they say themselves. Forma doesn't: the plugin only calls OpenSKP's public
API. OpenSKP's code is not in this repository. The build fetches the pinned release
(`cpp-v1.8.0`) from OpenSKP's own repository, or uses an installed one
(`-DOpenSkp_DIR=...`), and links it into the plugin alone. Build without it with
`-DFORMA_SKP_PLUGIN=OFF`, and switch it off in Help → Plugins. Questions about how
`.skp` files are read or written belong with [OpenSKP](https://github.com/iamahsanmehmood/openskp/issues).

**Open Block Model** (`plugins/obm`, `.obm`): Dev1lroot Software's open, JSON-based model
format, used by the game Strata (formerly GNUBlocks). Groups become components,
cubes become textured boxes, pictures come from the game's `textures` folder (beside
the model's `models` folder, or `FORMA_OBM_TEXTURES`). A picture that isn't
found is asked about ("Missing texture", Fix it: pick the file); picked from inside
a textures folder, that folder is remembered for the rest. Properties > OBM shows
and edits the group's, its cubes' and the model's tags. Exported, every box (and
lone rectangle) is a cube again; what wasn't changed is written back exactly as it
was read, tags, props and animations included.

## Documentation

[DOCUMENTATION.md](DOCUMENTATION.md) describes every tool, effect and panel with
pictures, and has the in-depth reference (geometry model, inference, file formats).
[GEARS.md](GEARS.md) is the guide to gears: spur pairs, trains, rack and pinion,
bevel gears at right angles, with animations.
`TESTING.md` is the manual test checklist. The pictures are rendered by Forma
itself: `tools/readme-media.sh` (a virtual screen; needs Python with Pillow).

## Not implemented yet

Component axes editing, 3-point arc and pie, rotated rectangle, text, dimensions,
section planes, tags/layers, scenes, an Intersect Faces command, folding of faces that
move out of plane, and playing the Animator's timeline in Game Mode.

## Contributing

Bug reports and pull requests are welcome; see [CONTRIBUTING.md](CONTRIBUTING.md)
for the clean-room policy and code style. `TESTING.md` is a manual test checklist.

## License

Copyright (C) 2026 David Eichendorf

Forma is free software: you can redistribute it and/or modify it under the
terms of the GNU Affero General Public License as published by the Free Software
Foundation, either version 3 of the License, or (at your option) any later
version. This program is distributed in the hope that it will be useful, but
WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
FITNESS FOR A PARTICULAR PURPOSE. See [LICENSE](LICENSE).

Under the AGPL, anyone who lets other people use a modified Forma over a network
(for example a hosted Collaborate session or a service built on its API) must
offer them its source code.

SketchUp is a trademark of Trimble Inc. Forma is an independent project and is
not affiliated with, endorsed by, or connected to Trimble. Forma contains no code
derived from SketchUp and does no reverse engineering. The optional SketchUp
plugin uses OpenSKP, a separate third-party project under the MIT license whose
authors reverse engineered the format; OpenSKP is not part of Forma, and Forma's
authors make no claim about it.
