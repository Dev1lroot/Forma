#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-or-later
# Runs the scripted UI self-test on a private virtual X server (Xvfb) so that
# nothing is shown on the real desktop. Usage: tools/headless-selftest.sh [build-dir]
BUILD_DIR="${1:-build}"
# Private settings and data too, so the test never touches the user's recent
# files, theme, preferences, prefabs or materials.
CONFIG_DIR="$(mktemp -d)"
trap 'rm -rf "$CONFIG_DIR"' EXIT
env -u WAYLAND_DISPLAY -u QT_QPA_PLATFORMTHEME XDG_CONFIG_HOME="$CONFIG_DIR" XDG_DATA_HOME="$CONFIG_DIR/data" \
    QT_QPA_PLATFORM=xcb LIBGL_ALWAYS_SOFTWARE=1 \
    xvfb-run -a -s "-screen 0 1600x1000x24" "$BUILD_DIR/forma" --selftest
