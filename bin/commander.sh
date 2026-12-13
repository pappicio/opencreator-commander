#!/opt/bin/sh
BASE="$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)"
exec "$BASE/bin/commander" serve
