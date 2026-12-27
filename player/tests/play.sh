#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# Makes a game with the Game Creator Companion and plays it on a virtual screen, as an .AppImage and, with Wine, as an
# .exe:  player/tests/play.sh FORMA-GAME-CREATOR FORMA_GAME_LEVEL [linux] [windows]
# Skipped (77): no players built (tools/build-players.sh), no xvfb-run, no python3 with PIL.
set -euo pipefail
CREATOR="$1" LEVELS="$2"; shift 2
WANT="${*:-linux windows}"
PLAYERS="${FORMA_PLAYERS:-$(dirname "$CREATOR")/share/Forma/players}"
for t in xvfb-run python3; do command -v $t >/dev/null || { echo "no $t"; exit 77; }; done
python3 -c "import PIL" 2>/dev/null || { echo "no PIL"; exit 77; }
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
export HOME="$T/home" XDG_CONFIG_HOME="$T/config" XDG_DATA_HOME="$T/data" FORMA_GAME_SILENT=1 LIBGL_ALWAYS_SOFTWARE=1
# Never on the real screen: without WAYLAND_DISPLAY, Wayland's default socket in the runtime folder would still be found.
unset WAYLAND_DISPLAY WAYLAND_SOCKET DISPLAY
export XDG_SESSION_TYPE=x11 XDG_RUNTIME_DIR="$T/run"
mkdir -p "$HOME"
mkdir -m 700 "$XDG_RUNTIME_DIR"
GAME="$("$CREATOR" --create "$T/project" 'Tëst Game')"
DIR="$(dirname "$GAME")"
"$LEVELS" "$DIR/levels"
cat > "$DIR/ui/index.html" <<'H'
<!DOCTYPE html><meta charset="utf-8"><link rel="stylesheet" href="style.css">
<style>body{margin:0;background:transparent}#bar{position:fixed;left:0;top:0;width:100%;height:60px;background:#00ff00}
#go{position:fixed;left:100px;top:200px;width:200px;height:80px;border:0;background:#ff00ff}</style>
<div id="bar"></div><button id="go" hidden>next</button>
<script>
game.on("pressed", d => { bar.style.background = d.n >= 2 ? "#0000ff" : "#ffff00"; game.set("heard", d.by); go.hidden = false; game.menu(true); });
go.onclick = () => { game.send("next", { word: "héllo" }); game.menu(false); };
game.on("aim", a => game.set("aimed", a ? a.name : "none"));
</script>
H
python3 - "$GAME" "$DIR" <<'P'
import json, math, struct, sys, wave
from PIL import Image
f = sys.argv[1]; g = json.load(open(f))
g["levels"] = [{"name": n, "file": f"levels/{n}.scena"} for n in ("first", "second")]
g.update(start="first", icon="icon.png", author="Someone", quality="low")
g["window"].update(width=800, height=600)
json.dump(g, open(f, "w"))
Image.new("RGBA", (100, 100), (255, 120, 0, 255)).save(sys.argv[2] + "/icon.png")
w = wave.open(sys.argv[2] + "/sounds/beep.wav", "wb"); w.setnchannels(1); w.setsampwidth(2); w.setframerate(22050)
w.writeframes(b"".join(struct.pack("<h", int(8000 * math.sin(k / 8))) for k in range(8000)))
P
"$CREATOR" --build "$GAME" --linux "$T/game.AppImage" --windows "$T/game.exe" || { [ -d "$PLAYERS" ] || { echo "no players"; exit 77; }; exit 1; }

play() {   # NAME PROGRAM... : the first time and, its count kept, again
    local name=$1; shift
    for run in 1 2; do
        printf '%s\n' "wait 1.5" print "shot $name-$run-a.png" "press e" "release e" "wait 1" print "shot $name-$run-b.png" \
            "mouse 200 240" click "wait 4" print "shot $name-$run-c.png" "press w" "wait 1" "release w" print > "$T/$name.txt"
        (cd "$T" && timeout 120 xvfb-run -a -s "-screen 0 1024x768x24" "$@" --script "$name.txt") > "$T/$name-$run.log" 2>&1 || { cat "$T/$name-$run.log"; echo "$name: the game failed"; return 1; }
        python3 - "$T" "$name" "$run" <<'P'
import re, sys
from PIL import Image
t, name, run = sys.argv[1], sys.argv[2], int(sys.argv[3])
log = open(f"{t}/{name}-{run}.log", encoding="utf-8", errors="replace").read()
said = re.findall(r"^level .*", log, re.M)
bad = []
def check(what, ok):
    print(("ok   " if ok else "FAIL ") + f"{name} {run}: {what}")
    if not ok: bad.append(what)
def pixel(shot, x, y):
    return Image.open(f"{t}/{name}-{run}-{shot}.png").convert("RGB").getpixel((x, y))
red, green, blue = (lambda p: p[0] > 1.6 * max(p[1], p[2]) and p[0] > 60), (0, 255, 0), (lambda p: p[2] > 1.5 * max(p[0], p[1]) and p[2] > 50)
check("four reports", len(said) == 4)
if len(said) == 4:
    check("starts in the first level, playing, aiming at the button", "level first" in said[0] and "playing" in said[0] and "aimed red" in said[0])
    check("the button counts, the HUD answers, its menu pauses", f"pressed={run}" in said[1] and 'heard="red"' in said[1] and "paused" in said[1])
    check("its sound plays", re.search(r"1 sounds", said[1]) is not None)
    check("a click on the page's button opens the second level", "level second" in said[2] and "said=" in said[2] and "playing" in said[2])
    check("the second level is silent", "0 sounds" in said[2])
    at = [[float(v) for v in re.search(r"at (\S+) (\S+) (\S+),", s).groups()] for s in said[2:]]
    check("W walks forward, up to the wall", at[1][0] > at[0][0] + 1 and at[1][0] < 3)
    check("no script errors", all("0 errors" in s for s in said))
check("the world shows behind the HUD", red(pixel("a", 400, 330)))
check("the HUD over it", pixel("a", 400, 20) == green)
check("the HUD changed", pixel("b", 400, 20) == ((255, 255, 0) if run == 1 else (0, 0, 255)) and pixel("b", 115, 212) == (255, 0, 255))
check("the second level's wall", blue(pixel("c", 400, 330)))
if bad: print(log); sys.exit(1)
P
    done
}
rc=0
for w in $WANT; do
    case "$w" in
        linux) APPIMAGE_EXTRACT_AND_RUN=1 play linux "$T/game.AppImage" || rc=1
               python3 - "$T/game.AppImage" <<'P' || rc=1
import subprocess, sys, tempfile
from PIL import Image
with tempfile.TemporaryDirectory() as d:
    subprocess.run([sys.argv[1], "--appimage-extract"], cwd=d, check=True, capture_output=True)
    ok = "Name=Tëst Game\n" in open(d + "/squashfs-root/game.desktop", encoding="utf-8").read() and Image.open(d + "/squashfs-root/.DirIcon").convert("RGB").getpixel((128, 128)) == (255, 120, 0)
print(("ok  " if ok else "FAIL") + " linux: its own name and icon"); sys.exit(not ok)
P
               ;;
        windows) if command -v wine >/dev/null; then WINEDEBUG=-all WINEPREFIX="$T/wine" play windows wine "$T/game.exe" || rc=1; else echo "no wine: the .exe is not played"; fi ;;
    esac
done
[ -z "${KEEP:-}" ] || cp -r "$T"/*.png "$T"/*.log "$T"/game.* "$KEEP"/
exit $rc
