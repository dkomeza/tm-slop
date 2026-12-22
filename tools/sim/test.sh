#!/bin/sh
# Builds the portable code with sanitizers and runs the checks in parallel.
set -e
cd "$(dirname "$0")/../.."
mkdir -p build/sim
g++ -std=c++17 -O1 -g -Wall -Wextra -Wdouble-promotion -fsanitize=address,undefined \
  -fsanitize=float-cast-overflow -fno-sanitize-recover=all -o build/sim/test tools/sim/test.cpp \
  src/aquarium.cpp src/canvas.cpp src/creatures.cpp src/demo.cpp src/devices.cpp \
  src/frame.cpp src/views.cpp
pids=
for part in 0 1 2 3; do
  build/sim/test $part & pids="$pids $!"
done
for pid in $pids; do wait "$pid"; done
