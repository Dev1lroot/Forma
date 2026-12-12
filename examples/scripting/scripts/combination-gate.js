// class: func_door
// A gate that opens to a code. Its buttons ("red", "green" and "blue", each press-button.js) fire it with
// their names; the right three in a row open it for a while. A wrong one starts the code again.
var code = ["blue", "red", "green"];
var closed = self.states[0], open = self.states[1];

var entered = [];
on("trigger", function (button) {
    if (self.state === open || self.moving) return;
    entered.push(button);
    for (var k = 0; k < entered.length; ++k) {
        if (entered[k] !== code[k]) {
            log("gate: wrong, from the start");
            entered = button === code[0] ? [button] : []; // (that press may begin a new try)
            return;
        }
    }
    if (entered.length < code.length) return;
    log("gate: open");
    entered = [];
    self.tween(open, { duration: 2, easing: "inOutQuad" }, function () {
        after(5, function () { self.tween(closed, { duration: 2, easing: "inOutQuad" }); });
    });
});
