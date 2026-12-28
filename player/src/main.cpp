// SPDX-License-Identifier: AGPL-3.0-or-later
// The game player: what a game made with Forma's Game Creator Companion runs as. Its game is a pack at the end of its own
// file (pack.h): the levels as Animus reads them (core/LevelFile.h), the HUD as a web page that Raccoon draws, the sounds.
//
//   --pack FILE     play this pack instead (the Companion's Play)
//   --dev           what goes wrong in scripts shows on the screen
//   --script FILE   do what it says, line by line, then quit (tests): wait SECONDS, press KEY, release KEY, look YAW PITCH
//                   (degrees), mouse X Y, click, shot FILE.png, say NAME JSON (as an entity script's game.send), print
//   --licenses      the licences of what is inside
//   --version
#include "pack.h"
#include "sound.h"
#include "world.h"

#include "core/Components.h"
#include "core/LevelFile.h"
#include "render/Camera.h"
#include "render/Gpu.h"
#include "render/SceneRenderer.h"

#include <nlohmann/json.hpp>
#include <raccoon.h>
#include <stb_image.h>
#include <stb_image_write.h>

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <optional>
#include <set>
#include <sstream>
#include <thread>

#ifdef _WIN32
#include <windows.h>
// (a laptop with two graphics cards: the fast one)
extern "C" {
__declspec(dllexport) DWORD NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif

extern const char* const kBridge;

namespace game {

using json = nlohmann::json;

namespace {

[[noreturn]] void fail(const std::string& why) {
    std::fprintf(stderr, "%s\n", why.c_str());
#ifdef _WIN32
    const std::filesystem::path wide(std::u8string(why.begin(), why.end()));
    if (!std::getenv("FORMA_GAME_SILENT")) MessageBoxW(nullptr, wide.c_str(), L"Game", MB_ICONERROR);
#endif
    std::exit(1);
}

// A material's picture for the renderer: RGBA, at most maxSide on a side, rows from the bottom.
bool decode(const Texture& t, int maxSide, std::vector<uint8_t>& out, int& w, int& h) {
    if (!t.valid() || maxSide < 1) return false;
    int n = 0;
    uint8_t* px = stbi_load_from_memory(t.data->data(), int(t.data->size()), &w, &h, &n, 4);
    if (!px) return false;
    std::vector<uint8_t> img(px, px + size_t(w) * size_t(h) * 4);
    stbi_image_free(px);
    while ((w > maxSide || h > maxSide) && w > 1 && h > 1) {   // halved: each pixel the four it was
        const int hw = w / 2, hh = h / 2;
        std::vector<uint8_t> half(size_t(hw) * size_t(hh) * 4);
        for (int y = 0; y < hh; ++y)
            for (int x = 0; x < hw; ++x)
                for (int c = 0; c < 4; ++c) {
                    auto at = [&](int xx, int yy) { return int(img[(size_t(yy) * size_t(w) + size_t(xx)) * 4 + size_t(c)]); };
                    half[(size_t(y) * size_t(hw) + size_t(x)) * 4 + size_t(c)] =
                        uint8_t((at(2 * x, 2 * y) + at(2 * x + 1, 2 * y) + at(2 * x, 2 * y + 1) + at(2 * x + 1, 2 * y + 1) + 2) / 4);
                }
        img = std::move(half), w = hw, h = hh;
    }
    out.resize(img.size());
    const size_t line = size_t(w) * 4;
    for (int y = 0; y < h; ++y) std::memcpy(out.data() + size_t(y) * line, img.data() + size_t(h - 1 - y) * line, line);
    return true;
}

double num(const json& o, const char* key, double otherwise, double lo, double hi) {
    const auto it = o.is_object() ? o.find(key) : o.end();
    return it != o.end() && it->is_number() ? std::clamp(it->get<double>(), lo, hi) : otherwise;
}
std::string str(const json& o, const char* key, const std::string& otherwise = {}) {
    const auto it = o.is_object() ? o.find(key) : o.end();
    return it != o.end() && it->is_string() ? it->get<std::string>() : otherwise;
}
bool flag(const json& o, const char* key, bool otherwise) {
    const auto it = o.is_object() ? o.find(key) : o.end();
    return it != o.end() && it->is_boolean() ? it->get<bool>() : otherwise;
}
std::string dump(const json& j) { return j.dump(-1, ' ', false, json::error_handler_t::replace); }
json parse(const std::string& s) { return json::parse(s, nullptr, false); }

// A level, loaded: on a thread of its own up to where its scripts start.
struct Level {
    std::string name, error;
    Document doc;
    CollisionWorld collision;
    std::unique_ptr<GameWorld> world;
    std::unique_ptr<Walker> walker;
    Vec3 spawn, center;
    double spawnYaw = 0, radius = 10;

    void load(Pack& pack, const std::string& file, const WalkerParams& body) {
        const Pack::Bytes* bytes = pack.read(file);
        if (!bytes) return void(error = "the level \"" + name + "\" is not in the game");
        const bool read = readLevel({reinterpret_cast<const char*>(bytes->data()), bytes->size()}, doc.state, doc.style, &error);
        pack.drop(file);
        if (!read) return;
        // Only the world shows, as in Forma's Game Mode.
        RenderStyle& s = doc.style;
        s.showAxes = s.showGuides = s.showHidden = s.showObjects = false;
        s.playing = true;
        s.xray = s.backEdges = false;
        s.edges = false;
        s.backfaceCulling = true;
        s.highlightSolids = false;
        if (s.faceStyle == RenderStyle::Wireframe || s.faceStyle == RenderStyle::HiddenLine) {
            s.faceStyle = RenderStyle::Shaded;
            s.colors = s.textures = s.shaders = true;
        }
        Vec3 mn, mx;
        bool any = false;
        modelBounds(doc.state, mn, mx, any);
        if (any) center = (mn + mx) * 0.5, radius = (mx - mn).length() * 0.5;
        world = std::make_unique<GameWorld>(doc.state);   // (its parts leave the static collision world)
        collision.buildFromModel(doc.state);
        findSpawn(any ? mx.z : 0);
        walker = std::make_unique<Walker>(collision, body);
    }
    // The first spawn point; or the middle of the level, on the highest thing there.
    void findSpawn(double top) {
        for (const SceneObject& o : doc.state.objects)
            if (o.alive && o.kind == SceneObject::SpawnPoint) {
                spawn = o.pos;
                spawnYaw = std::atan2(o.target.y - o.pos.y, o.target.x - o.pos.x);
                return;
            }
        spawn = Vec3(center.x, center.y, 0);
        double t = 0;
        int body = -1;
        if (collision.raycast(Vec3(center.x, center.y, top + 1), Vec3(0, 0, -1), 1e6, t, body)) spawn.z = top + 1 - t;
    }
};

struct Key {
    int glfw;
    const char* key;
    const char* code;
};
// The keys that type nothing, as a page knows them.
constexpr Key kKeys[] = {
    {GLFW_KEY_ENTER, "Enter", "Enter"}, {GLFW_KEY_KP_ENTER, "Enter", "NumpadEnter"}, {GLFW_KEY_TAB, "Tab", "Tab"},
    {GLFW_KEY_BACKSPACE, "Backspace", "Backspace"}, {GLFW_KEY_DELETE, "Delete", "Delete"}, {GLFW_KEY_ESCAPE, "Escape", "Escape"},
    {GLFW_KEY_LEFT, "ArrowLeft", "ArrowLeft"}, {GLFW_KEY_RIGHT, "ArrowRight", "ArrowRight"}, {GLFW_KEY_UP, "ArrowUp", "ArrowUp"},
    {GLFW_KEY_DOWN, "ArrowDown", "ArrowDown"}, {GLFW_KEY_HOME, "Home", "Home"}, {GLFW_KEY_END, "End", "End"},
    {GLFW_KEY_PAGE_UP, "PageUp", "PageUp"}, {GLFW_KEY_PAGE_DOWN, "PageDown", "PageDown"},
};
std::string codeOf(int key) {
    if (key >= GLFW_KEY_A && key <= GLFW_KEY_Z) return std::string("Key") + char(key);
    if (key >= GLFW_KEY_0 && key <= GLFW_KEY_9) return std::string("Digit") + char(key);
    if (key >= GLFW_KEY_F1 && key <= GLFW_KEY_F12) return "F" + std::to_string(key - GLFW_KEY_F1 + 1);
    if (key == GLFW_KEY_SPACE) return "Space";
    if (key == GLFW_KEY_LEFT_SHIFT) return "ShiftLeft";
    if (key == GLFW_KEY_LEFT_CONTROL) return "ControlLeft";
    for (const Key& k : kKeys)
        if (k.glfw == key) return k.code;
    return {};
}
std::string utf8(unsigned c) {
    std::string s;
    if (c < 0x80) s += char(c);
    else if (c < 0x800) s += char(0xC0 | c >> 6), s += char(0x80 | (c & 63));
    else if (c < 0x10000) s += char(0xE0 | c >> 12), s += char(0x80 | (c >> 6 & 63)), s += char(0x80 | (c & 63));
    else s += char(0xF0 | c >> 18), s += char(0x80 | (c >> 12 & 63)), s += char(0x80 | (c >> 6 & 63)), s += char(0x80 | (c & 63));
    return s;
}

} // namespace

class Game {
public:
    Game(Pack& pack, bool dev, const std::string& script);
    ~Game();
    int run();

private:
    // the window
    void openWindow();
    void setFree(bool on);
    void toggleFullscreen(std::optional<bool> on);
    void onKey(int key, int action, int mods);
    void onChar(unsigned c);
    void onMouse(double x, double y);
    void onButton(int button, int action, int mods);
    // the level
    void loadLevel(const std::string& name);
    void levelReady();
    void ask(const std::string& what, const std::string& name, const std::string& data);
    void setValue(const std::string& key, const std::string& data, bool fromHud);
    void setPaused(bool on);
    void simulate(double seconds);
    int aimed() const;
    void playSounds();
    // the HUD
    void openHud();
    void hudSend(const char* op, const std::string& name = {}, const json& data = nullptr);
    void hudMessages();
    void broadcast(const std::string& name, const json& data);
    // drawing
    void quality(const std::string& name);
    void draw();
    void shot(const std::string& file);
    void step();
    void save();

    Pack& pack_;
    bool dev_;
    json info_;
    std::string saves_;
    std::map<std::string, std::string> values_;
    json settings_ = json::object();
    bool dirty_ = false;
    double savedAt_ = 0;

    GLFWwindow* window_ = nullptr;
    int fbW_ = 1, fbH_ = 1, winW_ = 1, winH_ = 1, oldRect_[4] = {80, 80, 1280, 720};
    std::unique_ptr<gpu::Device> gpu_;
    std::unique_ptr<SceneRenderer> scene_;
    std::string quality_ = "high";
    Camera camera_;
    WalkerParams body_;
    double fov_ = 60, sensitivity_ = 1;

    std::unique_ptr<Level> level_, next_;
    std::thread loader_;
    std::atomic<bool> loaded_{false};
    std::string wanted_;
    uint64_t materials_ = 1;

    RaccoonView* hud_ = nullptr;
    std::vector<uint8_t> picture_;
    uint32_t picW_ = 0, picH_ = 0;
    float scale_ = 1;

    Sound sound_;
    std::set<int> held_;
    bool paused_ = false, free_ = true, skipMotion_ = true, quit_ = false;
    double mouseX_ = 0, mouseY_ = 0;
    int pendingKey_ = 0;
    int aimedAt_ = -1;
    double told_ = 0, shownErrors_ = 0;

    std::vector<std::string> script_;
    size_t line_ = 0;
    double until_ = 0;
    bool scripted_ = false;
    GLFWcursor* hand_ = nullptr;
};

Game::Game(Pack& pack, bool dev, const std::string& script) : pack_(pack), dev_(dev), sound_(pack) {
    info_ = parse(pack.text("game.json"));
    if (!info_.is_object() || !info_["levels"].is_array() || info_["levels"].empty()) fail("This game has no levels.");
    if (num(info_, "format", 0, 0, 1e9) != 1) fail("This game was made for another version of the player.");
    saves_ = saveDirectory(str(info_, "id"));
    if (!saves_.empty()) {
        if (std::FILE* f = openFile(saves_ + "/save.json", "rb")) {
            std::string text;
            char buf[65536];
            for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) text.append(buf, n);
            std::fclose(f);
            const json s = parse(text);
            if (s.is_object()) {
                if (s.contains("values") && s["values"].is_object())
                    for (const auto& [k, v] : s["values"].items()) values_[k] = dump(v);
                if (s.contains("settings") && s["settings"].is_object()) settings_ = s["settings"];
                raccoon_set_storage(str(s, "hud").c_str());
            }
        }
    }
    const json& p = info_["player"];
    body_.height = num(p, "height", body_.height, 0.3, 4), body_.radius = num(p, "radius", body_.radius, 0.05, 1);
    body_.eyeHeight = num(p, "eyeHeight", body_.eyeHeight, 0.2, 4);
    body_.walkSpeed = num(p, "walkSpeed", body_.walkSpeed, 0, 50), body_.runSpeed = num(p, "runSpeed", body_.runSpeed, 0, 100);
    body_.jumpSpeed = num(p, "jumpSpeed", body_.jumpSpeed, 0, 30), body_.stepHeight = num(p, "stepHeight", body_.stepHeight, 0, 2);
    body_.maxSlopeDegrees = num(p, "maxSlope", body_.maxSlopeDegrees, 0, 89);
    body_.height = std::max(body_.height, 2 * body_.radius + 0.05), body_.eyeHeight = std::min(body_.eyeHeight, body_.height - 0.02);
    fov_ = num(p, "fov", 60, 20, 120);
    sensitivity_ = num(settings_, "sensitivity", num(p, "mouseSensitivity", 1, 0.1, 5), 0.05, 10);
    sound_.volume(num(settings_, "volume", 1, 0, 1));
    if (!script.empty()) {
        scripted_ = true;
        std::FILE* f = openFile(script, "rb");
        if (!f) fail("cannot read " + script);
        char buf[4096];
        while (std::fgets(buf, sizeof buf, f)) script_.push_back(std::string(buf, std::strcspn(buf, "\r\n")));
        std::fclose(f);
    }
}

Game::~Game() {
    if (loader_.joinable()) loader_.join();
    if (hud_) raccoon_close(hud_);
    level_.reset(), next_.reset();
    if (scene_) scene_->cleanup();
    scene_.reset(), gpu_.reset();
    if (window_) glfwDestroyWindow(window_);
    glfwTerminate();
}

void Game::openWindow() {
    static std::string why;
    glfwSetErrorCallback([](int, const char* text) { why = text ? text : ""; });
    if (!glfwInit()) fail("There is no screen to play on: " + why);
    const json& w = info_["window"];
    const std::string title = str(info_, "name", "Game");
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
    glfwWindowHint(GLFW_DEPTH_BITS, 24);
    glfwWindowHintString(GLFW_X11_CLASS_NAME, str(info_, "id", "game").c_str());
    glfwWindowHintString(GLFW_WAYLAND_APP_ID, str(info_, "id", "game").c_str());
    window_ = glfwCreateWindow(int(num(w, "width", 1280, 320, 16384)), int(num(w, "height", 720, 200, 16384)), title.c_str(), nullptr, nullptr);
    if (!window_) fail("This game needs OpenGL 3.3, which this computer's graphics driver does not offer.\n" + why);
    glfwSetWindowUserPointer(window_, this);
    glfwMakeContextCurrent(window_);
    glfwSwapInterval(1);
    if (const Pack::Bytes* png = pack_.read("icon.png")) {
        GLFWimage icon{};
        int n = 0;
        icon.pixels = stbi_load_from_memory(png->data(), int(png->size()), &icon.width, &icon.height, &n, 4);
        if (icon.pixels) glfwSetWindowIcon(window_, 1, &icon), stbi_image_free(icon.pixels);
    }
    hand_ = glfwCreateStandardCursor(GLFW_POINTING_HAND_CURSOR);
#define GAME(w) (*static_cast<Game*>(glfwGetWindowUserPointer(w)))
    glfwSetKeyCallback(window_, [](GLFWwindow* g, int key, int, int action, int mods) { GAME(g).onKey(key, action, mods); });
    glfwSetCharCallback(window_, [](GLFWwindow* g, unsigned c) { GAME(g).onChar(c); });
    glfwSetCursorPosCallback(window_, [](GLFWwindow* g, double x, double y) { GAME(g).onMouse(x, y); });
    glfwSetMouseButtonCallback(window_, [](GLFWwindow* g, int b, int action, int mods) { GAME(g).onButton(b, action, mods); });
    glfwSetScrollCallback(window_, [](GLFWwindow* g, double, double dy) {
        Game& me = GAME(g);
        if (me.hud_ && me.free_) raccoon_wheel(me.hud_, float(-dy * 60));
        else me.broadcast("wheel", dy);
    });
    glfwSetWindowFocusCallback(window_, [](GLFWwindow* g, int on) {
        if (!on) GAME(g).held_.clear();
    });

    gpu::GLSetup s;
    s.getProc = [](const char* name) { return reinterpret_cast<void*>(glfwGetProcAddress(name)); };
    s.size = [this](int& width, int& height) { width = fbW_, height = fbH_; };
    std::string error;
    gpu_ = gpu::createOpenGL(s, error);
    if (!gpu_) fail("Drawing could not start: " + error);
    scene_ = std::make_unique<SceneRenderer>(*gpu_, decode);
    if (!scene_->initialize(&error)) fail("Drawing could not start: " + error);
    std::printf("game: %s, on %s\n", title.c_str(), gpu_->description().c_str());
    std::fflush(stdout);
    quality(str(settings_, "quality", str(info_, "quality", "high")));
    if (flag(settings_, "fullscreen", flag(w, "fullscreen", false)) && !scripted_) toggleFullscreen(true);
}

void Game::quality(const std::string& name) {
    quality_ = name == "low" || name == "medium" ? name : "high";
    const bool high = quality_ == "high", low = quality_ == "low";
    const int side = low ? 1024 : high ? 4096 : 2048;
    scene_->setShadowMapSize(side, side);
    // The sharp shadow area: the whole of a small level, 40 m around the player in a large one.
    scene_->setSoftShadows(!low, level_ ? std::clamp(level_->radius * 1.2, 6.0, 40.0) : 40.0);
    scene_->setDetailReach(true);
    scene_->setMirrors(low ? 1 : 3);
    scene_->setReflections(low ? 0 : high ? 128 : 64);
    scene_->setGlobalIllumination(high ? 32 : 0);
}

void Game::setFree(bool on) {
    free_ = on;
    skipMotion_ = true;
    held_.clear();
    glfwSetInputMode(window_, GLFW_CURSOR, on ? GLFW_CURSOR_NORMAL : GLFW_CURSOR_DISABLED);
    if (glfwRawMouseMotionSupported()) glfwSetInputMode(window_, GLFW_RAW_MOUSE_MOTION, on ? GLFW_FALSE : GLFW_TRUE);
    if (hud_ && !on) raccoon_mouse_leave(hud_);
}

void Game::setPaused(bool on) {
    if (on != free_) setFree(on);
    if (on == paused_) return;
    paused_ = on;
    sound_.pause(on);
    hudSend("paused", {}, on);
}

void Game::toggleFullscreen(std::optional<bool> on) {
    const bool is = glfwGetWindowMonitor(window_) != nullptr, want = on.value_or(!is);
    if (want == is) return;
    if (want) {
        glfwGetWindowPos(window_, &oldRect_[0], &oldRect_[1]);
        glfwGetWindowSize(window_, &oldRect_[2], &oldRect_[3]);
        GLFWmonitor* m = glfwGetPrimaryMonitor();
        const GLFWvidmode* v = m ? glfwGetVideoMode(m) : nullptr;
        if (v) glfwSetWindowMonitor(window_, m, 0, 0, v->width, v->height, v->refreshRate);
    } else {
        glfwSetWindowMonitor(window_, nullptr, oldRect_[0], oldRect_[1], oldRect_[2], oldRect_[3], 0);
    }
    glfwSwapInterval(1);
    settings_["fullscreen"] = want, dirty_ = true;
}

// ---- input ----

void Game::onKey(int key, int action, int mods) {
    if (key == GLFW_KEY_F11 && action == GLFW_PRESS) return toggleFullscreen({});
    if (free_) {
        if (action == GLFW_RELEASE) return;
        if (key == GLFW_KEY_ESCAPE && !(hud_ && raccoon_editing(hud_))) return hud_ ? hudSend("escape") : ask("escape", {}, {});
        if (!hud_) return;
        const int m = (mods & GLFW_MOD_CONTROL ? RACCOON_CTRL : 0) | (mods & GLFW_MOD_SHIFT ? RACCOON_SHIFT : 0) | (mods & GLFW_MOD_ALT ? RACCOON_ALT : 0) |
                      (mods & GLFW_MOD_SUPER ? RACCOON_META : 0);
        for (const Key& k : kKeys)
            if (k.glfw == key) return raccoon_key(hud_, k.key, k.code, m, nullptr);
        if ((m & (RACCOON_CTRL | RACCOON_META)) && key >= GLFW_KEY_A && key <= GLFW_KEY_Z)
            return raccoon_key(hud_, std::string(1, char(key - 'A' + 'a')).c_str(), codeOf(key).c_str(), m, nullptr);
        pendingKey_ = key;   // (what it types comes next: onChar)
        return;
    }
    if (action == GLFW_PRESS) {
        held_.insert(key);
        if (key == GLFW_KEY_ESCAPE) return hud_ ? hudSend("escape") : ask("escape", {}, {});
        if (key == GLFW_KEY_E && level_ && level_->world && !paused_)
            if (const int e = aimed(); e >= 0) level_->world->use(e);
        if (const std::string code = codeOf(key); !code.empty()) broadcast("key", code);
    } else if (action == GLFW_RELEASE) {
        held_.erase(key);
        if (const std::string code = codeOf(key); !code.empty()) broadcast("keyup", code);
    }
}

void Game::onChar(unsigned c) {
    if (!free_ || !hud_) return;
    const std::string t = utf8(c);
    raccoon_key(hud_, t.c_str(), codeOf(pendingKey_).c_str(), 0, t.c_str());
    pendingKey_ = 0;
}

void Game::onMouse(double x, double y) {
    const double dx = x - mouseX_, dy = y - mouseY_;
    mouseX_ = x, mouseY_ = y;
    if (free_) {
        if (hud_) raccoon_mouse_move(hud_, float(x * fbW_ / std::max(1, winW_)), float(y * fbH_ / std::max(1, winH_)));
        return;
    }
    if (skipMotion_) return void(skipMotion_ = false);   // (the first may still be from before)
    if (level_ && level_->walker && !paused_) level_->walker->look(-dx * 0.0025 * sensitivity_, -dy * 0.0025 * sensitivity_);
}

void Game::onButton(int button, int action, int mods) {
    if (free_ && hud_) {
        const int m = (mods & GLFW_MOD_CONTROL ? RACCOON_CTRL : 0) | (mods & GLFW_MOD_SHIFT ? RACCOON_SHIFT : 0) | (mods & GLFW_MOD_ALT ? RACCOON_ALT : 0);
        raccoon_mouse_button(hud_, button == GLFW_MOUSE_BUTTON_RIGHT ? 2 : button == GLFW_MOUSE_BUTTON_MIDDLE ? 1 : 0, action == GLFW_PRESS, m);
        return;
    }
    if (free_) {
        if (action == GLFW_PRESS) setPaused(false);
        return;
    }
    if (action != GLFW_PRESS) return broadcast("mouseup", button);
    if (button == GLFW_MOUSE_BUTTON_LEFT && level_ && level_->world && !paused_)
        if (const int e = aimed(); e >= 0) level_->world->use(e);
    broadcast("mousedown", button);
}

// ---- the HUD ----

extern "C" const uint8_t* hudFile(void* pack, const char* path, size_t* size) {
    const Pack::Bytes* b = static_cast<Pack*>(pack)->read(std::string("ui/") + path);
    if (!b) return nullptr;
    *size = b->size();
    return b->data();
}

void Game::openHud() {
    const std::string page = str(info_, "ui");
    if (page.empty() || !pack_.has("ui/" + page)) return;
    json state = {{"name", str(info_, "name")}, {"version", str(info_, "version")}, {"dev", dev_}, {"paused", paused_}, {"level", ""}, {"loading", false}};
    state["levels"] = json::array();
    for (const json& l : info_["levels"]) state["levels"].push_back({{"name", str(l, "name")}, {"title", str(l, "title", str(l, "name"))}});
    state["values"] = json::object();
    for (const auto& [k, v] : values_) state["values"][k] = parse(v);
    std::string bridge = kBridge;
    const std::string mark = "__STATE__";
    bridge.replace(bridge.find(mark), mark.size(), dump(state));
    hud_ = raccoon_open(uint32_t(fbW_), uint32_t(fbH_), scale_, page.c_str(), bridge.c_str(), hudFile, &pack_);
}

void Game::hudSend(const char* op, const std::string& name, const json& data) {
    if (hud_) raccoon_send(hud_, dump({{"op", op}, {"name", name}, {"data", data}}).c_str());
}

// Something that happened, for the HUD and for the entities' scripts.
void Game::broadcast(const std::string& name, const json& data) {
    hudSend("send", name, data);
    if (level_ && level_->world && !paused_) level_->world->hear("send", name, dump(data));
}

void Game::setValue(const std::string& key, const std::string& data, bool fromHud) {
    if (key.empty() || key.size() > 256 || data.size() > (1u << 20) || (values_.size() >= 4096 && !values_.count(key))) return;
    if (data == "null") values_.erase(key);
    else values_[key] = data;
    dirty_ = true;
    if (!fromHud) hudSend("set", key, parse(data));
    else if (level_ && level_->world) level_->world->hear("set", key, data);
}

void Game::hudMessages() {
    while (hud_) {
        const char* text = raccoon_message(hud_);
        if (!text) break;
        const json m = parse(text);
        if (!m.is_object()) continue;
        const std::string op = str(m, "op"), name = str(m, "name");
        const json data = m.contains("data") ? m["data"] : json();
        if (op == "send") {
            if (level_ && level_->world) level_->world->hear("send", name, dump(data));
        } else if (op == "set") {
            setValue(name, dump(data), true);
        } else if (op == "menu") {
            setPaused(data.is_boolean() && data.get<bool>());
        } else if (op == "mouse") {
            setFree(data.is_boolean() && data.get<bool>());
        } else if (op == "sound") {
            SoundRequest r;
            r.name = name, r.spatial = false, r.entity = -2;
            r.gain = num(data, "gain", 1, 0, 4), r.pitch = num(data, "pitch", 1, 0.25, 4), r.loop = flag(data, "loop", false);
            sound_.take(r);
        } else if (op == "stopSounds") {
            SoundRequest r;
            r.entity = -2, r.stop = true;
            sound_.take(r);
        } else if (op == "volume" && data.is_number()) {
            settings_["volume"] = std::clamp(data.get<double>(), 0.0, 1.0), dirty_ = true;
            sound_.volume(settings_["volume"].get<double>());
        } else if (op == "sensitivity" && data.is_number()) {
            sensitivity_ = std::clamp(data.get<double>(), 0.05, 10.0);
            settings_["sensitivity"] = sensitivity_, dirty_ = true;
        } else if (op == "quality") {
            quality(name);
            settings_["quality"] = quality_, dirty_ = true;
        } else if (op == "fullscreen") {
            toggleFullscreen(data.is_boolean() ? std::optional<bool>(data.get<bool>()) : std::nullopt);
        } else if (op == "error") {
            std::fprintf(stderr, "%s\n", name.c_str());
            if (dev_) hudSend("error", name);
        } else {
            ask(op, name, dump(data));
        }
    }
}

// ---- the level ----

// What an entity's script or the HUD asks of the game.
void Game::ask(const std::string& what, const std::string& name, const std::string& data) {
    if (what == "send") hudSend("send", name, parse(data));
    else if (what == "set") setValue(name, data, false);
    else if (what == "level") wanted_ = name.empty() ? str(info_, "start") : name;   // (not from inside the level's own script)
    else if (what == "restart") wanted_ = level_ ? level_->name : str(info_, "start");
    else if (what == "quit") quit_ = true;
    else if (what == "escape") {   // nobody took it
        if (paused_) quit_ = true;
        else setPaused(true);
    }
}

void Game::loadLevel(const std::string& name) {
    if (loader_.joinable()) return;   // (one at a time: asked again when this one is done)
    std::string file;
    for (const json& l : info_["levels"])
        if (str(l, "name") == name) file = str(l, "file");
    wanted_.clear();
    if (file.empty()) {
        std::fprintf(stderr, "game: there is no level \"%s\"\n", name.c_str());
        if (dev_) hudSend("error", "There is no level \"" + name + "\"");
        return;
    }
    hudSend("loading", name);
    next_ = std::make_unique<Level>();
    next_->name = name;
    loaded_ = false;
    loader_ = std::thread([this, file, l = next_.get()] {
        try {
            l->load(pack_, file, body_);
        } catch (const std::exception& e) {
            l->error = e.what();
        }
        loaded_ = true;
    });
}

void Game::levelReady() {
    loader_.join();
    if (!next_->error.empty()) fail("The level \"" + next_->name + "\" could not be opened: " + next_->error);
    sound_.stopWorld();
    aimedAt_ = -1;
    level_ = std::move(next_);
    scene_->invalidate();
    level_->doc.materialsRevision = ++materials_;   // (its pictures are not the last level's)
    quality(quality_);
    camera_.setSceneRadius(level_->center, level_->radius);
    level_->world->onGame = [this](const std::string& what, const std::string& name, const std::string& data) { ask(what, name, data); };
    level_->world->start(level_->collision, values_);
    level_->walker->spawn(level_->spawn);
    level_->walker->setYaw(level_->spawnYaw);
    shownErrors_ = 0;
    if (paused_) sound_.pause(true);
    hudSend("level", level_->name);
}

int Game::aimed() const {
    if (!level_ || !level_->world || level_->world->count() == 0) return -1;
    double t = 0;
    int body = -1;
    if (!level_->collision.raycast(level_->walker->eye(), level_->walker->lookDirection(), 2.5, t, body) || body < 0) return -1;
    const int e = level_->world->entityOfBody(body);
    return level_->world->usable(e) ? e : -1;
}

// As Forma's Game Mode does it (src/app/GameMode.cpp).
void Game::simulate(double seconds) {
    Walker& walker = *level_->walker;
    GameWorld& world = *level_->world;
    auto holds = [&](int k) { return held_.count(k) != 0; };
    WalkInput in;
    in.forward = (holds(GLFW_KEY_W) ? 1 : 0) - (holds(GLFW_KEY_S) ? 1 : 0);
    in.strafe = (holds(GLFW_KEY_D) ? 1 : 0) - (holds(GLFW_KEY_A) ? 1 : 0);
    in.run = holds(GLFW_KEY_LEFT_SHIFT) || holds(GLFW_KEY_RIGHT_SHIFT);
    in.jump = holds(GLFW_KEY_SPACE);
    const double turn = 2.0 * seconds;
    walker.look(((holds(GLFW_KEY_LEFT) ? 1 : 0) - (holds(GLFW_KEY_RIGHT) ? 1 : 0)) * turn,
                ((holds(GLFW_KEY_UP) ? 1 : 0) - (holds(GLFW_KEY_DOWN) ? 1 : 0)) * turn * 0.7);
    walker.advance(seconds, in);
    if (walker.feet().z < level_->collision.floorZ() - 60) {   // fell out of the world
        walker.spawn(level_->spawn);
        broadcast("fell", nullptr);
    }
    world.update(seconds);
    const Vec3 facing(std::cos(walker.yaw()), std::sin(walker.yaw()), 0), side(std::sin(walker.yaw()), -std::cos(walker.yaw()), 0);
    const Vec3 wish = facing * in.forward + side * in.strafe;
    for (int i = 0; i < world.count(); ++i) {
        const EntityProps& props = world.entity(i).props;
        if (props.trigger()) {   // at the feet and at the eye, so a low one and a high one both notice
            world.setInside(i, world.contains(i, walker.feet() + Vec3(0, 0, 0.1)) || world.contains(i, walker.eye()));
            continue;
        }
        bool touching = false;
        for (const AnimPart& p : world.entity(i).parts) touching = touching || (p.body >= 0 && walker.touches(p.body, 0.08));
        world.setTouching(i, touching);
        if (touching && world.isPhysical(i) && wish.length2() > 0.01) {   // a person's shove
            const Vec3 to = wish.normalized();
            world.pushBy(i, to * (in.run ? 600.0 : 400.0), walker.feet() + Vec3(0, 0, 1.0) + to * walker.params().radius, seconds);
        }
    }
}

void Game::playSounds() {
    for (const SoundRequest& r : level_->world->takeSounds()) sound_.take(r);
    sound_.listener(level_->walker->eye(), level_->walker->lookDirection());
    sound_.update();
}

// ---- drawing ----

void Game::draw() {
    int w = 0, h = 0;
    if (!gpu_->beginFrame(w, h)) return;
    static Document nothing;   // (before the first level: the HUD over black)
    camera_.setViewport(fbW_, fbH_);
    camera_.perspective = true;
    camera_.fovY = fov_;
    if (level_) {
        camera_.eye = level_->walker->eye();
        camera_.target = camera_.eye + level_->walker->lookDirection() * 25.0;   // (its distance sets the near plane)
        camera_.up = Vec3(0, 0, 1);
    } else {
        RenderStyle& s = nothing.style;
        s.sky = s.ground = s.showAxes = s.showGuides = false;
        s.background = Color(0, 0, 0);
    }
    scene_->render(level_ ? level_->doc : nothing, camera_, Preview(), 1.0);
    if (hud_) {
        uint32_t pw = 0, ph = 0;
        if (const uint8_t* px = raccoon_picture(hud_, &pw, &ph)) picture_.assign(px, px + size_t(pw) * ph * 4), picW_ = pw, picH_ = ph;
        if (!picture_.empty()) scene_->drawOverlay(picture_.data(), int(picW_), int(picH_));
    }
    gpu_->endFrame();
}

void Game::shot(const std::string& file) {
    draw();
    gpu_->finish();
    std::vector<uint8_t> px;
    int w = 0, h = 0;
    if (!gpu_->readPixels(gpu::Texture{}, px, w, h) || w <= 0 || h <= 0) return void(std::fprintf(stderr, "no picture\n"));
    for (size_t k = 3; k < px.size(); k += 4) px[k] = 255;
    stbi_flip_vertically_on_write(1);
    std::printf("shot %s %dx%d: %s\n", file.c_str(), w, h, stbi_write_png(file.c_str(), w, h, 4, px.data(), w * 4) ? "ok" : "failed");
    std::fflush(stdout);
}

void Game::save() {
    dirty_ = false;
    if (saves_.empty()) return;
    json s = {{"settings", settings_}, {"values", json::object()}};
    for (const auto& [k, v] : values_) s["values"][k] = parse(v);
    if (hud_) s["hud"] = raccoon_storage(hud_);
    const std::string text = dump(s), part = saves_ + "/save.json.part", file = saves_ + "/save.json";
    std::FILE* f = openFile(part, "wb");
    if (!f) return;
    const bool whole = std::fwrite(text.data(), 1, text.size(), f) == text.size();
    if (std::fclose(f) != 0 || !whole) return;
    std::error_code ec;   // (never half a file: put in its place when it is all there)
    std::filesystem::rename(std::filesystem::path(std::u8string(part.begin(), part.end())), std::filesystem::path(std::u8string(file.begin(), file.end())), ec);
}

// ---- tests: a script of what the player does ----

void Game::step() {
    const double now = glfwGetTime();
    if (now < until_ || !level_ || loader_.joinable()) return;
    auto keyOf = [](const std::string& n) {
        if (n.size() == 1) return int(std::toupper(static_cast<unsigned char>(n[0])));
        return n == "space" ? GLFW_KEY_SPACE : n == "escape" ? GLFW_KEY_ESCAPE : n == "shift" ? GLFW_KEY_LEFT_SHIFT : n == "enter" ? GLFW_KEY_ENTER : 0;
    };
    while (line_ < script_.size()) {
        std::istringstream in(script_[line_++]);
        std::string what, a;
        in >> what;
        if (what == "wait") {
            double s = 0;
            in >> s;
            until_ = now + s;
            return;
        }
        if (what == "press") in >> a, onKey(keyOf(a), GLFW_PRESS, 0);
        else if (what == "release") in >> a, onKey(keyOf(a), GLFW_RELEASE, 0);
        else if (what == "look") {
            double yaw = 0, pitch = 0;
            in >> yaw >> pitch;
            level_->walker->look(yaw * kPi / 180 - level_->walker->yaw(), pitch * kPi / 180 - level_->walker->pitch());
        } else if (what == "mouse") {
            double x = 0, y = 0;
            in >> x >> y;
            onMouse(x, y);
        } else if (what == "click") {
            onButton(GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0), onButton(GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE, 0);
        } else if (what == "shot") {
            std::getline(in >> std::ws, a);
            shot(a);
        } else if (what == "say") {
            std::string data;
            in >> a;
            std::getline(in >> std::ws, data);
            hudSend("send", a, parse(data));
        } else if (what == "print") {
            const Vec3 f = level_->walker->feet();
            std::string v;
            for (const auto& [k, x] : values_) v += " " + k + "=" + x;
            std::printf("level %s, at %.2f %.2f %.2f, %s, aimed %s, %d sounds, %d errors%s\n", level_->name.c_str(), f.x, f.y, f.z, paused_ ? "paused" : "playing",
                        aimed() >= 0 ? level_->world->entity(aimed()).props.targetname.c_str() : "-", sound_.playing(), int(level_->world->errors().size()), v.c_str());
            std::fflush(stdout);
        }
    }
    if (scripted_) quit_ = true;
}

int Game::run() {
    glfwInitHint(GLFW_JOYSTICK_HAT_BUTTONS, GLFW_FALSE);
    openWindow();
    glfwGetFramebufferSize(window_, &fbW_, &fbH_);
    glfwGetWindowSize(window_, &winW_, &winH_);
    float sy = 1;
    glfwGetWindowContentScale(window_, &scale_, &sy);
    paused_ = flag(info_, "menuFirst", false);
    setFree(paused_);
    openHud();
    wanted_ = str(info_, "start", str(info_["levels"][0], "name"));
    double last = glfwGetTime();
    while (!quit_ && !glfwWindowShouldClose(window_)) {
        glfwPollEvents();
        int w = 0, h = 0;
        float s = 1;
        glfwGetFramebufferSize(window_, &w, &h);
        glfwGetWindowSize(window_, &winW_, &winH_);
        glfwGetWindowContentScale(window_, &s, &sy);
        if (w > 0 && h > 0 && (w != fbW_ || h != fbH_ || s != scale_)) {
            fbW_ = w, fbH_ = h, scale_ = s;
            if (hud_) raccoon_resize(hud_, uint32_t(w), uint32_t(h), s);
        }
        hudMessages();
        if (loader_.joinable() && loaded_) levelReady(), last = glfwGetTime();
        if (!wanted_.empty()) loadLevel(std::string(wanted_));
        if (scripted_) step();
        const double now = glfwGetTime(), dt = std::min(now - last, 0.25);   // (a stall is not one long step of falling)
        last = now;
        if (level_) {
            if (!paused_) simulate(dt);
            playSounds();
            const auto& errors = level_->world->errors();
            for (; shownErrors_ < double(errors.size()); ++shownErrors_)
                if (dev_) hudSend("error", errors[size_t(shownErrors_)]);
            if (const int a = paused_ ? -1 : aimed(); a != aimedAt_) {
                aimedAt_ = a;
                hudSend("aim", {}, a < 0 ? json() : json{{"name", level_->world->entity(a).props.targetname}, {"classname", level_->world->entity(a).props.classname}});
            }
            if (now - told_ > 0.1 && !paused_) {
                told_ = now;
                const Walker& p = *level_->walker;
                const Vec3 f = p.feet(), v = p.velocity();
                hudSend("player", {}, {{"x", f.x}, {"y", f.y}, {"z", f.z}, {"yaw", p.yaw() * 180 / kPi}, {"pitch", p.pitch() * 180 / kPi},
                                       {"speed", std::hypot(v.x, v.y)}, {"grounded", p.grounded()}});
            }
        }
        if (hud_ && free_) glfwSetCursor(window_, raccoon_over_link(hud_) ? hand_ : nullptr);
        if (dirty_ && now - savedAt_ > 3) savedAt_ = now, save();
        if (glfwGetWindowAttrib(window_, GLFW_ICONIFIED)) {
            glfwWaitEventsTimeout(0.1);
            continue;
        }
        draw();
        glfwSwapBuffers(window_);
    }
    hudMessages();
    save();
    return 0;
}

} // namespace game

int main(int argc, char** argv) {
    std::string file, script;
    bool dev = false, licenses = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--pack" && i + 1 < argc) file = argv[++i];
        else if (a == "--script" && i + 1 < argc) script = argv[++i];
        else if (a == "--dev") dev = true;
        else if (a == "--licenses") licenses = true;
        else if (a == "--version") return std::printf("Forma game player %s\n", FORMA_PLAYER_VERSION), 0;
    }
#ifdef _WIN32
    if (AttachConsole(ATTACH_PARENT_PROCESS)) std::freopen("CONOUT$", "w", stdout), std::freopen("CONOUT$", "w", stderr);
#endif
    game::Pack pack;
    std::string error;
    if (!pack.open(file.empty() ? game::ownFile() : file, error)) game::fail(error);
    if (licenses) {
        for (const std::string& n : pack.names())
            if (n.starts_with("licenses/")) std::printf("==== %s\n\n%s\n", n.c_str() + 9, pack.text(n).c_str());
        return 0;
    }
    return game::Game(pack, dev, script).run();
}
