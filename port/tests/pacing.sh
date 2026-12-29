#!/bin/sh
# Frame pacing test: pacing.sh [SDL_INCLUDE_DIR]. Linux. Without the folder: SDL's headers from the SDK that tools/mister/build.sh downloaded.
set -eu
p=$(cd "$(dirname "$0")/.." && pwd); t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
i=${1:-}
[ -n "$i" ] || { tar xzf "$p"/build-mister/pinedra-sdk-*.tar.gz -C "$t" --strip-components=1; i=$t/include/SDL2; }
${CC:-cc} -O1 -w -D_GNU_SOURCE -DCVX_PINEDRA -I"$i" -o "$t/pacing" "$p/tests/pacing.c" "$p/sys/host.c" -ldl
unset PND_VSYNC PND_HZ PND_VRR
"$t/pacing"
