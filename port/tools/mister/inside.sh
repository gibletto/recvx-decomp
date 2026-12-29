#!/bin/sh
# Runs inside build.sh's container. /src: repo, /b: build output, /out: package
set -eu
trap 'chown -R "$OWNER" /b /out 2> /dev/null || true' EXIT
# Windows mounts are slow and have no symlinks, so build in the container
w=/work; mkdir -p "$w/sdk"
tar xzf "/b/pinedra-sdk-$SDK.tar.gz" -C "$w/sdk" --strip-components=1
for f in GL:libGL.so.1 SDL2:libSDL2-2.0.so.0; do ln -sf "${f#*:}" "$w/sdk/lib/lib${f%%:*}.so"; done
cmake -G Ninja -S /src/port -B "$w/build" -DCMAKE_TOOLCHAIN_FILE="$w/sdk/toolchain/pinedra-arm.cmake" -DCVX_PINEDRA=ON \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_FLAGS_RELEASE=-O2 > /b/cmake.log 2>&1 || { tail -30 /b/cmake.log; exit 1; }
ninja -C "$w/build" > /b/build.log 2>&1 || { grep -E "error|undefined" /b/build.log | head -40; tail -5 /b/build.log; exit 1; }
cp "$w/build/cvx" /b/cvx.sym                    # with symbols, to look a crash up
p=$w/package; mkdir -p "$p/licenses"
arm-linux-gnueabihf-strip -o "$p/cvx" "$w/build/cvx"
if grep -aqE '/work/|/src/port' "$p/cvx"; then echo "the program names the build's folders"; exit 1; fi
cp /src/port/mister/vis.bin /src/port/mister/PORT.txt "$p/"; cp /src/port/mister/licenses/*.txt "$p/licenses/"
chmod -R a+rX,u+w,go-w "$p"; chmod 755 "$p/cvx"; chmod 644 "$p/vis.bin" "$p/PORT.txt" "$p"/licenses/*
tar --sort=name --owner=0 --group=0 --numeric-owner --mtime="@$SOURCE_DATE_EPOCH" -C "$p" -c cvx vis.bin PORT.txt licenses | gzip -9n > "/out/cvx-collection-$V.tar.gz"
