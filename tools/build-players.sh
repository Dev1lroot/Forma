#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# Builds the game player (player/) for the systems the Game Creator Companion makes games for, into
# build/share/Forma/players, from where Forma's build and its installation take them:
#
#   tools/build-players.sh [linux] [windows]     (both unless said)
#
# Animus and Raccoon come from beside Forma (../Animus, ../Raccoon). Linux: with zig, for glibc 2.31 and later
# (Raccoon's build.sh fetches zig, cargo-zigbuild and the AppImage runtime into its builds/.tools), else with this
# system's own compiler, and then only for systems as new as this one. Windows: MinGW-w64. Needs python3 with PIL,
# and mksquashfs.
set -euo pipefail
SRC="$(cd "$(dirname "$0")/.." && pwd)"
RACCOON="$(cd "${RACCOON_DIR:-$SRC/../Raccoon}" && pwd)"
TOOLS="$RACCOON/builds/.tools"
WORK="$SRC/build/players"
OUT="$SRC/build/share/Forma/players"
VERSION="$(sed -n 's/^project(Forma VERSION \([0-9.]*\).*/\1/p' "$SRC/CMakeLists.txt")"
JOBS="${JOBS:-$(nproc)}"
WANT="${*:-linux windows}"
mkdir -p "$OUT" "$WORK/res"
python3 "$SRC/player/res/make-res.py" "$SRC/packaging/forma.png" "$VERSION" "$WORK/res"

linux() {
    local lib flags=()
    if [ -x "$TOOLS/zigbin/zig" ] && [ -x "$TOOLS/bin/cargo-zigbuild" ]; then
        export PATH="$TOOLS/zigbin:$TOOLS/bin:$PATH"
        (cd "$RACCOON" && cargo zigbuild --release -p raccoon-embed --target x86_64-unknown-linux-gnu.2.31)
        lib="$RACCOON/target/x86_64-unknown-linux-gnu/release/libraccoon_embed.a"
        # zig as a compiler for CMake; the X11 and Wayland headers of this system (the libraries themselves are
        # opened when the game runs)
        mkdir -p "$WORK/zig/include"
        for h in X11 xkbcommon; do ln -sfn "/usr/include/$h" "$WORK/zig/include/$h"; done
        for h in /usr/include/wayland-*.h; do ln -sfn "$h" "$WORK/zig/include/$(basename "$h")"; done
        for c in cc c++; do
            printf '#!/bin/sh\nexec "%s" %s -target x86_64-linux-gnu.2.31 -isystem "%s" "$@"\n' "$TOOLS/zigbin/zig" "$c" "$WORK/zig/include" > "$WORK/zig/$c"
        done
        for c in ar ranlib; do printf '#!/bin/sh\nexec "%s" %s "$@"\n' "$TOOLS/zigbin/zig" "$c" > "$WORK/zig/$c"; done
        chmod +x "$WORK"/zig/{cc,c++,ar,ranlib}
        flags=(-DCMAKE_C_COMPILER="$WORK/zig/cc" -DCMAKE_CXX_COMPILER="$WORK/zig/c++" -DCMAKE_AR="$WORK/zig/ar" -DCMAKE_RANLIB="$WORK/zig/ranlib" -DX11_X11_LIB=X11)
        for h in X11 Xrandr Xinerama Xkb Xcursor Xi Xshape; do flags+=("-DX11_${h}_INCLUDE_PATH=$WORK/zig/include"); done   # (not all of /usr/include)
    else
        echo "build-players: no zig in $TOOLS: this player will only run on systems as new as this one" >&2
        (cd "$RACCOON" && cargo build --release -p raccoon-embed)
        lib="$RACCOON/target/release/libraccoon_embed.a"
    fi
    cmake -S "$SRC/player" -B "$WORK/linux" -Wno-dev -DRACCOON_DIR="$RACCOON" -DRACCOON_LIBRARY="$lib" "${flags[@]}"
    cmake --build "$WORK/linux" -j"$JOBS"
    # The AppImage: the runtime, then a squashfs whose icon and .desktop lie uncompressed, so that they can be written over.
    rm -rf "$WORK/AppDir"
    mkdir -p "$WORK/AppDir"
    install -m 755 "$WORK/linux/player" "$WORK/AppDir/AppRun"
    cp "$WORK/res/game.png" "$WORK/res/game.desktop" "$WORK/AppDir/"
    ln -s game.png "$WORK/AppDir/.DirIcon"
    rm -f "$WORK/player.squashfs"
    mksquashfs "$WORK/AppDir" "$WORK/player.squashfs" -root-owned -noappend -no-xattrs -comp zstd -quiet -no-progress -no-tailends -no-duplicates \
        -action 'uncompressed@name(game.*)' -action 'no-fragments@name(game.*)'
    cat "$TOOLS/runtime-x86_64" "$WORK/player.squashfs" > "$OUT/player-linux-x86_64.AppImage.part"
    chmod +x "$OUT/player-linux-x86_64.AppImage.part"
    mv "$OUT/player-linux-x86_64.AppImage.part" "$OUT/player-linux-x86_64.AppImage"
}

windows() {
    (cd "$RACCOON" && cargo build --release -p raccoon-embed --target x86_64-pc-windows-gnu)
    cmake -S "$SRC/player" -B "$WORK/windows" -Wno-dev -DCMAKE_TOOLCHAIN_FILE="$SRC/player/cmake/mingw-w64.cmake" -DRACCOON_DIR="$RACCOON" \
        -DRACCOON_LIBRARY="$RACCOON/target/x86_64-pc-windows-gnu/release/libraccoon_embed.a" -DPLAYER_RES="$WORK/res/player.rc"
    cmake --build "$WORK/windows" -j"$JOBS"
    cp "$WORK/windows/player.exe" "$OUT/player-windows-x86_64.exe"
}

for w in $WANT; do
    case "$w" in linux | windows) "$w" ;; *) echo "unknown system: $w" >&2; exit 1 ;; esac
done
python3 "$SRC/player/res/licenses.py" "$SRC" "$RACCOON" "$WORK/$w/_deps" "$OUT/licenses"
ls -la "$OUT"
