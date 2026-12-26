#pragma once
#include <windows.h>

// Frame rate limiter. The wait is at the start of a frame of the main thread,
// before the game reads its input, so that it does not add control delay. The
// DXVK build that comes with this DLL then evens out what is left just before a
// frame goes to the screen.
void LimiterInit(unsigned fpsCap, unsigned vrrMargin);
void LimiterRenderer(HMODULE d3d11);     // lets DXVK even out the frames
void LimiterWindow(HWND w);              // the window whose monitor sets the limit
// synced: the frame waits for the monitor (VSync).
void LimiterPresent(bool synced);
// The limit for a cap, a margin below the monitor in percent, the launcher's limit and the monitor.
double LimiterFps(unsigned cap, unsigned margin, double launcher, unsigned hz, bool synced);                   // a frame was handed over; render thread
// One look of the game at its message queue.
struct QueueLook {
    const void* site;                    // the code that wants the queue emptied
    bool pump;                           // it went through the game's function for that
    bool again;                          // that function looks again, after a message
};
QueueLook LimiterLook(const void* returnAddress, const void* const* stack);
bool LimiterSkip(const QueueLook& look);        // the queue was empty a moment ago
bool LimiterFrame(const QueueLook& look);     // before the game looks for a message; true when a frame starts here
void LimiterResult(const QueueLook& look, bool message);
void LimiterWait();                      // waits until that frame may start
LONG LimiterSlowSeconds();               // seconds that did not hold the limit
void LimiterPoll();                      // follows the monitor; worker thread only
void LimiterReport();
