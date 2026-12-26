#include "limiter.h"
#include "config.h"
#include "stats.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x2
#endif

namespace {
LONGLONG g_freq = 1;
unsigned g_cap, g_margin;
volatile LONG g_interval;                // in ticks, 0 = no limit
volatile LONG g_presents;
HWND volatile g_window;
volatile LONG g_synced;                  // the last frame waited for the monitor
HANDLE g_timer;
bool g_oldTimer;
LONGLONG g_spin;                         // the last part of a wait, which does not sleep

// Main thread only.
const int kSites = 16;
struct Site {
    const void* address;
    LONG presents, frames, calls;
    LONG rounds, seen;                   // since g_siteSince: times it emptied the queue, frames it did so in
    bool message;                        // the last call returned one, so the next belongs to the same round
};
Site g_sites[kSites];
int g_siteCount, g_best;
LONG g_siteSince;
bool g_emptying;                         // the last call of the main loop returned a message
LONGLONG g_lastCall, g_lastStart, g_waited;
LONG g_startPresents, g_accepted, g_missed, g_onTime, g_skipped;
LONGLONG g_errorSum, g_errorMax;         // how far past its target each wait ended
LONG g_errorBig;                         // waits that ended more than 0.1 ms late
LONGLONG g_lastEmpty;                    // when the queue was last found empty

// Each second below the limit is reported, to tell a heavy scene from a short stall.
LONGLONG g_secondStart, g_secondWork;
LONG g_secondFrames;
volatile LONG g_slowSeconds;

// Matches DxvkReserveStats in our DXVK build.
struct PacerStats { UINT32 size, presents, late, stalls; UINT64 longest, waitSum; UINT32 uneven, reserved; };
typedef void(__cdecl* PacerFn)(UINT32 mode, UINT64 interval, PacerStats* stats);
PacerFn volatile g_pacer;
PacerStats g_stats;

// The game also empties its queue inside some waits, over and over or only in some
// frames. The main loop is the place that does it once in every frame.
void ChooseMainLoop() {
    const LONG kFrames = 240;
    LONG frames = g_presents - g_siteSince;
    if (frames < kFrames) return;
    int best = -1; LONG bestScore = 0;
    for (int i = 0; i < g_siteCount; i++) {
        Site& s = g_sites[i];
        LONG score = std::abs(s.rounds - frames) + std::abs(frames - s.seen);
        if (i == g_best) score -= frames / 20;
        if (best < 0 || score < bestScore) { best = i; bestScore = score; }
        s.rounds = s.seen = 0;
    }
    if (best >= 0) g_best = best;
    g_siteSince = g_presents;
}

bool IsMainLoop(const void* address) {
    ChooseMainLoop();
    int i = 0;
    while (i < g_siteCount && g_sites[i].address != address) i++;
    if (i == kSites) return false;
    if (i == g_siteCount) { g_sites[i] = {address, g_presents - 1, 0, 0, 0, 0, false}; g_siteCount++; }
    Site& s = g_sites[i];
    s.calls++;
    if (!s.message) s.rounds++;
    if (s.presents != g_presents) { s.presents = g_presents; s.frames++; s.seen++; }
    return i == g_best;
}

void SleepUntil(LONGLONG target) {
    for (;;) {
        LONGLONG left = target - Now() - g_spin;
        if (left <= 0) break;
        LARGE_INTEGER due;
        due.QuadPart = -std::max<LONGLONG>(1, left * 10000000 / g_freq);
        if (!g_timer || !SetWaitableTimer(g_timer, &due, 0, nullptr, nullptr, FALSE)) { Sleep(1); continue; }
        WaitForSingleObject(g_timer, 100);
    }
    while (Now() < target) YieldProcessor();
}
}

void LimiterInit(unsigned fpsCap, unsigned vrrMargin) {
    LARGE_INTEGER f; QueryPerformanceFrequency(&f);
    g_freq = f.QuadPart;
    g_cap = fpsCap; g_margin = vrrMargin;
    if (!g_cap) return;
    g_interval = (LONG)(g_freq / g_cap);
    // Windows 10 1803 and later. The timer usually wakes within half a millisecond, but
    // under load it can take more than one, so the last two are spent looking at the clock.
    g_timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    g_spin = g_freq * 2 / 1000;
    // Older Windows: a common timer, which LimiterPoll makes tick every millisecond.
    if (!g_timer) { g_timer = CreateWaitableTimerW(nullptr, FALSE, nullptr); g_oldTimer = true; }
    // With one or two processors the other threads need the one that would be looking.
    SYSTEM_INFO si; GetSystemInfo(&si);
    if (!g_oldTimer && si.dwNumberOfProcessors <= 2) g_spin = g_freq / 2000;
}

void LimiterRenderer(HMODULE d3d11) {
    PacerFn f = (PacerFn)(void*)GetProcAddress(d3d11, "ArkhamSmoothReserve");
    if (!f || !g_cap) return;
    f(3, g_interval, nullptr);
    g_pacer = f;
}

void LimiterWindow(HWND w) { g_window = w; }

void LimiterPresent(bool synced) { g_synced = synced; InterlockedIncrement(&g_presents); }

double LimiterFps(unsigned cap, unsigned margin, double launcher, unsigned hz, bool synced) {
    double fps = cap;
    if (launcher >= 20) fps = std::min(fps, launcher);
    if (!hz) return fps;
    // With VSync the monitor sets the pace. A limit just below it would repeat a frame now
    // and then, so ours stays above. Windows also says 59 for 59.94.
    if (synced) return std::min(fps, hz * 1.05);
    if (margin && margin < 50) fps = std::min(fps, std::floor(hz * (100 - margin) / 100.0));
    return fps;
}

// The game has one function that empties the queue. The main loop calls it, and so
// do the waits for the render thread in the middle of a frame. Only the caller of
// that function tells them apart, so it is read from the known stack layout. The
// function looks once, and then again after every message.
QueueLook LimiterLook(const void* returnAddress, const void* const* stack) {
    // push 1; push 0 (x3); lea eax, [esp+14h or 1Ch]; push eax; call esi
    static const BYTE kFirst[] = {0x6A, 1, 0x6A, 0, 0x6A, 0, 0x6A, 0, 0x8D, 0x44, 0x24, 0x14, 0x50, 0xFF, 0xD6};
    static const BYTE kAgain[] = {0x6A, 1, 0x6A, 0, 0x6A, 0, 0x6A, 0, 0x8D, 0x44, 0x24, 0x1C, 0x50, 0xFF, 0xD6};
    const BYTE* code = (const BYTE*)returnAddress - sizeof(kFirst);
    // Return address, five arguments, saved registers, 1Ch bytes of locals.
    if (!memcmp(code, kFirst, sizeof(kFirst))) return {stack[1 + 5 + 1 + 7], true, false};
    if (!memcmp(code, kAgain, sizeof(kAgain))) return {stack[1 + 5 + 3 + 7], true, true};
    return {returnAddress, false, false};
}

bool LimiterFrame(const QueueLook& look) {
    LONG presents = g_presents;
    if (!presents || look.again) return false;
    LONGLONG now = Now();
    if (!IsMainLoop(look.site)) {
        // The main loop was not seen for two frames, so this place stands in for it.
        if (presents - g_startPresents < 3) return false;
        g_missed++;
    } else {
        // The loop calls once per waiting message, which is one frame.
        bool same = g_emptying && now - g_lastCall < g_freq / 1000;
        g_lastCall = now;
        if (same) return false;
    }
    // Two frames never start this close together.
    if (now - g_lastStart < g_freq / 1000) return false;
    g_startPresents = presents;
    g_accepted++;
    if (!g_interval) g_lastStart = now;
    return true;
}

// While it frees objects and while it waits for the render thread, the game looks at
// the queue once per object or per turn. Each look is a system call, and a queue
// that was empty a moment ago need not be looked at again.
bool LimiterSkip(const QueueLook& look) {
    if (!look.pump || look.again || !g_siteCount || g_sites[g_best].address == look.site || Now() - g_lastEmpty > g_freq / 2000) return false;
    g_skipped++;
    return true;
}

void LimiterResult(const QueueLook& look, bool message) {
    if (!message) g_lastEmpty = Now();
    if (look.pump) return;
    for (int i = 0; i < g_siteCount; i++) if (g_sites[i].address == look.site) g_sites[i].message = message;
    if (g_siteCount && g_sites[g_best].address == look.site) { g_emptying = message; g_lastCall = Now(); }
}

// length: from one frame start to when the next one could begin, without the wait.
static void CountSecond(LONGLONG length, LONGLONG now, LONG interval) {
    g_secondFrames++; g_secondWork += length;
    LONGLONG passed = now - g_secondStart;
    if (passed < g_freq) return;
    double fps = (double)g_secondFrames * g_freq / passed;
    if (passed < 2 * g_freq && fps < 0.97 * g_freq / interval) {
        InterlockedIncrement(&g_slowSeconds);
        LogLine("segundo abaixo do limite: %.0f fps, quadro sem a espera %.1f ms em media", fps, g_secondWork * 1000.0 / g_freq / g_secondFrames);
    }
    g_secondStart = now; g_secondFrames = 0; g_secondWork = 0;
}

void LimiterWait() {
    LONG interval = g_interval;
    if (!interval) return;
    LONGLONG now = Now();
    CountSecond(now - g_lastStart, now, interval);
    LONGLONG target = g_lastStart + interval;
    if (target <= now) { g_lastStart = now; return; }
    SleepUntil(target);
    g_waited += target - now;
    g_onTime++;
    LONGLONG end = Now();
    g_errorSum += end - target;
    g_errorMax = std::max(g_errorMax, end - target);
    if (end - target > g_freq / 10000) g_errorBig++;
    // A wait that ran over does not shorten the next frame.
    g_lastStart = end - target > g_freq / 10000 ? end : target;
}

LONG LimiterSlowSeconds() { return g_slowSeconds; }

void LimiterPoll() {
    static LONG lastInterval; static DWORD lastHz;
    static bool faster;
    if (g_oldTimer && !faster) {
        faster = true;
        // The game brings winmm.dll itself.
        typedef UINT(WINAPI * Fn)(UINT);
        HMODULE m = GetModuleHandleW(L"winmm.dll");
        Fn f = m ? (Fn)(void*)GetProcAddress(m, "timeBeginPeriod") : nullptr;
        if (f) f(1);
        LogLine("limite de fps: relogio antigo do Windows");
    }
    static bool otherSeen;
    if (!g_cap || !g_window) return;
    if (!otherSeen && GetModuleHandleW(L"RTSSHooks.dll")) {
        otherSeen = true;
        LogLine("aviso: RivaTuner dentro do jogo; se ele tiver limite de fps, os dois brigam");
    }
    MONITORINFOEXW mi; mi.cbSize = sizeof(mi);
    DEVMODEW dm = {}; dm.dmSize = sizeof(dm);
    DWORD hz = 0;
    if (GetMonitorInfoW(MonitorFromWindow(g_window, MONITOR_DEFAULTTOPRIMARY), &mi) &&
        EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1)
        hz = dm.dmDisplayFrequency;
    const bool synced = g_synced != 0;
    const double fps = LimiterFps(g_cap, g_margin, g_fpsLimitSeen, hz, synced);
    LONG interval = (LONG)(g_freq / fps);
    if (interval != lastInterval || hz != lastHz) {
        lastInterval = interval; lastHz = hz;
        InterlockedExchange(&g_interval, interval);
        // The pacer may hold a frame for 30% of the interval. At 60 fps that is 5 ms of
        // delay in the controls, for a difference that is hard to see there.
        if (g_pacer) g_pacer(!synced && interval <= g_freq / 115 ? 3 : 0, interval, nullptr);
        LogLine("limite de fps: %.0f (monitor em %lu Hz%s)", fps, hz, synced ? ", VSync ligado" : "");
    }
    if (g_pacer) {
        PacerStats s = {sizeof(s), 0, 0, 0, 0, 0, 0, 0};
        g_pacer(2, 0, &s);
        g_stats = s;
    }
}

void LimiterReport() {
    if (!g_accepted) return;
    LogLine("limitador: %ld quadros de %ld exibidos, %ld no ritmo do limite, espera media %.1f ms, %ld segundos abaixo do limite, %ld fora do laco principal, %ld consultas repetidas evitadas",
            g_accepted, g_presents, g_onTime, g_onTime ? g_waited * 1000.0 / g_freq / g_onTime : 0, g_slowSeconds, g_missed, g_skipped);
    if (g_onTime)
        LogLine("precisao do limite: erro medio %.4f ms, maior %.3f ms, %ld de %ld esperas com mais de 0,1 ms",
                g_errorSum * 1000.0 / g_freq / g_onTime, g_errorMax * 1000.0 / g_freq, g_errorBig, g_onTime);
    for (int i = 0; i < g_siteCount; i++)
        LogLine("origem %d%s: +%lx, %ld quadros, %ld chamadas", i, i == g_best ? " (laco principal)" : "", (DWORD)(ULONG_PTR)g_sites[i].address - (DWORD)(ULONG_PTR)GetModuleHandleW(nullptr), g_sites[i].frames, g_sites[i].calls);
    const PacerStats& s = g_stats;
    if (s.presents)
        LogLine("ritmo na tela: %u quadros, %u fora do ritmo em mais de 10%%, %u atrasados, espera media %.2f ms",
                s.presents, s.uneven, s.late, s.waitSum * 1000.0 / g_freq / s.presents);
}
