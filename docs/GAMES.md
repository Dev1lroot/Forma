# Making games

**Build → Game Creator Companion…** opens a program of its own, `forma-game-creator`, that packs levels made in Forma and a
HUD written in HTML, CSS and JavaScript into a game: one `.exe` for Windows and one `.AppImage` for Linux, each with everything
inside. Either system makes both; no compiler or other tool is needed.

1. **New Game** makes a folder: `my-game.formagame` (the project, JSON), `ui/` (a HUD to start from), `sounds/`, `levels/`.
2. **Add** levels: `.scena` and `.forma` files, wherever they are. They stay Forma's: *Edit in Forma* opens one, and the next Play or
   Build takes it as it is saved. Opened from Forma, the Companion offers the model that is open there.
3. **Play** (F5) tries the game out. Script errors show on the screen, and everything printed shows under the project.
4. **Build Game** writes the files.

In the level, the player starts at the first **spawn point** (Draw → Spawn Point), facing its target; without one, in the middle.
Doors, buttons, triggers, physics and scripts do what they do in Forma's Game Mode. Keys: W A S D to walk (Shift runs, Space jumps), the mouse or the arrows to look, E or
the left mouse button to use, Escape for the menu, F11 for the whole screen.

## The HUD

Any page: `ui/index.html` with its own scripts, styles, pictures and `@font-face` fonts. Raccoon draws it over the game; where the
page paints nothing the world shows. It can load only the game's own files, by relative path. While playing, the mouse and the keys are the game's; with the menu
open (`game.menu(true)`) the game is paused and they are the page's.

| In the page | |
|---|---|
| `game.send(name, data)` | tells the entities' scripts |
| `game.on(name, fn)` | hears them, and the events below; gives back a function that stops it |
| `game.set(key, value)`, `game.get(key, otherwise)` | values shared with the scripts, kept between plays |
| `game.watch(key, fn)` | `fn(value)` now and whenever it changes |
| `game.menu(on)`, `game.paused` | the menu: paused, the mouse free |
| `game.mouse(free)` | frees the mouse without pausing |
| `game.start(level)`, `game.restart()`, `game.quit()` | |
| `game.level`, `game.levels`, `game.loading`, `game.name`, `game.version` | `levels`: `[{name, title}]` |
| `game.player` | `{x, y, z, yaw, pitch, speed, grounded}`, ten times a second |
| `game.aim` | what the player can use: `{name, classname}` or `null` |
| `game.sound(name, {gain, pitch, loop})`, `game.stopSounds()`, `game.volume(0…1)` | |
| `game.quality("low" \| "medium" \| "high")`, `game.sensitivity(n)`, `game.fullscreen(on)` | kept between plays |

Events: `player`, `aim`, `paused`, `loading`, `level`, `key` and `keyup` (a code: `"KeyF"`), `mousedown`, `mouseup`, `wheel`,
`fell` (out of the world, and put back), `escape`. A page that listens to `escape` decides what it does; else Escape opens
the menu, and Escape again quits.

## The entities' side

The same names in an entity's script:

```js
on("use", () => {
    const coins = (game.get("coins") || 0) + 1;
    game.set("coins", coins);                 // page: game.watch("coins", n => …)
    self.sound("coin");                       // sounds/coin.wav, .mp3 or .flac
    game.send("message", "A coin!");          // page: game.on("message", text => …)
    if (coins === 10) game.level("castle");
});
game.on("open the gate", () => self.play("open"));   // page: game.send("open the gate")
```

`game.level(name)`, `game.restart()` and `game.quit()` work there too. In Forma's own Game Mode there is no HUD, and all of these do
nothing.

## What is in the file

The game player (Animus, with OpenGL 3.3; Raccoon; under 10 MB on Linux, 30 MB on Windows) and a zip of the game at its end.
The zip is not encrypted: whoever has the game can take its levels, pages and sounds out, those of a password-protected scene too.
A level keeps what is needed to play it; bones, the Animator's timeline and guides are left out. Saves are kept under the game's `id` in
`~/.local/share/forma-games` or `%APPDATA%\FormaGames`; keep the `id` and players keep them.

An `.AppImage` made on Windows must be made executable on Linux (`chmod +x`): Windows keeps no such permission.

The `.exe` is not signed, so Windows may ask before it starts a downloaded one; signing it afterwards with `signtool` keeps it working
as long as the signature is under 250 KB.

**Licence.** The player is Forma, Animus and Raccoon, under the GNU AGPL 3 or later. A game carries that licence, the licences of the
libraries, and where the source is (`mygame --licenses` prints them). If you change the player itself, you must offer
your changes to those you give the game to. Your levels, pages and sounds are your own.

## From a script

```sh
forma-game-creator --create FOLDER "My Game"
forma-game-creator --build my-game.formagame --windows MyGame.exe --linux MyGame.AppImage
```

A game takes `--script FILE` to be played by itself, for tests (`player/src/main.cpp` says what it understands;
`player/tests/play.sh` is one).

## Building the player

`tools/build-players.sh` builds it for both systems from `player/`, with Animus and Raccoon beside Forma, into
`build/share/Forma/players`; `./build.sh players` does it with the rest. Without it the Companion opens but cannot Play or Build.
Linux needs glibc 2.31 or later when it is built with zig.
