#pragma once
#include <windows.h>

// Speeds up one search inside PhysXCore.dll, in memory only. See physxids.cpp.
void PhysXIdsPoll();                     // now and then: PhysX is loaded by the game
void PhysXIdsReport();
bool PhysXIdsPatch(BYTE* text, DWORD size);

// Picks the code for this processor: 2 = AVX2 or less, 1 = SSE4.1. False when it has neither.
bool PhysXIdsUse(int level);
