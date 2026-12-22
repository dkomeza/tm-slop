// The ear of the aquarium: a receive-only Wi-Fi sniffer on core 0 that keeps
// a table of anonymous devices for the renderer on core 1.
#pragma once

#include "devices.h"

// Starts listening. On failure the reason is printed and World::radioOk is
// false; snapshots keep working either way.
void radioBegin();

// Copies the current population. Returns false, leaving `out` alone, if the
// table is busy; just try again next frame.
bool radioSnapshot(World &out);

// Frames discarded because the queue was full.
uint32_t radioDropped();
