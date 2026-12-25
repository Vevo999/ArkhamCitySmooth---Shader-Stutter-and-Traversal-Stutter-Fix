#pragma once
#include <windows.h>
// Remembers files that do not exist. The engine probes the same missing paths
// hundreds of times in one frame, and each probe costs a trip to the kernel.
bool MissingEligible(const wchar_t* path);
bool MissingKnown(const wchar_t* path);
void MissingAdd(const wchar_t* path);
void MissingClear();                     // the game created or moved something
void OpenCount(const wchar_t* path, bool failed);
void OpenReport();                       // logs the most requested paths
