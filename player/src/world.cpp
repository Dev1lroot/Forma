// SPDX-License-Identifier: AGPL-3.0-or-later
#include "world.h"

#include "core/EntityClass.h"
#include "io/EntityPrelude.h"

#include <quickjs.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace game {

namespace {

long long nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
constexpr long long kCallMs = 2000;   // a script stuck in a loop must not freeze the game (as Forma's watchdog)

GameWorld& self(JSContext* c) { return *static_cast<GameWorld*>(JS_GetContextOpaque(c)); }

std::string text(JSContext* c, JSValueConst v) {
    size_t n = 0;
    const char* s = JS_ToCStringLen(c, &n, v);
    std::string out = s ? std::string(s, n) : std::string();
    if (s) JS_FreeCString(c, s);
    else JS_FreeValue(c, JS_GetException(c));
    return out;
}
double number(JSContext* c, JSValueConst v) {
    double d = 0;
    if (JS_ToFloat64(c, &d, v) < 0) JS_FreeValue(c, JS_GetException(c));
    return std::isfinite(d) ? d : 0;
}
int whole(JSContext* c, JSValueConst v) { return int(std::clamp(number(c, v), -2e9, 2e9)); }
JSValue js(JSContext* c, const std::string& s) { return JS_NewStringLen(c, s.data(), s.size()); }

std::string exceptionText(JSContext* c, int* line = nullptr) {
    JSValue e = JS_GetException(c);
    std::string s = text(c, e);
    // (the line is in the stack: "at file:line:column")
    JSValue stack = JS_GetPropertyStr(c, e, "stack");
    if (line && JS_IsString(stack)) {
        const std::string at = text(c, stack);
        const size_t end = at.find('\n');
        const std::string first = at.substr(0, end);
        const size_t col = first.rfind(':'), row = col == std::string::npos ? col : first.rfind(':', col - 1);
        if (row != std::string::npos) *line = std::atoi(first.c_str() + row + 1);
    }
    JS_FreeValue(c, stack);
    JS_FreeValue(c, e);
    return s.empty() ? "an error" : s;
}

const char* defaultScript(const std::string& classname) {
    for (const forma::EntityScriptPreset& p : forma::kEntityScriptPresets)
        if (classname == p.classname) return p.code;
    return "";
}

// "(function (self, on, ...) {" on the script's first line: messages count its own lines
std::string wrap(const std::string& code) {
    return "(function (self, on, after, every, cancel, find, log, game) {" + code + "\n})";
}

} // namespace

// The prelude's __native, and calls into the scripts.
struct GameWorld::Js {
    using Args = JSValueConst*;
    static JSValue setPose(JSContext* c, JSValueConst, int, Args a) {
        self(c).setPose(whole(c, a[0]), whole(c, a[1]), whole(c, a[2]), number(c, a[3]));
        return JS_UNDEFINED;
    }
    static JSValue resolve(JSContext* c, JSValueConst, int, Args a) {
        JSValue out = JS_NewArray(c);
        uint32_t n = 0;
        for (int i : self(c).resolve(whole(c, a[0]), text(c, a[1]))) JS_SetPropertyUint32(c, out, n++, JS_NewInt32(c, i));
        return out;
    }
    static JSValue print(JSContext* c, JSValueConst, int, Args a) {
        std::printf("script: %s\n", text(c, a[0]).c_str());
        std::fflush(stdout);
        return JS_UNDEFINED;
    }
    static JSValue error(JSContext* c, JSValueConst, int, Args a) {
        self(c).addError(text(c, a[0]));
        return JS_UNDEFINED;
    }
    static JSValue hingeAngle(JSContext* c, JSValueConst, int, Args a) { return JS_NewFloat64(c, self(c).hingeAngle(whole(c, a[0]))); }
    static JSValue setHingeAngle(JSContext* c, JSValueConst, int, Args a) {
        self(c).setHingeAngle(whole(c, a[0]), number(c, a[1]));
        return JS_UNDEFINED;
    }
    static JSValue sound(JSContext* c, JSValueConst, int, Args a) {
        GameWorld& w = self(c);
        const int i = whole(c, a[0]);
        SoundRequest r;
        r.entity = i;
        r.name = text(c, a[1]);
        if (r.name.empty()) return w.addError("sound() needs the name of a sound"), JS_NewInt32(c, 0);
        auto num = [&](const char* key, double otherwise) {
            JSValue v = JS_GetPropertyStr(c, a[2], key);
            const double d = JS_IsNumber(v) ? number(c, v) : otherwise;
            JS_FreeValue(c, v);
            return d;
        };
        auto flag = [&](const char* key, bool otherwise) {
            JSValue v = JS_GetPropertyStr(c, a[2], key);
            const bool b = JS_IsBool(v) ? JS_ToBool(c, v) > 0 : otherwise;
            JS_FreeValue(c, v);
            return b;
        };
        r.pos = w.entityPosition(i);
        // "at": somewhere else entirely, in the world's own coordinates
        if (JSValue at = JS_GetPropertyStr(c, a[2], "at"); JS_IsObject(at)) {
            const bool list = JS_IsArray(at);
            double p[3];
            for (int k = 0; k < 3; ++k) {
                JSValue v = list ? JS_GetPropertyUint32(c, at, uint32_t(k)) : JS_GetPropertyStr(c, at, k == 0 ? "x" : k == 1 ? "y" : "z");
                p[k] = number(c, v);
                JS_FreeValue(c, v);
            }
            r.pos = Vec3(p[0], p[1], p[2]);
            JS_FreeValue(c, at);
        } else {
            JS_FreeValue(c, at);
        }
        // What the entity itself says (a func_audio's gain, range, pitch) unless the call says otherwise.
        r.gain = std::clamp(num("gain", w.settingNumber(i, "gain", 1)), 0.0, 4.0);
        r.pitch = std::clamp(num("pitch", w.settingNumber(i, "pitch", 1)), 0.25, 4.0);
        r.range = std::max(0.1, num("range", w.settingNumber(i, "range", 20)));
        r.loop = flag("loop", w.settingFlag(i, "loop", false));
        r.spatial = flag("spatial", w.settingFlag(i, "spatial", true));
        return JS_NewInt32(c, int(w.addSound(r)));
    }
    static JSValue stopSound(JSContext* c, JSValueConst, int, Args a) {
        SoundRequest r;
        r.entity = whole(c, a[0]);
        r.handle = uint32_t(std::max(0, whole(c, a[1])));   // 0: every sound of this entity
        r.stop = true;
        self(c).addSound(r);
        return JS_UNDEFINED;
    }
    static JSValue setting(JSContext* c, JSValueConst, int, Args a) {
        const AnimEntity* e = self(c).at(whole(c, a[0]));
        return js(c, e ? e->props.text(text(c, a[1])) : std::string());
    }
    static JSValue setSetting(JSContext* c, JSValueConst, int, Args a) {
        if (AnimEntity* e = self(c).at(whole(c, a[0]))) e->props.setText(text(c, a[1]), text(c, a[2]));
        return JS_UNDEFINED;
    }
    static JSValue store(JSContext* c, JSValueConst, int, Args a) {
        const int i = whole(c, a[0]);
        const std::string key = text(c, a[1]), json = text(c, a[2]);
        if (!self(c).at(i) || key.empty()) return JS_UNDEFINED;
        auto& s = self(c).store(i);
        if (json.empty()) s.erase(key);
        else if (s.size() < 64 || s.count(key)) s[key] = json.substr(0, 64 * 1024);   // (it must not grow without end)
        return JS_UNDEFINED;
    }
    static JSValue recall(JSContext* c, JSValueConst, int, Args a) {
        const int i = whole(c, a[0]);
        if (!self(c).at(i)) return js(c, "");
        const auto& s = self(c).store(i);
        const auto it = s.find(text(c, a[1]));
        return js(c, it == s.end() ? std::string() : it->second);
    }
    static JSValue game(JSContext* c, JSValueConst, int, Args a) {
        if (auto& f = self(c).onGame) f(text(c, a[0]), text(c, a[1]), text(c, a[2]));
        return JS_UNDEFINED;
    }

    // One call into the scripts, within its time.
    struct Turn {
        GameWorld& w;
        explicit Turn(GameWorld& g) : w(g) {
            if (w.depth_++ == 0) w.deadline_ = nowMs() + kCallMs;
        }
        ~Turn() { --w.depth_; }
    };
    static bool call(GameWorld& w, const char* name, std::initializer_list<JSValue> args) {
        JSContext* c = w.js_;
        std::vector<JSValue> a(args);
        bool ok = false;
        {
            const Turn turn(w);
            JSValue global = JS_GetGlobalObject(c), f = JS_GetPropertyStr(c, global, name);
            JSValue r = JS_Call(c, f, global, int(a.size()), a.data());
            ok = !JS_IsException(r);
            if (!ok) w.addError(exceptionText(c));
            JS_FreeValue(c, r), JS_FreeValue(c, f), JS_FreeValue(c, global);
        }
        for (JSValue v : a) JS_FreeValue(c, v);
        return ok;
    }
    static void open(GameWorld& w) {
        w.rt_ = JS_NewRuntime();
        JS_SetMemoryLimit(w.rt_, size_t(256) << 20);
        JS_SetMaxStackSize(w.rt_, 512 * 1024);
        JS_SetInterruptHandler(w.rt_, [](auto*, void* me) { return int(nowMs() > static_cast<GameWorld*>(me)->deadline_); }, &w);
        JSContext* c = w.js_ = JS_NewContext(w.rt_);   // (the language alone: no files, no system, no network)
        JS_SetContextOpaque(c, &w);
        JSValue global = JS_GetGlobalObject(c), n = JS_NewObject(c);
        const struct {
            const char* name;
            JSCFunction* f;
            int args;
        } natives[] = {{"setPose", setPose, 4}, {"resolve", resolve, 2}, {"print", print, 1}, {"error", error, 1}, {"hingeAngle", hingeAngle, 1},
                       {"setHingeAngle", setHingeAngle, 2}, {"sound", sound, 3}, {"stopSound", stopSound, 2}, {"setting", setting, 2},
                       {"setSetting", setSetting, 3}, {"store", store, 3}, {"recall", recall, 2}, {"game", game, 3}};
        for (const auto& f : natives) JS_SetPropertyStr(c, n, f.name, JS_NewCFunction(c, f.f, f.name, f.args));
        JS_SetPropertyStr(c, global, "__native", n);
        JS_FreeValue(c, global);
    }
};

GameWorld::GameWorld(ModelState& state) : state_(state) {
    entities_ = prepareEntities(state_);
    const size_t n = entities_.size();
    linked_.assign(n, 0), touching_.assign(n, 0), inside_.assign(n, 0), fired_.assign(n, 0);
    store_.assign(n, {});
    hinge_.assign(n, 0);
    for (size_t i = 0; i < n; ++i)   // a hinge starts where the author left it
        if (entities_[i].props.hinge()) hinge_[i] = entities_[i].props.number("angle");
    for (size_t j = 0; j < n; ++j)
        for (const EntityTarget& t : entities_[j].props.targets)
            for (int i : resolveEntityName(entities_, int(j), t.name))
                if (size_t(i) != j) linked_[size_t(i)] = 1;
}

GameWorld::~GameWorld() {
    if (js_) JS_FreeContext(js_);
    if (rt_) JS_FreeRuntime(rt_);
}

void GameWorld::addError(const std::string& text) {
    if (errors_.size() < 20 && std::find(errors_.begin(), errors_.end(), text) == errors_.end()) errors_.push_back(text);
    std::fprintf(stderr, "script error: %s\n", text.c_str());
}

void GameWorld::setPose(int i, int a, int b, double t) {
    if (i < 0 || i >= count()) return;
    AnimEntity& e = entities_[size_t(i)];
    e.poseA = a, e.poseB = b, e.poseT = t;
    const bool shape = poseEntity(state_, e, a, b, t);
    auto syncBodies = [this](const AnimEntity& en, bool changedShape) {
        if (!world_) return;
        for (const AnimPart& p : en.parts) {
            if (p.body < 0) continue;
            const Mat4& xf = state_.instances[size_t(p.instance)].xf;
            if (changedShape && p.deforms) world_->setBodyMesh(p.body, state_.defs[size_t(p.def)].mesh, xf);
            else world_->setBodyTransform(p.body, xf);
        }
    };
    syncBodies(e, shape);
    poseMounted(state_, entities_, i, [&](int j) { syncBodies(entities_[size_t(j)], false); });   // what is inside it rides along
    // Something scripted moved: what rests on it may have to follow.
    if (!inPhysics_ && (a != b || lastA_ != a)) physics_.wakeAll();
    lastA_ = a;
}

void GameWorld::startPhysics() {
    for (int i = 0; i < count(); ++i) {
        AnimEntity& e = entities_[size_t(i)];
        if (!e.props.physics || e.parts.empty()) continue;
        std::vector<int> cols;   // its own parts and everything riding on it move as one
        std::function<void(int)> gather = [&](int k) {
            for (const AnimPart& p : entities_[size_t(k)].parts)
                if (p.body >= 0) cols.push_back(p.body);
            for (int j = 0; j < count(); ++j)
                if (entities_[size_t(j)].owner == k) gather(j);
        };
        gather(i);
        PhysicsParams params;
        params.mass = e.props.mass, params.friction = e.props.friction, params.bounce = e.props.bounce;
        e.body = physics_.addBody(params, cols, *world_);
        e.restBases.clear();
        for (const AnimPart& p : e.parts) e.restBases.push_back(p.base);
    }
}

void GameWorld::stepPhysics(double dt) {
    if (!world_ || physics_.count() == 0) return;
    inPhysics_ = true;
    std::vector<int> ofBody(size_t(physics_.count()), -1);
    for (int i = 0; i < count(); ++i)
        if (entities_[size_t(i)].body >= 0) ofBody[size_t(entities_[size_t(i)].body)] = i;
    physics_.step(dt, *world_, [&](int body) {
        const int i = ofBody[size_t(body)];
        AnimEntity& e = entities_[size_t(i)];
        const Mat4 motion = physics_.transform(body);
        for (size_t k = 0; k < e.parts.size(); ++k) e.parts[k].base = motion * e.restBases[k];
        setPose(i, e.poseA, e.poseB, e.poseT);
    });
    inPhysics_ = false;
}

void GameWorld::pushBy(int i, const Vec3& push, const Vec3& at, double seconds) {
    if (!isPhysical(i)) return;
    const int body = entities_[size_t(i)].body;
    const double speed = physics_.velocity(body).dot(push.normalized());
    if (speed >= push.length() / 200.0) return;   // not past the speed of what pushes it
    physics_.applyImpulse(body, push * seconds, at);
}

bool GameWorld::isPhysical(int i) const { return i >= 0 && i < count() && entities_[size_t(i)].body >= 0; }

int GameWorld::entityOfBody(int body) const {
    for (int i = 0; i < count(); ++i)
        for (const AnimPart& p : entities_[size_t(i)].parts)
            if (p.body == body) return i;
    return -1;
}

bool GameWorld::usable(int i) const {
    if (i < 0 || i >= count() || entities_[size_t(i)].props.classname.empty()) return false;   // (only physics: nothing to press)
    return !linked_[size_t(i)] || entities_[size_t(i)].props.classname == "func_button";
}

void GameWorld::event(int entity, const char* name) {
    if (js_) Js::call(*this, "__event", {JS_NewInt32(js_, entity), JS_NewString(js_, name)});
}

void GameWorld::hear(const std::string& what, const std::string& name, const std::string& json) {
    if (js_) Js::call(*this, "__hear", {js(js_, what), js(js_, name), js(js_, json)});
}

void GameWorld::start(CollisionWorld& world, const std::map<std::string, std::string>& values) {
    world_ = &world;
    for (AnimEntity& e : entities_) {
        if (!e.props.solidClass()) continue;   // (a func_trigger is walked straight through)
        for (AnimPart& p : e.parts) p.body = world.addBody(state_.defs[size_t(p.def)].mesh, state_.instances[size_t(p.instance)].xf);
    }
    Js::open(*this);
    JSContext* c = js_;
    {
        const Js::Turn turn(*this);
        JSValue v = JS_Eval(c, forma::kEntityPrelude, std::strlen(forma::kEntityPrelude), "prelude", JS_EVAL_TYPE_GLOBAL);
        if (JS_IsException(v)) addError("prelude: " + exceptionText(c));
        JS_FreeValue(c, v);
    }
    for (const auto& [key, json] : values) hear("set", key, json);   // (nobody listens yet)
    for (int i = 0; i < count(); ++i) {
        const AnimEntity& e = entities_[size_t(i)];
        int first = -1;   // the starting pose
        for (int k = 0; k < int(e.states.size()); ++k)
            if (e.states[size_t(k)] == e.props.startState) first = k;
        if (first < 0 && !e.states.empty()) first = 0;
        setPose(i, first, first, 0);   // parents come first, and carry the entities inside
        JSValue info = JS_NewObject(c), targets = JS_NewArray(c), names = JS_NewArray(c), settings = JS_NewObject(c);
        for (size_t k = 0; k < e.props.targets.size(); ++k) {
            JSValue t = JS_NewObject(c);
            JS_SetPropertyStr(c, t, "name", js(c, e.props.targets[k].name));
            JS_SetPropertyStr(c, t, "delay", JS_NewFloat64(c, e.props.targets[k].delay));
            JS_SetPropertyUint32(c, targets, uint32_t(k), t);
        }
        for (size_t k = 0; k < e.states.size(); ++k) JS_SetPropertyUint32(c, names, uint32_t(k), js(c, e.states[k]));
        // Its class settings: every default the class declares, and what the file has.
        if (const EntityClass* cls = entityClass(e.props.classname))
            for (const ClassProperty& p : cls->properties) JS_SetPropertyStr(c, settings, p.key.c_str(), js(c, e.props.text(p.key)));
        for (const auto& [key, value] : e.props.settings) JS_SetPropertyStr(c, settings, key.c_str(), js(c, value));
        JS_SetPropertyStr(c, info, "name", js(c, e.props.targetname));
        JS_SetPropertyStr(c, info, "classname", js(c, e.props.classname));
        JS_SetPropertyStr(c, info, "targets", targets);
        JS_SetPropertyStr(c, info, "linked", JS_NewBool(c, linked_[size_t(i)] != 0));
        JS_SetPropertyStr(c, info, "start", js(c, first >= 0 ? e.states[size_t(first)] : std::string()));
        JS_SetPropertyStr(c, info, "states", names);
        JS_SetPropertyStr(c, info, "settings", settings);
        Js::call(*this, "__add", {JS_NewInt32(c, i), info});
    }
    // All entities exist before any script runs: find() sees them all.
    for (int i = 0; i < count(); ++i) {
        const AnimEntity& e = entities_[size_t(i)];
        if (!e.props.isEntity()) continue;
        const std::string label = e.props.classname + (e.props.targetname.empty() ? "" : " " + e.props.targetname);
        const std::string code = wrap(e.props.script.empty() ? defaultScript(e.props.classname) : e.props.script);
        const Js::Turn turn(*this);
        JSValue body = JS_Eval(c, code.c_str(), code.size(), label.c_str(), JS_EVAL_TYPE_GLOBAL);
        if (JS_IsException(body)) {
            int line = 0;
            const std::string why = exceptionText(c, &line);
            addError(label + (line ? ", line " + std::to_string(line) : "") + ": " + why);
            continue;
        }
        Js::call(*this, "__load", {JS_NewInt32(c, i), body});
    }
    startPhysics();
    for (int i = 0; i < count(); ++i) event(i, "start");
}

void GameWorld::update(double dt) {
    if (!js_) return;
    now_ += dt;
    if (!later_.empty()) {   // a func_trigger with a delay: its event comes due now
        const auto it = std::stable_partition(later_.begin(), later_.end(), [this](const Later& l) { return l.at > now_; });
        const std::vector<Later> due(it, later_.end());
        later_.erase(it, later_.end());
        for (const Later& l : due) event(l.entity, l.event);
    }
    Js::call(*this, "__update", {JS_NewFloat64(js_, dt)});
    for (JSContext* c = nullptr; JS_ExecutePendingJob(rt_, &c) > 0;) {}   // (promises)
    stepPhysics(dt);
}

void GameWorld::use(int i) {
    if (usable(i)) event(i, "use");
}

bool GameWorld::contains(int i, const Vec3& point) const {
    if (i < 0 || i >= count()) return false;
    for (const AnimPart& p : entities_[size_t(i)].parts) {   // inside the box its geometry fills, in the part's own coordinates
        const Mesh& m = state_.defs[size_t(p.def)].mesh;
        if (m.vertices.empty()) continue;
        const Vec3 local = state_.instances[size_t(p.instance)].xf.inverted().transformPoint(point);
        Vec3 lo(1e300, 1e300, 1e300), hi(-1e300, -1e300, -1e300);
        for (const Vertex& v : m.vertices) {
            lo = Vec3(std::min(lo.x, v.p.x), std::min(lo.y, v.p.y), std::min(lo.z, v.p.z));
            hi = Vec3(std::max(hi.x, v.p.x), std::max(hi.y, v.p.y), std::max(hi.z, v.p.z));
        }
        if (local.x >= lo.x && local.x <= hi.x && local.y >= lo.y && local.y <= hi.y && local.z >= lo.z && local.z <= hi.z) return true;
    }
    return false;
}

void GameWorld::setInside(int i, bool inside) {
    if (i < 0 || i >= count() || bool(inside_[size_t(i)]) == inside) return;
    inside_[size_t(i)] = inside;
    const EntityProps& p = entities_[size_t(i)].props;
    if (!p.flag("enabled") || (inside && p.flag("once") && fired_[size_t(i)])) return;
    if (inside) fired_[size_t(i)] = 1;
    const char* name = inside ? "enter" : "leave";
    if (const double delay = p.number("delay"); delay > 0) later_.push_back({i, name, now_ + delay});
    else event(i, name);
}

void GameWorld::setTouching(int i, bool touching) {
    if (i < 0 || i >= count() || bool(touching_[size_t(i)]) == touching) return;
    touching_[size_t(i)] = touching;
    if (touching && !linked_[size_t(i)]) event(i, "touch");
}

double GameWorld::hingeAngle(int i) const { return i >= 0 && i < count() ? hinge_[size_t(i)] : 0; }

double GameWorld::setHingeAngle(int i, double degrees) {
    if (i < 0 || i >= count() || !entities_[size_t(i)].props.hinge()) return 0;
    AnimEntity& e = entities_[size_t(i)];
    double want = degrees;
    const bool hitEnd = clampHinge(e.props, want);
    const double was = hinge_[size_t(i)];
    if (want == was && !hitEnd) return was;
    hinge_[size_t(i)] = want;
    placeHinge(state_, e, want);
    if (world_)
        for (const AnimPart& p : e.parts)
            if (p.body >= 0) world_->setBodyTransform(p.body, state_.instances[size_t(p.instance)].xf);
    if (!inPhysics_) physics_.wakeAll();
    // Its script hears what happened, in the order it happened.
    if (want != was) {
        if (const double clicks = e.props.number("detents"); clicks > 0) {
            const double step = 360.0 / clicks;
            if (std::floor(want / step) != std::floor(was / step)) event(i, "detent");
        }
        event(i, "turn");
    }
    if (hitEnd) event(i, "endstop");
    return want;
}

Vec3 GameWorld::entityPosition(int i) const {
    if (i < 0 || i >= count()) return Vec3();
    const AnimEntity& e = entities_[size_t(i)];
    if (e.parts.empty())   // a point entity: where it was put
        return e.source != kNone && e.source < Id(state_.instances.size()) ? state_.instances[size_t(e.source)].xf.transformPoint(Vec3()) : Vec3();
    Vec3 sum;
    for (const AnimPart& p : e.parts) sum = sum + state_.instances[size_t(p.instance)].xf.transformPoint(Vec3());
    return sum * (1.0 / double(e.parts.size()));
}

uint32_t GameWorld::addSound(SoundRequest s) {
    if (!s.stop) s.handle = ++soundHandle_;
    if (sounds_.size() < 256) sounds_.push_back(s);   // a script in a loop must not eat the memory
    return s.handle;
}

std::vector<SoundRequest> GameWorld::takeSounds() {
    std::vector<SoundRequest> out;
    out.swap(sounds_);
    return out;
}

double GameWorld::settingNumber(int i, const char* key, double fallback) const {
    if (i < 0 || i >= count()) return fallback;
    const EntityClass* cls = entityClass(entities_[size_t(i)].props.classname);
    return cls && cls->property(key) ? entities_[size_t(i)].props.number(key) : fallback;
}

bool GameWorld::settingFlag(int i, const char* key, bool fallback) const {
    if (i < 0 || i >= count()) return fallback;
    const EntityClass* cls = entityClass(entities_[size_t(i)].props.classname);
    return cls && cls->property(key) ? entities_[size_t(i)].props.flag(key) : fallback;
}

} // namespace game
