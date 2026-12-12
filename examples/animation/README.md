# Animation examples

Open one, then **Window → Animator** and press play (or drag the red playhead). Right-click a span (the coloured bar
between two keyframes) for its **Transition** and **Easing**.

| Model | Shows |
|---|---|
| `turntable.scena` | A platter turned **720°** by hand (two whole turns) between frames 1 and 97, played at an even speed. Its pose is the same at both ends, so only the kept turns move it: a *Precise* tween. A camera layer moves in at the same time (Ease In and Out). |
| `door-swing.scena` | A door turned 110° on its hinge. The door's origin is in its middle, not on the hinge, and the hinge stays put all the way. It opens slowing down (Ease Out), holds (no tween, grey), shuts (Ease In and Out). A lamp layer fades in once it is open and out before it shuts. |
| `precise-vs-smooth.scena` | Two cranes, each arm turned **270°** about its post. Left: *Precise*, it turns 270° about the post as it was turned. Right: *Smooth*, it goes the short way (90° back) and its middle slides on a straight line, so it leaves its post. |
| `easing.scena` | Four blocks sliding 6 m and back: Linear, Ease In, Ease Out, Ease In and Out. |

## Transitions

A keyframe made after turning a component with the **Rotate** tool (or the API's `instance.transform` with
`rotate`) keeps that turn: the axis, the point it turned about, and the **whole angle**, a full turn or more
included. Several turns before one keyframe are all kept, in order. Turning again where a keyframe already is adds
to it, and a keyframe put between two takes its share of the next one's turn.

- **Precise** (new keyframes; teal spans): the kept turns are made again exactly, each about its own point, as
  far through as the tween is. What else changed (a move) is blended in as Smooth does. With no turns kept (a
  keyframe set by typing a position, say) it is the same as Smooth.
- **Smooth** (blue spans): the position and the rotation are blended separately, the rotation the shortest
  way. Keyframes from files made before 0.5.0 are Smooth, so they play as they did.

**Easing** (Linear, Ease In, Ease Out, Ease In and Out) changes the pace along the tween, not its path.

The same through the API (`timeline.layer`, `timeline.key`, `timeline.span`, `timeline.pose`: see
[API.md](../../API.md#animator-timeline)):

```js
// forma.* in script.eval, or the same calls over the local API
var i = forma.component.make({faces: forma.mesh.get({}).faces.map(function (f) { return f.id; }), name: "Door"});
var layer = forma.timeline.layer({instance: i, name: "Door"});
forma.instance.transform({id: i, rotate: {axis: [0, 0, 1], angle: 270, origin: [0, 0, 0]}});
forma.timeline.key({layer: layer, frame: 49, easing: "inOut"});
forma.timeline.pose({frame: 25});   // half way: 135 degrees round
```
