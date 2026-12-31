#!/opt/bin/sh
set -eu
BIN="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
if [ ! -x "$BIN/commander" ]; then
    echo "ERROR: native bin/commander is missing. Build it from native/ before starting the plugin."
    exit 1
fi
CONFIG="${COMMANDER_CONFIG:-/usr/data/opencreator/commander/config.json}"
if [ ! -f "$CONFIG" ]; then
    mkdir -p "$(dirname -- "$CONFIG")"
    printf '{"port": 8088}\n' > "$CONFIG"
    echo "Created $CONFIG (port 8088)."
fi
COMMANDER_PORT="$(sed -n 's/.*"port"[^0-9]*\([0-9][0-9]*\).*/\1/p' "$CONFIG" | head -n 1)"
COMMANDER_PORT="${COMMANDER_PORT:-8766}"
"$BIN/commander" navi add "OpenCreator Commander" "$COMMANDER_PORT" "" "M3,4H21V16H3V4M5,6V14H19V6H5M8,18H16V20H8V18Z" 90 ||
    echo "WARNING: Mainsail menu not changed."
echo "Web page: http://$(ip -4 route get 192.0.2.1 2>/dev/null | sed -n 's/.* src \([0-9.]*\).*/\1/p' | head -n 1):$COMMANDER_PORT"
