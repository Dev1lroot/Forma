// class: func_door
// A wall that nothing in the level opens: no button targets it and players can't use it. The world's own
// script (spatia/world/scripts/world.js) moves it, once the door has been opened three times.
on("use", function () { log("the wall does not move"); });
