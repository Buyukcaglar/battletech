#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Run a Genesis game's headless build: tools/genrun.sh GAME FRAMES EVERY [options]; pictures on build/shots/GAME.png
cd "$(dirname "$0")/.." || exit 1
g=$1; n=$2; e=$3; shift 3
rom=$(python -c "import sys;sys.path.insert(0,'tools');import games;print(games.find(['_references','games'])['$g'])")
d=build/shots/$g; rm -rf "$d"; mkdir -p "$d" build/misses
"build/bin/${g}_headless.exe" "$rom" --frames "$n" --every "$e" --shots "$d" --misses "build/misses/$g.txt" "$@"
python tools/sheet.py "build/shots/$g.png" "$d"
