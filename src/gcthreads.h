#pragma once
#include <windows.h>

// Puts the walk of gcmark.h in the place of the game's own. The game calls it
// through a table of functions in memory; one entry of that table changes, and
// only if the code around it is exactly the code this was written for. The exe on
// disk stays as it is.
void GcThreadsInit(int threads);
LONG WINAPI Gc_InterlockedIncrement(LONG volatile* p);     // the game calls it when a cleaning starts
void GcThreadsReport();
