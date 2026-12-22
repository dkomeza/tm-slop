#!/bin/sh
# Renders contact sheets of every view into build/sim. Needs g++ and python3.
set -e
cd "$(dirname "$0")/../.."
mkdir -p build/sim
g++ -std=c++17 -Os -Wall -Wextra -o build/sim/sim tools/sim/sim.cpp \
  src/aquarium.cpp src/canvas.cpp src/creatures.cpp src/demo.cpp src/devices.cpp \
  src/frame.cpp src/views.cpp
shot() { # name scene devices networks seconds fps columns pixel-size
  build/sim/sim "$2" "$3" "$4" "$5" "$6" "build/sim/$1.rgb"
  python3 tools/sim/sheet.py "build/sim/$1.rgb" "build/sim/$1.png" "$7" "$8"
}
shot quiet tank 5 2 4 1 2 10 &
shot office tank 40 10 4 1 2 10 &
shot crowd tank 150 30 4 1 2 10 &
shot feed feed 14 5 6 1 2 10 &
shot shark shark 25 6 8 1 2 10 &
shot radar radar 40 10 2 1 1 12 &
shot stats stats 40 10 1 1 1 12 &
wait
