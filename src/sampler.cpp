#include "sampler.h"
#include "threads.h"
#include "stats.h"
#include <tlhelp32.h>
#include <cstring>
#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace {
const int kThreads = 6, kPerFrame = 10, kRing = 1024, kStack = 768;
struct Thread { DWORD id; HANDLE h; char name[20]; };
struct Sample { LONG frame; int thread; float ms; DWORD eip; DWORD stack[kStack]; int words; };

Thread g_threads[kThreads];
volatile LONG g_count;
Sample g_ring[kRing];                 // written by the sampler thread only
volatile LONG g_written, g_frame;
volatile LONG g_hitch[256];           // frame numbers waiting for a report
volatile LONG g_hitchHead, g_hitchTail;
volatile LONGLONG g_frameStart;
volatile DWORD g_render;
volatile LONG g_stuck;                // samples still to take of a hung main thread
const LONG kStuckFrame = -2;
LONGLONG g_freq;
bool g_profile;

void AddThread(DWORD id, const char* name) {
    if (!id || g_count >= kThreads) return;
    for (int i = 0; i < g_count; i++) if (g_threads[i].id == id) return;
    HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, id);
    if (!h) return;
    Thread& t = g_threads[g_count];
    if (!strncmp(name, "dxvk-cs", 7)) {
        HANDLE own = OpenThread(THREAD_SET_LIMITED_INFORMATION, FALSE, id);
        if (own) { GiveOwnCore(own, OWN_DXVK); CloseHandle(own); }
    }
    t.id = id; t.h = h; lstrcpynA(t.name, name, sizeof(t.name));
    InterlockedIncrement(&g_count);
}

void FindDxvkThreads() {
    typedef HRESULT(WINAPI * Fn)(HANDLE, PWSTR*);
    auto get = (Fn)(void*)GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "GetThreadDescription");
    HANDLE s = get ? CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0) : INVALID_HANDLE_VALUE;
    if (s == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 e; e.dwSize = sizeof(e);
    for (BOOL ok = Thread32First(s, &e); ok; ok = Thread32Next(s, &e)) {
        if (e.th32OwnerProcessID != GetCurrentProcessId()) continue;
        HANDLE h = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, e.th32ThreadID);
        if (!h) continue;
        PWSTR d = nullptr;
        if (SUCCEEDED(get(h, &d)) && d) {
            char n[20] = "";
            WideCharToMultiByte(CP_ACP, 0, d, -1, n, sizeof(n) - 1, nullptr, nullptr);
            if (!strncmp(n, "dxvk-cs", 7) || !strncmp(n, "dxvk-submit", 11) || !strncmp(n, "dxvk-queue", 10)) AddThread(e.th32ThreadID, n);
            LocalFree(d);
        }
        CloseHandle(h);
    }
    CloseHandle(s);
}

struct Module { DWORD base, end, text, textEnd; char name[32]; };
Module g_mods[160]; int g_modCount;

const Module* Find(DWORD a) {
    for (int i = 0; i < g_modCount; i++) if (a >= g_mods[i].base && a < g_mods[i].end) return &g_mods[i];
    MEMORY_BASIC_INFORMATION mi;
    if (!VirtualQuery((void*)a, &mi, sizeof(mi)) || mi.Type != MEM_IMAGE || g_modCount >= 160) return nullptr;
    char* b = (char*)mi.AllocationBase;
    auto nt = (IMAGE_NT_HEADERS*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew);
    Module& m = g_mods[g_modCount];
    m.base = (DWORD)b; m.end = m.base + nt->OptionalHeader.SizeOfImage;
    auto sec = IMAGE_FIRST_SECTION(nt);
    m.text = m.base + sec[0].VirtualAddress; m.textEnd = m.text + sec[0].Misc.VirtualSize;
    char p[MAX_PATH] = "?";
    GetModuleFileNameA((HMODULE)b, p, MAX_PATH);
    const char* n = strrchr(p, '\\');
    lstrcpynA(m.name, n ? n + 1 : p, sizeof(m.name));
    if (char* dot = strrchr(m.name, '.')) *dot = 0;
    g_modCount++;
    return &m;
}

bool AfterCall(DWORD a) {
    BYTE c[7];
    SIZE_T n;
    if (!ReadProcessMemory(GetCurrentProcess(), (void*)(a - 7), c, 7, &n) || n != 7) return false;
    return c[2] == 0xE8 || (c[5] == 0xFF && (c[6] & 0x38) == 0x10) || (c[4] == 0xFF && (c[5] & 0x38) == 0x10) ||
           (c[1] == 0xFF && (c[2] & 0x38) == 0x10) || (c[3] == 0xFF && (c[4] & 0x38) == 0x10);
}

// Nothing here may allocate or lock between suspend and resume: the suspended
// thread can own the heap lock.
void Take(int i, LONG frame, float ms) {
    Sample& s = g_ring[g_written % kRing];
    CONTEXT c; c.ContextFlags = CONTEXT_CONTROL;
    if (SuspendThread(g_threads[i].h) == (DWORD)-1) return;
    SIZE_T got = 0;
    BOOL ok = GetThreadContext(g_threads[i].h, &c);
    if (ok) {
        SIZE_T want = sizeof(s.stack);
        if (!ReadProcessMemory(GetCurrentProcess(), (void*)c.Esp, s.stack, want, &got))
            ReadProcessMemory(GetCurrentProcess(), (void*)c.Esp, s.stack, 4096 - (c.Esp & 4095) < want ? 4096 - (c.Esp & 4095) : want, &got);
    }
    ResumeThread(g_threads[i].h);
    if (!ok) return;
    s.frame = frame; s.thread = i; s.ms = ms; s.eip = c.Eip; s.words = (int)(got / 4);
    InterlockedIncrement(&g_written);
}

void Profile(int i);

DWORD WINAPI SamplerThread(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    LONG frame = -1; int taken = 0; unsigned scans = 0, ticks = 0;
    LONGLONG nextScan = 0;
    for (;;) {
        Sleep(2);
        if (g_stuck > 0) {
            for (int i = 0; i < 2 && i < g_count; i++) Take(i, kStuckFrame, 0);
            InterlockedDecrement(&g_stuck);
            continue;
        }
        LONGLONG start = InterlockedCompareExchange64(&g_frameStart, 0, 0), now = Now();
        if (!start) continue;
        if (scans < 4 && now > nextScan) { AddThread(g_render, "render"); FindDxvkThreads(); nextScan = now + g_freq * 5; scans++; }
        if (g_profile && g_render && ++ticks % 8 == 0 && now - start < g_freq / 20) Profile(ticks / 8 % 3);
        LONG f = g_frame;
        if (f != frame) { frame = f; taken = 0; }
        double ms = (now - start) * 1000.0 / g_freq;
        if (ms < 7 || ms > 400 || taken >= kPerFrame) continue;
        for (int i = 0; i < g_count; i++) Take(i, f, (float)ms);
        taken++;
    }
}

// Where the main and the render thread, and the one that waits for the GPU, spend their time, frame after frame.
// Only the sampler thread writes these; the report runs after it has stopped or
// while it holds the lock.
struct Use { LONG samples; std::map<DWORD, LONG> self, inside; };
Use g_second[3];                      // the current second
Use g_use[3], g_slow[3];              // all of them, and those below the limit
CRITICAL_SECTION g_useLock;

void Profile(int which) {
    static Sample s;
    int i = 0;
    while (i < g_count && (which == 2 ? strncmp(g_threads[i].name, "dxvk-queue", 10) != 0 : g_threads[i].id != (which ? g_render : g_threads[0].id))) i++;
    if (i == g_count) return;
    CONTEXT c; c.ContextFlags = CONTEXT_CONTROL;
    if (SuspendThread(g_threads[i].h) == (DWORD)-1) return;
    SIZE_T got = 0;
    bool ok = GetThreadContext(g_threads[i].h, &c);
    if (ok && !ReadProcessMemory(GetCurrentProcess(), (void*)c.Esp, s.stack, 1536, &got))
        ReadProcessMemory(GetCurrentProcess(), (void*)c.Esp, s.stack, std::min<SIZE_T>(1536, 4096 - (c.Esp & 4095)), &got);
    ResumeThread(g_threads[i].h);
    if (!ok) return;
    EnterCriticalSection(&g_useLock);
    Use& u = g_second[which];
    u.samples++;
    u.self[c.Eip & ~15u]++;
    std::vector<DWORD> seen;
    for (size_t w = 0; w < got / 4 && seen.size() < 24; w++) {
        const Module* r = Find(s.stack[w]);
        if (!r || s.stack[w] < r->text || s.stack[w] >= r->textEnd || !AfterCall(s.stack[w])) continue;
        if (std::find(seen.begin(), seen.end(), s.stack[w]) == seen.end()) { seen.push_back(s.stack[w]); u.inside[s.stack[w]]++; }
    }
    LeaveCriticalSection(&g_useLock);
}

void ReportUse(const char* title, const std::map<DWORD, LONG>& m, LONG samples) {
    std::vector<std::pair<LONG, DWORD>> v;
    for (auto& e : m) v.push_back({e.second, e.first});
    std::sort(v.rbegin(), v.rend());
    std::string line;
    for (size_t i = 0; i < v.size() && i < 60; i++) {
        const Module* r = Find(v[i].second);
        char b[64];
        snprintf(b, sizeof(b), " %s+%lx=%.1f%%", r ? r->name : "?", r ? v[i].second - r->base : v[i].second, 100.0 * v[i].first / samples);
        line += b;
        if (i % 20 == 19) { LogLine("%s%s", title, line.c_str()); line.clear(); }
    }
    if (!line.empty()) LogLine("%s%s", title, line.c_str());
}

void Print(const Sample& s) {
    char line[1000];
    int most = s.frame == kStuckFrame ? 40 : 12, room = s.frame == kStuckFrame ? 900 : 600;
    const Module* m = Find(s.eip);
    int n = snprintf(line, sizeof(line), "   %5.1fms %-11s %s+%lx", s.ms, g_threads[s.thread].name, m ? m->name : "?", m ? s.eip - m->base : s.eip);
    int shown = 0;
    for (int i = 0; i < s.words && shown < most && n < room; i++) {
        const Module* r = Find(s.stack[i]);
        if (!r || s.stack[i] < r->text || s.stack[i] >= r->textEnd || !AfterCall(s.stack[i])) continue;
        n += snprintf(line + n, sizeof(line) - n, " < %s+%lx", r->name, s.stack[i] - r->base);
        shown++;
    }
    LogLine("%s", line);
}
}

static void Merge(Use& to, const Use& from) {
    to.samples += from.samples;
    for (auto& e : from.self) to.self[e.first] += e.second;
    for (auto& e : from.inside) to.inside[e.first] += e.second;
}

void SamplerSecond(bool slow) {
    if (!g_profile || !TryEnterCriticalSection(&g_useLock)) return;
    for (int i = 0; i < 3; i++) {
        Merge(g_use[i], g_second[i]);
        if (slow) Merge(g_slow[i], g_second[i]);
        g_second[i] = Use();
    }
    LeaveCriticalSection(&g_useLock);
}

void SamplerProfileReport() {
    if (!g_profile || !TryEnterCriticalSection(&g_useLock)) return;
    for (int k = 0; k < 6; k++) {
        int i = k % 3;
        Use& u = k < 3 ? g_use[i] : g_slow[i];
        if (u.samples < (k < 3 ? 100 : 10)) continue;
        LogLine("uso do processador%s, thread %s: %ld amostras", k < 3 ? "" : " abaixo do limite", i == 2 ? "que espera a placa de video" : i ? "render" : "principal", u.samples);
        ReportUse("  topo:", u.self, u.samples);
        ReportUse("  dentro:", u.inside, u.samples);
        u = Use();
    }
    LeaveCriticalSection(&g_useLock);
}

void SamplerStart(DWORD mainThread, bool profile) {
    InitializeCriticalSection(&g_useLock);
    g_profile = profile;
    LARGE_INTEGER f; QueryPerformanceFrequency(&f); g_freq = f.QuadPart;
    AddThread(mainThread, "principal");
    HANDLE h = CreateThread(nullptr, 128 << 10, SamplerThread, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (h) CloseHandle(h);
}

void SamplerFrameEnd(DWORD render, bool hitch) {
    g_render = render;
    if (hitch && g_hitchHead - g_hitchTail < 256) {
        g_hitch[g_hitchHead % 256] = g_frame;
        InterlockedIncrement(&g_hitchHead);
    }
    InterlockedIncrement(&g_frame);
    InterlockedExchange64(&g_frameStart, Now());
}

void SamplerStuck() {
    if (g_hitchHead - g_hitchTail >= 256) return;
    InterlockedExchange(&g_stuck, 20);
    Sleep(200);
    g_hitch[g_hitchHead % 256] = kStuckFrame;
    InterlockedIncrement(&g_hitchHead);
}

void SamplerReport() {
    // The ring holds the last few hitches; older ones are skipped, not misreported.
    static Sample s;
    while (g_hitchTail != g_hitchHead) {
        LONG f = g_hitch[g_hitchTail % 256];
        LONG end = g_written, begin = end > kRing - 32 ? end - (kRing - 32) : 0;
        bool header = false;
        for (LONG i = begin; i < end; i++) {
            if (g_ring[i % kRing].frame != f) continue;
            s = g_ring[i % kRing];
            if (g_written - i >= kRing || s.frame != f) continue;
            EnterCriticalSection(&g_useLock);
            if (!header) { LogLine("amostras do quadro %ld:", f); header = true; }
            if (s.ms > 0 || s.frame == kStuckFrame) Print(s);
            LeaveCriticalSection(&g_useLock);
        }
        InterlockedIncrement(&g_hitchTail);
    }
}
