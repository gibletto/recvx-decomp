#!/bin/sh
# Records what the cameras of every room see: record.sh PROGRAM DISC OUT TOUR|BOT SEED [FRAMES]
#   PROGRAM: a PC build with -DCVX_RECORD=ON. DISC: your disc image. Results: OUT/TOUR1/ROOM.txt and so on, for make.py.
# TOUR moves the camera over every area of every cut. BOT plays by itself.
# ROOMS="0060 5630": only those. JOBS=n at a time (8). VIS=vis.bin: checks that file too.
set -eu
[ $# -ge 5 ] || { sed -n '2,6s/^# *//p' "$0"; exit 1; }
full() { (cd "$(dirname "$1")" && printf '%s/%s' "$(pwd -W 2> /dev/null || pwd)" "$(basename "$1")"); }
src=$(cd "$(dirname "$0")/../../../src/ps2/veronica/prog" && pwd)
prog=$(full "$1") disc=$(full "$2"); mkdir -p "$3/$4$5"; out=$(cd "$3/$4$5" && pwd)
[ -z "${VIS:-}" ] || VIS=$(full "$VIS")
export CVX_FAST=1 CVX_HIDE=1 CVX_FRAMES="${6:-4000}" CVX_SAVE=save CVX_SCRIPT=../new-game.txt "CVX_$4=$5" CVX_VIS="${VIS:-0}"
echo @game > "$out/new-game.txt"; rm -f "$out/failed.lst"
one() {
    n=$1; s=${n%???}; r=${n#?}; r=${r%?}; mkdir -p "$out/$n"; cd "$out/$n"
    CVX_ROOM=$s,${r#0},${n#???} CVX_VISREC=../$n.txt timeout "${TIME:-300}" "$prog" "$disc" > out.log 2>&1 < /dev/null || echo "$n ended with $?" >> ../failed.lst
    cd ..; rm -rf "./$n"
}
i=0
for n in ${ROOMS:-$(grep -o '"RM_[0-9]*\.RDX"' "$src/ps2_dvd_image.c" | tr -dc '0-9\n')}; do
    one "$n" &
    i=$((i + 1)); [ $((i % ${JOBS:-8})) != 0 ] || wait
done; wait
rm "$out/new-game.txt"; echo "$4$5: $(ls "$out" | grep -c '^[0-9]*\.txt$') rooms, $(cat "$out"/*.txt | grep -c '^[KS]') views"
[ ! -f "$out/failed.lst" ] || cat "$out/failed.lst"
