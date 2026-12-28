# Dev1lroot Software: Forma

[![CI](https://github.com/Dev1lroot/Forma/actions/workflows/ci.yml/badge.svg)](https://github.com/Dev1lroot/Forma/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/Dev1lroot/Forma?include_prereleases&sort=semver)](https://github.com/Dev1lroot/Forma/releases)
[![License: AGPL v3+](https://img.shields.io/badge/License-AGPLv3%2B-blue.svg)](LICENSE)
![Platforms](https://img.shields.io/badge/platforms-Linux%20%7C%20Windows-informational)
![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus)
![Qt 6](https://img.shields.io/badge/Qt-6-41CD52?logo=qt)
![Vulkan 1.3](https://img.shields.io/badge/Vulkan-1.3-AC162C?logo=vulkan) ![OpenGL 3.3](https://img.shields.io/badge/OpenGL-3.3-5586A4?logo=opengl)
![Status: beta](https://img.shields.io/badge/status-beta-yellow)

**Forma** was formerly known as GNUSketch. Models saved as `.gsketch` (and library
materials saved as `.gsmat`) still open; Forma saves scenes as `.scena` and materials as `.materia` (older `.forma` and `.fmat` still open; see
[docs/FORMATS.md](docs/FORMATS.md)). Settings,
prefabs, materials and plugins from GNUSketch are carried over on first start.

**Forma is a free and open-source 3D modeller built around direct drawing and
push/pull**: draw edges, faces appear by themselves, pull them into solids. It is
made for architectural and engineering models, and goes further than sketching:
physically based materials, components with animations and scripts, a first-person
**Game Mode** to walk through buildings and levels, dimensioned technical drawings and
blueprints straight from the model, and 3D printing files (3MF, AMF, STL, PLY, OFF) in
and out in real units.

Written from scratch in C++20 with Qt 6 and Vulkan (OpenGL 3.3 where there is none), clean-room (no proprietary
code, formats or artwork); models are stored as open, documented JSON.

![A house, bent stairs, a terraformed lawn, a Follow Me pipe, a voxelated sphere, a rounded box and primitives in soft ray traced shadows](docs/media/hero.png)

**[Documentation: every tool with a moving picture →](DOCUMENTATION.md)** ·
**[Animation tutorial →](ANIMATION.md)** ·
**[Examples: animations, scripts, a Spatia world →](examples/README.md)** ·
**[Gears: meshing gears, racks and bevel pairs →](GEARS.md)** ·
**[Games: levels and an HTML HUD into one file →](docs/GAMES.md)** ·
**[API: drive Forma from scripts and agents →](API.md)** ·
**[Downloads (Linux AppImage, Windows) →](https://github.com/Dev1lroot/Forma/releases)**

## New in 0.6.0

- **Make games:** Build → Game Creator Companion packs your levels and a HUD written in HTML, CSS and
  JavaScript into a game of one file, a Windows `.exe` or a Linux `.AppImage`, with everything inside
  ([docs/GAMES.md](docs/GAMES.md)).
- **Entities with more to them:** point entities stand in a level without any geometry, scripts play sounds, turn hinges and
  watch triggers, and talk to a game's HUD. Placing a point entity no longer crashes.
- **Stairs** (Draw → Stairs): straight, L- and U-shaped, spiral and curved, with railings, checked by a
  building standard; or made from a ramp you have drawn.
- **Mechanisms and flights:** Simulate Mechanism works out gears, springs, cams and screws with real stiffness and friction;
  Ballistics, flights with drag and wind.
- **Password protection** for scenes (AES-256-GCM), and **checkpoints** to go back to.
- **Much less memory** for undo, solid tools on any closed model, faster STL and 3MF import, and crash
  reports that say what happened.

## New in 0.5.3

- **Large models draw and turn smoothly:** the edges stay on the graphics card, and what is
  under the cursor is found without going through the model again at every move.
- **Binary `.scena` and `.forma`:** smaller, and faster to open. Older files still open, and
  become binary at the first save (Forma 0.5.2 and older can't open those).
- **Solidify always ends in a closed solid:** it fills holes of any size, removes faces in the
  way, and draws a new tight skin round imports too broken to repair.

## New in 0.5.2

- **Languages:** French, Russian, German, Chinese and Spanish besides English, in
  Window → Settings → Language ([how to translate](i18n/README.md)).

## New in 0.5.1

- **Make Gears from Selected:** draw round parts where they belong, select them, and they
  become meshing gears, a worm and its wheel, or a gear-driven lead screw, with straight or
  slanted teeth ([GEARS.md](GEARS.md)).
- **Live previews** of parametric parts in the view, where they will be placed.
- **Primitives by edge length**, propellers and impellers, global illumination, autosave
  with crash recovery, file previews in Dolphin, X-ray without backs of faces.

## New in 0.5.0 (beta)

- **Render menu:** capture the view or a placed camera as an image; draw the model's
  edges in parallel projection as a vector picture (SVG, DXF, PDF, PNG) to turn 3D into
  2D plans.
- **Blueprints:** select something, then Render → Selection → Create Blueprint: front,
  top and left views plus an isometric view, hidden edges dashed, dimension chains in
  millimetres, on an A4–A0 sheet with frame and title block at a standard scale (ISO
  conventions, first angle projection). Saved as a multi-page PDF (one page per sheet
  at large scales), DXF for CAD, SVG or PNG.
- **Animator, precise turns:** a turn made with the Rotate tool is kept whole in the
  keyframe, about the point it turned around, so 270° plays as 270° and a door stays on
  its hinge. Each span has a **Transition** (Precise, or Smooth in-betweening) and an
  **Easing** (Linear, Ease In, Ease Out, Ease In and Out).
- **Texturing:** Shared UV Map and Map Texture lay one texture over curved faces as a
  single surface with no seams (round holes, rings, arches), with 3D rotation about X,
  Y and Z; painting fixes for selections and components.
- **Display style toggles:** X-ray, Back Edges, Wireframe, Colors, Shadows, Textures and
  Shaders, each on or off by itself.
- **Properties follow the tool:** bone settings with the Bone and Weight Paint tools,
  player height (cm), speed, jump and field of view with the Game Mode tool.
  F3 shows what a frame takes; **keep it smooth** (F6, on from the start) leaves the dearest effects out, a step at a
  time, while a world runs under 55 frames a second. `forma --game-bench MODEL --spawn=X,Y,Z --yaw=RADIANS` times each
  effect.
- **SketchUp `.skp`** through an optional plugin (see [Plugins](#plugins)).
- **[Examples](examples/README.md):** animations, scripted entities and a Spatia world,
  avatar and prop.
- Faster snapping in large models; a scripting API for timelines, blueprints, vector
  pictures and camera orbits.

All the details are in the [release notes](packaging/release-notes.md).

## What it does

| | |
|---|---|
| ![Push/Pull](docs/media/pushpull.gif) | **Direct modelling.** Lines split and close into faces; faces are true n-gons with holes. Push/Pull, Move, Rotate, Scale with grips, Offset, Follow Me, Round Corners, Bend, Solid Tools (union, subtract, intersect, trim, split, and a Knife that cuts any model along a flat face). Inference snaps to endpoints, midpoints, edges, faces, axes, parallels and intersections; lengths can snap to steps, and typed values are exact. |
| ![Bend](docs/media/bend.gif) | **Shapes beyond boxes.** Bend anything around an axis, ten parametric primitives, standard parts (ISO metric screws, nuts and washers with real threads, propellers, fans and impellers from their parameters, involute spur gears, racks and bevel gears that mesh, see [GEARS.md](GEARS.md)), terrain sculpting with brushes, and effects: Noise, Blur, Decimate, Remesh to quads/hexagons/triangles, Voxelate, De-triangulate, Gear Notches, Screw Thread, Thicken, Hollow and Solidify. |
| ![Animator](docs/media/animator.gif) | **Alive models.** Components with animation states, an Animator timeline with keyframes, motion tweens, precise turns about a hinge and easing, bones with weight painting, entities scripted in JavaScript (doors, buttons, lifts, actors), rigid-body physics, and Game Mode to walk around in first person with your own player height and speed. See the [examples](examples/README.md). |
| ![PBR materials](docs/media/pbr.png) | **Look and light.** PBR materials with maps and custom GLSL surface shaders, textures laid seamlessly over curved surfaces (Shared UV Map, Map Texture with 3D rotation), sun with shadows, point, spot and directional lights, ambient occlusion, optional cinematic lighting (ray traced soft shadows and light rays), and display styles you combine freely: X-ray, back edges, wireframe, colours, shadows, textures, shaders. |
| ![Blueprint](docs/media/blueprint.png) | **Drawings from the model.** Render → Selection → Create Blueprint makes a dimensioned technical drawing in the ISO conventions: front, top and left views and an isometric view, hidden edges dashed, a sheet from A4 to A0 with frame and title block at a standard scale, one PDF page per sheet. Vector pictures of any side (SVG, DXF, PDF) turn the model into 2D plans; Capture View and Capture from Camera save images. Everything is also in the [API](API.md). |
| ![Hollow](docs/media/hollow.png) | **Made to be built.** Real units with chosen precision, 3D printing export and import (3MF, AMF, STL, PLY, OFF), Hollow with an exact wall thickness, Solidify for clean printable solids, the Slicer to cut a large model into parts that fit the build plate (with pegs, keys or ribs to glue them), OBJ (n-gons) and glTF 2.0 export, and SketchUp `.skp` through an optional plugin. |

![The interface: the Render menu, display style toggles, Hierarchy, History, Properties, Materials, Instructor and the Animator with a precise span](docs/media/window.png)

## Build

Quick way: `./build.sh` (add `test`, `install`, `run`, `clean` or `debug`; see `./build.sh --help`).
Or by hand:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build -j
./build/forma            # or: ./build/forma model.scena
```

Forma's geometry kernel and physics are [Animus](https://github.com/Dev1lroot/Animus), the engine it shares with
Spatia: put its sources beside Forma's (`../Animus`), or let CMake fetch them (Git and network access, the first
time). Animus fetches Jolt Physics the first time it is built.

Requirements: a C++20 compiler, CMake ≥ 3.21, Qt ≥ 6.4 (Core, Gui, Widgets, OpenGL,
OpenGLWidgets, Svg) and a Vulkan 1.3 or OpenGL 3.3 capable driver. Forma draws with
[Animus](https://github.com/Dev1lroot/Animus)' renderer on Vulkan, and on OpenGL where there is no
Vulkan (`FORMA_RENDERER=opengl` chooses it; `FORMA_RENDERER=llvmpipe`, Vulkan on the CPU). Works on Wayland and X11.
The SketchUp plugin also needs Git, a C compiler and network access the first time
CMake configures (it fetches OpenSKP); `-DFORMA_SKP_PLUGIN=OFF` builds without it.

Ubuntu 26.04 / Debian packages (the project is developed and released on Ubuntu 26.04.1):

```sh
sudo apt install build-essential cmake ninja-build zlib1g-dev libssl-dev qt6-base-dev qt6-declarative-dev qt6-svg-dev libqt6opengl6-dev qt6-image-formats-plugins
```

Fedora: `sudo dnf install gcc-c++ cmake openssl-devel qt6-qtbase-devel qt6-qtsvg-devel qt6-qtimageformats`
Arch: `sudo pacman -S cmake openssl qt6-base qt6-svg qt6-imageformats`

Install system-wide with `sudo cmake --install build`.

**Windows** (MSYS2, UCRT64 shell):

```sh
pacman -S mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,zlib,openssl,qt6-base,qt6-svg,qt6-declarative,qt6-imageformats,qt6-tools}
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
[ANIMATION.md](ANIMATION.md) is the animation tutorial (keyframes, precise turns,
transitions and easing). [API.md](API.md) is the scripting API, used by
`tools/forma-api` and by agents. [examples/](examples/README.md) has ready-made
animations, scripted entities and a Spatia world, avatar and prop; their models are
written by `tools/make-examples.cpp`.
`TESTING.md` is the manual test checklist. The pictures are rendered by Forma
itself: `tools/readme-media.sh` (a virtual screen; needs Python with Pillow).

[docs/GAMES.md](docs/GAMES.md) is about making games: Build → Game Creator Companion packs levels and a HUD in HTML,
CSS and JavaScript into one `.exe` or `.AppImage`.

## Not implemented yet

Component axes editing, 3-point arc and pie, rotated rectangle, text, dimensions in the
model (blueprints are dimensioned),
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

Game Mode's physics is Animus' physics engine, on [Jolt Physics](https://github.com/jrouwe/JoltPhysics) by Jorrit
Rouwe and its contributors (MIT licence; its notice is installed as `share/licenses/forma/JoltPhysics-LICENSE.txt`).

The Solid Tools fall back on [Manifold](https://github.com/elalish/manifold) by Emmett Lalish and contributors (Apache
License 2.0; installed as `share/licenses/forma/Manifold-LICENSE.txt`) for scans and other big or untidy solids.

The standard materials in the Materials library (`assets/materials`) are made from
[ambientCG](https://ambientcg.com)'s material packs, released under
[CC0 1.0](https://docs.ambientcg.com/license/) (public domain): no attribution is required, but they are credited
here with thanks. See [assets/materials/README.md](assets/materials/README.md).

SketchUp is a trademark of Trimble Inc. Forma is an independent project and is
not affiliated with, endorsed by, or connected to Trimble. Forma contains no code
derived from SketchUp and does no reverse engineering. The optional SketchUp
plugin uses OpenSKP, a separate third-party project under the MIT license whose
authors reverse engineered the format; OpenSKP is not part of Forma, and Forma's
authors make no claim about it.
