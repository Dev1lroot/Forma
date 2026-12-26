// SPDX-License-Identifier: AGPL-3.0-or-later
#include "EntityScript.h"

#include "AssetLibrary.h"
#include "core/EntityClass.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJSEngine>
#include <QJSValueList>
#include <QRegularExpression>
#include <QSaveFile>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

namespace forma {

namespace {

// The animator, in JavaScript: the part scripts talk to.
const char* kPrelude = R"JS(
var __E = [], __timers = [], __time = 0, __nextTimer = 1;
var game = { get time() { return __time; } };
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

void setTargetsProperty(QJSEngine* engine, QJSValue& info, const std::vector<EntityTarget>& targets) {
    QJSValue list = engine->newArray((uint)targets.size());
    for (size_t k = 0; k < targets.size(); ++k) {
        QJSValue t = engine->newObject();
        t.setProperty(QStringLiteral("name"), QString::fromStdString(targets[k].name));
        t.setProperty(QStringLiteral("delay"), targets[k].delay);
        list.setProperty((quint32)k, t);
    }
    info.setProperty(QStringLiteral("targets"), list);
}

QString wrap(const QString& code) {
    // On one line with the script's first: messages count the script's own lines.
    return QStringLiteral("(function (self, on, after, every, cancel, find, log, game) {") + code + QStringLiteral("\n})");
}

// (the classes themselves are core/EntityClass.h's: this keeps the old array shape for what still asks for it)

std::vector<ScriptPreset> builtInPresets() {
    return {
        {QStringLiteral("Door: open, close by itself"), QStringLiteral("func_door"), QStringLiteral(R"JS(// Opens when pressed, walked into or triggered, and closes again.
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
)JS"), true, QString()},
        {QStringLiteral("Door: toggle"), QStringLiteral("func_door"), QStringLiteral(R"JS(// Each press or trigger opens it or closes it; stays as it is left.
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
)JS"), true, QString()},
        {QStringLiteral("Button: press and return"), QStringLiteral("func_button"), QStringLiteral(R"JS(// Goes in, fires its target, comes back out.
var up = self.states[0], down = self.states[1];
if (self.states.length < 2) { log(self.name, "needs two states: open the component and press F5 twice"); return; }

on("use", function () {
    if (self.moving) return;
    self.tween(down, { duration: 0.12 }, function () {
        self.fire();
        after(0.4, function () { self.tween(up, { duration: 0.2 }); });
    });
});
)JS"), true, QString()},
        {QStringLiteral("Button: latching switch"), QStringLiteral("func_button"), QStringLiteral(R"JS(// Stays in until pressed again; fires both ways.
var up = self.states[0], down = self.states[1];
if (self.states.length < 2) { log(self.name, "needs two states: open the component and press F5 twice"); return; }

var pressed = false;
on("use", function () {
    if (self.moving) return;
    pressed = !pressed;
    self.tween(pressed ? down : up, { duration: 0.15 }, function () { self.fire(pressed); });
});
)JS"), true, QString()},
        {QStringLiteral("Actor: loop through states"), QStringLiteral("func_actor"), QStringLiteral(R"JS(// Plays every state as a keyframe, forever, from the start.
var secondsPerState = 1.0;
on("start", function () {
    self.play(self.states, { duration: secondsPerState, easing: "linear", loop: true });
});
)JS"), true, QString()},
        {QStringLiteral("Actor: back and forth"), QStringLiteral("func_actor"), QStringLiteral(R"JS(// Between the first and the last state and back, with soft ends.
var first = self.states[0], last = self.states[self.states.length - 1];
on("start", function () {
    self.play([last, first], { duration: 2.0, easing: "inOutCubic", loop: true });
});
)JS"), true, QString()},
        {QStringLiteral("Actor: play once when triggered"), QStringLiteral("func_actor"), QStringLiteral(R"JS(// Runs through its states each time it is pressed or triggered.
function run() {
    if (self.moving) return;
    self.set(self.states[0]);
    self.play(self.states.slice(1), { duration: 1.0 });
}
on("use", run);
on("trigger", run);
)JS"), true, QString()},
        {QStringLiteral("Sound: play when told"), QStringLiteral("func_audio"), QStringLiteral(R"JS(// A sound source standing in the world. Its settings say which sound, how loud and how far it carries.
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
)JS"), true, QString()},
        {QStringLiteral("Trigger: fire what it targets"), QStringLiteral("func_trigger"), QStringLiteral(R"JS(// A volume nobody can see or touch: it notices what comes in and fires its targets.
// Set "once" if it should only ever fire the first time.
on("enter", function () { self.fire(); });
on("leave", function () { /* self.fire() again, or send something else */ });
)JS"), true, QString()},
        {QStringLiteral("Hinge: report where it is turned"), QStringLiteral("func_hinge"), QStringLiteral(R"JS(// A part that turns on an axis: a dial, a valve wheel, a joystick, a robot arm's joint.
// Its settings say the axis, how far it travels, and who turns it.
on("turn", function () {
    log(self.name || self.classname, "at", self.angle.toFixed(1), "degrees");
});
on("detent", function () { self.sound("click", { gain: 0.4 }); });
on("endstop", function () { self.sound("thud", { gain: 0.3 }); });
)JS"), true, QString()},
        {QStringLiteral("Hinge: a joystick that drives another hinge"), QStringLiteral("func_hinge"), QStringLiteral(R"JS(// Push it over and what it targets keeps turning, the further over the faster. Let go (it is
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
)JS"), true, QString()},
    };
}

} // namespace

const char* const* entityClasses(int* count) {
    // From the one table (core/EntityClass.h), kept alive here for callers that want plain strings.
    static const std::vector<std::string> names = [] {
        std::vector<std::string> v;
        for (const EntityClass& c : animus::entityClasses()) v.push_back(c.name);
        return v;
    }();
    static const std::vector<const char*> ptrs = [] {
        std::vector<const char*> v;
        for (const std::string& n : names) v.push_back(n.c_str());
        return v;
    }();
    *count = int(ptrs.size());
    return ptrs.data();
}

std::vector<ScriptPreset> scriptPresets() {
    std::vector<ScriptPreset> out = builtInPresets();
    const QDir dir(assetDir(QStringLiteral("scripts")));
    for (const QString& f : dir.entryList({QStringLiteral("*.js")}, QDir::Files, QDir::Name)) {
        QFile file(dir.filePath(f));
        if (!file.open(QIODevice::ReadOnly)) continue;
        ScriptPreset p;
        p.builtIn = false;
        p.path = file.fileName();
        p.name = QFileInfo(f).completeBaseName();
        p.code = QString::fromUtf8(file.readAll());
        // "// class: func_door" on the first line limits it to that class.
        const QRegularExpressionMatch m = QRegularExpression(QStringLiteral(R"(^//\s*class:\s*(\w+))")).match(p.code);
        if (m.hasMatch()) p.classname = m.captured(1);
        out.push_back(std::move(p));
    }
    return out;
}

QString saveScriptPreset(const QString& name, const QString& classname, const QString& code) {
    QString safe = name.trimmed();
    safe.replace(QRegularExpression(QStringLiteral(R"([/\\:*?"<>|\x00-\x1f])")), QStringLiteral("_"));
    while (safe.startsWith('.')) safe.remove(0, 1);
    if (safe.isEmpty()) return {};
    const QString path = QDir(assetDir(QStringLiteral("scripts"))).filePath(safe + QStringLiteral(".js"));
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return {};
    QString text = code;
    text.remove(QRegularExpression(QStringLiteral(R"(^//\s*class:[^\n]*\n)")));
    if (!classname.isEmpty()) text = QStringLiteral("// class: %1\n").arg(classname) + text;
    f.write(text.toUtf8());
    return f.commit() ? path : QString();
}

QString defaultScript(const std::string& classname) {
    const QString c = QString::fromStdString(classname);
    for (const ScriptPreset& p : builtInPresets())
        if (p.classname == c) return p.code;
    return {};
}

bool checkEntityScript(const QString& code, QString* error) {
    QJSEngine engine;
    const QJSValue v = engine.evaluate(wrap(code), QStringLiteral("script"));
    if (!v.isError()) return true;
    if (error) *error = QStringLiteral("Line %1: %2").arg(v.property(QStringLiteral("lineNumber")).toInt()).arg(v.toString());
    return false;
}

void ScriptBridge::setPose(int i, int a, int b, double t) { world_->setPose(i, a, b, t); }
QVariantList ScriptBridge::resolve(int from, const QString& name) {
    QVariantList out;
    for (int k : world_->resolve(from, name.toStdString())) out << k;
    return out;
}
void ScriptBridge::print(const QString& text) {
    std::printf("script: %s\n", qPrintable(text));
    std::fflush(stdout);
}
void ScriptBridge::error(const QString& text) { world_->addError(text); }

double ScriptBridge::hingeAngle(int i) { return world_->hingeAngle(i); }
void ScriptBridge::setHingeAngle(int i, double degrees) { world_->setHingeAngle(i, degrees); }

int ScriptBridge::sound(int i, const QString& name, const QJSValue& opts) {
    if (name.isEmpty()) {
        world_->addError(QStringLiteral("sound() needs the name of a sound"));
        return 0;
    }
    auto num = [&opts](const char* key, double fallback) {
        const QJSValue v = opts.property(QString::fromLatin1(key));
        return v.isNumber() ? v.toNumber() : fallback;
    };
    auto flag = [&opts](const char* key, bool fallback) {
        const QJSValue v = opts.property(QString::fromLatin1(key));
        return v.isBool() ? v.toBool() : fallback;
    };
    SoundRequest r;
    r.entity = i;
    r.name = name.toStdString();
    r.pos = world_->entityPosition(i);
    // "at": somewhere else entirely, in the world's own coordinates
    if (const QJSValue at = opts.property(QStringLiteral("at")); at.isArray() || at.isObject()) {
        if (at.property(QStringLiteral("length")).toInt() >= 3)
            r.pos = Vec3(at.property(0u).toNumber(), at.property(1u).toNumber(), at.property(2u).toNumber());
        else if (at.property(QStringLiteral("x")).isNumber())
            r.pos = Vec3(at.property(QStringLiteral("x")).toNumber(), at.property(QStringLiteral("y")).toNumber(),
                         at.property(QStringLiteral("z")).toNumber());
    }
    // What the entity itself says (a func_audio's gain, range, pitch) unless the call says otherwise.
    r.gain = std::clamp(num("gain", world_->settingNumber(i, "gain", 1)), 0.0, 4.0);
    r.pitch = std::clamp(num("pitch", world_->settingNumber(i, "pitch", 1)), 0.25, 4.0);
    r.range = std::max(0.1, num("range", world_->settingNumber(i, "range", 20)));
    r.loop = flag("loop", world_->settingFlag(i, "loop", false));
    r.spatial = flag("spatial", world_->settingFlag(i, "spatial", true));
    r.handle = world_->nextSoundHandle();
    world_->addSound(r);
    return int(r.handle);
}

void ScriptBridge::stopSound(int i, int handle) {
    SoundRequest r;
    r.entity = i;
    r.handle = handle > 0 ? uint32_t(handle) : 0;   // 0: every sound of this entity
    r.stop = true;
    world_->addSound(r);
}

QString ScriptBridge::setting(int i, const QString& key) {
    return QString::fromStdString(world_->setting(i, key.toStdString()));
}

void ScriptBridge::setSetting(int i, const QString& key, const QString& value) {
    world_->setSetting(i, key.toStdString(), value.toStdString());
}

void ScriptBridge::store(int i, const QString& key, const QString& json) {
    world_->store(i, key.toStdString(), json.toStdString());
}

QString ScriptBridge::recall(int i, const QString& key) {
    return QString::fromStdString(world_->recall(i, key.toStdString()));
}

// A script stuck in a loop must not freeze the game: it gets interrupted.
struct EntityWorld::Watchdog {
    QJSEngine* engine;
    std::atomic<bool> quit{false};
    std::atomic<int64_t> startedMs{0};
    std::thread thread;
    static int64_t now() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    explicit Watchdog(QJSEngine* e) : engine(e) {
        thread = std::thread([this] {
            while (!quit) {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                const int64_t s = startedMs;
                if (s != 0 && now() - s > 2000) engine->setInterrupted(true);
            }
        });
    }
    ~Watchdog() {
        quit = true;
        thread.join();
    }
    struct Scope {
        Watchdog& w;
        explicit Scope(Watchdog& d) : w(d) { w.startedMs = now(); }
        ~Scope() { w.startedMs = 0; }
    };
};

EntityWorld::EntityWorld(ModelState& state) : state_(state) {
    entities_ = prepareEntities(state_);
    linked_.assign(entities_.size(), 0);
    touching_.assign(entities_.size(), 0);
    inside_.assign(entities_.size(), 0);
    fired_.assign(entities_.size(), 0);
    store_.assign(entities_.size(), {});
    hinge_.assign(entities_.size(), 0);
    for (size_t i = 0; i < entities_.size(); ++i)      // a hinge starts where the author left it
        if (entities_[i].props.hinge()) hinge_[i] = entities_[i].props.number("angle");
    for (size_t i = 0; i < entities_.size(); ++i)
        for (size_t j = 0; j < entities_.size(); ++j)
            for (const EntityTarget& t : entities_[j].props.targets) {
                const std::vector<int> hit = resolveEntityName(entities_, (int)j, t.name);
                if (i != j && std::find(hit.begin(), hit.end(), (int)i) != hit.end()) linked_[i] = 1;
            }
}

EntityWorld::~EntityWorld() {
    watchdog_.reset();
    engine_.reset(); // before the bridge it holds
}

void EntityWorld::addError(const QString& text) {
    if (errors_.size() < 20 && !errors_.contains(text)) errors_ << text;
    std::fprintf(stderr, "script error: %s\n", qPrintable(text));
}

void EntityWorld::setPose(int i, int a, int b, double t) {
    if (i < 0 || i >= (int)entities_.size()) return;
    AnimEntity& e = entities_[i];
    e.poseA = a;
    e.poseB = b;
    e.poseT = t;
    const bool shape = poseEntity(state_, e, a, b, t);
    auto syncBodies = [this](const AnimEntity& en, bool changedShape) {
        if (!world_) return;
        for (const AnimPart& p : en.parts) {
            if (p.body < 0) continue;
            const Mat4& xf = state_.instances[p.instance].xf;
            if (changedShape && p.deforms) world_->setBodyMesh(p.body, state_.defs[p.def].mesh, xf);
            else world_->setBodyTransform(p.body, xf);
        }
    };
    syncBodies(e, shape);
    // What is inside it rides along.
    poseMounted(state_, entities_, i, [&](int j) { syncBodies(entities_[j], false); });
    // Something scripted moved: what rests on it may have to follow.
    if (!inPhysics_ && (a != b || lastA_ != a)) physics_.wakeAll();
    lastA_ = a;
}

std::vector<int> EntityWorld::resolve(int from, const std::string& name) const { return resolveEntityName(entities_, from, name); }

void EntityWorld::startPhysics() {
    if (!world_) return;
    std::vector<int> owner(entities_.size());
    for (int i = 0; i < count(); ++i) {
        AnimEntity& e = entities_[i];
        if (!e.props.physics || e.parts.empty()) continue;
        // Its own parts and everything riding on it move as one.
        std::vector<int> cols;
        std::function<void(int)> gather = [&](int k) {
            for (const AnimPart& p : entities_[k].parts)
                if (p.body >= 0) cols.push_back(p.body);
            for (int j = 0; j < count(); ++j)
                if (entities_[j].owner == k) gather(j);
        };
        gather(i);
        PhysicsParams params;
        params.mass = e.props.mass;
        params.friction = e.props.friction;
        params.bounce = e.props.bounce;
        e.body = physics_.addBody(params, cols, *world_);
        e.restBases.clear();
        for (const AnimPart& p : e.parts) e.restBases.push_back(p.base);
    }
}

void EntityWorld::stepPhysics(double dt) {
    if (!world_ || physics_.count() == 0) return;
    inPhysics_ = true;
    std::vector<int> ofBody(physics_.count(), -1);
    for (int i = 0; i < count(); ++i)
        if (entities_[i].body >= 0) ofBody[entities_[i].body] = i;
    physics_.step(dt, *world_, [&](int body) {
        const int i = ofBody[body];
        AnimEntity& e = entities_[i];
        const Mat4 motion = physics_.transform(body);
        for (size_t k = 0; k < e.parts.size(); ++k) e.parts[k].base = motion * e.restBases[k];
        setPose(i, e.poseA, e.poseB, e.poseT);
    });
    inPhysics_ = false;
}

void EntityWorld::pushBy(int i, const Vec3& push, const Vec3& at, double seconds) {
    if (i < 0 || i >= count() || entities_[i].body < 0) return;
    const int body = entities_[i].body;
    // Not past the speed of what pushes it.
    const Vec3 dir = push.normalized();
    const double speed = physics_.velocity(body).dot(dir);
    if (speed >= push.length() / 200.0) return;
    physics_.applyImpulse(body, push * seconds, at);
}

bool EntityWorld::isPhysical(int i) const { return i >= 0 && i < count() && entities_[i].body >= 0; }

int EntityWorld::entityOfBody(int body) const {
    for (int i = 0; i < (int)entities_.size(); ++i)
        for (const AnimPart& p : entities_[i].parts)
            if (p.body == body) return i;
    return -1;
}

bool EntityWorld::usable(int i) const {
    if (i < 0 || i >= count()) return false;
    if (entities_[i].props.classname.empty()) return false; // only physics, nothing to press
    return !linked_[i] || entities_[i].props.classname == "func_button";
}

bool EntityWorld::call(const QString& function, int entity, const QString& event) {
    if (!engine_) return false;
    Watchdog::Scope scope(*watchdog_);
    QJSValue fn = engine_->globalObject().property(function);
    const QJSValue r = fn.call({entity, event});
    engine_->setInterrupted(false);
    if (r.isError()) addError(r.toString());
    return !r.isError();
}

void EntityWorld::start(CollisionWorld& world) {
    world_ = &world;
    for (AnimEntity& e : entities_) {
        // A class that is not solid is not in the collision world at all: a func_trigger is walked straight
        // through, and whether anything is inside it is worked out from its own geometry instead.
        if (!e.props.solidClass()) continue;
        for (AnimPart& p : e.parts) p.body = world.addBody(state_.defs[p.def].mesh, state_.instances[p.instance].xf);
    }
    engine_ = std::make_unique<QJSEngine>();
    watchdog_ = std::make_unique<Watchdog>(engine_.get());
    bridge_ = std::make_unique<ScriptBridge>(this);
    QJSEngine::setObjectOwnership(bridge_.get(), QJSEngine::CppOwnership);
    engine_->globalObject().setProperty(QStringLiteral("__native"), engine_->newQObject(bridge_.get()));
    {
        const QJSValue v = engine_->evaluate(QString::fromUtf8(kPrelude), QStringLiteral("prelude"));
        if (v.isError()) addError(QStringLiteral("prelude: %1").arg(v.toString()));
    }
    QJSValue add = engine_->globalObject().property(QStringLiteral("__add"));
    QJSValue load = engine_->globalObject().property(QStringLiteral("__load"));
    for (int i = 0; i < count(); ++i) {
        const AnimEntity& e = entities_[i];
        // The starting pose.
        int start = -1;
        for (int k = 0; k < (int)e.states.size(); ++k)
            if (e.states[k] == e.props.startState) start = k;
        if (start < 0 && !e.states.empty()) start = 0;
        setPose(i, start, start, 0); // parents come first, and carry the entities inside
        QJSValue info = engine_->newObject();
        info.setProperty(QStringLiteral("name"), QString::fromStdString(e.props.targetname));
        info.setProperty(QStringLiteral("classname"), QString::fromStdString(e.props.classname));
        setTargetsProperty(engine_.get(), info, e.props.targets);
        info.setProperty(QStringLiteral("linked"), (bool)linked_[i]);
        info.setProperty(QStringLiteral("start"), start >= 0 ? QString::fromStdString(e.states[start]) : QString());
        QJSValue names = engine_->newArray((uint)e.states.size());
        for (int k = 0; k < (int)e.states.size(); ++k) names.setProperty((quint32)k, QString::fromStdString(e.states[k]));
        info.setProperty(QStringLiteral("states"), names);
        // Its class settings, as the file has them, plus every default the class declares.
        QJSValue settings = engine_->newObject();
        if (const EntityClass* cls = entityClass(e.props.classname))
            for (const ClassProperty& prop : cls->properties)
                settings.setProperty(QString::fromStdString(prop.key), QString::fromStdString(e.props.text(prop.key)));
        for (const auto& [key, value] : e.props.settings) settings.setProperty(QString::fromStdString(key), QString::fromStdString(value));
        info.setProperty(QStringLiteral("settings"), settings);
        add.call({i, info});
    }
    // All entities exist before any script runs: find() sees them all.
    for (int i = 0; i < count(); ++i) {
        const AnimEntity& e = entities_[i];
        const QString label = QStringLiteral("%1 %2").arg(QString::fromStdString(e.props.classname), QString::fromStdString(e.props.targetname)).trimmed();
        Watchdog::Scope scope(*watchdog_);
        const QString code = !e.props.isEntity() ? QString() : e.props.script.empty() ? defaultScript(e.props.classname) : QString::fromStdString(e.props.script);
        const QJSValue body = engine_->evaluate(wrap(code), label);
        if (body.isError()) {
            addError(QStringLiteral("%1, line %2: %3").arg(label).arg(body.property(QStringLiteral("lineNumber")).toInt()).arg(body.toString()));
            continue;
        }
        const QJSValue r = load.call({i, body});
        engine_->setInterrupted(false);
        if (r.isError()) addError(QStringLiteral("%1: %2").arg(label, r.toString()));
    }
    startPhysics();
    for (int i = 0; i < count(); ++i) call(QStringLiteral("__event"), i, QStringLiteral("start"));
}

void EntityWorld::update(double dt) {
    if (!engine_) return;
    now_ += dt;
    // A func_trigger with a delay: its event comes due now.
    if (!later_.empty()) {
        std::vector<Later> due;
        auto it = std::stable_partition(later_.begin(), later_.end(), [this](const Later& l) { return l.at > now_; });
        due.assign(it, later_.end());
        later_.erase(it, later_.end());
        for (const Later& l : due) call(QStringLiteral("__event"), l.entity, l.event);
    }
    Watchdog::Scope scope(*watchdog_);
    QJSValue fn = engine_->globalObject().property(QStringLiteral("__update"));
    const QJSValue r = fn.call({dt});
    engine_->setInterrupted(false);
    if (r.isError()) addError(r.toString());
    stepPhysics(dt);
}

void EntityWorld::use(int i) {
    if (usable(i)) call(QStringLiteral("__event"), i, QStringLiteral("use"));
}

bool EntityWorld::contains(int i, const Vec3& point) const {
    if (i < 0 || i >= count()) return false;
    const AnimEntity& e = entities_[i];
    for (const AnimPart& p : e.parts) {
        const Mesh& m = state_.defs[p.def].mesh;
        if (m.vertices.empty()) continue;
        // In the part's own coordinates, inside the box its geometry fills. A trigger is drawn as a box; a
        // stranger shape is taken as the box around it, which is what Hammer does too.
        const Mat4 inv = state_.instances[p.instance].xf.inverted();
        const Vec3 local = inv.transformPoint(point);
        Vec3 lo(1e300, 1e300, 1e300), hi(-1e300, -1e300, -1e300);
        for (const Vertex& v : m.vertices) {
            lo = Vec3(std::min(lo.x, v.p.x), std::min(lo.y, v.p.y), std::min(lo.z, v.p.z));
            hi = Vec3(std::max(hi.x, v.p.x), std::max(hi.y, v.p.y), std::max(hi.z, v.p.z));
        }
        if (local.x >= lo.x && local.x <= hi.x && local.y >= lo.y && local.y <= hi.y &&
            local.z >= lo.z && local.z <= hi.z)
            return true;
    }
    return false;
}

void EntityWorld::setInside(int i, bool inside) {
    if (i < 0 || i >= count() || (bool)inside_[i] == inside) return;
    inside_[i] = inside;
    if (!entities_[i].props.flag("enabled")) return;
    if (inside && entities_[i].props.flag("once") && fired_[i]) return;
    if (inside) fired_[i] = 1;
    const QString event = inside ? QStringLiteral("enter") : QStringLiteral("leave");
    if (const double delay = entities_[i].props.number("delay"); delay > 0) later_.push_back({i, event, now_ + delay});
    else call(QStringLiteral("__event"), i, event);
}

// ---- func_hinge: a part that turns on an axis ----

double EntityWorld::hingeAngle(int i) const {
    return i >= 0 && i < count() ? hinge_[i] : 0;
}

double EntityWorld::setHingeAngle(int i, double degrees, bool tellScript) {
    if (i < 0 || i >= count() || !entities_[i].props.hinge()) return 0;
    AnimEntity& e = entities_[i];
    double want = degrees;
    const bool hitEnd = clampHinge(e.props, want);
    const double was = hinge_[i];
    if (want == was && !hitEnd) return was;
    hinge_[i] = want;
    // Turn the geometry, then tell the collision world where its parts went.
    placeHinge(state_, e, want);
    if (world_)
        for (const AnimPart& p : e.parts)
            if (p.body >= 0) world_->setBodyTransform(p.body, state_.instances[p.instance].xf);
    if (!inPhysics_) physics_.wakeAll();   // something turned: what rests on it may have to follow
    if (!tellScript) return want;
    // Its script hears what happened, in the order it happened.
    if (want != was) {
        const double clicks = entities_[i].props.number("detents");
        if (clicks > 0) {
            const double step = 360.0 / clicks;
            if (std::floor(want / step) != std::floor(was / step)) call(QStringLiteral("__event"), i, QStringLiteral("detent"));
        }
        call(QStringLiteral("__event"), i, QStringLiteral("turn"));
    }
    if (hitEnd) call(QStringLiteral("__event"), i, QStringLiteral("endstop"));
    return want;
}

// ---- sounds: described here, played by whoever plays the world ----

Vec3 EntityWorld::entityPosition(int i) const {
    if (i < 0 || i >= count()) return Vec3();
    const AnimEntity& e = entities_[i];
    // A point entity has no parts: it is where it was put.
    if (e.parts.empty())
        return e.source != kNone && e.source < (Id)state_.instances.size()
                   ? state_.instances[e.source].xf.transformPoint(Vec3())
                   : Vec3();
    Vec3 sum;
    int n = 0;
    for (const AnimPart& p : e.parts) {
        sum = sum + state_.instances[p.instance].xf.transformPoint(Vec3());
        ++n;
    }
    return n ? sum * (1.0 / n) : Vec3();
}

void EntityWorld::addSound(const SoundRequest& s) {
    if (sounds_.size() < 256) sounds_.push_back(s);   // a script in a loop must not eat the memory
}

std::vector<SoundRequest> EntityWorld::takeSounds() {
    std::vector<SoundRequest> out;
    out.swap(sounds_);
    return out;
}

// ---- settings and the entity's own store ----

std::string EntityWorld::setting(int i, const std::string& key) const {
    return i >= 0 && i < count() ? entities_[i].props.text(key) : std::string();
}

double EntityWorld::settingNumber(int i, const char* key, double fallback) const {
    if (i < 0 || i >= count()) return fallback;
    const EntityClass* cls = entityClass(entities_[i].props.classname);
    if (!cls || !cls->property(key)) return fallback;   // the class does not have such a setting
    return entities_[i].props.number(key);
}

bool EntityWorld::settingFlag(int i, const char* key, bool fallback) const {
    if (i < 0 || i >= count()) return fallback;
    const EntityClass* cls = entityClass(entities_[i].props.classname);
    if (!cls || !cls->property(key)) return fallback;
    return entities_[i].props.flag(key);
}

void EntityWorld::setSetting(int i, const std::string& key, const std::string& value) {
    if (i < 0 || i >= count()) return;
    entities_[i].props.setText(key, value);
}

void EntityWorld::store(int i, const std::string& key, const std::string& json) {
    if (i < 0 || i >= count() || key.empty()) return;
    if (json.empty()) {
        store_[i].erase(key);
        return;
    }
    if (store_[i].size() >= 64 && !store_[i].count(key)) return;   // a script must not grow it without end
    store_[i][key] = json.substr(0, 64 * 1024);
}

std::string EntityWorld::recall(int i, const std::string& key) const {
    if (i < 0 || i >= count()) return {};
    const auto it = store_[i].find(key);
    return it == store_[i].end() ? std::string() : it->second;
}

void EntityWorld::setTouching(int i, bool touching) {
    if (i < 0 || i >= count() || (bool)touching_[i] == touching) return;
    touching_[i] = touching;
    if (touching && !linked_[i]) call(QStringLiteral("__event"), i, QStringLiteral("touch"));
}

} // namespace forma

