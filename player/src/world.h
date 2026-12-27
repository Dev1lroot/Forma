// SPDX-License-Identifier: AGPL-3.0-or-later
// The living part of a level: its entities, their scripts, what falls and rolls. What Forma's Game Mode does with
// EntityWorld (src/io/EntityScript.h, which says what a script sees), without Qt: the same prelude and the same ready-made
// scripts (src/io/EntityPrelude.h) on QuickJS. A change to how entities behave is made in both.
#pragma once

#include "core/Animation.h"
#include "core/Physics.h"
#include "core/Walker.h"

#include <functional>
#include <map>
#include <string>
#include <vector>

struct JSRuntime;
struct JSContext;

namespace game {

using namespace animus;

class GameWorld {
public:
    // Takes the model apart into moving parts. Build the static collision world after this, then call start().
    explicit GameWorld(ModelState& state);
    ~GameWorld();
    GameWorld(const GameWorld&) = delete;
    GameWorld& operator=(const GameWorld&) = delete;

    // Something a script asks of the game: "send", "set", "level", "restart", "quit", a name, and what goes with it (JSON).
    std::function<void(const std::string& what, const std::string& name, const std::string& json)> onGame;
    // values: what game.get() finds from the start (JSON by name).
    void start(CollisionWorld& world, const std::map<std::string, std::string>& values);
    // To the scripts: a message ("send") or a value set ("set").
    void hear(const std::string& what, const std::string& name, const std::string& json);

    void update(double dt);
    int count() const { return int(entities_.size()); }
    const AnimEntity& entity(int i) const { return entities_[size_t(i)]; }
    int entityOfBody(int body) const;
    bool usable(int i) const;
    void use(int i);
    void setTouching(int i, bool touching);
    void setInside(int i, bool inside);
    bool contains(int i, const Vec3& point) const;
    bool isPhysical(int i) const;
    void pushBy(int i, const Vec3& force, const Vec3& at, double seconds);
    std::vector<SoundRequest> takeSounds();
    Vec3 entityPosition(int i) const;
    const std::vector<std::string>& errors() const { return errors_; }

    // (for the prelude's natives)
    void setPose(int i, int a, int b, double t);
    std::vector<int> resolve(int from, const std::string& name) const { return resolveEntityName(entities_, from, name); }
    void addError(const std::string& text);
    double hingeAngle(int i) const;
    double setHingeAngle(int i, double degrees);
    double settingNumber(int i, const char* key, double fallback) const;
    bool settingFlag(int i, const char* key, bool fallback) const;
    AnimEntity* at(int i) { return i >= 0 && i < count() ? &entities_[size_t(i)] : nullptr; }
    std::map<std::string, std::string>& store(int i) { return store_[size_t(i)]; }
    uint32_t addSound(SoundRequest s);

private:
    void event(int entity, const char* name);
    void startPhysics();
    void stepPhysics(double dt);

    ModelState& state_;
    CollisionWorld* world_ = nullptr;
    PhysicsWorld physics_;
    bool inPhysics_ = false;
    int lastA_ = -1;
    std::vector<AnimEntity> entities_;
    std::vector<char> linked_, touching_, inside_, fired_;
    struct Later { int entity; const char* event; double at; };   // a func_trigger's delay
    std::vector<Later> later_;
    double now_ = 0;
    std::vector<double> hinge_;
    std::vector<std::map<std::string, std::string>> store_;
    std::vector<SoundRequest> sounds_;
    uint32_t soundHandle_ = 0;
    std::vector<std::string> errors_;
    JSRuntime* rt_ = nullptr;
    JSContext* js_ = nullptr;
    long long deadline_ = 0;
    int depth_ = 0;   // (a script's call that comes back into the scripts: the first one's time counts)
    struct Js;
    friend struct Js;
};

} // namespace game
