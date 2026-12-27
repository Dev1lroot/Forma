// SPDX-License-Identifier: AGPL-3.0-or-later
// What entity scripts run on, in plain C++ so that Game Mode (EntityScript.cpp, on Qt's JavaScript) and the games the Game
// Creator Companion makes (player/, on QuickJS) run one and the same: the prelude, and the ready-made scripts.
// EntityScript.h says what a script sees.
#pragma once

namespace forma {

// The animator, in JavaScript: the part scripts talk to.
inline constexpr const char* kEntityPrelude = R"JS(
var __E = [], __timers = [], __time = 0, __nextTimer = 1;
// The game around the level. Its own values (set, get) are kept from level to level, and a game made with the Game Creator
// Companion keeps them on disk and shares them with its HUD; in Game Mode there is no HUD: what is sent goes nowhere.
var __heard = {}, __kept = {};
var game = {
    get time() { return __time; },
    send: function (name, data) { __tell("send", name, data); return this; },
    on: function (name, fn) { (__heard[name] = __heard[name] || []).push(fn); return this; },
    set: function (key, value) { __kept[key] = value; __tell("set", key, value); return this; },
    get: function (key, otherwise) { return __kept[key] === undefined ? otherwise : __kept[key]; },
    level: function (name) { __tell("level", name); },
    restart: function () { __tell("restart", ""); },
    quit: function () { __tell("quit", ""); }
};
function __tell(what, name, data) {
    if (__native.game) __native.game(what, String(name), data === undefined ? "null" : JSON.stringify(data));
}
// From the HUD: a message, or a value it set.
function __hear(what, name, json) {
    var data = JSON.parse(json);
    if (what === "set") __kept[name] = data;
    var h = __heard[what === "set" ? "set:" + name : name];
    if (h) h.slice().forEach(function (fn) { __guard(function () { fn(data); }); });
}
var __ease = {
    linear: function (t) { return t; },
    inQuad: function (t) { return t * t; },
    outQuad: function (t) { return t * (2 - t); },
    inOutQuad: function (t) { return t < 0.5 ? 2 * t * t : 1 - 2 * (1 - t) * (1 - t); },
    inCubic: function (t) { return t * t * t; },
    outCubic: function (t) { var u = 1 - t; return 1 - u * u * u; },
    inOutCubic: function (t) { var u = 1 - t; return t < 0.5 ? 4 * t * t * t : 1 - 4 * u * u * u; },
    outBack: function (t) { var u = t - 1; return 1 + 2.70158 * u * u * u + 1.70158 * u * u; },
    outBounce: function (t) {
        if (t < 1 / 2.75) return 7.5625 * t * t;
        if (t < 2 / 2.75) { t -= 1.5 / 2.75; return 7.5625 * t * t + 0.75; }
        if (t < 2.5 / 2.75) { t -= 2.25 / 2.75; return 7.5625 * t * t + 0.9375; }
        t -= 2.625 / 2.75; return 7.5625 * t * t + 0.984375;
    },
    outElastic: function (t) {
        if (t <= 0 || t >= 1) return t;
        return Math.pow(2, -10 * t) * Math.sin((t * 10 - 0.75) * 2 * Math.PI / 3) + 1;
    }
};
function __Entity(i, info) {
    this._i = i;
    this.name = info.name;
    this.classname = info.classname;
    this.targets = info.targets;
    this.target = info.targets.length ? info.targets[0].name : "";
    this.states = info.states;
    this.linked = info.linked;
    this.settings = info.settings;
    this.state = info.start;
    this._h = {};
    this._a = null;
    this._seq = null;
}
__Entity.prototype = {
    get moving() { return this._a !== null || this._seq !== null; },
    _index: function (name) {
        var k = this.states.indexOf(name);
        if (k < 0) throw new Error(this.classname + " " + (this.name || "(unnamed)") + " has no state \"" + name + "\"; it has: " + this.states.join(", "));
        return k;
    },
    set: function (name) {
        var k = this._index(name);
        this._a = null;
        this._seq = null;
        this.state = name;
        __native.setPose(this._i, k, k, 0);
        return this;
    },
    tween: function (to, opts, done) {
        this._seq = null;
        this._tween(to, opts, done);
        return this;
    },
    _tween: function (to, opts, done) {
        if (typeof opts === "number") opts = { duration: opts };
        if (typeof opts === "function") { done = opts; opts = {}; }
        opts = opts || {};
        var b = this._index(to), dur = opts.duration === undefined ? 1 : opts.duration;
        var ease = __ease[opts.easing || "inOutQuad"];
        if (!ease) throw new Error("no easing called \"" + opts.easing + "\"");
        var cur = this._a, t = 0, a;
        if (opts.from !== undefined) a = this._index(opts.from);
        else if (cur && cur.a === b && cur.dur > 0) {
            // Going back mid-way: from where it is now.
            a = cur.b;
            t = (1 - cur.t / cur.dur) * dur;
        } else a = this._index(this.state);
        this._a = { a: a, b: b, t: t, dur: dur, ease: ease, done: done, to: to };
        if (dur <= 0) this._step(0);
    },
    _step: function (dt) {
        var A = this._a;
        A.t += dt;
        if (A.t >= A.dur) {
            this._a = null;
            this.state = A.to;
            __native.setPose(this._i, A.b, A.b, 0);
            if (A.done) A.done.call(this);
        } else {
            __native.setPose(this._i, A.a, A.b, A.ease(A.t / A.dur));
        }
    },
    play: function (list, opts, done) {
        if (typeof opts === "number") opts = { duration: opts };
        if (typeof opts === "function") { done = opts; opts = {}; }
        opts = opts || {};
        for (var k = 0; k < list.length; ++k) this._index(list[k]);
        var self = this, n = 0;
        var seq = {};
        this._seq = seq;
        function next() {
            if (self._seq !== seq) return;
            if (n >= list.length) {
                if (opts.loop && list.length > 1) n = 0;
                else {
                    self._seq = null;
                    if (done) done.call(self);
                    return;
                }
            }
            self._tween(list[n++], opts, next);
        }
        next();
        return this;
    },
    find: function (name) {
        if (!name) return [];
        return __native.resolve(this._i, name).map(function (k) { return __E[k]; });
    },
    stop: function () { this._a = null; this._seq = null; return this; },
    get angle() { return __native.hingeAngle(this._i); },
    setAngle: function (degrees) { __native.setHingeAngle(this._i, Number(degrees) || 0); return this; },
    sound: function (name, opts) { return __native.sound(this._i, String(name), opts || {}); },
    stopSound: function (handle) { __native.stopSound(this._i, handle === undefined ? -1 : handle | 0); return this; },
    setting: function (key) { return __native.setting(this._i, String(key)); },
    setSetting: function (key, value) {
        var text = typeof value === "boolean" ? (value ? "1" : "0") : String(value);
        __native.setSetting(this._i, String(key), text);
        this.settings[key] = text;
        return this;
    },
    save: function (key, value) { __native.store(this._i, String(key), value === undefined ? "" : JSON.stringify(value)); return this; },
    load: function (key) {
        var text = __native.recall(this._i, String(key));
        if (text === "") return undefined;
        try { return JSON.parse(text); } catch (e) { return undefined; }
    },
    send: function (event, arg) {
        var h = this._h[event];
        if (h) for (var k = 0; k < h.length; ++k) h[k].call(this, arg);
        return this;
    },
    fire: function (arg) {
        var self = this;
        this.targets.forEach(function (t) {
            function go() { self.find(t.name).forEach(function (e) { e.send("trigger", arg); }); }
            if (t.delay > 0) after(t.delay, go);
            else go();
        });
        return this;
    }
};
function log() { __native.print(Array.prototype.join.call(arguments, " ")); }
function after(seconds, fn) {
    var id = __nextTimer++;
    __timers.push({ id: id, at: __time + seconds, fn: fn });
    return id;
}
function every(seconds, fn) {
    var id = __nextTimer++;
    __timers.push({ id: id, at: __time + seconds, fn: fn, repeat: Math.max(seconds, 0.001) });
    return id;
}
function cancel(id) { __timers = __timers.filter(function (t) { return t.id !== id; }); }
function __guard(fn) {
    try { fn(); } catch (e) { __native.error(String(e) + (e.lineNumber ? " (line " + e.lineNumber + ")" : "")); }
}
function __add(i, info) { __E[i] = new __Entity(i, info); }
function __load(i, body) {
    var self = __E[i];
    function on(event, fn) { (self._h[event] = self._h[event] || []).push(fn); }
    function find(name) { return self.find(name); }
    __guard(function () { body(self, on, after, every, cancel, find, log, game); });
}
function __event(i, event) { __guard(function () { __E[i].send(event); }); }
function __update(dt) {
    __time += dt;
    var due = __timers.filter(function (t) { return t.at <= __time; });
    due.forEach(function (t) {
        if (t.repeat) t.at += t.repeat;
        else cancel(t.id);
        __guard(t.fn);
    });
    __E.forEach(function (e) {
        __guard(function () {
            if (e._a) e._step(dt);
            if (e._h.tick) e.send("tick", dt);
        });
    });
}
)JS";

struct EntityScriptPreset {
    const char* name;
    const char* classname; // "" = any
    const char* code;
};
// The first of a class is what an entity of it without a script of its own runs.
inline constexpr EntityScriptPreset kEntityScriptPresets[] = {
    {"Door: open, close by itself", "func_door", R"JS(// Opens when pressed, walked into or triggered, and closes again.
var closed = self.states[0], open = self.states[1];
var openTime = 1.0, staysOpen = 3.0;
if (self.states.length < 2) { log(self.name, "needs two states: open the component and press F5 twice"); return; }

var timer = 0;
function openDoor() {
    cancel(timer);
    self.tween(open, { duration: openTime }, function () {
        timer = after(staysOpen, function () { self.tween(closed, { duration: openTime }); });
    });
}
on("use", openDoor);
on("touch", openDoor);
on("trigger", openDoor);
)JS"},
    {"Door: toggle", "func_door", R"JS(// Each press or trigger opens it or closes it; stays as it is left.
var closed = self.states[0], open = self.states[1];
var openTime = 1.0;
if (self.states.length < 2) { log(self.name, "needs two states: open the component and press F5 twice"); return; }

var isOpen = false;
function toggle() {
    isOpen = !isOpen;
    self.tween(isOpen ? open : closed, { duration: openTime });
}
on("use", toggle);
on("trigger", toggle);
)JS"},
    {"Button: press and return", "func_button", R"JS(// Goes in, fires its target, comes back out.
var up = self.states[0], down = self.states[1];
if (self.states.length < 2) { log(self.name, "needs two states: open the component and press F5 twice"); return; }

on("use", function () {
    if (self.moving) return;
    self.tween(down, { duration: 0.12 }, function () {
        self.fire();
        after(0.4, function () { self.tween(up, { duration: 0.2 }); });
    });
});
)JS"},
    {"Button: latching switch", "func_button", R"JS(// Stays in until pressed again; fires both ways.
var up = self.states[0], down = self.states[1];
if (self.states.length < 2) { log(self.name, "needs two states: open the component and press F5 twice"); return; }

var pressed = false;
on("use", function () {
    if (self.moving) return;
    pressed = !pressed;
    self.tween(pressed ? down : up, { duration: 0.15 }, function () { self.fire(pressed); });
});
)JS"},
    {"Actor: loop through states", "func_actor", R"JS(// Plays every state as a keyframe, forever, from the start.
var secondsPerState = 1.0;
on("start", function () {
    self.play(self.states, { duration: secondsPerState, easing: "linear", loop: true });
});
)JS"},
    {"Actor: back and forth", "func_actor", R"JS(// Between the first and the last state and back, with soft ends.
var first = self.states[0], last = self.states[self.states.length - 1];
on("start", function () {
    self.play([last, first], { duration: 2.0, easing: "inOutCubic", loop: true });
});
)JS"},
    {"Actor: play once when triggered", "func_actor", R"JS(// Runs through its states each time it is pressed or triggered.
function run() {
    if (self.moving) return;
    self.set(self.states[0]);
    self.play(self.states.slice(1), { duration: 1.0 });
}
on("use", run);
on("trigger", run);
)JS"},
    {"Sound: play when told", "func_audio", R"JS(// A sound source standing in the world. Its settings say which sound, how loud and how far it carries.
// "autoplay" starts it as the world starts; otherwise it waits to be triggered.
var playing = 0;

function play() {
    if (playing) self.stopSound(playing);
    playing = self.sound(self.settings.sound || "", {});
}
function stop() {
    self.stopSound(playing);
    playing = 0;
}
on("start", function () { if (self.settings.autoplay === "1") play(); });
on("trigger", play);
on("use", play);
on("play", play);
on("stop", stop);
)JS"},
    {"Trigger: fire what it targets", "func_trigger", R"JS(// A volume nobody can see or touch: it notices what comes in and fires its targets.
// Set "once" if it should only ever fire the first time.
on("enter", function () { self.fire(); });
on("leave", function () { /* self.fire() again, or send something else */ });
)JS"},
    {"Hinge: report where it is turned", "func_hinge", R"JS(// A part that turns on an axis: a dial, a valve wheel, a joystick, a robot arm's joint.
// Its settings say the axis, how far it travels, and who turns it.
on("turn", function () {
    log(self.name || self.classname, "at", self.angle.toFixed(1), "degrees");
});
on("detent", function () { self.sound("click", { gain: 0.4 }); });
on("endstop", function () { self.sound("thud", { gain: 0.3 }); });
)JS"},
    {"Hinge: a joystick that drives another hinge", "func_hinge", R"JS(// Push it over and what it targets keeps turning, the further over the faster. Let go (it is
// "sprung") and it comes back to the middle and the turning stops. The arm's own hinges are
// "driven: script", so nothing but this moves them.
var speed = 60;   // degrees a second at full deflection

on("tick", function (dt) {
    if (Math.abs(self.angle) < 0.5) return;
    var by = (self.angle / 45) * speed * dt;
    self.targets.forEach(function (t) {
        self.find(t.name).forEach(function (e) { e.setAngle(e.angle + by); });
    });
});
)JS"},
};

} // namespace forma
