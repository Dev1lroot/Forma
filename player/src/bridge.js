// The page's side of the game: window.game. (docs/GAMES.md says what each does.) Runs before any script of the page.
(function (post) {
    "use strict";
    const first = __STATE__;
    const heard = new Map(), values = Object.assign(Object.create(null), first.values);
    let paused = first.paused, level = first.level, player = null, aim = null, loading = first.loading;
    const tell = (op, name, data) => post(JSON.stringify({ op, name: name === undefined ? "" : String(name), data: data === undefined ? null : data }));
    const call = (name, data) => {
        const fns = heard.get(name);
        if (fns) for (const fn of [...fns]) { try { fn(data); } catch (e) { console.error(e); tell("error", "HUD: " + (e && e.stack ? e.message + " " + e.stack.split("\n")[0] : e)); } }
        return !!fns && fns.size > 0;
    };
    const game = {
        name: first.name, version: first.version, levels: first.levels,
        get level() { return level; },
        get loading() { return loading; },
        get paused() { return paused; },
        get player() { return player; },
        get aim() { return aim; },
        on(name, fn) {
            if (!heard.has(name)) heard.set(name, new Set());
            heard.get(name).add(fn);
            return () => heard.get(name).delete(fn);
        },
        send(name, data) { tell("send", name, data); },
        set(key, value) { values[key] = value; tell("set", key, value); call("set:" + key, value); },
        get(key, otherwise) { return key in values ? values[key] : otherwise; },
        watch(key, fn) { if (key in values) fn(values[key]); return game.on("set:" + key, fn); },
        menu(on) { on = on === undefined ? !paused : !!on; tell("menu", "", on); },
        mouse(free) { tell("mouse", "", !!free); },
        start(name) { tell("level", name === undefined ? "" : name); },
        restart() { tell("restart"); },
        quit() { tell("quit"); },
        sound(name, options) { tell("sound", name, options || {}); },
        stopSounds() { tell("stopSounds"); },
        volume(v) { tell("volume", "", Number(v)); },
        sensitivity(v) { tell("sensitivity", "", Number(v)); },
        quality(name) { tell("quality", name); },
        fullscreen(on) { tell("fullscreen", "", on === undefined ? null : !!on); },
    };
    Object.defineProperty(globalThis, "game", { value: Object.freeze(game), enumerable: true });
    if (first.dev) {   // tried out from the Companion: what goes wrong shows
        const show = text => {
            const box = document.createElement("div");
            box.textContent = text;
            box.style.cssText = "position:fixed;left:8px;bottom:" + (8 + 26 * document.querySelectorAll("[data-game-error]").length) + "px;z-index:2147483647;background:rgba(150,20,20,.85);color:#fff;font:13px sans-serif;padding:3px 8px;border-radius:3px";
            box.setAttribute("data-game-error", "");
            (document.body || document.documentElement).appendChild(box);
        };
        game.on("error", show);
        addEventListener("error", e => show("HUD: " + e.message));
        addEventListener("unhandledrejection", e => show("HUD: " + (e.reason && e.reason.message || e.reason)));
    }
    return text => {
        const m = JSON.parse(text);
        switch (m.op) {
        case "send": call(m.name, m.data); break;
        case "set": values[m.name] = m.data; call("set:" + m.name, m.data); break;
        case "player": player = m.data; call("player", player); break;
        case "aim": aim = m.data; call("aim", aim); break;
        case "paused": paused = m.data; call("paused", paused); break;
        case "loading": loading = true; call("loading", m.name); break;
        case "level": level = m.name; loading = false; call("level", level); break;
        case "escape": if (!call("escape")) tell("escape"); break;
        case "error": call("error", m.name); break;
        }
    };
})
