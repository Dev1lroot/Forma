# Scripting examples

Entities are components given a class in **Properties** (func_door, func_button, func_actor) with **states**:
poses of their geometry, recorded by opening the component and pressing F5 for each. Their script (JavaScript,
Properties → Script) plays the states when they are used, walked into or triggered. Run them in **Game Mode**
(Ctrl+G, then click where to stand; E uses what you look at). The same scripts run in Spatia's worlds, on the host.

| Model | Entities and scripts |
|---|---|
| `door-and-button.scena` | `button` (func_button, [press-button.js](scripts/press-button.js)) targets `door` (func_door, [door-auto-close.js](scripts/door-auto-close.js)): pressed, the door swings open, waits 3 s and shuts; pressed while it shuts, it turns back. A door that a button targets takes no "use" from the player, only the button's trigger, as in Hammer. |
| `lift.scena` | `lift` (func_actor, [lift.js](scripts/lift.js)) between the ground and a platform 3 m up; `call_low` and `call_high` (press-button.js) fire it **with their names**, so it knows where to go. Called while it travels, it goes there next; left at the top, it comes down by itself. |
| `combination-lock.scena` | `red`, `green`, `blue` (press-button.js) fire `gate` (func_door, [combination-gate.js](scripts/combination-gate.js)): blue, red, green in a row opens it for 5 s; a wrong one starts again. |
| `windmill.scena` | `windmill` (func_actor, [windmill.js](scripts/windmill.js)): four states a quarter turn apart, each tween started when the last ends, so the wind can change its speed. |

[lid-toggle.js](scripts/lid-toggle.js) and [secret-wall.js](scripts/secret-wall.js) are used by the Spatia examples.

## What a script has

```js
self            // this entity: .name .states .state .moving .targets
self.tween("open", { duration: 1, easing: "outCubic" }, function () { /* arrived */ });
self.play(["a", "b", "c"], { duration: 0.5, loop: true });
self.fire(arg)  // "trigger" to every target (after its delay), with arg
on("use" | "touch" | "trigger" | "start" | "tick" | "anything sent", function (arg) { ... });
after(seconds, fn), every(seconds, fn), cancel(id), find("name"), log(...), game.time
```

Easings: linear, inQuad, outQuad, inOutQuad, inCubic, outCubic, inOutCubic, outBack, outBounce, outElastic. The
whole list is at the top of `src/io/EntityScript.h`. A `// class: func_door` first line marks which class a
script is for; save one into Forma's `scripts` asset folder and it is offered with the presets.

Between two states, a part that only moved turns about one fixed axis (a door on its hinge) rather than sliding
straight, so turning states (the windmill's) turn.
