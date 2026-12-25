#include "loadslice.h"
#include "stats.h"
#include <algorithm>
#include <cstring>

// Once per frame the game goes on loading in the background, on the main thread, and
// stops after 6 ms, or 4 while old objects are being freed. That was chosen for 60 fps.
// At 200 the whole frame lasts 5 ms, so each full slice makes a frame of 8-10 ms. This changes only the time it is given: the
// same code loads the same things, in more and smaller slices.
namespace {
const DWORD kCall = 0x886E9, kLoader = 0x2E6D0, kValue = 0x116DA64;   // offsets from the base of BatmanAC.exe
const LONGLONG kHurryAfter = 2;                   // seconds of full slices

unsigned g_limitUs;
const char* g_state;
LONGLONG g_freq, g_firstTime, g_lastFrame, g_full;
unsigned long long g_firstCycles;
bool g_hurry;
double g_cyclesPerUs;
LONG g_slices, g_over4, g_hurries;
unsigned long long g_sum;
DWORD g_longest;

unsigned long long Cycles() { return __builtin_ia32_rdtsc(); }
}

extern "C" {
__attribute__((used)) DWORD LoadSliceTarget;      // the game's function
__attribute__((used)) float LoadSliceLimit;       // seconds
__attribute__((used)) DWORD LoadSliceStart, LoadSliceTook;

// The game's compiler may count on registers the loader leaves alone, so only the time
// limit changes. The stack on entry: return address, use the limit, limit.
__attribute__((naked, used)) void LoadSliceEntry() {
    __asm__(
        "pushl %eax\n pushl %edx\n rdtsc\n movl %eax, _LoadSliceStart\n popl %edx\n popl %eax\n"
        // The smaller of both limits; positive floats compare like integers.
        "pushl 8(%esp)\n pushl %eax\n movl _LoadSliceLimit, %eax\n cmpl 4(%esp), %eax\n jge 1f\n movl %eax, 4(%esp)\n"
        "1: popl %eax\n pushl 8(%esp)\n"
        "call *_LoadSliceTarget\n"
        "leal 8(%esp), %esp\n"
        "pushl %eax\n pushl %edx\n rdtsc\n subl _LoadSliceStart, %eax\n movl %eax, _LoadSliceTook\n popl %edx\n popl %eax\n"
        "ret\n");
}
}

bool LoadSlicePatch(BYTE* call, BYTE* loader) {
    // mulss xmm0, [0.001]; movss [esp], xmm0; push 1; call loader
    if (memcmp(call - 15, "\xF3\x0F\x59\x05", 4) || memcmp(call - 7, "\xF3\x0F\x11\x04\x24\x6A\x01\xE8", 8)) return false;
    DWORD offset;
    memcpy(&offset, call + 1, 4);
    if ((DWORD)(ULONG_PTR)call + 5 + offset != (DWORD)(ULONG_PTR)loader) return false;
    LoadSliceTarget = (DWORD)(ULONG_PTR)loader;
    LoadSliceLimit = g_limitUs / 1e6f;
    DWORD old;
    if (!VirtualProtect(call, 5, PAGE_EXECUTE_READWRITE, &old)) return false;
    // Only the main thread runs this code, and it is the one here.
    offset = (DWORD)(ULONG_PTR)&LoadSliceEntry - (DWORD)(ULONG_PTR)(call + 5);
    memcpy(call + 1, &offset, 4);
    VirtualProtect(call, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), call, 5);
    return true;
}

void LoadSliceInit(unsigned limitUs) {
    LARGE_INTEGER f; QueryPerformanceFrequency(&f);
    g_freq = f.QuadPart;
    g_limitUs = limitUs;
    g_firstTime = Now(); g_firstCycles = Cycles();
}

static void Install() {
    BYTE* base = (BYTE*)GetModuleHandleW(nullptr);
    BYTE code[24]; SIZE_T got = 0;
    const bool read = ReadProcessMemory(GetCurrentProcess(), base + kCall - 15, code, sizeof(code), &got) && got == sizeof(code);
    if (read && LoadSlicePatch(base + kCall, base + kLoader)) {
        g_state = "ligada";
        float value = 0;
        ReadProcessMemory(GetCurrentProcess(), base + kValue, &value, 4, nullptr);
        LogLine("carga em fatias menores ligada: %.1f ms por quadro, o jogo usa %.1f", LoadSliceLimit * 1000, value);
        return;
    }
    g_state = "desligada";
    char hex[80] = ""; int n = 0;
    for (BYTE b : code) n += wsprintfA(hex + n, "%02x ", b);
    LogLine("carga em fatias menores desligada: o jogo tem outro codigo ali (%s)", read ? hex : "sem leitura");
}

void LoadSliceFrame() {
    if (!g_limitUs) return;
    const LONGLONG now = Now();
    if (!g_state) {
        Install();
        g_lastFrame = now;
        return;
    }
    if (!LoadSliceTarget) return;
    if (now - g_firstTime > g_freq) g_cyclesPerUs = (double)(Cycles() - g_firstCycles) * g_freq / 1e6 / (now - g_firstTime);
    const LONGLONG passed = std::min(now - g_lastFrame, g_freq / 10);
    g_lastFrame = now;
    const DWORD took = LoadSliceTook;
    LoadSliceTook = 0;
    if (!took || g_cyclesPerUs <= 0) return;
    const double us = took / g_cyclesPerUs;
    g_slices++; g_sum += took; g_longest = std::max(g_longest, took);
    if (us > 4000) g_over4++;
    // A loading screen, or an area that is really late: full slices for two seconds in a
    // row bring the game's own limit back until there is little left to load.
    if (us >= g_limitUs * 0.8) g_full = std::min(g_full + passed, kHurryAfter * g_freq);
    else g_full = std::max<LONGLONG>(g_full - 2 * passed, 0);
    const bool hurry = g_hurry ? g_full > 0 : g_full >= kHurryAfter * g_freq;
    if (hurry == g_hurry) return;
    g_hurry = hurry;
    LoadSliceLimit = hurry ? 1.0f : g_limitUs / 1e6f;
    if (hurry) g_hurries++;
}

void LoadSliceReport() {
    if (!g_state || !g_slices || g_cyclesPerUs <= 0) return;
    LogLine("carga em fatias menores %s: %ld fatias, %.2f ms em media, maior %.1f ms, %ld acima de 4 ms, %ld vezes no limite do jogo por carga longa",
            g_state, g_slices, g_sum / g_cyclesPerUs / 1000 / g_slices, g_longest / g_cyclesPerUs / 1000, g_over4, g_hurries);
}
