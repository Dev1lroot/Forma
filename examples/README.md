# Examples

Small models to open, play and take apart. Each folder has its own README.

| Folder | What is in it |
|---|---|
| [animation/](animation/README.md) | The Animator's timeline: a turntable making two whole turns, a door on its hinge with a lamp, *Precise* and *Smooth* tweens side by side, the four easings |
| [scripting/](scripting/README.md) | Entities and their JavaScript, for Game Mode (Ctrl+G) and Spatia: a door and its button, a lift with call buttons, a combination lock, a windmill |
| [spatia/](spatia/README.md) | For Spatia: a world (its level, entities and world script), an avatar with scripts, a prop with moving parts |

Open a `.scena` with File → Open (or drop it on the window).

## How they are made

The models are written by Forma's own kernel and file writer, `tools/make-examples.cpp`, so they are exactly what Forma
saves. The scripts are the `.js` files in these folders; the generator puts each into the models that use it, so a
script changed here goes into the models when they are made again:

```sh
cmake --build build --target forma-make-examples
build/forma-make-examples examples
```

The I/O tests (`build/forma_io_tests`) open every example, play the animations, run the scripted entities and
check every script and package manifest.
