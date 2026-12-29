#!/bin/sh
# xvfb-run supplies an isolated X server. Also hide the default wayland-0
# socket, which some vkcube builds probe even with WAYLAND_DISPLAY unset.
set -eu
unset WAYLAND_DISPLAY WAYLAND_SOCKET
XDG_RUNTIME_DIR=$(mktemp -d)
export XDG_RUNTIME_DIR
export XDG_SESSION_TYPE=x11
"$1" -- "$2" &
hud=$!
cleanup() {
    kill -TERM "$hud" 2>/dev/null || true
    wait "$hud" || true
    rmdir "$XDG_RUNTIME_DIR" || true
}
trap cleanup EXIT

# The X11 window title is updated only after painting the new FPS pixels.
# Check the whole path, including Vulkan loader discovery and frame delivery.
first=0
attempt=0
while [ "$attempt" -lt 80 ] && kill -0 "$hud" 2>/dev/null; do
    sleep 0.25
    attempt=$((attempt + 1))
    if "$3" -root -tree | grep -E '"PulseHUD - FPS [1-9][0-9]*"'; then
        # A single brief burst expires after 1.5 seconds.
        if [ "$first" -eq 0 ]; then
            first=$attempt
        elif [ $((attempt - first)) -ge 7 ]; then
            exit 0
        fi
    fi
done
"$3" -root -tree >&2
echo 'PulseHUD failed to display a positive FPS for vkcube.' >&2
exit 1
