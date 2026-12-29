#!/bin/sh
# Run a command-line probe through each Metal HUD launcher. No GPU required.
set -eu
if [ "${1-}" = "--probe" ]; then
    [ "$#" -eq 4 ] && [ "$2" = "one argument" ] && [ "$3" = "" ] && [ "$4" = "--help" ] || exit 10
    [ "$MTL_HUD_ENABLED" = 1 ] && [ "$MTL_HUD_ELEMENTS" = fps ] || exit 11
    [ "$MTL_HUD_ALIGNMENT" = topright ] && [ "$MTL_HUD_DISABLE_MENU_BAR" = 1 ] || exit 12
    [ -z "${MTL_HUD_CONFIG_FILE+x}${MTL_HUD_POSITION_X+x}${MTL_HUD_POSITION_Y+x}" ] || exit 13
    exit 23
fi

export MTL_HUD_ENABLED=0 MTL_HUD_ELEMENTS=all MTL_HUD_ALIGNMENT=left MTL_HUD_DISABLE_MENU_BAR=0
export MTL_HUD_CONFIG_FILE=override MTL_HUD_POSITION_X=100 MTL_HUD_POSITION_Y=200
expect_status() {
    expected=$1
    shift
    status=0
    "$@" || status=$?
    if [ "$status" -ne "$expected" ]; then
        echo "Expected status $expected, got $status for $*" >&2
        exit 1
    fi
}

expect_status 0 "$@" --help
expect_status 2 "$@" --
expect_status 127 "$@" -- /missing/pulsehud/test/program
expect_status 127 "$@" -- pulsehud-nonexistent-test-program
expect_status 126 "$@" -- /bin
expect_status 126 "$@" -- "/missing/pulsehud/Test Game.app/"
expect_status 23 "$@" -- /bin/sh "$0" --probe "one argument" "" --help

if [ "$(uname -s)" = Darwin ]; then
    work=$(mktemp -d)
    trap 'rm -rf "$work"' EXIT
    app="$work/Test Game.app"
    mkdir -p "$app/Contents/MacOS"
    cp "$0" "$app/Contents/MacOS/Game Probe"
    chmod +x "$app/Contents/MacOS/Game Probe"
    cat > "$app/Contents/Info.plist" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
    <key>CFBundleExecutable</key><string>Game Probe</string>
    <key>CFBundlePackageType</key><string>APPL</string>
</dict></plist>
EOF
    expect_status 23 "$@" -- "$app/" --probe "one argument" "" --help
fi
