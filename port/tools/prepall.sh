#!/bin/sh
# Generates patched sources and headers (64-bit long -> u_long) in $1
P=$(cd "$(dirname "$0")/.." && (pwd -W 2>/dev/null || pwd)); D=$P/..; S=$D/src/ps2/veronica/prog; mkdir -p "$1"
PY=python3; command -v python3 >/dev/null || PY=python
L=$(grep -v '^#' "$P/tools/long64.txt"); set -e
for f in "$P"/patch/*.c; do
    n=$(basename "$f"); t=$1/$n
    if [ ! -e "$t" ] || [ "$f" -nt "$t" ] || [ "$P/tools/prep.py" -nt "$t" ]; then rm -f "$t"; $PY "$P/tools/prep.py" "$S/$n" "$f" "$t" </dev/null || { rm -f "$t"; exit 1; }; fi
done
$PY "$P/tools/headers.py" "$D" "$1" $L </dev/null
