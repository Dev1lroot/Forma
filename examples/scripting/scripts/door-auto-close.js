// class: func_door
// Opens when triggered (by its button) or used, stays open a while, then closes by itself. Triggered again
// while it closes, it turns round from where it is and opens again.
var closed = self.states[0], open = self.states[1];
var openTime = 1.2, staysOpen = 3;
if (self.states.length < 2) { log(self.name, "needs two states: open the component and press F5 twice"); return; }

var timer = 0;
function openUp() {
    cancel(timer);
    self.tween(open, { duration: openTime, easing: "outCubic" }, function () {
        timer = after(staysOpen, function () {
            self.tween(closed, { duration: openTime, easing: "inOutQuad" });
        });
    });
}
on("trigger", openUp);
on("use", openUp);
