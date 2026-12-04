#!/opt/bin/sh
set -eu
# Keep the runtime directory/configuration so reinstalling does not alter other data.
BIN="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)/bin"
CONFIG="${COMMANDER_CONFIG:-/usr/data/opencreator/commander/config.json}"
COMMANDER_PORT="$(sed -n 's/.*"port"[^0-9]*\([0-9][0-9]*\).*/\1/p' "$CONFIG" 2>/dev/null | head -n 1 || true)"
COMMANDER_PORT="${COMMANDER_PORT:-8766}"
"/usr/data/python-hf/bin/python3" -I "$BIN/oc_navi.py" remove "OpenCreator Commander" "$COMMANDER_PORT" "" "M3,4H21V16H3V4M5,6V14H19V6H5M8,18H16V20H8V18Z" 90 ||
    echo "WARNING: Mainsail menu not changed."
exit 0
