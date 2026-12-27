// The game's HUD. `game` is the game itself (Forma's docs/GAMES.md lists all it can do):
//   game.on("name", fn)      hears what an entity's script sends with game.send("name", data)
//   game.send("name", data)  the other way: a script hears it with game.on("name", fn)
//   game.set / game.get      values both sides share, kept between plays
const $ = id => document.getElementById(id);

$("title").textContent = game.name;
$("resume").onclick = () => game.menu(false);
$("restart").onclick = () => { game.restart(); game.menu(false); };
$("quit").onclick = () => game.quit();

const qualities = ["low", "medium", "high"];
let quality = game.get("quality", "high");
const showQuality = () => { $("quality").textContent = "Graphics: " + quality; };
$("quality").onclick = () => {
    quality = qualities[(qualities.indexOf(quality) + 1) % qualities.length];
    game.set("quality", quality);
    game.quality(quality);
    showQuality();
};
showQuality();

// Escape opens the menu and closes it.
const showMenu = on => { $("menu").hidden = !on; $("hud").hidden = on; };
game.on("escape", () => game.menu(!game.paused));
game.on("paused", showMenu);
showMenu(game.paused);

// What the player looks at and can use.
game.on("aim", aim => { $("hint").textContent = aim ? "E – use" : ""; });

$("loading").hidden = !!game.level;
game.on("loading", () => { $("loading").hidden = false; });
game.on("level", () => { $("loading").hidden = true; });

// In an entity's script: game.send("message", "The door is locked.")
let gone;
game.on("message", text => {
    $("message").textContent = text;
    clearTimeout(gone);
    gone = setTimeout(() => { $("message").textContent = ""; }, 4000);
});
