#!/bin/sh
# Builds the test harness: tools/host/build.sh [output file] [compiler flags]
#
# It has to be a 32 bit build (Debian/Ubuntu: gcc-multilib), because the
# converted game data and the zone sizes match 32 bit pointers. Run
# tools/make_wad.py first.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-/tmp/doom-host}
[ $# -gt 0 ] && shift
cc=${CC:-gcc -m32}
flags="-std=gnu17 -O2 -g -fwrapv -Wall -Wno-misleading-indentation -I$here/../../src/doom $*"
mkdir -p "$out.o"
ls "$here/main.c" "$here"/../../src/doom/*.c |
    xargs -P 6 -I{} sh -c "$cc $flags -c {} -o $out.o/\$(basename {}).o"
$cc $flags -o "$out" "$out.o"/*.o -lm
