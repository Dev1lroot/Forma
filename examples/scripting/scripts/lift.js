// class: func_actor
// A lift between two floors. Its call buttons (press-button.js) fire it with their names: "call_low" or
// "call_high". It goes to that floor; called while it travels, it goes there next. Left at the top, it
// comes back down by itself after a while.
var low = "low", high = "high";
var travel = 3.0;     // seconds from floor to floor
var waitAtTop = 6.0;  // then back down

var next = null, timer = 0;
function goTo(floor) {
    if (self.moving) { next = floor; return; }
    if (self.state === floor) return;
    cancel(timer);
    self.tween(floor, { duration: travel, easing: "inOutCubic" }, arrived);
}
function arrived() {
    log("lift: at the " + (self.state === high ? "top" : "bottom"));
    var then = next;
    next = null;
    if (then && then !== self.state) return goTo(then);
    if (self.state === high) timer = after(waitAtTop, function () { goTo(low); });
}
on("trigger", function (from) {
    if (from === "call_high") goTo(high);
    else if (from === "call_low") goTo(low);
    else goTo(self.state === low ? high : low); // (fired by something else: the other floor)
});
