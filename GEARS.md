# Gears in Forma

Forma makes real, standard gears that mesh with each other: involute spur gears
(straight or slanted), gear racks, bevel gears, worms and their wheels, and gear-driven
lead screws. You can make them without knowing gear engineering:
choose a tooth size and how big the gear should be, and the program works out the
rest and places gears already meshing. The engineering settings (module, number of
teeth, pressure angle, backlash) are one click away when you need them.

* [The one rule: same tooth size](#the-one-rule-same-tooth-size)
* [The easy way: make gears from parts you drew](#the-easy-way-make-gears-from-parts-you-drew)
  * [What each part becomes: gears, worms, lead screws](#what-each-part-becomes-gears-worms-lead-screws)
* [Quick start](#quick-start)
* [Junctions](#junctions)
  * [Parallel shafts: two spur gears](#parallel-shafts-two-spur-gears)
  * [Gear trains](#gear-trains)
  * [Turning into sliding: rack and pinion](#turning-into-sliding-rack-and-pinion)
  * [Shafts at right angles: bevel gears](#shafts-at-right-angles-bevel-gears)
  * [Combining them: a drivetrain](#combining-them-a-drivetrain)
* [Sizing by eye](#sizing-by-eye)
* [Gears from your own shapes: Gear Notches](#gears-from-your-own-shapes-gear-notches)
* [For engineers](#for-engineers)
* [Tips for 3D printing](#tips-for-3d-printing)
* [Limits](#limits)

The animations below were rendered by Forma itself (`GS_SHOTS=gears
tools/readme-media.sh`), with every gear turning at its true ratio.

## The one rule: same tooth size

**Gears mesh when their teeth are the same size.** The tooth size is called the
**module** (in millimetres). A gear of module 1 with 20 teeth is 20 mm across where
it touches other gears (its *pitch diameter*), and its teeth are π × 1 = 3.14 mm
apart. A module 1 gear with 40 teeth is 40 mm across and has the same teeth.
So every module 1 gear meshes with every other module 1 gear and rack, whatever
their size. The tooth flanks must also lean the same way (the **pressure angle**,
almost always 20°).

That is all Forma needs from you. Pick a module once for a project (1 mm is
a good size for small 3D-printed mechanisms, 1.5–2 mm for sturdier ones), and only
change sizes.

## The easy way: make gears from parts you drew

![A disc turning two rods](docs/media/gears_adapt_turn.gif)

You don't have to know gears to make them. Draw the round parts where you want them, select them, and Forma
turns them into gears that mesh. Here a 25 mm disc turns two 7 mm rods beside it, for example two lead
screws driven together by one motor.

**1. Draw the parts.** Make each one a plain round part: draw a circle and push/pull it into a disc or a
rod. A hole through the middle is fine. Make each part a **component** (select it, right-click → **Make
Component…**). Put them where they belong: **on parallel axes, their sides touching**. They don't have to be exact.
Parts up to about a third of the smaller one's radius off still count as touching, and are moved to the
exact distance.

| | |
|---|---|
| ![The parts as drawn](docs/media/gears_adapt_1_parts.png) | ![Selected](docs/media/gears_adapt_2_selected.png) |
| As drawn: a disc between two rods. | **2. Select them all** (click, Shift+click, or drag a box). |

**3. Draw → Mechanical → Make Gears from Selected…** (also on the right-click menu of selected
components).

![The dialog, the gears shown in the model](docs/media/gears_adapt_3_dialog.png)

**4. Choose the tooth size** from the list, and that's all. The gears appear in the model as you choose:

* **Tooth size:** the sizes marked **fits where they are** make every pair mesh with nothing moved.
  The others move parts a little, never more than the list says. *(suggested)* marks the size Forma would
  pick: the largest that fits and still gives every gear at least 12 teeth.
* **Tooth depth:** 100 % is the standard tooth. Shallower teeth (70–80 %) are stronger and print more
  easily; they hold a little less firmly. Gears that mesh share the depth.
* **Becomes:** what each part turns into, *Automatic* unless you choose: a gear, a worm, a worm wheel,
  a lead screw, or left as it is. See [What each part becomes](#what-each-part-becomes-gears-worms-lead-screws).
* **Teeth slant:** straight teeth, or slanted (helical) ones on gears side by side.
* **Teeth all along each part:** off, a long part such as a rod gets teeth **only where it meets
  another gear**, and stays round elsewhere. That suits a shaft. On, the whole part is toothed (a
  pinion rod). A lead screw is threaded wherever it has no teeth.
* **Try it, turn:** drag it to turn the gears in the view, each at its true speed, and watch them roll
  on each other. Nothing stays turned.
* The list under it tells, for each part: its teeth, its size, and how fast it turns compared with the
  part that stays put. Notes in orange say what to know: a part that moves, a part that touches nothing
  (left as it is), a small gear with weak teeth.

**5. Make Gears.** It is one undo step.

![The result, close up](docs/media/gears_adapt_5_result.png)

What happens to each part:

* **It keeps its size.** Its outside becomes the *pitch circle*, where gears roll on each other. It is
  rounded to whole teeth: teeth stand out by one tooth size and go in by 1.25. The disc above became a
  50-tooth gear of 0.5 mm teeth, 25 mm across, and each rod a 14-tooth gear, 7 mm across.
* **One part stays put**, the one with the most teeth. The others move straight towards or away from it,
  if they need to, and turn about their own axis so every tooth sits in a gap.
* **The hole stays**, and so do its colours and its name. Copies of a component change together. Parts
  you didn't select that use the same component get the teeth too, as the notes say. Use **Make
  Unique** first to keep them plain.
* **It remembers its teeth.** Spur Gear… and Gear Rack… can be **fitted** to it later, and they mesh.
* **Speeds** follow the teeth: the rods turn 50 / 14 = 3.57 times as fast as the disc, the other way.
  (`speed` from a script is about each part's own axis.)

Parts that can't become gears are left alone, and the dialog says why. A part that isn't a plain
cylinder or tube (it has bevels, steps or other parts inside it) is one. So is a part touching nothing,
or on an axis at an angle to the others other than a right angle (at a right angle, a rod across a disc's
rim becomes a worm; for two gears whose axes meet, use Bevel Gear…).

**Choosing a tooth size for printing.** Small parts get few teeth when the teeth are big. A 7 mm rod has 7
teeth of 1 mm, but 14 of 0.5 mm. Under 17 teeth they get thin at the root, which is fine for light loads.
On an FDM printer, 0.8–1 mm teeth print cleanly. Smaller ones need a fine nozzle or a resin printer, or
bigger parts. Set the **depth** to 80 % and give 0.1–0.2 mm of **backlash** (engineering settings) so
printed gears don't bind.

### What each part becomes: gears, worms, lead screws

![A worm turning its wheel](docs/media/gears_roles_worm_turn.gif) ![A gear turning a lead screw, the carriage climbing](docs/media/gears_roles_lead_turn.gif)

The dialog lists every selected part with a **Becomes** choice, and says next to it what the part turns into.
**Automatic** suits most: parts side by side become gears; a rod lying across a disc's rim, at right angles,
becomes a **worm** and the disc its **wheel**. Pick a role yourself when Automatic isn't what you mean:

| Becomes | What it is | Use it for |
|---|---|---|
| **Automatic** | A gear; at right angles, the slimmer part is the worm and the other its wheel | Almost everything |
| **Gear** | Teeth where it meets other gears (a worm wheel where a worm meets it) | |
| **Worm (threaded rod)** | A thread that turns a wheel at right angles to it: **one turn of the worm, one tooth of the wheel** | A big slow-down in one step: a joint of a robot arm, a winch, a turntable |
| **Worm wheel** | The wheel a worm turns, its teeth slanted to sit in the worm's thread | |
| **Lead screw (actuator rod)** | A trapezoidal thread all along, gear teeth where gears meet it | Turning into moving: a nut or carriage on it travels along as it turns |
| **Leave as it is** | Not changed | A part you selected only to keep the others company |

**A worm and its wheel.** Draw the wheel as a disc and the worm as a rod lying across the disc's rim, its
side on the rim, at right angles. Select both, and Make Gears from Selected: nothing else to choose.

| | | |
|---|---|---|
| ![The parts](docs/media/gears_roles_1_worm_parts.png) | ![The dialog](docs/media/gears_roles_2_worm_dialog.png) | ![The worm and its wheel](docs/media/gears_roles_3_worm.png) |
| A 30 mm disc, a 10 mm rod across its rim. | The dialog: *Automatic* made the rod the worm. | 0.8 mm teeth: a 38-tooth wheel, a worm of 2.51 mm pitch. |

* The wheel turns **once every *teeth ÷ starts* turns** of the worm: 38 here. More starts (engineering
  settings) turn it faster.
* The suggested tooth size keeps the worm at least 8 tooth sizes across, so its thread isn't too deep
  for it.
* A single-start worm with a thread slant under 5° **holds the wheel still when stopped**: the wheel
  can't turn the worm back. The notes say when yours does. That is why robot arms and lifts use worms.
* The worm is threaded wherever the wheel's teeth reach (and a pitch more), and stays round elsewhere,
  unless *Teeth all along each part* is on. Its thread is the rack of the gear teeth wound round the rod:
  2.25 tooth sizes deep, 20° flanks, π × tooth size apart, the rod's side at its middle.
* The wheel's teeth slant as the worm's thread does, the same hand. It is a slanted gear, not a throated
  worm wheel. It touches the worm at a point rather than along a line: fine for printed parts and light
  loads.

**A gear turning a lead screw.** Draw the rod beside the gear, as for any two gears, and set the rod to
**Lead screw (actuator rod)**. It gets gear teeth where the gear meets it, and a **trapezoidal thread
everywhere else** (30°, ISO 2904): Tr 8×1.5 on an 8 mm rod, Tr 10×2, Tr 12×3… on bigger ones. Thread a
nut or a carriage to match with the Screw Thread tool: select the inside of its hole, the Trapezoid
profile, the same pitch, *Carve into it*. A rod selected on its own can be made a lead screw too.

| | |
|---|---|
| ![The dialog, the rod set to Lead screw](docs/media/gears_roles_4_leadscrew_dialog.png) | ![The gear and the lead screw](docs/media/gears_roles_5_leadscrew.png) |
| The rod set to *Lead screw*, the teeth slanted 20°. | 0.5 mm teeth: a 48-tooth gear, a 16-tooth band on a Tr 8×1.5 lead screw. |

* A nut on it travels **one lead per turn**: the pitch × the starts (engineering settings). The notes
  say how far. Here the rod turns 3 times per turn of the gear, so the carriage climbs 4.5 mm per turn of
  the gear.
* The disc and the two rods at the top of this section are two lead screws driven together: set both
  rods to *Lead screw*. A 7 mm rod gets Tr 7×1.5.

**Slanted (helical) teeth.** *Teeth slant* gives gears side by side slanted teeth: quieter, smoother and
stronger than straight ones, as each tooth comes into mesh gradually. Neighbours slant opposite ways, a
right-hand gear against a left-hand one, and Forma does that for you. 15° to 30° is usual. Slanted teeth
push each gear along its shaft as they turn, so hold the gears there. Three gears in a ring can't all
have slanted teeth: the notes say so. A worm wheel always slants as its worm, whatever this says.

### Engineering settings

![The engineering settings](docs/media/gears_adapt_4_engineering.png)

Tick **Engineering settings** for everything else:

* **Module:** any tooth size, standard or not (the list then shows *Other*).
* **Pressure angle** (20° standard, 14.5°, 25°) and **backlash**, taken off each tooth at the pitch circle.
* **Flank pieces:** how smooth each involute flank is.
* **Touching within:** how far apart (or into each other) two parts' sides may be, as a share of the
  smaller radius, and still count as touching.
* **Worm starts:** threads side by side on a worm (1–8). The wheel turns that many teeth per turn.
* **Lead screw pitch** (*ISO 2904 for its size* unless set) and **lead screw starts**: the lead is
  their product. A 3D printer's Tr 8×8 is 4 starts of 2 mm.
* **Left-hand threads:** worms and lead screws threaded the other way (the worm wheel's teeth follow).

The teeth are true involutes, the same as Spur Gear… makes. A tooth depth under 100 % scales the addendum
(1 m) and the dedendum (1.25 m) together, as for stub teeth. Teeth that are only on part of a long part go
one tooth size past the gear it meets at each end.

### From a script

The same in the Script Console (**Collaborate → Script Console**) or with `forma-api eval gears.js`
(lengths in metres):

```js
// A 25 mm disc and two 7 mm rods beside it, standing up (axes along Z), sides touching
const cog = forma.primitive.add({kind: "cylinder", radius: 0.0125, height: 0.005, segments: 48, component: "Cog",
                                 translate: [0, 0.2, 0]});
const rodL = forma.primitive.add({kind: "cylinder", radius: 0.0035, height: 0.052, component: "Rod",
                                  translate: [-0.016, 0.2, -0.0235]});
const rodR = forma.primitive.add({kind: "cylinder", radius: 0.0035, height: 0.052, component: "Rod",
                                  translate: [0.016, 0.2, -0.0235]});
const parts = [cog, rodL, rodR];
const plan = forma.gear.plan({instances: parts});
log("tooth sizes that fit as placed:", plan.fitting);
const made = forma.gear.fromParts({instances: parts, module: 0.0005});
for (const p of made.parts) log(p.name, p.teeth, "teeth, speed", p.speed);
```

```
tooth sizes that fit as placed: [0.0005,0.0008,0.001]
Cog 50 teeth, speed 1
Rod 14 teeth, speed -3.5714285714285716
Rod 14 teeth, speed -3.5714285714285716
```

Or from Python, on what is selected in the running Forma:

```python
from forma_api import Forma
f = Forma()
parts = f.selection.get()["instances"]
print(f.gear.plan(instances=parts)["fitting"])          # tooth sizes that fit as placed, metres
f.gear.fromParts(instances=parts, module=0.0008, depth=0.8, backlash=0.0001)
```

Roles, slanted teeth, a worm and a lead screw:

```js
// A 30 mm wheel standing up (axis Z) and a 10 mm rod lying across its rim (axis X, 20 mm from the wheel's centre)
const wheel = forma.primitive.add({kind: "cylinder", radius: 0.015, height: 0.006, segments: 48, component: "Wheel",
                                   translate: [0, 0.4, -0.003]});
const worm = forma.primitive.add({kind: "cylinder", radius: 0.005, height: 0.04, segments: 32, component: "Worm",
                                  rotate: {axis: [0, 1, 0], angle: 90}, translate: [-0.02, 0.42, 0]});
// A 24 mm gear and an 8 mm rod beside it, standing up: the rod is to drive a nut along it
const gear = forma.primitive.add({kind: "cylinder", radius: 0.012, height: 0.008, segments: 48, component: "Gear",
                                  translate: [0.1, 0.4, 0]});
const rod = forma.primitive.add({kind: "cylinder", radius: 0.004, height: 0.06, segments: 32, component: "Lead",
                                 translate: [0.084, 0.4, -0.02]});
const made = forma.gear.fromParts({instances: [wheel, worm, gear, rod], module: 0.001, helix: 20,
                                   roles: {[rod]: "leadscrew"}});
for (const p of made.parts) log(p.name, p.role, p.teeth, "teeth, speed", p.speed.toFixed(4));
for (const n of made.notes) log(n);
```

```
Wheel wheel 30 teeth, speed 1.0000
Worm worm 0 teeth, speed 30.0000
Gear gear 24 teeth, speed 1.0000
Lead leadscrew 8 teeth, speed -3.0000
The worm Worm turns Wheel once every 30 turns.
Lead is a lead screw (Tr 8×1.5): a nut on it travels 1.5 mm per turn.
Lead gets 8 teeth: under 17 they are thin at the root. Smaller teeth (more of them) are stronger.
```

`gear.plan` changes nothing and answers what `gear.fromParts` would do. Its answer has the tooth size it
picks (`module`, metres), the sizes that fit as placed (`fitting`) or at all (`possible`), and `notes`. For
each part it gives `role` (`gear`, `worm`, `wheel` or `leadscrew`), `teeth`, `pitchDiameter`, `speed`
(turns per turn of the part that stays put, about the part's own axis), `moved`, and `teethAlong`: where
along the part the teeth (`kind: "teeth"`, with their `helix`) and worm threads (`kind: "worm"`) go. Worms
and lead screws also give `starts`, `pitch` and `lead` (metres), a worm its `leadAngle`. `gear.fromParts`
takes `instances` (else the selection), `roles` (`{id: "auto"|"gear"|"worm"|"wheel"|"leadscrew"|"leave"}`),
`module` (0: the suggested one), `depth`, `helix` (degrees), `wholeLength`, `wormStarts`, `leadPitch`,
`leadStarts`, `leftHand`, `pressureAngle`, `backlash`, `flankSteps` and `reach`. It does the same as the
dialog, as one undo step.

## Quick start

1. **Draw → Mechanical → Spur Gear…**. Leave **Choose by** on *Size*, pick a
   **Tooth size**, type a **Diameter** (across the tips) and a **Thickness**, then
   click **Place**. The gear follows the cursor; click to put it down.
2. Select that gear and open **Draw → Mechanical → Spur Gear…** again. **Fit to**
   now shows the selected gear and takes its tooth size, so you only choose the new
   gear's size. With **Place it next to the selected gear, meshing** ticked, the
   new gear is placed beside the first at the right distance, turned so its teeth
   sit in the first gear's gaps.
3. Do the same for a rack (**Gear Rack…**, it goes under the gear) or bevel gears
   (**Bevel Gear…**, for shafts at right angles).

The dialog always shows what you will get: the number of teeth, the real
diameters, how far apart the centres are, and how fast the new gear turns compared
with the one it fits. Every gear remembers its settings, so you can fit new gears
to it later, even after saving and reopening the model.

## Junctions

### Parallel shafts: two spur gears

![Two spur gears](docs/media/gears_spur_pair.gif)

The most common junction: two spur gears on parallel shafts. The small gear
(16 teeth) drives the large one (28 teeth). They turn in **opposite directions**,
and the large one turns **28 / 16 = 1.75 times slower**, with 1.75 times the
torque.

| | Small gear | Large gear |
|---|---|---|
| Module | 1 mm | 1 mm (fitted) |
| Teeth | 16 | 28 |
| Pitch diameter | 16 mm | 28 mm |
| Distance between the shafts | 22 mm = (16 + 28) / 2 | |

How to make it:
1. Spur Gear… → Size, tooth size 1, diameter 18 mm (16 teeth + 2 × module across
   the tips). Place.
2. Select it, Spur Gear… → diameter 30 mm → Place. It lands 22 mm away, meshing.

The speed ratio is always the ratio of the tooth counts, and the shaft distance is
always module × (teeth₁ + teeth₂) / 2. Drill your shaft holes that far apart and
the gears will mesh.

### Gear trains

![A gear train](docs/media/gears_train.gif)

A train passes motion through several gears. Here the red 12-tooth pinion drives
the blue 24-tooth gear, which drives two more: yellow (18 teeth) and green (30
teeth).

* Each pair turns in opposite directions, so yellow and green turn **the same way
  as the red pinion**. A gear between two others that only passes motion on is an
  *idler*: it reverses the direction, but its size does not change the overall ratio.
* The ratio from start to end is the first gear's teeth over the last gear's:
  red → green is 12 / 30, so green turns at 0.4 × the red pinion's speed; red →
  yellow is 12 / 18 ≈ 0.67 ×.

How to make it: place the first gear, then select each gear in turn and add the
next with **Fit to** + **Place it next to the selected gear, meshing**. New gears
go to the right of the selected one (+X in its own axes). To put one somewhere else
around it, rotate it about the selected gear's axis by a whole number of that
gear's teeth (360° / teeth per tooth), and it still meshes.

### Turning into sliding: rack and pinion

![Rack and pinion](docs/media/gears_rack.gif)

A **rack** is a straight gear. A spur gear turning on it (the *pinion*) moves it
along, or rolls along it. The rack moves **π × pitch diameter per turn** of the
pinion: here a 14-tooth pinion of module 1.5 (pitch diameter 21 mm) moves the rack
66 mm per turn. Racks are used in steering, linear slides, sliding gates and CNC
axes.

How to make it: select the pinion and open **Draw → Mechanical → Gear Rack…**. The
rack takes the pinion's tooth size. Choose its **Length** (rounded to whole teeth,
π × module apart), and **Place it under the selected gear, meshing** puts its
pitch line on the pinion's pitch circle. The other way round also works: select a
rack, add a Spur Gear fitted to it, and the gear is set on top of the rack.

### Shafts at right angles: bevel gears

![A 1:1 miter pair](docs/media/gears_bevel_miter.gif)
![A 2:1 bevel pair](docs/media/gears_bevel_reduction.gif)

**Bevel gears** turn the motion through 90°: the shafts cross at right angles, as
in a hand drill, a differential or a corner drive. Their teeth sit on a cone and
get smaller towards its tip. The tips of the two cones meet at the point where the
shafts would cross.

* **Miter pair (left, 20 + 20 teeth):** both cones are at 45°, so the teeth stand
  at 45° and the speed is unchanged (1:1). Only the direction turns.
* **Reduction pair (right, 15 + 30 teeth):** cones of 26.6° and 63.4°. The large gear
  turns at half the speed. The cone angle is atan(teeth / mate's teeth).

Unlike spur gears, **a bevel gear is made for one mate**: its cone depends on both
tooth counts. So the dialog asks for both sizes (*Diameter* and *Other gear's
diameter*, or both tooth counts) and by default places **both gears**, meshing, as
one component. Explode it to move the gears separately. To add the mate of a bevel
gear already in the model, select it and open Bevel Gear…: **Fit to** makes exactly
the gear it needs and puts it on the selected one.

**Tooth length** is the face width along the cone: *Auto* uses a third of the
cone's length, and it can be at most half.

### Combining them: a drivetrain

![A drivetrain](docs/media/gears_drivetrain.gif)

Gears on the same shaft turn together, so junctions chain. Here a motor pinion
(red, 12 teeth) drives a large spur gear (blue, 36 teeth): 3:1 slower. A bevel gear
(yellow) sits on the same shaft as the blue gear and drives its mate (green) at
1:1 on a horizontal shaft. The output turns at a third of the motor's speed, through
90°.

How to make it:
1. Place the pinion, then the 36-tooth gear fitted and placed next to it.
2. Place a bevel pair (Bevel Gear…, both sizes equal, *Place both gears*). Explode
   it, then move the first bevel gear onto the blue gear's axis, on top of it. Use
   the axis as the snapping point.
3. Group (Make Component) the blue gear and the bevel gear on its shaft, or keep
   them as separate parts on one shaft.

## Sizing by eye

![Sizing by eye](docs/media/gears_fit.gif)

With **Choose by: Size**, you type roughly how big a gear should be. Forma
rounds it to the nearest whole number of teeth of your tooth size: a gear can't
have 20.4 teeth. Because the tooth size stays the same, the gear meshes with the
others at every size. The dialog shows the size you actually get. In the animation
the right gear grows from 10 to 40 teeth and stays meshed with the 18-tooth gear
on the left; only the distance between the shafts changes.

* Spur gear **Diameter** is across the tips: teeth = diameter / module − 2.
* Rack **Length**: teeth = length / (π × module).
* Bevel **Diameter**: the pitch diameter at the large end, teeth = diameter / module.

## Gears from your own shapes: Gear Notches

![Gear Notches with a standard tooth size](docs/media/gears_notches.png)

**Effects → Shape → Gear Notches** puts teeth on anything selected: a circle, the
edges of a face, a line. Set **Spacing by** to *Standard tooth size (fits other
gears)* and it makes real gear teeth of a module:

* **A circle** is taken as the gear's pitch circle. With *Resize circles to whole
  teeth* it is resized to the nearest whole number of teeth and becomes exactly the
  same involute gear as Draw → Mechanical → Spur Gear. In the picture, a circle
  about 21 mm across became the green 21-tooth gear, and a 13-tooth Spur Gear of
  the same module meshes with it at 17 mm.
* **Straight edges** get rack teeth exactly π × module apart. The line is the pitch
  line: teeth stand 1 × module above it and gaps go 1.25 × module below. Whole
  teeth are centred on each straight side, so the corners stay where they are. The
  grey plate's top edge became a rack.

Then push/pull the face to the thickness you want. This is how to put a rack along
the edge of a part you already drew, or teeth on a round part of a bigger model.
Only the module, pressure angle and *Resize circles* show in this mode. The other
spacing modes (number of teeth, distance between teeth) still make decorative or
custom notches.

## For engineers

Switch **Choose by** to *Module and number of teeth (engineering)* to set
everything directly: module (any value, with the ISO 54 series offered), number of
teeth, pressure angle (20° standard; 14.5° and 25° offered), backlash and the
number of pieces per involute flank.

| Quantity | Spur gear | Rack | Bevel gear (large end) |
|---|---|---|---|
| Pitch diameter d | m · z | — | m · z |
| Tip (outside) diameter | m · (z + 2) | tips m above the pitch line | d + 2 m cos δ |
| Root diameter | m · (z − 2.5) | roots 1.25 m below | d − 2.5 m cos δ |
| Base diameter | d · cos α | — | — |
| Circular pitch | π · m | π · m | π · m |
| Centre distance (pair) | m · (z₁ + z₂) / 2 | pitch line at d/2 from the gear's centre | shafts at 90°, cone apexes together |
| Cone angle δ | — | — | atan(z / z_mate) |

* Profiles are true involutes from the base circle (with a radial flank below it
  when the root circle is smaller), on the ISO 53 basic rack: addendum 1 m,
  dedendum 1.25 m.
* **Backlash** is taken off each tooth's thickness at the pitch circle. Meshing
  gears are placed at the exact centre distance, so the backlash shows as a gap.
* **Undercut:** with fewer than 2 / sin² α teeth (17 at 20°), a hobbed gear would
  be undercut. The dialog warns, and the undercut is not modelled.
* **Helical (slanted) gears:** Spur Gear…'s *Teeth slant* (+ right hand, − left
  hand; fitting to a gear takes its slant, the other hand). The module and the
  tooth outline are those of the end face (transverse), so a helical gear is as big
  as a straight one of the same module and teeth, and meshes at the same centre
  distance. The pressure angle is across the teeth (normal): the end face's is
  atan(tan α / cos β). The teeth turn tan β / r per unit of length along the axis.
  The normal module is m · cos β.
* **Worms** (Make Gears from Selected): axial pitch π m, lead = starts × π m, lead
  angle γ = atan(starts · m / d) at the rod's diameter d, which is the worm's pitch
  diameter. Tip d + 2 m, root d − 2.5 m, flanks at the pressure angle in the axial
  section. Its wheel is a helical gear of helix γ, the worm's hand, with the
  pressure angle set so its end face matches the worm's axial section. Centre
  distance d / 2 + m · z / 2. Ratio z / starts.
* **Lead screws:** ISO 2904 trapezoidal profile (30°, depth half the pitch, crest
  at the rod's diameter), the pitch for the diameter from its table unless set.
* **Bevel gears** use Tredgold's approximation: on the back cone each tooth is the
  tooth of a virtual spur gear of z / cos δ teeth. Every tooth line runs to the
  cone apex, so teeth scale evenly from the large end to the small end. Module and
  diameters are given at the large end.
* Each gear keeps its parameters with its component (`formaGear` in the
  component's data in the .forma file), so **Fit to** works on saved models.
  Spur gears and racks from 0.3.2 are recognised from their names, with a 20°
  pressure angle assumed.

## Tips for 3D printing

* Add **backlash** of about 0.1–0.2 mm (engineering mode) so printed gears don't
  bind, or scale the shaft distance up slightly.
* Use at least module 1 for FDM printers, and at least 12–15 teeth to avoid weak,
  undercut teeth.
* **Flank pieces** sets how smooth the tooth curve is; 6–10 is plenty for printing.
* Bevel gears print best standing on their large end, as they are modelled.
* Export with File → Export → STL/3MF; see the main documentation.

## Limits

* Bevel gears are for shafts at exactly 90°. Spiral bevel, hypoid and crossed
  helical gears are not available yet, nor internal (ring) gears with involute
  teeth. Gear Notches on a hole makes internal teeth with straight (rack-shaped)
  flanks, which is fine for light duty only. Racks have straight teeth only.
* Worm drives come from Make Gears from Selected. The worm wheel is a slanted
  (helical) gear, not a throated one cut by a hob: it touches the worm at a point,
  so it suits printed parts and light loads. The worm is cylindrical.
* Meshing placement puts the new gear on one side (+X of the selected gear's own
  axes). Rotate it around the selected gear's axis by whole teeth to move it
  elsewhere.
* A gear that was scaled after placing is not offered for meshing placement: its
  teeth no longer match its recorded module.
* Make Gears from Selected makes spur and helical gears on parallel axes, worms and
  their wheels at right angles, and lead screws, from plain cylinders and tubes. It
  does not make bevel gears for parts at an angle, racks from flat parts, internal
  gears from a part inside a ring, or the thread inside a nut (use the Screw Thread
  tool on its hole). A loop of gears that can't all mesh (a
  closed ring of an odd number, say) is made, but the notes say which pair won't mesh.
