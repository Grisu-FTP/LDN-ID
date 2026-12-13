#!/usr/bin/env bash
# Fetches and builds the dependencies into third_party/. Needs devkitPro with
# switch-dev and switch-zlib/minizip. The installed devkitPro is not modified.
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")"
DKP="${DEVKITPRO:-/opt/devkitpro}"
mkdir -p third_party/devkitpro third_party/tmp && cd third_party
export TMPDIR="$PWD/tmp"

fetch() { # dir url commit
    [ -d "$1" ] && return
    git init -q "$1"
    git -C "$1" fetch -q --depth 1 "$2" "$3"
    git -C "$1" -c advice.detachedHead=false checkout -q FETCH_HEAD
}
fetch atmosphere   https://github.com/Atmosphere-NX/Atmosphere      48d32d17722d8d5785a9e35f4fdaf66df88a06a2 # 1.12.3
fetch libnx-src    https://github.com/switchbrew/libnx              846b36ed45ee65afaafc683edc77cb115b58c689
fetch libultrahand https://github.com/ppkantorski/libultrahand      7572558d23537a983711b99686fe1f6f5782467c

# A devkitPro tree that only differs in libnx: Atmosphere 1.12.3 needs a newer
# one than the 4.12.0 release.
for d in "$DKP"/*; do
    n=$(basename "$d")
    [ "$n" = libnx ] || ln -sfn "$d" "devkitpro/$n"
done
if [ ! -d devkitpro/libnx ]; then
    DEVKITPRO="$DKP" make -C libnx-src/nx -j"$(nproc)"
    DEVKITPRO="$DKP" make -C libnx-src/nx install DESTDIR="$PWD/inst"
    mv "inst$DKP/libnx" devkitpro/libnx
    rm -r inst
fi
DEVKITPRO="$PWD/devkitpro" make -C atmosphere/libraries/libstratosphere nx_release -j"$(nproc)"
