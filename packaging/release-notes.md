Dev1lroot Software: Forma (formerly GNUSketch) is a free and open-source 3D modeller built around direct drawing and
push/pull, for architectural and engineering models, with PBR materials,
animations, scripting, a first-person Game Mode and 3D printing import/export.
See the [README](https://github.com/Dev1lroot/Forma#readme) and the
[documentation](https://github.com/Dev1lroot/Forma/blob/main/DOCUMENTATION.md).

**This is a beta.** Save often and report problems in the issues.

### Downloads
- **Linux:** `Forma-*-x86_64.AppImage`: make it executable (`chmod +x`) and run it.
  Built on Ubuntu 26.04 (needs a distribution of that age or newer).
- **Windows (64-bit):** `Forma-*-windows-x64-setup.exe` installs it (Start menu,
  desktop shortcut, opens .scena and .forma files); or unpack `Forma-*-windows-x64.zip`
  anywhere and run `bin\forma.exe`. Needs a graphics driver with OpenGL 3.3.
- Both have the Game Creator Companion (Build menu; on Windows in the Start menu too). The games it makes run on 64-bit
  Windows 10 and later, and on Linux with glibc 2.31 or later.

### New in 0.6.0
- **Games:** Build > Game Creator Companion, a program of its own, packs levels and a HUD in HTML, CSS and JavaScript into a game of one
  file, a Windows `.exe` or a Linux `.AppImage` ([docs/GAMES.md](https://github.com/Dev1lroot/Forma/blob/main/docs/GAMES.md)).
- **Fixed:** Forma crashed when a point entity was placed with the Hierarchy or the entity settings open.
- **Stairs** (Draw > Stairs): straight, L- and U-shaped, round a well, spiral and curved, with landings or winders, solid, slab or on
  stringers, with railings; worked out and checked by a building standard (IBC, IRC, Approved Document K, DIN 18065 and others).
  **Stairs from Ramp** puts them in the place of a wedge, a sloping slab or face, a curved ramp or an upright triangle.
- **Password protection:** File > Password Protection encrypts a `.scena` (AES-256-GCM, scrypt), its autosaves and Game Mode
  copies included. A forgotten password cannot be recovered.
- **Simulate Mechanism** (Draw > Mechanical): gears with real tooth stiffness, play and friction, worms that lock or not, springs,
  cams, latches, ratchets and preloaded screws, in double precision; results as curves, stresses, and on the timeline.
- **Ballistics** (Draw > Mechanical): flights with G1, G7 or constant drag, wind and the standard atmosphere.

- **Memory:** undo keeps only the parts a step changed, within a budget (a sixteenth of the memory, 256 MB to 2 GB): moving
  a 122,000-face component 15 times takes 68 MB instead of 1.2 GB. When memory runs low the oldest steps are let go.
- **Crash reports:** a crash, or the system ending Forma for want of memory, leaves a log in the `crashes` folder of the
  application data: the last step begun, the memory in use and a backtrace. The next start says so and opens the folder.
- **Solid tools on any closed model:** Union, Subtract, Trim, Intersect and Split work on scans and dense imports
  (with [Manifold](https://github.com/elalish/manifold)); from scripts as `solid.*`.
- **STL and 3MF import** is several times faster, runs beside the window, and keeps closed solids closed where the file has
  triangles without a width. Making a component of a dense mesh no longer takes minutes.
- **API:** a client that goes away between `op.begin` and `op.commit` has its step undone.

### New in 0.5.3
- **Large models:** orbiting and zooming a model of a million faces went from about 155 ms a frame to about 5 ms
  (measured on an RTX 4070), with nothing left out of the picture: edges are kept on the graphics card, which picks
  the outlines, and snapping no longer prepares the model again whenever the camera moves.
- **Binary files:** `.scena` and `.forma` hold their meshes in binary: a 231,000-face scene opens in 0.23 s instead of
  2.1 s. Older files open as before and become binary the first time they are saved.
  **Forma 0.5.2 and older can't open files saved by this version**, nor can a Spatia from before it. The format is
  described in [FORMATS.md](https://github.com/Dev1lroot/Forma/blob/main/docs/FORMATS.md).
- **Solidify** (Effects > Solid) makes a closed solid of nearly anything: it repairs what it can (holes of any size
  filled, doubled faces and fins removed), and where a model is too broken for that, such as a CAD import in
  thousands of pieces, draws a new closed skin tight round it, or at worst its convex hull. Method chooses one of them.
  A new skin keeps the materials, but not textures laid by hand.

### New in 0.5.2
- **Languages:** the interface in **Français, Русский, Deutsch, 中文 and Español** besides English
  (Window → Settings → Language, or the system's). Menus, tools, panels, dialogs, tool hints and status
  messages; longer explanations are still partly English. How to add or improve a translation:
  [i18n/README.md](https://github.com/Dev1lroot/Forma/blob/main/i18n/README.md).

### New in 0.5.1
- **Make Gears from Selected** (Draw > Mechanical, or right-click): draw plain round parts (discs, rods, tubes)
  where they belong, select them, and they become gears that mesh: each keeps its size, the tooth size is
  chosen from a list of the ones that fit, and they show in the view as you choose. Each part can be given a
  role: a gear, a **worm** and its **worm wheel** (a rod across a disc's rim at right angles), or a **lead
  screw** (an actuator rod: a trapezoidal ISO 2904 thread, turned by the gears it meets). **Slanted (helical)
  teeth** there and in Spur Gear. A guide with pictures in [GEARS.md](https://github.com/Dev1lroot/Forma/blob/main/GEARS.md);
  scripts: `gear.plan`, `gear.fromParts`.
- **Live previews in the view:** Primitive, Screw, Nut, Washer, the gears, Propeller and Impeller show the part
  where it will be placed while their dialog is open, rebuilt as you change a value.
- **Primitives by edge length:** Platonic solids, cylinders and cones can be sized by their edge instead of
  their radius; the Polygon tool too (Ctrl, or type `50e`).
- **Propellers and impellers** (Draw > Mechanical).
- **Global illumination and light probes** in the views (View > Render).
- **Autosave** every 5 minutes to a separate copy, and **Recover Autosave** after a crash.
- **Thumbnails:** files opened without a preview get one; previews in Dolphin and KDE file dialogs.
- **X-ray** no longer draws the backs of faces.
- Fixed: a freeze (shown as a crash) moving the Circle tool over a high-poly model; snapping lag; the Texture
  and Material Brush on slow renderers.
- Forma now draws, builds meshes and shades with **Animus**, the engine shared with Spatia.

### New in 0.5.0
- **Render menu:** Capture View saves the 3D view as an image; Capture from Camera saves what a camera placed in
  the model sees. Vector Picture draws the model's edges in parallel projection (hidden ones dashed, faces filled
  if you like) as SVG, DXF, PDF or PNG: a 3D model turned into 2D plans.
- **Blueprints:** select something, then Render > Selection > Create Blueprint (or Render > Blueprint of the
  Model): a dimensioned technical drawing in the European ISO conventions: first angle projection with front,
  top and left views and an isometric view, hidden edges dashed, dimension chains in millimetres, an A4 to A0
  sheet with frame and title block at a standard scale. A preview shows it; Save writes PDF, DXF (for any CAD),
  SVG or PNG.
- **API:** `render.vector`, `render.blueprint`, `render.frame` and `view.orbit` (turn the camera about the
  model, the selection or a point), so scripts and agents can open a model, turn around it and take pictures
  and drawings. `view.standard` now shows the same side as the Camera menu (it showed the opposite one).
- **Display styles as toggles:** X-ray, Back Edges, Wireframe, Colors, Shadows, Textures and Shaders are each
  switched on and off by themselves (shadows without textures, textures without shaders, and so on), with
  new dodecahedron icons.
- **Bones in Properties:** the bone settings show in the Properties panel while the Bone or Weight Paint tool is
  in hand or bones are selected, instead of a separate Bones panel.
- The standard view icons are pictures of a small house seen from each side.
- Snapping is much faster in big models: hovering looks only at what is under the cursor.
- **Game Mode player settings:** with the Game Mode tool in hand, Properties shows the player's height (in cm),
  eye height, width, walk and run speed, jump and step height, steepest slope, field of view and mouse
  sensitivity; the game window walks with them.
- **Shared UV Map:** select faces, right-click → Texture → Shared UV Map, and they show the texture as one
  surface: unfolded across their edges, and around a hole or a ring in whole tiles, with no seam.
- **Animator, precise turns:** a component turned with the Rotate tool (or the API) keeps that turn in its next
  keyframe: the axis, the point it turned about and the whole angle, so 720° is two whole turns and a door goes
  270° round its hinge rather than 90° back. Right-click a span for its **Transition** (Precise, or Smooth: the
  shortest way, as before) and **Easing** (Linear, Ease In, Ease Out, Ease In and Out). Files from before keep
  playing as they did. The API has `timeline.*` calls to build and play animations.
- **Examples** (`examples/`): animations, scripted entities (a door and its button, a lift with call buttons, a
  combination lock, a windmill) and a Spatia world, avatar and prop, each with a README.
- **Map Texture** (right-click → Texture): lay a texture over curved faces as one surface (joined over every
  edge, stretched a little rather than broken where the surface does not unfold flat, such as the rounded
  inside of an arch), or project it planar or box-wise; turn the texture in 3D about X, Y and Z, and size its
  tiles, with a live preview. Also `texture.map` in the API.
- **Fixes in texturing and painting:**
  - Textures no longer shift when faces are packed into a component, opened, closed or exploded.
  - The Paint Bucket paints every selected face, not only those seen from where you are.
  - Painting a component replaces the clicked material all over it; faces painted with other materials keep
    theirs until clicked.
- The Open Block Model plugin names its game by its new name: Strata (formerly GNUBlocks); `.obm` is Dev1lroot
  Software's open JSON model format.
- **Collaborate:** a guest's edit that reaches the host just after a change of the host's own is now turned
  down and resynced, rather than taken over the newer model.
- **SketchUp files** (an optional plugin): open, import and export `.skp` through OpenSKP, a third-party MIT
  library its authors made by reverse engineering the format. It is not part of Forma: the build fetches it
  from its own repository and links it into the plugin only.

### New in 0.4.0
- **New file formats** (see [docs/FORMATS.md](https://github.com/Dev1lroot/Forma/blob/main/docs/FORMATS.md)): Forma
  now saves a **`.scena`**, a zip that is whole by itself: the scene, its body (`.forma`), its bones (`.spina`),
  each material (`.materia`, its pictures and shader inside) and its baked shadows. Older `.forma` files still
  open; Save offers to keep them as `.scena`. File > Export > Body only / Bones, File > Import > Bones / Material.
  The Materials library keeps `.materia` files, prefabs are `.scena`.
- **Bake Shadows** (Tools > Bake Shadows, or `forma --bake model.scena`): soft sun shadows and crease darkening,
  saved with the model for Spatia to show.
- **Vertices:** hold Shift with nothing selected to see every vertex as a dot; click or drag to pick them, then
  Move, Rotate or Scale just those.
- **Toolbars:** an undocked toolbar has a title strip with its name and a close button; Window > Toolbars brings
  it back, and Dock All Toolbars puts every one back.
- Side panels can be minimized without losing their width; bones are drawn as Spatia Creator's tetrahedra.
- The self-test no longer touches your own settings.

### New in 0.3.3
- Gears that fit each other without the engineering: choose a tooth size and roughly
  how big a gear should be, and the number of teeth follows. **Fit to** a gear in the
  model and the new one is placed right next to it, meshing. The module and tooth
  count are still there for engineers.
- Draw > Mechanical > Bevel Gear: straight bevel gears for shafts at right angles
  (45° miter pairs or reductions), placed alone or as a meshing pair
- Gear Notches: a *Standard tooth size* that turns a circle into an exact involute gear
  and straight edges into a rack, meshing with Draw > Mechanical gears
- [GEARS.md](https://github.com/Dev1lroot/Forma/blob/main/GEARS.md): a guide to
  gears with animations of every kind of junction
- Eraser: a round brush you can see, sized in the Properties panel or with [ and ];
  it no longer erases components or edges behind the face you are cleaning
- Faster: snapping while drawing over large models is 50–80× quicker per mouse
  move, and parts out of view or edges turned off no longer cost frame time

### New in 0.3.2
- Draw > Engineering: ISO metric screws and bolts (hex, socket cap, countersunk,
  threaded rod), hex and square nuts and washers, M1 to M36, with real threads that
  fit each other
- Draw > Mechanical: involute spur gears and gear racks by module, tooth count and
  pressure angle
- Effects: Screw Thread (carve or raise a helical thread on a rod or in a hole),
  Gear Notches (teeth along any outline), Slicer (cut a large model into printable
  pieces with pegs, keys or ribs)
- One click on a smooth surface (a cylinder's side, a sphere, a thread) selects all of it

### 0.3.1
Packaging fixes for the first public builds of 0.3: the AppImage bundles everything
Qt's X11 and SVG support need, and its libraries find each other wherever it runs.

### New in 0.3.0
- Valve Source engine exports (plugins): Hammer maps (.vmf) with brushes, entities and
  lights, and studio models (.smd with a .qc for studiomdl)
- Help > Plugins is a plugin browser: vendor, license, version, credits; turn plugins on
  or off
- New app icon, a fuller About dialog, a Windows installer
- Documentation with pictures of every tool, and an animation tutorial

### Also in this series
- Dark interface with duotone icons, separate panels (Hierarchy, Properties,
  Materials, Instructor, Environment, Animator), font and icon size settings
- Animator: a timeline with layers, keyframes and motion tweens
- Cinematic lighting: ray traced soft shadows and light rays
- 3D printing: import and export 3MF, AMF, STL, PLY, OFF in real units
- Effects: De-triangulate, Hollow, Solidify; Bend, Round Corners, Solid Tools
- Length snapping and exact display precision; typed sizes for Scale
- Many kernel fixes (push/pull ghost faces, healing, lines lying on faces)
