#pragma once
#include <windows.h>
// Keeps the game on the processor cores that share the largest cache. On chips
// with two core groups, threads that hop between them make frame times uneven.
// Windows treats this as a preference, so the game never runs out of cores.
// With ownCores, the calling thread also gets a core of its own, and GiveOwnCore can
// do the same for the others that hold up a frame.
void PreferCacheGroup(bool ownCores);

enum OwnCore { OWN_MAIN, OWN_RENDER, OWN_DXVK, OWN_CORES };
void GiveOwnCore(HANDLE thread, OwnCore which);
