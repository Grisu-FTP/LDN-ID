#!/usr/bin/env bash
# Builds the sysmodule and overlay into out/ (copy its contents to the SD root).
# Run ./setup.sh once before.
# VERSION=1.2.3 sets the version the overlay shows; GitHub does that for releases.
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")"
export TMPDIR="$PWD/third_party/tmp"
g++ -std=c++20 -Wall -Wextra sysmodule/tests/id_map_test.cpp -o "$TMPDIR/id_map_test" && "$TMPDIR/id_map_test"
make -C sysmodule TARGET=ldn_id ATMOSPHERE_CHECKED_LIBSTRATOSPHERE=1 -j"$(nproc)" > sysmodule/build.log 2>&1 || { tail -30 sysmodule/build.log; exit 1; }
make -C overlay ${VERSION:+APP_VERSION="$VERSION"} > overlay/build.log 2>&1 || { tail -30 overlay/build.log; exit 1; }
MODULE=out/atmosphere/contents/42000000004C4944
rm -rf out
mkdir -p "$MODULE/flags" out/switch/.overlays out/config/ldn_id
cp sysmodule/out/nintendo_nx_arm64_armv8a/release/ldn_id.nsp "$MODULE/exefs.nsp"
touch "$MODULE/flags/boot2.flag"
# Makes ldn wait for us before it opens arp:r, see sysmodule/source/main.cpp.
printf 'arp:r\n' > "$MODULE/mitm.lst"
printf '{"name":"ldn_id","tid":"42000000004C4944","requires_reboot":true}\n' > "$MODULE/toolbox.json"
cp overlay/ldn_id.ovl out/switch/.overlays/
cp config.ini out/config/ldn_id/
# Optional test app, only there after: make -C ldn_probe
if [ -f ldn_probe/ldn_probe_s1.nro ]; then cp ldn_probe/ldn_probe_s1.nro out/switch/; fi
find out -type f | sort
