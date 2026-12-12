// The music box's own script (prop.json "scripts"): run by the host beside its entities, as a world's
// scripts are. Its button (press-button.js) opens and closes the lid (lid-toggle.js); here we count.
var opens = 0;
find("lid").forEach(function (lid) {
    lid.on("trigger", function () {
        opens++;
        if (opens % 2) log("the music box opens (" + Math.ceil(opens / 2) + ")");
    });
});
