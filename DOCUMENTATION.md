# Forma documentation

Every tool, effect and panel, with a picture of it at work (rendered by Forma
itself). The second half is the in-depth [reference](#reference).

**Contents:** [The window](#the-window) · [Navigating](#navigating) ·
[Drawing](#drawing) · [Modifying](#modifying) · [Snapping and exact values](#snapping-and-exact-values) ·
[Components and hierarchy](#components-and-hierarchy) · [Solid Tools](#solid-tools) ·
[Effects](#effects) · [Terraform](#terraform) · [Materials](#materials) ·
[Lights, cameras and cinematic lighting](#lights-cameras-and-cinematic-lighting) ·
[Animator](#animator) ([tutorial](ANIMATION.md)) · [Bones](#bones) · [Entities, scripts and physics](#entities-scripts-and-physics) ·
[Game Mode](#game-mode) · [Files and 3D printing](#files-and-3d-printing) ·
[Settings](#settings) · [Keyboard](#keyboard) · [Reference](#reference)

## The window

![The window](docs/media/window.png)

- **Toolbars** (Window → Toolbars shows or hides each): Standard, Views, Styles,
  Camera, Scene (lights and cameras), Solid Tools, and the large tool set on the left.
- **Panels** (Window menu; drag them anywhere, they are remembered; each title bar has **minimize** (only its title
  stays; again to open it), **detach** (a window of its own; again to put it back) and **close**):
  **Hierarchy** (everything in the model as a tree: search, show/hide, group, rename),
  **Properties** (the equipped tool's settings, or what is selected),
  **Materials**, **Instructor** (how the current tool works, F1), **Environment**
  (sun and styles) and the **Animator** (timeline).
- The **Measurements** box (bottom right) takes typed lengths, angles and counts at
  any time; just start typing.

## Navigating

| Tool | Key | |
|---|---|---|
| Orbit | O, middle mouse | Around the model (Camera → Orbit Mode: around geometry or the target) |
| Pan | H, Shift + middle mouse | |
| Zoom | Alt+Z, mouse wheel | The wheel zooms towards the cursor |
| Zoom Window, Zoom Extents | Ctrl+Shift+W, Shift+Z | |
| Standard views | Views toolbar | Iso, top, front, right, back, left; perspective or parallel |

Double-clicking the middle button re-centres the view.

## Drawing

### Line (L)
![Line](docs/media/line.gif)

Click points; each segment splits the edges it crosses and every closed outline in a
plane becomes a face. Type a length after the first point. Arrow keys (or holding
X / Y / Z) keep it on the red / green / blue axis; Shift locks the current direction.
A line drawn over existing lines in its direction replaces them: the pieces and the
gaps between them become one edge with the new line's look (shown and hard, even
where the old ones were soft or hidden). Points where another edge meets it stay.

### Rectangle (R), Circle (C), Polygon (G), 2 Point Arc (A), Freehand
![Rectangle](docs/media/rectangle.gif) ![Circle and polygon](docs/media/circle.gif)

Rectangles go on the ground, on faces, or on vertical planes (drag up the blue axis or
use the arrow keys); type `width,height`. On a face — loose or of a component, tilted or
turned — rectangles, circles, polygons and arcs stay in that face's plane even when the
cursor strays off it or onto an axis; X/Y/Z or the arrow keys still force an axis plane.
Started on an edge or a corner where several faces meet, they take the face the cursor
moves over; started in free space, they take the face of the edge or point they finish
on, if that face holds the start. A rectangle lines up with the face's edge it starts
on (or finishes on, else the nearest straight edge of the face). A face seen almost
edge-on (within about 17°, like a wall from above) is skipped: from its edge you draw on
the ground or the plane you look at. While drawing a rectangle, a side snaps to the
length of an existing edge: one you hovered lately (before or after the first click) or
a side of the face you started on; that edge and the side turn magenta ("Edge Length").
Circles and polygons take a radius and `Ns`
for the number of sides. A polygon can be sized by its edge length instead: **Ctrl** switches
between radius and edge (the Measurements box shows and takes the one chosen, the measured
edge drawn magenta), and a typed `50e` or `50r` says which for that value. A hexagon's edge
equals its radius; a pentagon's does not (radius = edge / (2 sin(π/n))). Arcs are curves of segments that stay together.
Clicking one edge of a circle, an arc or any smooth curve (also an imported one)
selects the whole curve, up to the points where another edge divides it: a line
across a circle splits it into two arcs that select separately. A rectangle's sides
stay single edges.
Clicking a face of a smooth surface (a cylinder's side, a sphere, a screw thread)
selects the whole surface: every face joined to it across edges that are not drawn
(soft or hidden), with those edges. A drawn edge divides it. Double-click adds the
surface's outline edges too.

### Primitives (Draw → Primitive…)
![Primitives](docs/media/primitives.png)

Box, sphere, geodesic sphere, cylinder, cone or frustum, torus, and the five Platonic
solids. The dialog shows the face count live and the shape in the view where it goes;
**Place** leaves it there as one component. **Size by** chooses the radius or the edge length for the
Platonic solids (e.g. a dodecahedron with 30 mm edges) and for a cylinder's or cone's
base polygon (its edge, for the segments chosen); the dialog shows the other of the two.

The dialogs that make parametric geometry (Primitive, Screw, Nut, Washer, Spur Gear, Gear
Rack, Bevel Gear, Propeller, Impeller) show what **Place** will make in the view itself,
where it goes: on the surface under the cursor (under the middle of the view when the
command came from the menu), at its real size among what is there, or meshing with the
selected gear when it is fitted to one; the dialog stands aside, by the view's top right
corner. It is built again a moment after each change (on a thread of its own: a big gear
or a fine thread takes a moment, typing stays smooth; the shape before stays till the new
one is there). **Place** leaves it right there, selected (Move takes it elsewhere), as one
undo step; **Cancel** takes it away. A bevel gear made as a pair shows both, meshing.

### Stairs (Draw → Stairs)

**Stairs…** makes stairs from floor to floor, shown in the view as you choose:

| | |
|---|---|
| ![L-shaped stairs](docs/media/stairs_l.png) | ![Spiral staircase](docs/media/stairs_spiral.png) |

* **Shape:** straight (in several flights with landings), L- and U-shaped, three flights round an open well,
  **spiral** round a column, or curved with an open middle; to the left or the right. Turns are on a landing or on
  **winders**, whose centre is moved into the well so that their narrow ends are as wide as the standard asks.
* **Standard:** the number of risers and the going (from one step's front edge to the next's) are worked out by it:
  IBC and IRC (USA), Approved Document K (UK), DIN 18065 (Germany), ERP rules (France), SP 1.13130 (Russia), GB 50352
  (China), CTE DB SUA (Spain), ISO 14122-3 (machinery), or simply comfortable steps (2 risers + going about 630 mm).
  Any size can be typed instead. The dialog then lists what the standard does not allow: risers, goings, slope,
  width, risers in a flight, winders, handrail height, headroom under a spiral's own turns. These are summaries to
  design by, and not all a code asks for: check the one in force where you build.
* **Last step level with the upper floor:** off, the last riser goes up to the floor itself (16 risers, 15 treads); on,
  the stairs have a step at the floor's height.
* **Built as:** solid to the floor, a sloping slab, treads on stringers (closed risers if you like), or treads alone.
* **Railing:** a handrail on posts, balusters (never further apart than you say), or panels, on either side.

**Stairs from Ramp…** (also on the right-click menu) puts stairs in the place of a ramp in the model. Select a component,
or a face of loose geometry: a wedge, a sloping slab (the stairs get its thickness), a single sloping face, several
slopes with landings between, or a curved ramp. The rise, length, width and turn are the ramp's; you choose the rest. An
upright **triangle** works too: it is the stairs' side, and you give the width. The ramp goes (unless **Keep the ramp
too**), as one undo step.

![A ramp and the stairs in its place](docs/media/stairs_ramp.png)

A solid or slab staircase without railings is one closed body. The others are closed parts let into each other, as they
are built, so a volume measured of them counts what overlaps more than once. Scripts: `stairs.add`, `stairs.fromRamp`, `stairs.standards`.

### Standard parts (Draw → Engineering, Draw → Mechanical)

Ready-made parts to standard sizes, generated from their dimensions (nothing is a
stored model). Pick a size and the dialog shows the part's name, standard, main
dimensions and face count; **Place** leaves it where the view showed it, as one
component named after it (e.g. *Hex Bolt M6 × 30*).

* **Engineering → Screw / Bolt…**: hex bolt (ISO 4017, fully threaded), socket head
  cap screw (ISO 4762), countersunk socket screw (ISO 10642, 90° head; its length is
  overall, head included) or threaded rod (DIN 976). Sizes M1 to M36, length from the
  ISO preferred lengths or any value typed in (mm), coarse or fine pitch, right- or
  left-hand.
* **Engineering → Nut…**: hexagonal (ISO 4032) or square (DIN 557; sizes outside
  M5–M16 are approximate), M1 to M36, coarse or fine.
* **Engineering → Washer…**: plain washer, ISO 7089.
* **Engineering → Propeller / Fan…**: a **marine propeller** (wide skewed blades,
  ogival sections, a boss cap behind), an **aircraft propeller** (slender airfoil
  blades, a spinner) or an **axial fan** (many wide blades on a large hub). The blades
  are helicoidal: at every radius the section follows the helix of the **pitch** (the
  distance one turn would screw it forward), so they twist from steep at the hub to
  flat at the tips. Set the diameter, number of blades, pitch, blade width, **skew**
  (tips swept back against the turn), **rake** (blades leaning back), the section
  (flat plate, ogival, cambered airfoil) with its camber and its thickness at the root
  and tip, the hub (diameter, length, shaft hole, a spinner in front or a boss cap
  behind) and the hand. **In a duct** adds a ring round the tips (a Kort nozzle for a
  marine propeller). The dialog shows pitch ÷ diameter, the blade angles at the hub
  and tips and the blade area ratio.
* **Engineering → Impeller…**: a centrifugal **closed** (blades between a back disc
  and a front shroud with an eye), **semi-open** (on a back disc) or **open** (on the
  hub alone) impeller, or a mixer: a **Rushton turbine** (flat radial blades on a disc)
  or a **pitched-blade turbine** (flat blades at an angle; 90° makes a paddle). The
  centrifugal blades curve from the **inlet angle β1** at the eye to the **outlet angle
  β2** at the rim, both measured from the circle: under 90° backward-curved (pumps,
  efficient fans), 90° radial, over 90° forward-curved (squirrel-cage blowers). Set
  the eye diameter, the blade heights at the eye and at the rim, blade and disc
  thickness, **splitter blades** (a short one between each two) and the hub.

  In both dialogs the other sizes follow the **diameter**, keeping their proportions,
  and **Typical Proportions** sets them back to the usual ones of the type. Each rotor
  is one closed solid, axis upright, on the ground; right-hand rotors turn
  counter-clockwise seen from the top: a propeller then pushes towards the bottom
  (moving up), an impeller draws in at its eye on top.
* **Mechanical → Spur Gear…**: involute spur gear from an ISO 54 module (or any
  value), number of teeth, pressure angle (20° standard, 14.5°, 25°), face width,
  bore and optional backlash. Pitch Ø = module × teeth, addendum 1 × module,
  dedendum 1.25 × module. With fewer teeth than 2 / sin²(pressure angle) (17 at 20°)
  the dialog notes that a cut gear would be undercut; the undercut is not modelled.
  **Teeth slant** makes it helical (+ right hand, − left hand; transverse module, so
  it is as big as a straight one); fitted to a helical gear it takes its slant, the
  other hand.
* **Mechanical → Gear Rack…**: a straight rack of a number of teeth, to mesh with
  spur gears of the same module and pressure angle.

See **[GEARS.md](GEARS.md)** for a guide with animated examples of every kind of
junction (spur pairs, trains, rack and pinion, bevel gears, drivetrains).

**Gears that fit each other, without the engineering.** Gears mesh when they share
the tooth size (the module) and pressure angle; only their size may differ, and the
number of teeth follows from the size. The gear and rack dialogs work that way by
default (**Choose by: Size**): pick a tooth size and type roughly how wide the gear
(or how long the rack) should be. It is rounded to whole teeth, and the dialog shows
the tooth count and real diameters. **Module and number of teeth (engineering)**
brings back the tooth count, pressure angle, backlash and flank pieces.

Every gear placed this way remembers its parameters. **Fit to** lists the model's
gears; choosing one takes its module and pressure angle (and thickness), so only the
size is left to choose, and the dialog shows the centre distance and speed ratio.
Select a gear before opening the dialog and it is fitted to that one; with **Place it
next to the selected gear, meshing** the new gear goes right beside it, at the exact
centre distance and turned so the teeth interlock: to its right (+X in its own
axes) for a gear, under it for a rack; a gear fitted to a rack sits on top of it.
Gears placed by earlier versions are recognised by their names (taken as 20°).

* **Mechanical → Bevel Gear…**: a straight bevel gear for shafts at right angles. A
  bevel gear is made for one mate: give its size (or teeth) and the other gear's;
  equal sizes make a 1:1 **miter** pair with the teeth at 45°, others a reduction
  (cone angle = atan(teeth / mate's teeth)). The teeth are involute on the back cone
  (Tredgold's approximation) and narrow evenly towards the cone's tip; the module is
  that of the large end, the tooth length (face width) at most half the cone distance
  (Auto: a third). **Place both gears** puts the gear and its mate together, meshing,
  as one component (Explode it to move them separately). With a bevel gear selected,
  **Fit to** makes its mate and places it on the selected gear, the two shafts at
  right angles and the cones' tips together.

* **Mechanical → Make Gears from Selected…** (also on the right-click menu): select
  round parts you drew (components, each a plain cylinder or tube: discs, rods,
  shafts), side by side on parallel axes with their sides touching. They become spur
  gears of one tooth size that mesh. Each keeps its size (its outside becomes the
  pitch circle, rounded to whole teeth), its hole and its colours. Long parts get
  teeth only where they meet another gear, unless *Teeth all along each part* is on.
  Choose the **tooth size** (the list marks the ones that fit with nothing moved)
  and the **tooth depth** (100 % standard, less for stub teeth). The gears show in
  the model as you choose, and **Try it** turns them at their true speeds. The part
  with the most teeth stays put; the others move at most a little to the exact
  distance and turn so every tooth sits in a gap. The dialog lists each part's teeth
  and speed, and says why it leaves a part alone. Engineering settings: any module,
  pressure angle, backlash, flank pieces, how near counts as touching. Scripts:
  `gear.plan`, `gear.fromParts` (see GEARS.md).
  Each selected part has a **Becomes** choice: *Automatic* (gears side by side; a
  rod across a disc's rim at right angles becomes a **worm** and the disc its
  **wheel**, one turn of the worm per tooth), *Gear*, *Worm*, *Worm wheel*, **Lead
  screw** (a trapezoidal ISO 2904 thread all along, gear teeth where gears meet it:
  a nut travels one lead per turn; a rod alone can be made one) or *Leave as it is*.
  **Teeth slant** gives gears side by side helical teeth, neighbours of opposite
  hands. Engineering settings add worm starts, lead screw pitch and starts, and
  left-hand threads.

Threads are cut with the Screw Thread algorithm in the ISO 60° basic profile (depth
5H/8 = 0.541 × pitch). A screw's crest is at the nominal diameter; a nut's hole is
bored to the minor diameter and threaded out to the nominal one, so a screw and a
nut of the same size and pitch fit exactly (no clearance). Untick **Model the
thread** for a plain shank or hole when the polygons are not needed. Screws stand on
their tip with the head up; nuts, washers, gears and racks lie flat; propellers and
impellers stand on their axis.

## Modifying

### Push/Pull (P)
![Push/Pull](docs/media/pushpull.gif)

Pulls a face into a solid or pushes it in to make a pocket; push it through to cut a
hole. Ctrl keeps the starting face; double-click repeats the last distance. Hovering a
parallel face pushes exactly to its plane, and a face close to another one snaps onto
it (a pocket's floor onto the back wall cuts a clean hole). Several selected faces
move together.

### Move (M), Rotate (Q), Scale (S)
![Move](docs/media/move.gif) ![Rotate](docs/media/rotate.gif) ![Scale](docs/media/scale.gif)

- **Move:** Ctrl makes a copy; type `5x` for five copies or `/5` for five between.
- **Rotate** (a protractor): sticks to the face under the cursor; snaps every 15°,
  onto the axes, parallel to a hovered edge and into the plane of a hovered face;
  Shift turns in 5° steps.
- **Scale:** grips on a box around the selection (corners uniform, edges two axes,
  faces one; Shift and Ctrl change that). The box shows its sizes (W, L, H), and the
  Properties panel lets you type them, with *Keep proportions* and the point that
  stays in place.

### Offset (F)
![Offset](docs/media/offset.gif)

Draws a copy of a face's outline inside or outside it at a distance.

### Follow Me
![Follow Me: an H beam swept along a rising curve](docs/media/followme.gif)

Sweeps a face along a path of edges, also curved and climbing in 3D: pipes, beams,
mouldings, rails, lathed shapes. Select the path first, or click the face and then
follow the path; the joints are mitred.

### Round Corners
![Round Corners](docs/media/roundcorners.png)

Rounds the selected edges or corners with a radius and a number of segments, with a
live preview.

### Bend (Ctrl+B)
![Bend](docs/media/bend.gif)

Bends the selection around an axis like a strip of soft metal: click where the bend
starts and where it ends, then turn. Straight stairs become a spiral staircase; type
the angle and `24s` for the segments.

### Eraser (E), Paint Bucket (B), Tape Measure (T), Position Texture (Ctrl+U)

The Eraser removes edges and the faces they bound; the edge between two faces in one
plane joins them into one face (also with Delete). Shift hides, Ctrl softens. It is a
round brush, drawn as a circle around the cursor: every visible edge it touches goes.
Set its size (in screen pixels) in the Properties panel while the Eraser is equipped,
with `[` and `]`, or by typing a size. It only erases what you can see: edges, lines and
components behind a face stay, so cleaning up a wall never reaches what is behind it
(turn on X-ray or back edges to erase behind faces). The
Paint Bucket fills faces with the current material (Ctrl: connected, Shift: all
matching, Alt: pick up). Clicking a selected face paints every selected face, on the side you clicked, also
the faces turned away from you. Clicking a component (closed) replaces the material of the face you clicked
everywhere in it, the components inside it included; faces with another material keep it until you click
them too. Its copies change with it: they share their faces. The Tape Measure measures and drops guides, and can resize
the whole model to a typed length. Position Texture moves, scales, rotates and skews
a face's image with handles.

## Snapping and exact values

Inference snaps the cursor to endpoints, midpoints, edges, faces, the axes, parallel
and perpendicular directions, guides, and the lines where faces cut through each other;
components and, inside an open component, the geometry around it snap too. With
X-ray or back edges on, what is behind faces snaps as well. X-ray draws faces
see-through from the front only: the back of a face (the red side, an inside seen through
the front) is not drawn at all, nor picked; the edges behind still show.

**Length snapping** (Window → Model Info, or Properties while drawing): off, to the
display precision (0.1 mm at one decimal), or every step you choose (1 m, 10 cm,
5 mm, 1/16"). The **display precision** is chosen by example: `0mm`, `0.0mm`,
`0.00mm` … Typed values are always used exactly.

## Components and hierarchy

Select geometry and right-click → Make Component: copies share one definition, so
editing one (double-click it) changes all. Make Unique, Explode, nesting, groups in
the Hierarchy panel, prefabs (Window → Prefab Browser) to reuse components between
models, and animation **states** (record the open component's pose by name) for
doors and moving parts.

## Solid Tools
![Union, subtract and intersect](docs/media/solidtools.png)

Union, Intersect, Subtract, Trim and Split on closed components (Tools → Solid Tools,
or the toolbar). Faces stay n-gons; Entity Info shows a solid's volume.
Scans and dense imports work too, as long as they are closed.

## Simulating mechanisms and flights

**Draw → Mechanical → Simulate Mechanism…** runs a machine made of components. Select them first; each turns about its
axis or slides along it. Masses and inertias come from the solids and the density. Gears, racks, bevel gears, worms and
lead screws made in Forma mesh by themselves where they stand, with the play their distance gives.

- **Motors and Forces**: a speed, a force or a position, reached over a time, with a most it can give.
- **Springs**: rate, free length, length at the start, solid length; one that only pushes comes off its seat.
- **Cams and Latches**: a follower on a profile (`0:0 5:2` is position:height). A steep wall holds, a slope lets go when pushed
  hard enough: cams, detents, ratchets, pins in notches.
- **Screwed Joints**: preload from size, class and tightening torque; whether the joint opens or a screw yields.

**Simulate** draws movements and forces, and lists peak tooth forces with their bending (Lewis) and contact (Hertz)
stress. **Put on the Timeline** makes keyframes of the run, slowed as asked. The machine is saved with the model.

Limits: every axis is held by the frame (no part riding on another moving part), shafts do not bend, and there is no heat, wear or
fatigue. Tooth stresses leave out stress concentration. Use it to size and compare; test what you build.

**Draw → Mechanical → Ballistics…** gives the path of a body through the air (external ballistics): drag by a constant coefficient or the
standard G1 and G7 curves, the standard atmosphere, wind. The body is a point: no spin drift, no tumbling.

Both are in the [API](API.md) too, with more settings.

## Effects

Effects work on the selected faces or components, with a dialog that previews live
and one undo step (Ctrl+F repeats the last one).

| | |
|---|---|
| ![Noise](docs/media/fx_noise.png) | **Noise** moves the surface randomly along chosen axes: rock, terrain, crumpled shapes. **Blur** softens shapes and terrain. **Decimate** reduces polygons by a ratio or a density. |
| ![Remesh to hexagons](docs/media/fx_remesh.png) | **Remesh** to quads, hexagons or triangles of a set size, following the creases. **Subdivide**, **Triangulate**, **Merge Flat Faces**. |
| ![Voxelate](docs/media/fx_voxelate.png) | **Voxelate** rebuilds the geometry from cubes on a world grid, solid or as a shell. |
| ![De-triangulate](docs/media/fx_detriangulate.png) | **De-triangulate** joins triangles (imported STL, 3MF…) into polygons: flat parts become single faces, curved ones optionally quads. |
| ![Gear Notches](docs/media/fx_gear.png) | **Gear Notches** (Effects → Shape) puts teeth or notches on whatever is selected: a circle or any flat shape (its outline), a curve, a rectangle's sides, a single line. Settings: tooth shape (square, trapezoid, triangle, sawtooth, rounded, gear with curved flanks), number of teeth or distance between them, depth, tooth and tip width, teeth outward or notches inward, offset along a closed curve, corner angle (each straight side between corners gets its own whole number of teeth, so corners stay clean), holes too, and which side of a free line. Push/pull the result into a gear, a notched plate or a rack. Work on the flat shape before push/pull; overlapping teeth are refused with a message. **Spacing by: Standard tooth size** makes real gear teeth of a module instead (only the module, pressure angle and *Resize circles* show): the selected line or circle is the pitch line, a circle is resized to the nearest whole number of teeth and becomes an exact involute gear (the same shape as Draw → Mechanical → Spur Gear), straight sides get rack teeth exactly π × module apart. Everything with the same tooth size meshes, whether drawn here or placed from Draw → Mechanical. |
| ![Screw Thread](docs/media/fx_screw.png) | **Screw Thread** (Effects → Shape) winds a helical thread around a round surface: click the side of a rod for a bolt or a carved beam, or the inside of a round hole for a nut, then apply. **Carve in** cuts grooves into the material, **raise out** stands ridges out of it; both go by the side the faces face, so carving into a rod makes it thinner and carving into a hole's wall makes the hole wider. Settings: profile (V, ISO metric 60°, square, trapezoid/Acme, buttress, rounded/knuckle), pitch, depth (ISO metric: about 0.61 × pitch), number of starts, right- or left-hand, segments around. The flat faces at the ends (a rod's caps, the faces a hole goes through) are reshaped to meet the thread, so a solid stays closed; any other face joined to the surface is refused with a message. Crest and root lines are drawn, the flanks are smooth, and one click selects the whole thread. |
| ![Slicer](docs/media/fx_slicer.png) | **Slicer** (Effects → Solid) cuts a solid, its selected faces or components, into pieces no larger than a width, length and height: a giant model into parts that fit a 3D printer's build plate. Each piece becomes a component in place (or pulled apart by a gap). Equal pieces divides every axis evenly; otherwise full-size parts and a remainder. **Connectors**: round pegs, square keys or ribs (tongue and groove) stand out of one cut face and sink into a matching socket, larger by the clearance, in the next piece, so the glued parts only fit one way and hold on more surface. They are placed only where the solid leaves the set wall around them. The model must be closed (Solidify closes small holes). Sculpted and imported models cut cleanly: their slightly bent faces are split into flat triangles where a cut passes (the new edges are smooth). |
| ![Hollow](docs/media/hollow.png) | **Hollow** makes a closed solid hollow with walls of an exact thickness, for any shape. **Solidify** makes one clean solid of any model: holes are closed, overlapping parts merge, inner walls, sealed hollows, loose sheets and faces in the way go; what is too broken to repair (an import in thousands of pieces) gets a new closed skin drawn tight round it. |

**Round Corners** and **Trace Image** (outlines from a face's picture: alpha cutouts or
dark/light shapes) are in the Effects menu too.

## Terraform
![Terraform](docs/media/terraform.gif)

Mountain, Pit, Flatten and Material Brush (Tools → Terraform): press and hold on any
surface. The equipped tool's radius, force, hardness and mesh density are in the
Properties panel; Ctrl + wheel changes the radius, Alt + wheel the hardness and
Shift + wheel the force (the Surface Painter: its density). The upright line in the
brush shows the force: how far the ground moves in a second of holding. The surface is
subdivided under the brush as needed.

### Material Brush
![Painting Stone Wall and Red Brick over an asphalt hill](docs/media/texturebrush.gif)

Paints the current material over any surface, blending softly into what is there,
PBR materials included (their normal and height maps keep their depth). Choose the
material in the Materials panel; painting with the default material erases.

## Materials

![PBR materials in a low sun: oak floor, red brick, stone wall, marble, brushed steel, concrete, corrugated metal](docs/media/pbr.png)

Drop an image on a face to texture it. The Materials panel and Browser hold colours,
textures and two libraries of generated PBR materials: **Architectural** (bricks,
stone, concrete, wood, tiles, metals, glass) and **Nature** (grass, dry grass, moss,
soil, mud, sand, gravel, pebbles, rock, forest floor, tree bark, leaves, snow, ice,
water); the Material Editor makes your own **PBR** materials
(base colour, normal, metallic, roughness, occlusion, height, emission and opacity
maps) and custom **GLSL surface shaders** with their own properties. The maps give
real depth in grazing light, as above.

## Lights, cameras and cinematic lighting
![Red, green and blue lamps and a warm spot over shapes and a terrain](docs/media/lights.png)

Point, spot and directional lights and cameras (Scene toolbar or Draw → Lights);
**spawn points** (Draw → Spawn Point, or the Scene toolbar: click the ground, then the
way to face) mark where players come into the world in Spatia, one at random each
time when there are several;
select one to edit it in Properties, Look Through a camera. The sun (Window →
Environment) gives shadows; View → Render adds ambient occlusion and **Cinematic
Lighting**: ray traced soft shadows from the sun and every light, and light rays in
the air. ![Cinematic lighting](docs/media/cinematic.png)

## Animator
![Animator](docs/media/animator.gif)

A timeline like Flash's (Window → Animator). Select components, lights or cameras and
press **New Layer**; move the playhead and change them: with **Auto Key** on a
keyframe appears (or press F6). Between keyframes a **motion tween** (blue, with an
arrow) moves smoothly; without one the thing holds. Drag keyframes, right-click for
tweens, eye and lock per layer, frame rate, length, play and loop. Saved with the model.

A turn made with the Rotate tool is kept by the next keyframe exactly (its axis, its point, its whole angle: 720°
is two whole turns), and a **Precise** tween makes it again about that point. Right-click a span for
**Transition** (Precise, or Smooth: the shortest way) and **Easing** (Linear, Ease In, Ease Out, Ease In and Out).

**Examples:** [examples/](examples/README.md) has animations, scripted entities (doors, lifts, a combination lock,
a windmill) and a Spatia world, avatar and prop.

**Step by step: [ANIMATION.md](ANIMATION.md)** (a door that opens and a lamp that
comes on).

## Bones
![Bones](docs/media/bones.png)

A skeleton for the model (Window → Bones). A bone runs from its head, where it turns, to
its tail, and can hang from a parent. What a bone moves:
- **parts**: select components and press **Bind Selection**. They follow the bone whole,
  which suits hands, a head or a held prop;
- **loose geometry**: **Auto Weights** gives each vertex to its nearest bone. A vertex
  can follow up to four bones by weight.

The **Bone tool** (J; the Rigging toolbar, Draw → Rigging) works like the 3D Curve's anchors:
- **Making bones.** Click a bone's head, then its tail (or type its length); each click after it adds the next bone
  of the chain, hanging from the one before. Esc, Enter, a double-click, or a click on a bone's point ends the chain.
- **Moving them, any time after.** Click a bone's point (its head or tail) and it is picked up: move, click where it
  goes (or drag it there). Its body moves the whole bone. The inference, the axis locks and typed `<x,y,z>` work as
  for any point. A click on a point while a chain is being drawn ends the chain and picks that point up.
- **Shortcuts.** Shift+click a tail starts a child bone from it; Ctrl+click a bone removes it.

**Bones stay joined.** Moving a bone's point, by any tool, moves every bone point at that spot with it, so a chain
never comes apart at its joints.

**Bones with Select, Move and Rotate.** With the Select tool:
- click a bone to select it (Shift adds or takes one away);
- click a bone's point to pick it up and put it right (the Bone tool takes over).

Move and Rotate then work on the selected bones as on any selection, joints and all.

### Pose Mode
**Pose Mode** (Ctrl+Shift+P; the Rigging toolbar, Draw → Rigging) bends the model by its bones:
- **Posing.** Select a bone and turn it with **Rotate**; its children follow. **Move** carries the root bone (the
  hips) and everything with it.
- **What bends.** Parts bound to bones move whole, and painted vertices blend between their bones.
- **Rest Pose** puts every bone back.
- **The model at rest is never lost.** The pose isn't saved or undone. Turning Pose Mode off, any edit, undo, or
  saving puts the model back at rest first.

### Weights: the Weight Paint tool and the Bone Weight Paint style
![Four views, weights](docs/media/rig.png)

**Bone Weight Paint** (a face style beside Monochrome and X-ray, also on the Rigging toolbar) shows the picked bone's
pull as a heat map: blue where it moves nothing, through green and yellow, to red where it moves all of it. A
component bound to the bone shows red as a whole.

The **Weight Paint tool** (K, on the Rigging toolbar beside the Bone tool) paints it. It turns the heat map on while
it is used and puts the style back after.
- **Painting.** Pick a bone (Window → Bones, the Bone tool, or Alt+click the model for the bone that pulls a vertex
  most), then drag over the model: its vertices go to that bone. **Ctrl+drag** takes them off; **Shift+drag** smooths.
- **Weights add up to 1.** What one bone gets, a vertex's other bones give up in proportion. A vertex pulled by this
  bone alone stays fully on it until another bone takes some.
- **The brush.** `[` and `]`, or Ctrl+wheel, size it; type `60px`, a strength like `0.3`, or both (`60px, 0.3`). It
  paints what faces the view (in X-ray, what is behind too). Each stroke is one undo step.

## Views

**View → Four Views** (Alt+4) splits the window in four:
- **Top**, **Front** and **Left**, in parallel projection, each named in its corner. The middle button pans them;
  they keep looking their way.
- **The 3D view**, at the bottom right.

**View → New View Window** (Alt+N) opens another 3D view in a window of its own, which can be docked anywhere.

How the views work together:
- **One tool for all.** Choosing a tool chooses it in every view, so you can draw in Top and check in 3D.
- **The active view.** Clicking a view makes it the one the menus (Zoom Extents, the standard views, Perspective)
  and the Measurements box act on; it is framed in blue.
- **Shared state.** Every view shows the same model, style and picked bone.

**Swings** in the panel makes a bone passive (a tail, ears, hair): in Spatia it swings after its parent, with the
stiffness, damping and gravity set here.

**Add Bone** puts one up through the selection, or carries on from the picked bone's
tail. Name it, parent it, and type its head, tail and roll. **Try pose** turns the
picked bone while you drag, then springs back. Bones are drawn over the model, the
picked one in orange, and saved with it (`"skeleton"` in the .forma file).

Bones can live inside a component, packed with its geometry: **Make Component** (or **Group**) with bones
selected takes them in, and so does **Bind Selection** with several bones (or the whole Skeleton) and one
component selected, or the Skeleton dragged onto the component in the Hierarchy. Then the component is
*skinned*: its geometry is weighted to those bones (near a joint to both, so it bends smoothly), and every copy
of it has the rig, like its geometry (Make Unique gives a copy its own). Open the component to see, move or
paint its bones; outside it they are drawn faded. In the file they are the component's own `"skeleton"`, in its
coordinates; Spatia gives each placed copy its own bones. **Bind Selection** with one bone picked still makes
the selected components rigid parts of that bone.

**Avatar Bones** sets up a whole humanoid for [Spatia](../Spatia), sized to the model, in a T-pose facing +Y:
- `hips`, `spine`, `chest`, `neck`, `head`;
- each side's `shoulder`, `upper_arm`, `lower_arm`, `hand`, `upper_leg`, `lower_leg`, `foot`, `toes` (`.L` / `.R`);
- five fingers on each hand, three segments each: `thumb.01.L` … `thumb.03.L`, `index`, `middle`, `ring`, `little`.

Components named head, hand.L and hand.R are bound to their bones. In
Spatia the headset and controllers (or the desktop's stand-ins) drive those three bones,
and the other bones hang from them. Other bone names Spatia knows are in
Animus' `src/core/Skeleton.h`. Spatia's default avatar is `samples/avatar_default.forma`.

## Entities, scripts and physics

A component can be a **func_door**, **func_button** or **func_actor** (Tools →
Properties): it plays its animation states in Game Mode when used or triggered, with
targets and delays, and can run a **JavaScript** script. Any component can be a rigid
body with mass, friction and bounce. **Collides** (on by default) makes it something to
walk on and into, in Game Mode and in Spatia; turn it off for what is only seen
(grass, leaves, a sculpture overhead) and players walk through it and all inside it.

## Game Mode
![Game Mode](docs/media/gamemode.png)

Ctrl+G, click where to stand: a separate window opens in first person. WASD, mouse,
Shift to run, Space to jump, E to use doors and buttons, F5 for cinematic lighting.
Collisions, stairs and slopes, physics bodies and scripted entities work as in a game.

While the Game Mode tool is in hand, **Properties** shows the player: height (180 cm by default; the eyes
move with it), eye height, width, walk and run speed in km/h, jump height, the highest step walked up
without jumping, the steepest walkable slope, the field of view and the mouse sensitivity. The green capsule
under the cursor shows the player's size. The settings are kept for the next time and apply when the game
window starts; Reset to Defaults brings back the standard player.

## Making games

**Build → Game Creator Companion…** opens a program of its own that packs levels and a HUD written in HTML, CSS and
JavaScript into a game: one `.exe` for Windows, one `.AppImage` for Linux. [docs/GAMES.md](docs/GAMES.md) has all of it.

## Files and 3D printing

- **`.scena`** (what Save writes): a zip, whole by itself: `scene.json` (lights, cameras, spawn points, entities,
  timeline, bake, view), `body.forma` (the shape), `skeleton.spina` (the bones), `materials/*.materia` (each
  material with its pictures and shader) and `lightmaps/`. Every format is declared in
  [docs/FORMATS.md](docs/FORMATS.md).
- **`.forma`**: a body, the shape alone (File → Export → Body only). Older `.forma` files, which held everything
  (plain JSON, or the zip of format 2), still open; Save offers to save them as `.scena`.
- **`.spina`**: the bones alone (File → Export → Bones; File → Import → Bones puts them on the same model).
- **`.materia`**: one material (the Materials library keeps them so; File → Import → Material, or drop one on the
  window). `.textura` is reserved for a texture format; any picture file stands in for now.
- **Previews in the file manager:** a `.scena` keeps a picture of the model as the main view showed it when it was
  saved, and a `.materia` a ball made of the material, with nothing round it. Dolphin (KDE), Nautilus and other
  file managers show them once Forma is installed (`./build.sh install`: it adds the file types and
  `share/thumbnailers/forma.thumbnailer`); Windows' Explorer shows them through `forma_thumbs.dll`, which the
  installer registers. A `.scena` saved before pictures were kept gets one when Forma opens it (as the view
  first shows it; only `thumbnail.png` is added, the rest of the file stays as it was). A file that cannot keep
  one (a plain-JSON `.forma` or `.gsketch`) is drawn by `forma --thumbnail`, from the camera it was saved with.
  KDE shows only the previews named in its settings once those were ever saved (Dolphin → Configure → Interface →
  Previews): Forma adds its own ("forma") to that list in `dolphinrc` and `kdeglobals` when it starts, once;
  Dolphin picks it up when it is started again.
- **Bake Shadows** (Tools → Bake Shadows…, or `forma --bake model.forma`): the sun's shadows (soft, as wide as the
  sun's disc is set) and the creases' darkening, worked out once by rays over everything visible and saved with the
  model as lightmaps, for Spatia to show. Detail (texels a metre), softness and how far creases reach are set there;
  the sun is Window → Environment's. Once the geometry changes, the bake is stale and isn't saved till baked again.
- **Import:** OBJ, 3MF, AMF, STL, PLY, OFF (File → Import, or Open). 3D printing files
  come in at their real size as a component, flat triangles joined back into faces.
- **Export:** OBJ (n-gons), glTF 2.0 (PBR, lights, cameras), and for 3D printing 3MF
  and AMF (unit and colours inside), STL binary/ASCII, PLY and OFF in the unit you choose.
- **Too big for the printer?** Effects → Solid → Slicer cuts the model into parts that
  fit the build plate, with pegs, keys or ribs to glue them together (see Effects).
- **Export Selection** (File → Export Selection): any of those formats, plugin formats
  included, or a `.forma` model, with only what is selected: faces, edges,
  components with everything inside them, lights and cameras, and just the materials
  they use. It stays where it is in the model (no move to the origin), so pieces
  exported one by one still fit together.
- **Plugins** add formats; Help → Plugins shows each one's vendor, license and
  version, and turns it on or off. Included: **Open Block Model** (`.obm`, Dev1lroot Software's open JSON model format, used by Strata, formerly GNUBlocks), and the
  **Valve Source** exports: Hammer maps (.vmf: convex pieces as brushes, components
  named `info_player_start`, `light`, `npc_*`… as entities, lights and sun as light
  entities) and studio models (.smd with a .qc for studiomdl). FBX: export OBJ or glTF
  and convert with Blender or assimp.

### Password protection

**File → Password Protection…** encrypts the scene's file with a password (AES-256-GCM, the key made from the password
by scrypt). From then on every save, autosave and Game Mode copy of it is encrypted, and it has no preview picture.
Opening it asks for the password. **A forgotten password cannot be recovered.**

What it does not cover:

- Exports to other formats, prefabs, the clipboard and shared sessions are not encrypted: they are made to be used elsewhere.
- A copy saved before the scene was protected stays readable, and deleted files can often be recovered from a disk. For
  a model that must never lie open, protect it before the first save, and encrypt the disk too.
- The file's name, size and date show, and the name is in the recent files and the log.
- It protects a file that is lost or copied, not a computer someone else controls. It has not been certified or
  independently reviewed: where rules ask for approved products (classified work), use those.

## Settings

Window → Settings: the interface **language** (English, Français, Русский, Deutsch,
中文, Español, or the system's), dark or light interface, duotone or full colour icons
with your own two colours, font size and toolbar icon size. A new language applies when
Forma starts again; the dialog offers to restart at once (the open model is reopened if it
is saved). Window → Model Info: unit, display precision and length snapping.

Translations are built in; how to add or improve one: [i18n/README.md](i18n/README.md).

## Keyboard

| Key | | Key | |
|---|---|---|---|
| Space | Select | E | Eraser |
| L | Line | B | Paint Bucket |
| R | Rectangle | C | Circle |
| G | Polygon | A | 2 Point Arc |
| P | Push/Pull | M | Move |
| Q | Rotate | S | Scale |
| F | Offset | T | Tape Measure |
| O / H / Alt+Z | Orbit / Pan / Zoom | Shift+Z | Zoom Extents |
| Arrows, hold X/Y/Z | Lock to an axis | Shift | Lock the inference |
| Ctrl+B | Bend | Ctrl+U | Position Texture |
| Ctrl+G | Game Mode | Ctrl+F | Repeat last effect |
| F6 / Shift+F6 | Insert / clear keyframe | F1 | Instructor |

# Reference

### Geometry model

* **Edges are first-class; faces are planar n-gons** with an outer loop and any
  number of holes. Nothing is triangulated in the model. Triangulation happens only
  on the fly for display and for triangle-based exporters (glTF, STL).
* **Drawing a line** welds its endpoints to nearby vertices, **splits every edge it
  crosses** (and itself) at the intersections, then runs face inference.
* **Face inference** builds the planar arrangement of all edges in each affected plane:
  * a closed planar loop gets a face;
  * a line across a face splits it;
  * a loop inside a face turns into a hole plus an inner face;
  * a loop drawn around an existing face makes that face a hole.

  Materials and texture placement carry over to the split faces. Re-tracing an
  existing edge heals a deleted face.
* **Erasing** an edge between two coplanar faces merges them, and collinear edge
  pieces are re-joined.
* **Push/Pull** extrudes faces. When a face's edges all border perpendicular faces,
  it stretches the solid instead. Coplanar side faces are healed, pushing through a
  solid cuts a hole, and the sides of circles and arcs become soft and smooth-shaded.
  Clicking one of several selected faces pushes/pulls all of them by the same
  distance, each along its own normal; neighbouring coplanar faces move as one.
* **Follow Me** sweeps any profile face (with holes) along a path of lines, arcs
  or a closed outline, with mitred joints: pipes, T/H/I beams, mouldings and
  lathed shapes. Select the path and click the profile, or click the profile and
  then a path edge (Alt: a face's outline). Curved paths and profiles come out
  smooth-shaded.
* **Primitives** (Draw → Primitive…) builds a box, sphere, geodesic sphere,
  cylinder, cone/frustum, torus or a Platonic solid (tetrahedron, octahedron,
  dodecahedron, icosahedron) as a closed component of n-gons (the dodecahedron
  keeps its pentagons) shown in the view where it goes while the dialog is open, and left there by Place. Sizes are
  in the model's units, by radius or, for the Platonic solids and a cylinder's or cone's
  base, by edge length; curved surfaces get soft, smooth-shaded edges. Explode it to
  merge it with loose geometry.
* **Standard parts** (Draw → Engineering, Draw → Mechanical): ISO metric screws,
  bolts, threaded rods, hex and square nuts and washers (M1–M36) with real threads,
  propellers, fans and impellers from their parameters, involute spur gears, racks
  and bevel gears by module; see *Standard parts* above.
* **Round Corners** (Tools menu, tool set, right-click) rounds the selected edges
  with a radius in mm and a number of segments, with a live preview. Edges between
  two faces get a rounded strip with mitred or spherical corners; corners of
  rectangles and polylines get a tangent arc.
* **Position Texture** (Ctrl+U, Tools menu, tool set, right-click > Texture) adjusts the
  texture of the selected faces on the model, live: an orange outline shows one repeat of
  the image. Drag inside to move, corners to resize (Shift: free proportions, Ctrl: about the
  centre; they snap to the face's corners), side squares to stretch, diamonds to skew, the
  circle to rotate; drag a corner across to mirror. Selected faces change together. To type a
  value, click a handle instead of dragging, then type `45`, `2`, `2,1` or `0.5,0.2`.
* **Bend** (Ctrl+B, Tools menu, tool set) bends any geometry: select it (or click it),
  click the start and the end of the bend, then move the mouse or type the angle. Before the
  bend nothing moves, the stretch curves with its length kept, and what lies after it
  follows rigidly. The arrow keys pick the axis (default: blue), so straight stairs bent
  90° around blue become a quarter-circle staircase that keeps its height. Type `24s` for
  the number of segments. Flat pieces stay single n-gons and curved parts are smooth-shaded.
  Painted or fitted textures keep their old placement: use Position Texture to refit them.
* **Effects** (menu, like the Effects menu of an image editor) work on the selected
  faces or components, with a dialog and a live preview; **Ctrl+F** repeats the last
  one. Faces around the selection stay put and stay connected. A component that has
  copies outside the selection gets its own geometry first.
  * **Distort > Noise**: random distortion. Choose which axes may move and the
    farthest distance, plus bump size, roughness and pattern.
  * **Soften > Blur**: softens edges and corners, by a distance in meters, optionally
    keeping the volume.
  * **Polygons > Voxelate**: rebuilds the geometry out of cubes of a chosen size, on a
    world-aligned grid, as one closed mesh. A shape that fits the grid keeps its exact
    size; *Solid inside* fills closed shapes; *Merge flat sides* removes the grid lines.
    It replaces the surface, so it does not stay joined to unselected faces around it.
  * **Polygons**: **Decimate** (a percentage, or polygons per m²), **Subdivide**
    (edges per meter), **Quads / Hexagons / Triangles** (rebuild as a regular pattern,
    in cells per meter), **Triangulate** and **Merge Flat Faces**. Pattern cells are
    planar on flat surfaces and slightly warped across curved ones, so Solid Tools
    and exact picking work best on the flat ones.
* **Sun** (View > Render, Window > Environment): sunlight with sky and ground bounce, the sun
  itself in the sky, and its direction, height and brightness. Low sun is warm, below
  the horizon it is night. Shadows follow it.
* **Backface Culling** (View > Render, off by default): the back of a face is neither
  drawn nor picked, as in a game engine. New faces drawn on the ground face down, so
  they vanish from above with this on: use Reverse Faces.
* **Back faces** are red with small white dots wherever nothing is painted on the back,
  so a face turned the wrong way is not mistaken for a front in shade (selection uses
  finer blue dots). The back colour can still be changed (Window > Environment, Styles);
  the dots stay. Files saved with the old grey-blue back colour open with the red one.
* **Highlight Solids** (View > Edge Style, on by default): components whose faces close
  up with no holes (solids, which the Solid Tools work on) get green edges. The check
  is redone whenever a component's geometry changes. Solids also have a cube icon in
  the Outliner, with a tooltip, whether or not the highlight is on.
* **Game Mode** (Ctrl+G, Tools menu, tool set): click to place a character and a separate
  window opens to walk around the model. The character is 1.80 m tall and 0.30 m
  across and collides with every visible face. WASD walks, the mouse (or arrow keys)
  looks, Shift runs, Space jumps, R returns to the start, Tab shows edges, F11 is full
  screen; Esc frees the mouse, then closes the window. It climbs steps up to 35 cm and
  slopes up to 50°. Under the model is a floor at the ground plane or the model's lowest
  point. The game runs on a copy of the model: place it again to see later edits. On
  Wayland it runs through XWayland, which mouse look needs.
* **Components**: select geometry and right-click **Make Component**. Copies made
  with Ctrl+Move (or copy/paste) share one definition. **Double-click** a component
  to edit it in place: the rest of the model fades, and every copy follows your
  edits live. Click outside it or press Esc to close it. Move, Rotate and Scale on
  a closed component only change that one copy's placement. Right-click
  **Make Unique** gives the selected copies their own definition, and **Explode**
  turns a component back into loose geometry. Exporters write components as
  ordinary geometry.
* **Components inside components**: select components (with or without geometry) and
  Make Component, or open a component and paste, drop a prefab or make a component in it.
  Double-click goes in a level at a time, Esc comes out one. A click on a closed component
  takes it whole. A state (F5) also remembers where the components inside are, so a handle
  goes with its door. Scripted components stay alive wherever they are nested: a door
  with a handle, inside a frame, saved together, is one prefab that still opens. A
  component cannot go inside itself.
* **Hierarchy** (Window → Hierarchy, a panel on the left): everything in the model as a
  tree, with search: loose geometry, groups and components with what is inside them,
  lights and cameras. Click a row to select it (a row inside a group opens the way to it);
  the tick shows or hides it; F2 renames; Delete erases; **Group** puts the selected things
  in a new group, **Ungroup** takes one apart; double-click opens a component or looks
  through a camera. It stays in step with what you select in the model.
* **Physics**: in a component's **Properties**, tick *Falls and slides in Game Mode* and set
  its **mass**, friction and bounce. In Game Mode it falls, slides down slopes, tumbles and
  lands on other things, and the character pushes it by walking into it: a person's shove
  moves a light crate, not a five-ton block. It works on plain components and on doors or
  buttons alike, which then keep their scripts as they fall. Only vertices against
  triangles collide (edge against edge does not), good for crates and blocks, less so for
  long thin bars crossing.
* **Prefabs**: right-click a component (or selected geometry) and choose **Save as
  Prefab**. It becomes its own `.forma` file in `~/.local/share/Forma/prefabs`
  (with its materials and a picture). **Window → Prefab Browser** lists them with
  search: **drag one into the model**, where it lands with its base on the surface
  under the cursor, or double-click it to carry it on the mouse. Everything placed
  from one prefab shares one definition, as copies of a component do. A prefab holds
  the component's own geometry, without the scale or rotation of the copy it was saved
  from. Right-click **Open to Edit** opens the file like any model; any model saved
  into the folder also works as a prefab.
* **Lights and cameras in the world** (Draw → Lights, Camera → Place Camera, Window →
  Scene): click a surface to put a **point light** above it (type a value for the
  height), click twice to place and aim a **spot** or **directional light** or a
  **camera**. Camera → **Add Camera From View** keeps the current view. Their markers
  select, move, rotate, copy and erase like geometry; the Scene panel sets colour,
  brightness, range, cone angle and field of view. Double-click a camera to look
  through it. Lights shine on every material, in Game Mode too, and are exported to
  glTF with the cameras. Only the sun casts shadows; these lights do not, yet.
* **Animation and game logic**, in the manner of Valve Hammer. Right-click a component →
  **Properties**: choose the class **func_door**, **func_button** or **func_actor**.
  Double-click the component to open it, press **F5** to save its geometry as a named
  state (CLOSED, say), move or rotate the geometry, press **F5** again (OPEN). The whole
  geometry inside is recorded, so a frame can stay while a panel swings; separate pieces
  move on their own, along true arcs. Properties also lists the states (Go To, Rename,
  Delete) and picks the one it starts in.

  **Names are namespaced by the group or component around them.** A target means the
  nearest of that name: in the same group first, then further out, then the whole model.
  So a room holding a button and a door can be copied freely, and each button opens its
  own door. From outside, `door` means every door of that name; give the groups a Name
  and `front/door` picks the one inside the group called front.

  To link them as in Hammer, give the door a **Name** and list that name in the button's
  **Targets** tab. A button can have any number of targets, each with its own **delay**
  in seconds; the **Sources** tab shows who fires an entity, and adds or removes them from
  that side. A door nothing targets opens by touch or **E**; a door a button targets
  opens by that button only. In Game Mode, **E** or a click presses what you look at.

  Behaviour is a JavaScript script you can read and change, starting from a preset
  (Save as Preset keeps yours in `~/.local/share/Forma/scripts`):

  ```js
  var closed = self.states[0], open = self.states[1];
  on("trigger", function () {
      self.tween(open, { duration: 1, easing: "outBounce" }, function () {
          after(3, function () { self.tween(closed, 1); });
      });
  });
  ```

  `self.tween(state, seconds or {duration, easing, from}, done)`,
  `self.play([states], {duration, easing, loop}, done)` for keyframes,
  `self.set(state)`, `self.stop()`, `self.fire(arg)` (all targets, each after its delay),
  `self.send(event, arg)`;
  `self.name .classname .targets .target .states .state .moving .linked`; `on("start" | "use" |
  "touch" | "trigger" | "tick", fn)`; `after(s, fn)`, `every(s, fn)`, `cancel(id)`,
  `find(name)`, `log(...)`, `game.time`. Easings: linear, inQuad, outQuad, inOutQuad,
  inCubic, outCubic, inOutCubic, outBack, outBounce, outElastic. Scripts cannot reach
  files or the network, and one stuck in an endless loop is interrupted after 2 seconds.
  Errors show in the corner of the game window. Doors collide where they are.
* **Knife** (Solid Tools): cuts any component in two along a flat face, solid or
  not (open surfaces, sheets, imported meshes). Draw a flat face through the part
  (a rectangle, a circle, any shape; or use a flat component), click it, then click
  the component. The cut follows the face's outline exactly, so it has to reach
  across the whole cross-section of what should come off; parts it doesn't touch
  stay in the component. A closed solid gets the cut closed with flat faces (rings
  where it has holes through it), so both parts stay solids; open surfaces are
  just split. The knife is kept; one undo takes the cut back.
* **Solid Tools** (Tools → Solid Tools, Solid Tools toolbar, right-click a
  component): boolean operations on closed components ("solids"). Click the
  first solid, then the second:
  **Subtract** cuts the first out of the second and deletes the first (holes,
  pockets, notches); **Trim** does the same but keeps the first; **Union** joins
  both; **Intersect** keeps only what they share; **Split** leaves three
  components (each one's own part and the shared part). Select a component before
  picking the tool to make it the first click; with several components selected,
  Union and Intersect combine them all at once. Results stay true n-gon faces (with
  holes where a cutter goes through), flush faces merge, soft edges and materials
  carry over (cut surfaces take the cutter's material), and each result keeps its
  component's placement and name. A copy that shares its definition with other
  copies gets its own definition, so the other copies don't change. Reversed faces
  are fixed automatically; a component with holes in its surface or edges shared by
  more than two faces isn't a solid, and the status bar says why. Entity Info
  shows **Solid Component** and the volume for solids.
* **Effects → Polygons → De-triangulate**: joins triangles (imported STL/3MF...)
  back into polygons: flat neighbours within a tolerance become one n-gon and the
  points in between on straight outlines go; optionally pairs of triangles on curved
  surfaces become quads.
* **Effects → Solid → Thicken**: gives the selected faces a wall of an exact
  thickness (in mm), inward (behind the faces) or outward (in front of them).
  Works on open and closed surfaces of flat polygons: a dome becomes a bowl
  with a flat rim, a sheet a plate, a box a shell. Every face gets a parallel
  copy exactly the thickness away; where the moved planes of a corner cannot
  all meet in one point (some irregular quad meshes) that copy face is split
  into triangles. A wall too thick for the tightest curve is refused.
* **Effects → Solid → Hollow**: makes a closed solid hollow with walls of a chosen
  thickness, for any shape and topology (the inner wall follows the distance to the
  surface; parts thinner than two walls stay solid). **Solidify**: one solid seen
  from outside: small holes are closed (Close small holes: up to four grid cells
  across), overlapping parts merge, inner walls, sealed hollows and loose sheets
  go, faces showing their back outside are turned round. A face is never removed
  where that would open the surface. If that leaves it open, larger holes are
  filled too, and doubled faces and fins (a third face on an edge) go. A model too
  broken for that (an import in thousands of pieces that don't meet) is
  replaced by a new skin, drawn tight round it as a ball rolling over it would
  touch it: always closed, its sharp edges kept, solid inside. **Method** chooses:
  Automatic (all of these, in that order), Repair only, New skin (concave), or
  Convex hull. **Detail** is the grid: more cells follow finer details, fewer
  close wider openings (up to four cells across). The message says which it was.
* **Panels** (Window menu): **Hierarchy**, **Properties** (the equipped tool's
  settings: terraform brushes, light tools; otherwise the selection: a light or
  camera to edit, faces, edges, components), **Materials** and **Instructor** open
  at the start; **Environment** (sun and styles) and the **Animator**. Window →
  Settings also sets the font size and the toolbar icon size.
* **Animator** (Window → Animator): a timeline like Flash's. Select a component,
  light or camera and press **New Layer**; move the playhead, change or move the
  thing and a keyframe appears there (Auto Key), or press **F6**. Between keyframes
  a **motion tween** (blue, with an arrow) moves it smoothly; without one it holds
  (grey). Drag keyframes, right-click for tweens, the eye hides, the lock protects a
  layer; frame rate, length, play/loop below. Saved with the model.
* **View → Render → Cinematic Lighting** (also Window → Environment, F5 in Game Mode):
  ray traced soft shadows from the sun and from every light (a bounding volume
  hierarchy of the model is traced on the graphics card), and light rays: sun shafts
  through the air and beams of lamps, with Window → Environment → Light rays for their strength.
* **View → Render**: sun **Shadows**, **Ambient Occlusion** (soft darkening in
  creases, corners and where objects meet; screen-space, so it follows what is on
  screen) and **Antialiasing** toggles.
* **Terraform** (Tools → Terraform, tool set; settings in the Properties panel): **Mountain**,
  **Pit** and **Flatten** sculpting brushes. Press and hold on a face: Mountain
  raises it, Pit sinks it, Flatten levels it to the height where the stroke started;
  drag to paint. The faces under the brush turn into a smooth-shaded triangle mesh
  that keeps subdividing wherever triangles stretch, so it stays smooth. Brushes
  work in any direction (on walls and slopes too). Radius (shown on the cursor),
  Force (cm per second of holding) and Hardness are set in the Properties panel
  section; type a value while a Terraform tool is active to set the radius. Hold
  **Shift** to keep the brush on the vertical axis instead of the surface normal.
  **Ctrl+wheel** changes the radius, **Alt+wheel** the hardness.
  Textures run across the sculpted triangles without seams: they keep projecting
  the way the original face did (saved in the file as the face side's `axis`).
* **Material Brush** (Terraform group): paints the material chosen in Materials over
  any surface, on top of its own texture, with the shared Radius and Hardness
  (Ctrl/Alt+wheel). Painting another material over it mixes them; painting with
  the Default material erases. Paint is stored per vertex as blend weights (the
  faces under the brush are subdivided to carry it) and saved in `.forma`;
  OBJ/glTF/STL exports show only the faces' own materials.
  Vertices shared with untouched faces stay put, so neighbouring walls stay flat.

### Tools (SketchUp-compatible shortcuts)

| Key | Tool | Key | Tool |
|---|---|---|---|
| Space | Select | E | Eraser |
| B | Paint Bucket | L | Line |
| R | Rectangle | C | Circle |
| G | Polygon | A | 2 Point Arc |
| P | Push/Pull | M | Move / Copy (Ctrl) / Array (`5x`, `/5`) |
| Q | Rotate (Ctrl = copy) | S | Scale with grips (corner / edge / face, Shift, Ctrl) |
| F | Offset | T | Tape Measure (guides, model resize) |
| O / H / Alt+Z | Orbit / Pan / Zoom | Shift+Z | Zoom Extents |
| hold X / Y / Z | keep any tool on the red / green / blue axis (what the arrow keys lock in that tool) while held | | |

Also Freehand, Zoom Window, **Follow Me**, the **Solid Tools** and the
**Terraform** brushes and Material Brush (Tools menu and the
tool set; no shortcut keys). Middle mouse orbits and Shift+middle pans with any
tool. The wheel zooms towards the cursor; double-clicking the middle button
re-centres the view.

**Units, precision and length snapping** (Window → Model Info, or the Properties
panel while a drawing tool is equipped): the length unit, the display precision
(chosen by example: `0mm`, `0.0mm`, `0.00mm`…) and length snapping: off, to the
display precision (0.1 mm at one decimal), or every step you type (`1m`, `10cm`,
`5mm`, `1/16"`). Freely drawn lengths (Line, each Rectangle side, Circle/Polygon
radius, Arc, Push/Pull, Move, Offset, Tape) come out in whole steps; snapping to
points, edges and guides stays exact, and typed values are used as typed.

**Scale** shows a box with grips around the selection, labelled with its sizes
(W red, L green, H blue; live while dragging). With the Scale tool equipped the
Properties panel has the three sizes: type a new one (any unit) to rescale, with
**Keep proportions** (the others follow) and the point that stays in place
(bottom centre, corner or centre). The box follows a single component's own
axes. Corner grips scale uniformly, edge-midpoint grips scale two axes and
face-centre grips one axis, keeping the opposite grip fixed. Shift toggles
uniform scaling, Ctrl scales about the centre. Type `2`, `1.5,2` or `1,2,1`
while scaling, or right after to adjust it.

**Inference:** endpoint (green), midpoint (cyan), on edge (red), on face (blue),
origin, red/green/blue axis lines, "from point" alignment, guides, and magenta
directions of existing geometry: **Along Edge** (from a corner along the edges
that meet there, or their extension behind it), **Parallel to Edge** and
**Perpendicular to Edge** (hover an edge, then move away; perpendicular stays in the
drawing plane when there is one) and **Perpendicular to Face** (hover a face, then
draw or move away from it along its normal). Shift or Down arrow locks a magenta
direction too. Components offer all of these just like loose geometry (corners,
midpoints, edges, faces and their directions), so Move can put a component's
midpoint exactly on another component's midpoint to centre it; the copies being
moved are never snapped to. The Tape Measure makes guides from component edges too.
The **arrow keys** lock the red, green or blue axis. In Rectangle, Circle and Rotate
they choose the drawing plane instead. **Shift** locks the current inference.

**Measurements box:** start typing numbers at any time, then press Enter. It accepts
`1500`, `1.5m`, `150cm`, `5'6"`, `w,h` for rectangles, `24s` for segment counts,
`<dx,dy,dz>` relative and `[x,y,z]` absolute coordinates. Values typed right after a
Push/Pull or Move adjust that operation.

### Follow Me

Follow Me sweeps a **profile** (any face, including one with holes) along a
**path** (a chain of edges) to build pipes, beams, handrails, mouldings and lathed
shapes.

1. Draw the profile as a face, usually at the start of the path and across it:
   a circle for a pipe, a ring for a hollow pipe, a T, H or I outline for a beam.
2. Draw the path: lines, arcs or a closed outline such as a circle or the edge of
   a box top.
3. Either select the path (or a face, to use its outline) and then click the profile
   with Follow Me, or start Follow Me, click the profile and then click a path edge.
   Clicking an edge follows its whole connected line, arc or circle. Alt-click a face
   to follow its outline. The path is highlighted before you click.

How the sweep behaves:

* The profile keeps its shape and its position relative to the path. A profile
  centred on the path stays centred; one beside it (a moulding along a box top)
  stays beside it.
* Corners are mitred: the profile is cut by the plane halfway between the two path
  directions, so beams and frames get clean corner joints.
* **Open paths** get end caps; the profile itself becomes the start cap.
  **Closed paths** (lathes, mouldings around an outline) start and end exactly on
  the profile and leave a closed solid with no caps.
* Curved paths (arcs, circles) and curved profile edges (circles, arcs) give soft,
  smooth-shaded surfaces. The faces take the profile's materials.
* Path edges are kept, so you can reuse or erase them afterwards.
* The sweep only adds geometry; it does not merge with or cut into existing
  solids. If the profile cannot follow the path (the path branches or is
  disconnected, doubles back on itself, or the profile lies along it) nothing
  changes and the status bar says why.

### Textures: drag and drop

Drag an image file (PNG, JPEG, WebP, BMP, TIFF, …) from your file manager onto a
face. It becomes a new material and the image is **fitted to that face**. Hold
**Ctrl** while dropping to **tile it at real-world size** instead (default tile
1 m wide; change it in Materials → Edit). If the face is part of the selection, every
selected face receives the texture. Dropping onto the Materials panel just adds the
material. Right-click → Texture → Fit to Face / Reset Position
re-maps selected faces. **Shared UV Map (One Surface)** maps the selected faces as one surface: the texture
is unfolded across the edges they share, so it runs on over a curved wall, a rounded box or the inside of a
round hole without breaks. Where the faces close around (a hole, a ring, a band), the texture runs around and
its tile is stretched slightly so a whole number of tiles fits: no seam where it meets itself. Painting a
shared map with another material keeps it, at the new tile size.

**Map Texture…** (right-click → Texture, or Edit) lays the texture over the selected faces with a preview:
- **One surface (follows curves):** like Shared UV Map, from the largest face, with the texture upright. Over
  curves that cannot be flattened (a rounded edge, the inside of an arch, a dome) it stays joined over every
  edge and stretches a little instead, spread as evenly as it can; the dialog says how much. Each face keeps its
  own texture position at each corner for this, so neighbouring faces meet exactly.
- **Planar projection:** projected straight through, as a slide projector would.
- **Box projection:** each face from the side it faces most.
- **Turn about X, Y, Z:** turns the texture in 3D before it is laid on: about Y to tilt bricks on a front
  wall, about X to tip it forward or back, about Z to swing it round.
- **Tile size:** bigger or smaller than the material's own. Packing faces into a component, opening it,
closing it and exploding it leave the textures where they were. The Materials panel also ships generated textures (brick,
wood, tiles, grass, concrete, gravel, water, stone) and a colour palette.

### PBR materials and custom shaders

The **Materials** panel starts on **Architectural**: glass (clear, frosted, tinted),
brick, concrete, plaster, oak, marble, tile, stone, asphalt, slate, corrugated metal
and steel, all with generated maps, shown as globes. Choosing a material only makes it
current; the active tool stays (the Paint button takes the Paint Bucket). **Create
Material** starts a new one and opens the **Edit** tab, right in the sidebar; its
Window button (or Window → Material Editor) opens a larger editor. A material becomes
physically based as soon as you change anything here:

* **Maps:** Base Color, Normal, Metallic, Roughness, Ambient Occlusion, Height, Emission
  and Opacity, each with its own **strength** slider. Without an image, Metallic and
  Roughness are plain values. **Add Maps** (or dropping files on the editor)
  takes a whole set at once and sorts it by file name (`oak_Normal.png`,
  `oak_Roughness.jpg`, ...); dropping on a row sets that map. Tick *DirectX style* for
  normal maps whose green channel points down.
* **Custom shaders**, like Unity's surface shaders: the Shader tab holds GLSL with a
  `surface` function that sets albedo, metallic, roughness, normal, emission, ao and
  alpha; lighting and shadows stay automatic. An ordinary `uniform` becomes a slider or
  colour in the editor:

  ```glsl
  uniform float _Speed; // range(0, 10) default(1)
  uniform vec3 _Tint;   // color default(1, 0.5, 0.2)
  void surface(inout Surface s) {
      s.albedo = texture(_BaseMap, s.uv).rgb * _Tint;
      s.emission = _Tint * (0.5 + 0.5 * sin(_Time * _Speed));
  }
  ```

  Compile errors show their line number and leave the material unchanged. Only surface
  code is customisable, not the vertex stage. glTF and OBJ carry the maps and values,
  but other programs cannot run the shader code.
* **Node graphs, in Materia**: **Edit in Materia** opens the current material in
  [Materia](../Materia), the ecosystem's material editor: its maps, a ball to turn, and
  a node graph (noise, cells, bricks, fresnel, parameters, custom GLSL ...) that it
  compiles into the surface shader above. Each save in Materia changes the material
  here, as one undo step. The material keeps its graph (in its `.materia`) so it can be
  edited again; the Shader tab says so, and compiling code typed there makes the shader
  hand-written and drops the graph. A graph's parameters are sliders here as any
  shader's are.

PBR shading shows in the *Shaded With Textures* style. **Window → Material Browser**
is a large window with search and adjustable picture size for the model's materials,
ready-made PBR materials, your library, generated and folder textures and colours:
click to paint with one, **drag one onto a face**. Save to Library (right-click) keeps a
material in `~/.local/share/Forma/materials`; images in
`~/.local/share/Forma/textures` or an added folder are listed as textures.

**Images as planes:** drop an image file from the desktop or Dolphin onto **empty
space** and it becomes a flat rectangle showing the image, at 1 pixel = 1 mm. It lies
on the axis plane that faces the camera most: the ground in a top view, a vertical
wall (standing on the ground) in front or side views. The new plane is selected, so
you can Scale it to size or trace it straight away.

**Images from the clipboard:** Edit → Paste (Ctrl+V) places a copied image the same
way, under the mouse pointer: a screenshot, an image copied in a web browser or image
viewer, or image files copied in Dolphin.

### Copy and paste between windows

Copy (Ctrl+C) and Cut put the selected geometry on the **system clipboard**, together
with its soft/smooth edges, curves, materials and textures. Paste it into another
Forma window, even a separate instance with a different model open. The paste
lands at the same coordinates and the Move tool starts, so you can place it right away.
Materials with the same name and image are reused instead of duplicated. The clipboard
data uses the documented `.forma` JSON under the MIME type `application/x-forma`,
so other programs can read and write it too.

### Trace Image

**Tools → Trace Image…** (also in the tool set and the right-click menu) turns the
picture on the selected faces into outline geometry. It works on any face that shows
an image, typically one made by dropping an image into the scene.

* **Alpha cutout**: outlines the opaque parts of an image with a transparent
  background (logos, sprites, cut-out PNGs). Chosen by default when the image has
  transparency.
* **Dark shapes**: outlines black-on-white artwork (scanned drawings, stencils,
  text). **Light shapes** does the opposite.
* **Threshold** sets where the edge is (50 % = halfway between background and shape).
  **Smoothing** sets how far the outline may stray from the image, in pixels; larger
  values give fewer, straighter edges. **Ignore specks below** drops dust and noise.
* **Remove the background** cuts the shape out, leaving only faces inside the outline
  (holes such as the inside of an "O" stay open). Untick it to keep the whole face and
  just split it along the outline.

The preview updates live as you change the settings; OK keeps it as one undo step.
Outlines are traced with sub-pixel precision and simplified, and sharp corners are
restored, so rectangular artwork stays rectangular. The pieces keep the image as their
texture and can be push/pulled into solid letters, logos or stencils. Only one copy of
the image is traced, so on a tiled texture fit the image to the face first.

### File formats

* **`.scena` and `.forma` (native)** are documented in [FORMATS.md](docs/FORMATS.md). Meshes
  are binary since 0.5.3; older files (JSON) still open, and become binary when saved. The body
  stores vertices, edges (soft/smooth/hidden/curve flags), n-gon faces with holes,
  per-side materials (with PBR maps and shader code) and planar UV mappings, guides,
  lights and cameras, view camera and style. Textures are embedded as their original PNG/JPEG bytes (base64).
* **OBJ + MTL** (export/import) keeps n-gon faces; only faces with holes are
  triangulated, because OBJ cannot express holes. Loose edges are written as `l`.
  Y-up on disk.
* **glTF 2.0** (export) produces a single self-contained `.gltf`, Y-up, with PBR
  materials, their maps and textures, lights (`KHR_lights_punctual`) and cameras.
* **3D printing** (File → Export → 3D Printing), all in the model's unit by
  default (another can be picked when exporting), solids welded so slicers see them
  closed:
  * **3MF** and **AMF** store the unit in the file, and the materials' colours;
  * **STL** (binary or ASCII), **PLY** and **OFF** have no unit field: the numbers are
    in the chosen unit and the header/comment says which.
  * The same formats **import** (File → Import → 3D Printing, or File → Open): 3MF
    and AMF (also zipped AMF) in their own unit, with 3MF components, transforms and
    colours; STL/PLY/OFF written by Forma in theirs, others in the unit you pick
    (millimeters by default). Each file becomes a component named after it, its
    triangles welded and flat ones joined back into n-gons, colours as materials.

**To get FBX:** export OBJ or glTF, then convert with Blender (File → Import, then
File → Export → FBX) or with assimp (`assimp export model.gltf model.fbx`).

### Code layout

```
../Animus   the engine Forma shares with Spatia (no Qt; github.com/Dev1lroot/Animus):
  src/core    Math, Mesh (B-rep kernel + face inference), Triangulate, Units, Document (undo),
              FollowMe (profile sweeps), RoundCorners (fillets), ImageTrace (image outlines),
              Terrain (sculpting brushes), Solids (boolean solid tools),
              Effects (noise, blur, decimate, remesh), Walker (Game Mode walking), Physics (Game Mode bodies)
  src/physics PhysicsEngine (on Jolt Physics)
src/io      NativeFormat, ObjIO, GltfExport, StlExport, PrintExport (3MF/AMF/STL/PLY/OFF), ImageUtil
src/render  Camera, Renderer (GL 3.3: faces, geometry-shader wide/dashed lines, sky/ground)
src/app     Viewport, Inference, tools (Draw/Modify/Camera/Terrain/Solid), Panels, Properties, Animator (timeline), MainWindow, Icons, Theme (dark UI, duotone icons, Settings),
            EffectsUi (Effects menu and dialog), GameMode (placement tool and game window)
tests       I/O, API and plugin tests (the kernel's are Animus')
```
