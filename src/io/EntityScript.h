// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - JavaScript behind entities in Game Mode.
//
// Every entity (func_door, func_button, func_actor) runs its own script. The
// script has no access to files or the system. It sees:
//
//   self            this entity
//     .name .classname .targets (array of { name, delay }) .target (the first's name)
//     .states (array of names) .state (the current one)
//     .moving .linked (another entity targets this one)
//     .set(state)                       jump there
//     .tween(state, opts, done)         animate there; opts: a duration in seconds, or
//                                       { duration, easing, from }; done is optional
//     .play([states], opts, done)       one after another; opts also { loop: true }
//     .stop()                           stay where it is now
//     .fire(arg)                        send "trigger" to all its targets, each after its delay
//     .find(name)                       as find() below
//     .send(event, arg)                 send an event to this entity
//     .angle .setAngle(degrees)         func_hinge: where it is turned to, and turning it
//     .sound(name, opts)                make a sound where this entity is; returns a handle.
//                                       opts: { gain, pitch, range, loop, spatial, at }
//     .stopSound(handle)                stop one of its looping sounds (no handle: all of them)
//     .settings                         its class settings, as the file has them
//     .setting(key) .setSetting(key, v) read and change one while it runs
//     .save(key, value) .load(key)      its own little store, for the session
//   on(event, fn)   "start", "use" (the player presses it), "touch" (walks into it),
//                   "trigger" (fired by another entity), "tick" (fn receives dt),
//                   "enter" and "leave" (a func_trigger: something came in, the last went out),
//                   "turn", "endstop" and "detent" (a func_hinge was turned),
//                   or any name used with send()
//   after(seconds, fn), every(seconds, fn), cancel(id)
//   find(name)      the entities a name means from here: those in the innermost
//                   component around this one that has any by that name, or else any
//                   in the model. "front/door" only counts those inside a component
//                   named front. Targets are looked up the same way.
//   log(...)        prints to the terminal
//   game.time       seconds since the start
//   game.send(name, data)  game.on(name, fn)   messages to and from the HUD of a game made with the Companion
//   game.set(key, value)   game.get(key, otherwise)   values kept from level to level, shared with the HUD
//                   (game.on("set:" + key, fn): when the HUD changes one)
//   game.level(name)  game.restart()  game.quit()   another level, this one again, the end
//                   (in Game Mode, which has one level and no HUD, these do nothing)
//   Easing names: linear, inQuad, outQuad, inOutQuad, inCubic, outCubic, inOutCubic,
//   outBack, outBounce, outElastic
//
// As in Valve Hammer: a door or actor that another entity targets takes no "use"
// or "touch" from the player, only "trigger".
#pragma once

#include "core/Animation.h"
#include "core/Physics.h"
#include "core/Walker.h"

#include <QJSValue>
#include <QObject>

#include <map>
#include <QString>
#include <QStringList>
#include <QVariantList>

#include <memory>
#include <string>
#include <vector>

class QJSEngine;

namespace forma {

struct ScriptPreset {
    QString name;
    QString classname; // empty = any
    QString code;
    bool builtIn = true;
    QString path;
};
// The ready-made presets, then the user's from the "scripts" asset directory.
std::vector<ScriptPreset> scriptPresets();
// Writes a user preset; returns its file path or empty.
QString saveScriptPreset(const QString& name, const QString& classname, const QString& code);
QString defaultScript(const std::string& classname);
const char* const* entityClasses(int* count);

// Checks the syntax; false with a message with its line number.
bool checkEntityScript(const QString& code, QString* error);

class EntityWorld;

// The native side of the scripts' animator.
class ScriptBridge : public QObject {
    Q_OBJECT
public:
    explicit ScriptBridge(EntityWorld* w) : world_(w) {}
    Q_INVOKABLE void setPose(int i, int a, int b, double t);
    Q_INVOKABLE QVariantList resolve(int from, const QString& name);
    Q_INVOKABLE void print(const QString& text);
    Q_INVOKABLE void error(const QString& text);
    // func_hinge: where it is turned to now, and turning it (held within its travel; its script hears "turn",
    // and "endstop" when it ran into an end).
    Q_INVOKABLE double hingeAngle(int i);
    Q_INVOKABLE void setHingeAngle(int i, double degrees);
    // A sound asked for: it is put on the world's list for whoever plays the world to pick up (Animus makes no
    // sound itself). Returns the handle a loop is stopped by.
    Q_INVOKABLE int sound(int i, const QString& name, const QJSValue& opts);
    Q_INVOKABLE void stopSound(int i, int handle);
    // The entity's class settings (core/EntityClass.h), read and written while it runs.
    Q_INVOKABLE QString setting(int i, const QString& key);
    Q_INVOKABLE void setSetting(int i, const QString& key, const QString& value);
    // A little store of its own that outlives nothing but the session: an instrument's calibration, a counter.
    Q_INVOKABLE void store(int i, const QString& key, const QString& json);
    Q_INVOKABLE QString recall(int i, const QString& key);

private:
    EntityWorld* world_;
};

class EntityWorld {
public:
    // Turns the entities of this model (a throw-away copy) into moving parts.
    // Build the static collision world after this, then call start().
    explicit EntityWorld(ModelState& state);
    ~EntityWorld();

    // Adds the moving bodies to a built collision world and starts the scripts.
    void start(CollisionWorld& world);
    void update(double dt);
    int count() const { return (int)entities_.size(); }
    const AnimEntity& entity(int i) const { return entities_[i]; }
    // The entity a collision body belongs to, or -1.
    int entityOfBody(int body) const;
    // Whether the player can press it directly.
    bool usable(int i) const;
    bool linked(int i) const { return linked_[i]; }
    void use(int i);
    // Call each step with whether the walker touches the entity now.
    void setTouching(int i, bool touching);
    // func_trigger: call each step with whether anything the trigger watches is inside it now. Its script hears
    // "enter" when the first thing comes in and "leave" when the last goes out.
    void setInside(int i, bool inside);
    // Whether a world point is inside the entity's own geometry (the box it fills). For a class that is not in
    // the collision world at all, this is how being inside it is worked out.
    bool contains(int i, const Vec3& point) const;

    // func_hinge: where each one is turned to, in degrees.
    double hingeAngle(int i) const;
    // Turns it, within its travel, and places its geometry there. Its script hears "turn" (and "endstop" when it
    // would have gone past an end). Returns where it actually ended up.
    double setHingeAngle(int i, double degrees, bool tellScript = true);

    // The sounds asked for since this was last called (self.sound(...), a func_audio told to play). Animus makes no
    // sound: whoever plays the world takes these and plays them its own way. Forma's Game Mode has no audio yet, so
    // it only counts them; Spatia and Incipe play them.
    std::vector<SoundRequest> takeSounds();
    uint32_t nextSoundHandle() { return ++soundHandle_; }
    void addSound(const SoundRequest& s);
    Vec3 entityPosition(int i) const;   // where it is now (the middle of its parts, or its own place)

    // Its class settings while it runs, and its own little store.
    std::string setting(int i, const std::string& key) const;
    // A setting as a number or a flag, or the fallback when the class does not declare it at all.
    double settingNumber(int i, const char* key, double fallback) const;
    bool settingFlag(int i, const char* key, bool fallback) const;
    void setSetting(int i, const std::string& key, const std::string& value);
    void store(int i, const std::string& key, const std::string& json);
    std::string recall(int i, const std::string& key) const;
    QStringList errors() const { return errors_; }
    void setPose(int i, int a, int b, double t);
    std::vector<int> resolve(int from, const std::string& name) const;
    // Rigid bodies.
    const PhysicsWorld& physics() const { return physics_; }
    bool isPhysical(int i) const;
    // Pushes it for that long with a force in N at a world point. It stops
    // gaining once it moves at a fifth of a m/s per 40 N: a walker pushes, no more.
    void pushBy(int i, const Vec3& force, const Vec3& at, double seconds);
    void addError(const QString& text);

private:
    bool call(const QString& function, int entity, const QString& event);
    void startPhysics();
    void stepPhysics(double dt);
    PhysicsWorld physics_;
    bool inPhysics_ = false;
    int lastA_ = -1;
    ModelState& state_;
    CollisionWorld* world_ = nullptr;
    std::vector<AnimEntity> entities_;
    std::vector<char> linked_, touching_, inside_, fired_;
    struct Later { int entity; QString event; double at; };   // a func_trigger's delay
    std::vector<Later> later_;
    double now_ = 0;
    std::vector<double> hinge_;                                 // where each func_hinge is turned to
    std::vector<std::map<std::string, std::string>> store_;     // each entity's own little store
    std::vector<SoundRequest> sounds_;                          // asked for, not yet taken
    uint32_t soundHandle_ = 0;
    std::unique_ptr<QJSEngine> engine_;
    std::unique_ptr<ScriptBridge> bridge_;
    QStringList errors_;
    struct Watchdog;
    std::unique_ptr<Watchdog> watchdog_;
};

} // namespace forma
