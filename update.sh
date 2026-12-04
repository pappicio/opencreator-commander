#!/opt/bin/sh
set -eu
# Preserve the runtime port configuration; SSH credentials are never stored server-side.
DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
if [ ! -f "$DIR/../opencreator-mdns/opencreator-plugin.json" ]; then
    echo "WARNING: opencreator-mdns is not installed. Install it with:"
    echo "  oc-plugin install https://github.com/pappicio/opencreator-mdns"
fi
sh "$DIR/bin/setup.sh"
exit 0
