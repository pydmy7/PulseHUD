#!/bin/sh
# Apple Metal HUD, scoped to the command below. No SDK or installation needed.
set -eu
if [ "${1-}" = "--" ]; then
    shift
fi
if [ "$#" -eq 0 ] || [ "$1" = "--help" ] || [ "$1" = "-h" ]; then
    echo 'Usage: sh pulsehud-metal.sh [--] Game.app|executable [args...]' >&2
    if [ "$#" -eq 0 ]; then exit 2; fi
    exit 0
fi

case "$1" in
    *.app|*.app/)
        app=${1%/}
        shift
        plist="$app/Contents/Info.plist"
        if [ ! -r "$plist" ] || ! name=$(/usr/bin/plutil -extract CFBundleExecutable raw -o - "$plist") ||
            [ -z "$name" ] || [ ! -f "$app/Contents/MacOS/$name" ]; then
            echo "PulseHUD: cannot resolve executable for $app" >&2
            exit 126
        fi
        set -- "$app/Contents/MacOS/$name" "$@"
        ;;
esac

# macOS /bin/sh can return 1 for a failed exec. Match the native launcher's
# exit codes for a missing command and for a path that cannot be executed.
case "$1" in
    */*)
        if [ ! -e "$1" ]; then
            echo "PulseHUD: no such file: $1" >&2
            exit 127
        fi
        if [ ! -f "$1" ] || [ ! -x "$1" ]; then
            echo "PulseHUD: cannot execute $1" >&2
            exit 126
        fi
        ;;
    *)
        if ! command -v "$1" >/dev/null 2>&1; then
            echo "PulseHUD: command not found: $1" >&2
            exit 127
        fi
        ;;
esac

unset MTL_HUD_CONFIG_FILE MTL_HUD_POSITION_X MTL_HUD_POSITION_Y
export MTL_HUD_ENABLED=1 MTL_HUD_ELEMENTS=fps MTL_HUD_ALIGNMENT=topright
export MTL_HUD_DISABLE_MENU_BAR=1
exec "$@"
