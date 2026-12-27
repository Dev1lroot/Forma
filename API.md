# Forma API and Collaborate mode

Scripts, agents and other people can work on the model open in a running Forma while you watch it change.

## Local API

At start Forma listens on a socket only your user can open:
`$XDG_RUNTIME_DIR/forma-api.sock`. If another Forma already holds that socket, it uses `forma-api-<pid>.sock` instead.
Turn it on or off with **Collaborate > Local API**. **Collaborate > Copy API Socket Path** copies the socket's path.

```sh
forma-api help                                   # every method and its parameters
forma-api call doc.info
forma-api call mesh.polygon '{"points": [[0,0,0],[2,0,0],[2,1,0],[0,1,0]]}'
forma-api eval build.js                          # JavaScript run inside Forma, one Undo step
forma-api screenshot view.png --width 1280
forma-api watch                                  # one line per change
```

From Python, the client works as a module:

```python
from forma_api import Forma
f = Forma()
face = f.mesh.polygon(points=[[0,0,0],[1,0,0],[1,1,0],[0,1,0]])["faces"][0]
f.mesh.pushPull(face=face, distance=2)
```

## Protocol

Messages are newline-delimited JSON (one UTF-8 object per line):

| | |
|---|---|
| request | `{"id": any, "method": "group.name", "params": {...}}` |
| answer  | `{"id": same, "result": ...}` or `{"id": same, "error": "text"}` |
| subscribe | `{"id": n, "subscribe": true}`, then `{"event":"changed","rev","what"}` after every change |
| identify | `{"name": "..."}`: who the steps this connection makes are credited to in the History (default `API`; `forma-api --name`, or `$FORMA_API_NAME`) |

- **Undo:** each editing call is one Undo step named `API: <method>`. `op.begin` / `op.commit` / `op.cancel` group several calls into one step, over one connection: a client that disconnects before `op.commit` has its step undone. A call that fails changes nothing.
- **Scripts:** `script.eval {code}` runs JavaScript with `forma.<group>.<method>(params)` and `log(...)`. The whole run is one Undo step, and a run that throws is undone. It answers `{value, log}`. **Collaborate > Script Console** (Ctrl+Alt+J) is the same thing inside the app.

Method groups:

| Group | What it covers |
|---|---|
| `api.*` | help, version |
| `doc.*` | info, new, open, save, export, import, json, setJson |
| `history.*` | undo, redo, state, list (every step with its author), jump |
| `checkpoint.*` | save, list, restore: the model as it was at chosen moments, on disk beside its file |
| `measure.*` | clearance (between two instances), thickness (a solid's walls), section (what a plane cuts out) |
| `op.*` | begin, commit, cancel |
| `mesh.*` | get, line, polygon, add, pushPull, transform, setVertices, erase, reverse, soften |
| `primitive.*` | kinds, add |
| `gear.*` | plan, fromParts (Make Gears from Selected: round parts that touch become meshing gears, slanted or straight, worms and their wheels, lead screws; `roles`, `helix`; see GEARS.md) |
| `stairs.*` | standards, add, fromRamp (stairs by a building standard, or in the place of a ramp; they answer what the standard does not allow in `issues`) |
| `component.*`, `instance.*` | list, make, transform, clone, erase, set, open, close |
| `solid.*` | check (is an instance a closed solid, its volume), union, intersect, subtract, trim, split: the Solid Tools on two instances |
| `material.*` | list, add, paint |
| `selection.*` | get, set |
| `view.*` | screenshot, camera, zoomExtents, standard, orbit, style (only in the app) |
| `render.*` | vector, blueprint (also headless); frame (only in the app) |
| `session.*` | info, host, join, leave, chat |

`forma-api help` lists every method with its parameters.

### Pictures, vector drawings and blueprints

The Render menu's pictures, as calls. Turn the camera, then take the picture:

```sh
forma-api call doc.open '{"path": "/home/me/SmallHouse.scena"}'
forma-api call view.standard '{"view": "front"}'                       # front looks along +Y (as Camera > Standard Views)
forma-api call view.orbit '{"degrees": 90, "axis": "z", "around": "model"}'   # now the right side
forma-api call render.frame '{"path": "/tmp/right.png", "width": 1280}'
forma-api call render.frame '{"camera": "Street", "path": "/tmp/street.png"}' # through a camera placed in the model
```

- `view.orbit {degrees, axis?, around?}` turns the camera about an axis (`x`, `y`, `z` or `[x,y,z]`, default `z`)
  through the view's target, the `selection`'s centre, the `model`'s centre or a point `[x,y,z]`.
- `render.frame {camera?, path?, width?, height?}` is the 3D view as an image, or what a camera of the model
  (its id or name) sees; the view stays as it was.
- `render.frame {eye, target, up?, fov?, perspective?, only?, hide?, edges?, ...}` looks from a point of its own, so an
  agent can inspect the model while you keep your view (it may flicker for a frame). `only` and `hide` are instances
  to show alone or leave out, in the picture only.
- `render.vector {view? | dir?, up?, hidden?, faces?, selection?, scale?, path?, format?}`: the edges in parallel
  projection, exactly: each edge split where something in front starts and stops hiding it. Hidden pieces come
  dashed (`hidden: false` leaves them out); `faces: true` fills the faces seen, lit by their normals and in their
  materials' colours. `view` is `front`, `back`, `left`, `right`, `top`, `bottom` or `iso`; `dir` is any direction
  looked along. `scale` (`"1:50"`) sets the drawing's size, else it is fitted to 200 mm. Saved by the path's
  extension (`.svg`, `.dxf`, `.pdf`, `.png`), else answered as SVG text (`format: "dxf"` or `"png"` for those).
  It also answers `segments`: `[x1, y1, x2, y2, hidden]` in metres on the picture.
- `render.blueprint {selection?, title?, number?, owner?, author?, approver?, date?, revision?, sheet?, scale?,
  layout?, hidden?, iso?, dimensions?, path?, format?}`: a technical drawing of the selection (or of the model when nothing
  is selected, or `selection: false`). It follows the European ISO conventions: first angle projection (the top
  view below the front view, the left view on its right, an isometric view where there is room), visible edges
  0.5 mm and hidden ones dashed 0.25 mm (ISO 128), dimension chains and overall sizes in millimetres (ISO 129-1),
  an A4–A0 sheet with its frame, centring marks and grid zones (ISO 5457), a standard scale (ISO 5455) and an
  ISO 7200 title block. Without `sheet` and `scale` it takes the smallest sheet the drawing reads well on, at the
  largest scale that fits. `layout`: `auto` (default) puts all views on one sheet when they fit there, else gives
  each view a sheet of its own (front, top, left, isometric; each dimensioned, numbered "Sheet 1/4" ...): so a
  large scale such as `{sheet: "A3", scale: "1:10"}` makes several pages. `single` or `perView` force one or the
  other. It answers `{sheet, scale, fits, size, sheets, perView, names}` and the drawing as `path` or `format`
  say: a `.pdf` has a page per sheet, a `.dxf` the sheets side by side, `.svg` and `.png` a file per sheet
  (`name-1.svg`, `name-2.svg`..., listed in `paths`); answered inline, the first sheet is `svg`/`png` and all of
  them `svgSheets`/`pngSheets`.
  The DXF is AutoCAD R12 (any CAD opens it) with layers `VISIBLE`, `HIDDEN` (DASHED), `DIMENSIONS`, `CENTER`,
  `FRAME`, `TITLEBLOCK` and `TEXT`, in millimetres.

`render.vector` and `render.blueprint` need no window: they work in scripts (`script.eval`) as well.
`tools/make-view-icons.py` uses these calls to draw the Camera > Standard Views icons from a model.

### Machines

SI units: metres, kilograms, seconds, newtons, radians. A machine is `{axes, springs?, cams?, bolts?, screws?, drives?, duration?=1,
sample?, tolerance?=1e-4, density?=7850, gravity?=false, mesh?=true, toothFriction?=0.06, wormFriction?=0.08}`. `mechanism.set` keeps one with the
model; `mechanism.simulate` and `mechanism.animate` run it, what is given in the call taking the place of what is kept.
Elements name axes by number or name; `"frame"` or nothing is the frame.

- `axes`: `{instance?, name?, slides?, axis?, origin?, mass?, inertia?, density?, x?, v?, min?, max?, friction?, viscous?, load?}`. The axis is the
  component's own Z unless given; without `instance` give `mass` (a slide) or `inertia`.
- Gears of the same module at the right distance, racks, bevel pairs, worms and their wheels mesh by themselves. A screw and its nut:
  `screws: [{screw, nut, lead?, radius?, flank?, friction?, backlash?}]`.
- `springs`: `{a, b?, rate, free, length?, perA?=1, perB?=-1, damping?, solid?, pushOnly?}`: its length is `length + perA x_a + perB x_b`.
  `coil: {wire, diameter, coils, free}` works the rate out.
- `cams`: `{a, b, profile: [[x_a, height], ...], period?, radius?, friction?=0.12}`: `b` cannot go below the height. `radius`: where a
  turning profile meets the follower.
- `bolts`: `{a, b?, size: "M6" | diameter, pitch, grip, torque, class?=8.8, count?=1}` between slides.
- `drives`: `{axis, kind: force|speed|position, value | rpm | table: [[t, value], ...], ramp?, limit?}`. Without `limit` it goes exactly as told.

Methods:

- `mechanism.set {...}`, `mechanism.get {}`.
- `mechanism.simulate {...}`: `{time, axes: [{x, v, inertia, ...}], meshes: [{ratio, contactRatio, backlash, efficiency, force, peak,
  bendingStress, contactStress, selfLocking}], springs, cams, bolts, drives, driveWork, frictionLoss, complete, notes}`. It stops after 20 seconds
  of work (`complete: false`).
- `mechanism.animate {slow?=1, ...}`: the run on the timeline.
- `spring.coil {wire, diameter, coils, free, length?}`, `joint.bolted {size, grip, torque, class?}`: hand calculations.
- `ballistics.flight {speed, elevation? | reach?: {range, height}, mass, diameter, drag?: G1|G7|constant|table, bc?, cd?, table?, height?,
  air?: {altitude, temperature, pressure, humidity}, wind?, latitude?, azimuth?, every?, maxRange?}`: `{elevation, points: [{t, pos, speed, mach, energy}], apex, range, time,
  landed}`. `bc` in lb/in², temperature in °C, angles in degrees; x towards the target, y to the left, z up.

`doc.protect {password}` encrypts the model's file from the next save on (`null`: no more); `doc.open {path, password}` opens one.

### Texture mapping

- `texture.share {faces?}`: a shared UV map over the faces (else the selected ones), as right-click → Texture →
  Shared UV Map: they show the texture as one surface, unfolded across their shared edges. Closed around (the
  inside of a hole, a ring), the texture runs around and fits a whole number of tiles, so there is no seam.
  Answers `{faces, surfaces, tilesAround, tilesAround2}`.
- `texture.map {faces?, mode?: surface|planar|box, rotation?: [x, y, z], scale?}`: as Texture → Map Texture.
  `surface` lays it as one surface over curves (joined over every edge, a little stretched where the faces do
  not unfold flat); `planar` and `box` project it. `rotation` turns the texture's frame in degrees, about X,
  then Y, then Z. Answers `{faces, surfaces, tilesAround, gap, stretch}`: the worst break over an edge (in
  tiles) and the worst stretch (1 = none).
- `texture.uv {face, point, side?}`: the texture coordinates (in tiles) of a point on a face side.

### Animator timeline

- `timeline.get {}`: `{fps, length, layers: [{name, kind, target, locked, keys: [{frame, tween, transition, easing,
  transform | pos, target, intensity, turns: [{axis, origin, angle}]}]}]}`.
- `timeline.set {fps?, length?}`.
- `timeline.layer {instance? | object?, name?, frame?=1}`: a layer with a first keyframe where the thing is now.
  Answers its index.
- `timeline.key {layer, frame, transition?, easing?, tween?}`: keys the thing as it is now (Insert Keyframe). The
  turns made since by `instance.transform` with `rotate` (or by the Rotate tool) go with it, with their whole
  angles: a `precise` tween replays them about their points. `transition`, `easing` and `tween` are of the span
  from this keyframe on.
- `timeline.span {layer, frame, transition?: precise|smooth, easing?: linear|in|out|inOut, tween?}`: the span from
  the keyframe at or before the frame.
- `timeline.unkey {layer, frame}`.
- `timeline.pose {frame}`: everything animated put where it is at the (fractional) frame. Answers
  `[{layer, transform}]` for the instance layers.

```sh
forma-api call instance.transform '{"id": 0, "rotate": {"axis": [0,0,1], "angle": 270, "origin": [0,1,0]}}'
forma-api call timeline.key '{"layer": 0, "frame": 31}'
forma-api call timeline.pose '{"frame": 16}'     # 135 degrees round, about [0,1,0]
```

## History

**Window > History** works like Chroma's History panel, with one addition: every step carries the name of whoever made it.
- The list runs oldest first. Steps after the current one are undone and shown greyed.
- Clicking a step goes back or forward to it. The buttons are Start, Undo, Redo and Last.
- Your own steps carry your Collaborate name. Steps from a session peer carry that peer's name, and steps from an API client carry the name the client gave.
- In a session, the panel shows the shared model's history, which the host keeps, and a click on any person's Forma moves everyone there.

### Checkpoints

The undo history ends with the window; checkpoints stay. **Edit > Checkpoints > Save Checkpoint…** (`checkpoint.save {name?}`)
keeps the model as it is in `<name>.checkpoints/` beside its file, numbered, with its name, author and time. Picking one in the
menu (`checkpoint.restore {number}`) puts the model back as it was then, as one undo step: Undo takes that back too.
A protected model's checkpoints are protected with the same password.

## Measuring

Distances are in meters, on the instances as they are placed in the model.

- `measure.clearance {first, second}`: `{distance, at: [on first, on second], firstInside, secondInside}`; 0 where they cross or touch.
- `measure.thickness {id, below?}`: `{min, p1, p5, median}`; with `below`, also the `share` of the surface thinner than that and the
  thinnest `places`.
- `measure.section {ids, origin, normal}`: each instance's outline in a plane, as loose segments.

## Collaborate (LAN)

1. **Host Session…** shares your model on a TCP port (default 47800) with a password.
2. Other people pick **Join Session…** with your address, the port and the password. Their open model is replaced by the shared one.

How a session works:

- **Changes:** everyone edits with the normal tools.
  - The host's model is authoritative. Each change, from the host or an editor, becomes a new revision, and the whole model is sent to every editor.
  - An editor whose change was built on an out-of-date revision has it turned down and receives the current model.
- **Undo:** an editor's Undo and Redo are carried out by the host on the shared model.
- **Seeing each other:** each person's camera is drawn in the others' views with their name. **People** jumps your view to look from where someone else is looking.
- **Messages:** **Send Message** shows text in everyone's status bar.

Scripts and agents on other machines join as API clients:

```sh
forma-api --host 192.168.1.20 --password ...
```

### Security

- The password is never sent. Peers prove they know it with HMAC-SHA256 over a random nonce, and a wrong password is answered only after a delay.
- Remote peers cannot touch the host's files. These are refused to them, including from inside `script.eval`:
  - `doc.open`, `doc.save`, `doc.export`, `doc.import`, `checkpoint.*`
  - texture paths
  - `session.host`, `session.join`, `session.leave`
  - `view.screenshot` and `render.frame` writing to a path (remote peers get the image as base64 instead)
  - `render.vector` and `render.blueprint` writing to a path (remote peers get the drawing back instead)
- **Traffic is not encrypted.** Use a session only on a network you trust, or over a VPN or SSH tunnel.
