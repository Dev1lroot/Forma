// class: func_button
// A push button: goes in, fires its targets with its own name (so a target can tell which button it was),
// then comes back out. Pressing it again while it moves does nothing.
var up = self.states[0], down = self.states[1];
if (self.states.length < 2) { log(self.name, "needs two states: open the component and press F5 twice"); return; }

on("use", function () {
    if (self.moving) return;
    self.tween(down, { duration: 0.1, easing: "outQuad" }, function () {
        self.fire(self.name);
        after(0.3, function () { self.tween(up, 0.2); });
    });
});
