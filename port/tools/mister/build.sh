#!/bin/sh
# Usage: port/tools/mister/build.sh VERSION OUTDIR (Linux, or Git Bash with Docker Desktop)
# Output: OUTDIR/cvx-collection-VERSION.tar.gz and .sha256. Requires Docker and the cri and katana submodules.

set -eu
v=${1:?usage: build.sh VERSION OUTDIR} out=${2:?usage: build.sh VERSION OUTDIR}
case $v in *[!0-9A-Za-z._-]*) echo "build.sh: a version has letters, digits, dots and dashes" >&2; exit 1 ;; esac
port=$(cd "$(dirname "$0")/../.." && pwd); root=$(cd "$port/.." && pwd); b=$port/build-mister
[ -e "$root/include/recvx-decomp-cri/cri" ] && [ -e "$root/include/recvx-decomp-katana/KATANA" ] || {
    echo "build.sh: first: git submodule update --init include/recvx-decomp-cri include/recvx-decomp-katana" >&2; exit 1; }
# Use the commit time for reproducible packages
SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-$(git -C "$port" log -1 --format=%ct 2> /dev/null || echo 0)}
mkdir -p "$out" "$b"; out=$(cd "$out" && pwd)
host() { (cd "$1" && { pwd -W 2> /dev/null || pwd; }); }

# Pinedra SDK
SDK=0.5.86 SHA=c1702c9c6d609b8e1dffb62610deee37f4a39c4b8664cdf976b1050e3dfaab30
t=$b/pinedra-sdk-$SDK.tar.gz
[ -f "$t" ] || { curl -fsSL --retry 3 -m 300 -o "$t.part" "https://github.com/catallo/pinedra-gpu/releases/download/driver-v$SDK/pinedra-sdk-$SDK.tar.gz"; mv "$t.part" "$t"; }
echo "$SHA  $t" | sha256sum -c - > /dev/null || { rm -f "$t"; echo "build.sh: the SDK is not the one pinned" >&2; exit 1; }

docker build -q -t cvx-mister-gcc "$(host "$port/tools/mister")" > /dev/null
MSYS_NO_PATHCONV=1 docker run --rm -v "$(host "$root"):/src:ro" -v "$(host "$b"):/b" -v "$(host "$out"):/out" \
    -e V="$v" -e SDK="$SDK" -e SOURCE_DATE_EPOCH="$SOURCE_DATE_EPOCH" -e OWNER="$(id -u):$(id -g)" cvx-mister-gcc sh /src/port/tools/mister/inside.sh
cd "$out" && sha256sum "cvx-collection-$v.tar.gz" | tee "cvx-collection-$v.tar.gz.sha256"
