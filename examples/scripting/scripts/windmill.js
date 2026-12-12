// class: func_actor
// A windmill. Its states are its sails a quarter turn on each ("0", "90", "180", "270"): going from one to
// the next, a moving part turns about one fixed axis, so the sails turn round the hub. Each quarter is
// started when the last one ends, so the speed can change on the way: the wind picks up and drops.
var quarter = 1.2; // seconds a quarter turn
var k = 0;
function next() {
    k = (k + 1) % self.states.length;
    self.tween(self.states[k], { duration: quarter, easing: "linear" }, next);
}
on("start", next);
every(8, function () {
    quarter = quarter > 0.8 ? 0.5 : 1.2;
    log("windmill: the wind " + (quarter < 1 ? "picks up" : "drops"));
});
