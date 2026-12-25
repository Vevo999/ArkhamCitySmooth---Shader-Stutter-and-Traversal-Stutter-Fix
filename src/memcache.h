#pragma once
#include <windows.h>

// Keeps recently released large VirtualAlloc blocks so that streaming does not
// pay for a kernel round trip and fresh page faults on every allocation.
void MemCacheInit(size_t budgetBytes);
void MemCacheFlush(bool disable);
size_t MemCacheHits();
LPVOID WINAPI Hook_VirtualAlloc(LPVOID addr, SIZE_T size, DWORD type, DWORD protect);
BOOL WINAPI Hook_VirtualFree(LPVOID addr, SIZE_T size, DWORD type);
