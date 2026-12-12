// The example world's own script. Spatia's host runs it beside the level's entities (world.json "scripts").
// It has on, find, after, every, cancel, log and game.time; every entity it finds has on, tween, play ...
var opened = 0;
on("start", function () {
    log("Example world: press the red button by the door. The lift's buttons call it; the windmill turns by itself.");
});
// The door's button fires it: hear that too, and count.
find("door").forEach(function (door) {
    door.on("trigger", function () {
        opened++;
        log("the door has opened " + opened + (opened === 1 ? " time" : " times"));
        if (opened === 3) {
            log("... and the wall at the back sinks into the ground");
            find("secret").forEach(function (wall) { wall.tween(wall.states[1], { duration: 3, easing: "outBounce" }); });
        }
    });
});
every(60, function () { log("up for " + Math.round(game.time / 60) + " min"); });
