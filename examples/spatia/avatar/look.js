// An avatar script (avatar.json "scripts"): run on every player's machine, sandboxed, each frame.
// Standing still, the avatar looks slowly from side to side; walking, it looks ahead. The head bone runs
// up (+Y along the bone), so turning about its own Y turns the head left and right.
var idle = 0;
function update() {
    var still = avatar.speed < 0.1 ? 1 : 0;
    idle += (still - idle) * Math.min(1, avatar.dt * 2); // in and out of it gently
    avatar.turn("head", 0, 1, 0, idle * Math.sin(avatar.time * 0.7) * 25);
}
