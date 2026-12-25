#include "fastevent.h"
#include "stats.h"
#include <emmintrin.h>

namespace {
// State of an adopted event. The kernel object stays valid the whole time: a
// signal that arrives without going through these hooks is still seen, because
// the waiting thread always ends up in a real wait after the short spin.
enum : LONG { ASLEEP = -1, CLEAR = 0, SIGNALED = 1 };
struct alignas(64) Slot { HANDLE volatile h; HANDLE was; volatile LONG state; DWORD owner; volatile LONG skipped, woken; };

// Slots are never reused, so a thread that looked one up can always finish.
const int kSlots = 64;
Slot g_slot[kSlots];
volatile LONG g_used;
SRWLOCK g_adopt = SRWLOCK_INIT;

struct Candidate { HANDLE h; DWORD owner; LONG count; DWORD since; };
Candidate g_cand[64];
const LONG kAdoptWaits = 2000;       // waits within one second
// Leaving the game's window or changing its options gives it a new render thread, which
// waits on the same event. That one is known already. In a heavy scene the thread hardly
// ever waits, so the usual number would never be reached and every signal would stay slow.
const LONG kAdoptAgainWaits = 20;
LONGLONG g_spin;
volatile LONG g_mainSignals;         // written by the main thread only

typedef LONG(NTAPI* QueryEventFn)(HANDLE, int, void*, ULONG, ULONG*);
QueryEventFn g_query;

Slot* Find(HANDLE h) {
    for (LONG i = 0, n = g_used; i < n; i++) if (g_slot[i].h == h) return &g_slot[i];
    return nullptr;
}

// The event was in use before, by a render thread that has been replaced.
bool Inherited(HANDLE h, DWORD tid) {
    for (LONG i = g_used; i-- > 0;) if (g_slot[i].was == h) return g_slot[i].owner != tid;
    return false;
}

// Returns the event to plain Windows behaviour, keeping a pending signal.
void Retire(HANDLE h) {
    if (!h) return;
    Slot* s = Find(h);
    if (!s || InterlockedCompareExchangePointer((void* volatile*)&s->h, nullptr, h) != h) return;
    if (InterlockedCompareExchange(&s->state, CLEAR, SIGNALED) == SIGNALED) SetEvent(h);
}

void Consider(HANDLE h, DWORD tid) {
    if (tid != RenderThread() || g_used >= kSlots || !TryAcquireSRWLockExclusive(&g_adopt)) return;
    Candidate& c = g_cand[((ULONG_PTR)h >> 2) % 64];
    DWORD now = GetTickCount();
    if (c.h != h || c.owner != tid || now - c.since > 1000) { c.h = h; c.owner = tid; c.count = 0; c.since = now; }
    if (++c.count >= (Inherited(h, tid) ? kAdoptAgainWaits : kAdoptWaits) && !Find(h)) {
        c.count = 0;
        struct { int type; LONG state; } info = {0, 0};
        // Only auto-reset events: type 1, SynchronizationEvent.
        if (g_query && g_query(h, 0, &info, sizeof(info), nullptr) == 0 && info.type == 1) {
            Slot& s = g_slot[g_used];
            s.state = CLEAR; s.owner = tid; s.was = h;
            InterlockedExchangePointer((void* volatile*)&s.h, h);
            InterlockedIncrement(&g_used);
            LogLine("sinal rapido ativado: evento 0x%lx, thread %lu", (unsigned long)(ULONG_PTR)h, tid);
        }
    }
    ReleaseSRWLockExclusive(&g_adopt);
}
}

void FastEventInit() {
    LARGE_INTEGER f; QueryPerformanceFrequency(&f);
    SYSTEM_INFO si; GetSystemInfo(&si);
    g_spin = si.dwNumberOfProcessors > 2 ? f.QuadPart / 10000 : 0;    // 0.1 ms
    g_query = (QueryEventFn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryEvent");
}

LONG MainSignals() { return g_mainSignals; }

BOOL WINAPI Fast_SetEvent(HANDLE h) {
    if (IsMainThread()) g_mainSignals = g_mainSignals + 1;
    Slot* s = h ? Find(h) : nullptr;
    if (!s) return SetEvent(h);
    LONG old = InterlockedExchange(&s->state, SIGNALED);
    // The second test covers an event that was retired in between.
    if (old != ASLEEP && s->h == h) { InterlockedIncrement(&s->skipped); return TRUE; }
    LONGLONG t = Now();
    BOOL r = SetEvent(h);
    DWORD e = GetLastError();
    InterlockedIncrement(&s->woken);
    StatAdd(ST_SIGNAL, Now() - t);
    SetLastError(e);
    return r;
}

DWORD WINAPI Fast_WaitForSingleObject(HANDLE h, DWORD ms) {
    Slot* s = h ? Find(h) : nullptr;
    DWORD tid = GetCurrentThreadId();
    if (!s) {
        if (h && ms) { DWORD e = GetLastError(); Consider(h, tid); SetLastError(e); s = Find(h); }
        // From the moment it is adopted, a signal only reaches Windows when the state says
        // that this thread sleeps. A plain wait here would miss it and never end.
        if (!s) return WaitForSingleObject(h, ms);
    }
    if (s->owner != tid) { Retire(h); return WaitForSingleObject(h, ms); }

    if (InterlockedCompareExchange(&s->state, CLEAR, SIGNALED) == SIGNALED) return WAIT_OBJECT_0;
    if (!ms) return WaitForSingleObject(h, 0);
    for (LONGLONG end = Now() + g_spin; Now() < end;) {
        for (int i = 0; i < 8; i++) {
            _mm_pause();
            if (s->state == SIGNALED && InterlockedCompareExchange(&s->state, CLEAR, SIGNALED) == SIGNALED) return WAIT_OBJECT_0;
        }
    }
    if (InterlockedCompareExchange(&s->state, ASLEEP, CLEAR) == SIGNALED) {
        InterlockedExchange(&s->state, CLEAR);
        return WAIT_OBJECT_0;
    }
    DWORD r = WaitForSingleObject(h, ms), e = GetLastError();
    // A signal that raced with the timeout is on its way to the kernel object.
    if (InterlockedExchange(&s->state, CLEAR) == SIGNALED && r == WAIT_TIMEOUT) r = WaitForSingleObject(h, INFINITE);
    SetLastError(e);
    return r;
}

DWORD WINAPI Fast_WaitForMultipleObjectsEx(DWORD n, const HANDLE* h, BOOL all, DWORD ms, BOOL alertable) {
    for (DWORD i = 0; g_used && h && i < n && i < MAXIMUM_WAIT_OBJECTS; i++) Retire(h[i]);
    return WaitForMultipleObjectsEx(n, h, all, ms, alertable);
}
BOOL WINAPI Fast_ResetEvent(HANDLE h) { Retire(h); return ResetEvent(h); }
BOOL WINAPI Fast_PulseEvent(HANDLE h) { Retire(h); return PulseEvent(h); }
BOOL WINAPI Fast_CloseHandle(HANDLE h) { Retire(h); return CloseHandle(h); }

void FastEventReport() {
    for (LONG i = 0; i < g_used; i++)
        LogLine("sinal rapido, thread %lu: %ld sem chamar o Windows, %ld acordando a thread%s", g_slot[i].owner, g_slot[i].skipped, g_slot[i].woken, g_slot[i].h ? "" : ", desativado");
}
