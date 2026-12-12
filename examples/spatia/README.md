# Spatia examples

Three folders, each ready for `spatia-pack` (Spatia's `docs/packaging.md`), or to open in Spatia Creator Companion:

```sh
spatia-pack world  examples/spatia/world   -o example.world
spatia-pack avatar examples/spatia/avatar  -o example.avatar
spatia-pack prop   examples/spatia/prop    -o musicbox.prop
```

## world/

`world.json` names the level and the world's script. The level (`level.scena`) has a door with its button, a lift
with a call button on each floor, a windmill, a spawn point and a lamp; behind the door a yard ends in a wall
(`secret`) that nothing in the level opens. The entities run their own scripts (the ones in
[../scripting/scripts](../scripting/scripts)); the host runs them, so every player sees the same world.

[scripts/world.js](world/scripts/world.js) is the **world script**: it runs beside the entities with `on`, `find`,
`after`, `every`, `cancel`, `log` and `game.time`, and listens to them with `entity.on(event, fn)`. It counts the
door's openings and, at the third, sinks the secret wall with `tween`.

## avatar/

Forma's default avatar (`avatar.forma`: bones `head`, `hand.L`, `hand.R`) with two **avatar scripts**: they run
on every player's machine, each frame calling `update()`, with the global `avatar`:

- [look.js](avatar/look.js): standing still, the avatar looks slowly from side to side (`avatar.turn`,
  `avatar.speed`, `avatar.dt`);
- [wave.js](avatar/wave.js): waves its right hand while its own param `wave` is up. `avatar.json` declares the
  param; a program sets it through Spatia's local API (`POST /api/v1/avatar/param`), a stream deck for one.

## prop/

A music box (`musicbox.scena`): its button (func_button) opens and closes the lid (func_door,
[lid-toggle.js](../scripting/scripts/lid-toggle.js)) on its hinge. `prop.json` gives its physics (it falls and can
be thrown) and its own script, [musicbox.js](prop/musicbox.js), which the host runs beside its entities, as a
world's.

These scripts are checked by Forma's tests (they compile, the entities do what they should). Spatia checks a
package again when it is packed and when it is loaded.
