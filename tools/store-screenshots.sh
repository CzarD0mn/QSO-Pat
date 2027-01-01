#!/usr/bin/env bash
# The CardputerZero store screenshots (320x170 PNGs, listed in
# app-builder.json): QSO-Pat's demo mode on a file framebuffer, one screen
# per run. Needs a build (make) and python3-pil. Pat, the modems and Hamlib
# are the stand-ins in tools/store-stubs (pinned versions, a sample session
# with placeholder calls); nothing opens a sound card, serial port or radio.
#   usage: tools/store-screenshots.sh [OUTDIR]   (default packaging/store/screenshots)
set -euo pipefail
cd "$(dirname "$0")/.."
out="${1:-packaging/store/screenshots}"
[[ -x build/qso-pat ]] || make
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export HOME="$tmp/home" XDG_CONFIG_HOME="$tmp/home/.config" XDG_STATE_HOME="$tmp/home/.state" \
  XDG_DATA_HOME="$tmp/home/.data" FBSHOT_SCALE=1 PATH="$PWD/tools/store-stubs:$PATH"
mkdir -p "$out" "$HOME"
shot() { # name, keys
  python3 tools/fbshot.py "$tmp/$1" 320x170 "wait:1.5 $2 wait:1 shot:$1" >/dev/null
  cp "$tmp/$1/$1.png" "$out/$1.png"
  echo "$out/$1.png"
}
shot 01-home ""
shot 02-setup "DOWN DOWN DOWN DOWN DOWN DOWN DOWN DOWN ENTER wait:1.5"
shot 03-modems "DOWN DOWN DOWN DOWN DOWN ENTER wait:1"
# Connect: ARDOP to N0CALL-10 on 7102 kHz; the busy check can't hear (no
# sound card), so it asks and y calls anyway.
shot 04-session "DOWN DOWN DOWN DOWN ENTER wait:1 DOWN ENTER wait:0.5 n 0 c a l l SYM71 1 0 ENTER wait:0.5 \
DOWN DOWN ENTER wait:0.5 7 1 0 2 ENTER wait:0.5 c wait:2 y wait:3.5"
