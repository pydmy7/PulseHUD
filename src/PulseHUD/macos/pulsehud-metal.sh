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

unset MTL_HUD_CONFIG_FILE MTL_HUD_POSITION_X MTL_HUD_POSITION_Y
export MTL_HUD_ENABLED=1 MTL_HUD_ELEMENTS=fps MTL_HUD_ALIGNMENT=topright
export MTL_HUD_DISABLE_MENU_BAR=1
exec "$@"
