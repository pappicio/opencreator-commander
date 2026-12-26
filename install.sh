#!/bin/sh
set -eu

# Other side (SoC / SBC), mDNS, API Server and Mode Monitor: asks, and installs only what is missing. Never fatal.
sh "$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)/scripts/oc-peer.sh" soc "${1:-}" || true

# opencreator-mdns provides opencreatorsoc.local / opencreatorsbc.local.
# New install: required. Update of an installed plugin: only a warning.
PLUGINS_DIR="$(dirname -- "${OC_PLUGIN_DIR:-/usr/data/opencreator/plugins/this}")"
if [ ! -f "$PLUGINS_DIR/opencreator-mdns/opencreator-plugin.json" ]; then
    if [ "${1:-}" = "--update" ]; then
        echo "WARNING: opencreator-mdns is not installed. Install it with:"
        echo "  oc-plugin install https://github.com/pappicio/opencreator-mdns"
    else
        echo "ERROR: opencreator-mdns is required. Install it first, then retry:"
        echo "  oc-plugin install https://github.com/pappicio/opencreator-mdns"
        exit 1
    fi
fi

SCRIPT_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
COMMANDER_BIN="$SCRIPT_DIR/bin/commander"
if [ ! -f "$COMMANDER_BIN" ]; then
    echo "ERROR: native bin/commander is missing. Build it first from native/ with the Ingenic CROSS_COMPILE toolchain."
    exit 1
fi
chmod +x "$COMMANDER_BIN"
OPKG="${OPKG:-/opt/bin/opkg}"
BIN_DIR="${BIN_DIR:-/opt/bin}"
SBIN_DIR="${SBIN_DIR:-/opt/sbin}"

DEFAULT_ROUTE="$(ip -4 route show default 2>/dev/null | head -n 1 || true)"
LAN_CIDR=""

if [ -n "$DEFAULT_ROUTE" ]; then
    LAN_IF="$(printf '%s\n' "$DEFAULT_ROUTE" | sed -n 's/.* dev \([^ ]*\).*/\1/p')"
    if [ -n "$LAN_IF" ]; then
        LAN_CIDR="$(
            ip -o -4 addr show dev "$LAN_IF" scope global 2>/dev/null |
            awk '
            NR == 1 {
                split($4, a, "/")
                split(a[1], ip, ".")
                prefix = a[2]
                for (i = 1; i <= 4; i++) {
                    bits = prefix - (i - 1) * 8
                    if (bits >= 8) net[i] = ip[i]
                    else if (bits <= 0) net[i] = 0
                    else {
                        block = 2 ^ (8 - bits)
                        net[i] = int(ip[i] / block) * block
                    }
                }
                printf "%d.%d.%d.%d/%d\n", net[1], net[2], net[3], net[4], prefix
                exit
            }'
        )"
    fi
fi

if [ -z "$LAN_CIDR" ]; then
    echo "ERROR: Could not detect the LAN network."
    exit 1
fi

if [ ! -x "$OPKG" ]; then
    echo "ERROR: Entware package manager not found: $OPKG"
    exit 1
fi

is_installed() {
    "$OPKG" list-installed |
        awk -v name="$1" '$1 == name { found = 1 } END { exit !found }'
}

MISSING=""

for PACKAGE in tmux htop less lsof nano vim-full mc tree ncdu iftop iperf3 coreutils-ls bash; do
    if is_installed "$PACKAGE"; then
        echo "Already installed: $PACKAGE"
    else
        echo "Missing: $PACKAGE"
        MISSING="$MISSING $PACKAGE"
    fi
done

if [ -n "$MISSING" ]; then
    echo "Updating Entware package indexes..."
    "$OPKG" update

    echo "Installing missing terminal dependencies:$MISSING"
    "$OPKG" install $MISSING
fi

# tmux may need newer ncurses libraries than the ones already installed
# (e.g. "undefined symbol: tiparm_s"): opkg install does not upgrade them.
echo "Checking ncurses libraries..."
if "$OPKG" update; then
    "$OPKG" upgrade terminfo libncurses libncursesw ||
        echo "WARNING: ncurses upgrade failed; tmux may not start."
else
    echo "WARNING: Could not update package indexes; ncurses not checked."
fi

for PROGRAM in tmux htop less lsof nano vim mc tree ncdu iftop iperf3 bash; do
    if [ ! -x "$BIN_DIR/$PROGRAM" ] && [ ! -x "$SBIN_DIR/$PROGRAM" ]; then
        echo "ERROR: Required program is missing: $PROGRAM"
        exit 1
    fi
    echo "Verified: $PROGRAM"
done

if [ ! -x /opt/libexec/ls-coreutils ]; then
    echo "WARNING: GNU ls not found; file type colors will be limited."
fi

chmod +x "$SCRIPT_DIR/bin/commander.sh"

sh "$SCRIPT_DIR/bin/setup.sh"

echo "OpenCreator Commander installed."
echo "Sign in with a local Creator 5 SSH username and password."
echo "Allowed network: $LAN_CIDR and loopback."
