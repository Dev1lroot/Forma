// class: func_door
// A lid on a hinge: each trigger (its button) opens it or closes it, and it stays as it is left.
var closed = self.states[0], open = self.states[1];
var isOpen = false;
on("trigger", function () {
    isOpen = !isOpen;
    self.tween(isOpen ? open : closed, { duration: 0.8, easing: isOpen ? "outBack" : "inOutQuad" });
});
