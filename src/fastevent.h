#pragma once
#include <windows.h>

// User-mode fast path for the auto-reset events that the render thread waits on
// thousands of times per second: the queue that the main thread fills. Setting them then needs no call into Windows
// unless the waiting thread is really asleep.
void FastEventInit();
BOOL WINAPI Fast_SetEvent(HANDLE h);
DWORD WINAPI Fast_WaitForSingleObject(HANDLE h, DWORD ms);
DWORD WINAPI Fast_WaitForMultipleObjectsEx(DWORD n, const HANDLE* h, BOOL all, DWORD ms, BOOL alertable);
BOOL WINAPI Fast_ResetEvent(HANDLE h);
BOOL WINAPI Fast_PulseEvent(HANDLE h);
BOOL WINAPI Fast_CloseHandle(HANDLE h);
LONG MainSignals();       // SetEvent calls made by the main thread so far
void FastEventReport();   // logs the totals
