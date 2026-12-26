#include "gcthreads.h"
#include "gcmark.h"
#include "stats.h"
#include <algorithm>

namespace {
const DWORD kSite = 0xAF9B8;             // where a cleaning starts; offsets from the base of the exe
const DWORD kTable = 0xE38CB0;           // functions of the walk: [2] is the walk itself
const DWORD kWalk = 0xAB480;
const DWORD kPlainCode = 0xA3950;        // the function most classes have for references of their own
const LONG kChecked = 3;                 // cleanings per session that the game's own walk checks
const DWORD kImageBase = 0x400000;       // the known code holds addresses for this one
struct Known { DWORD begin, end, hash; };
const Known kCode[] = {{0xA53B0, 0xA5C62, 0x6896FCFB}, {0xAB480, 0xAB5A0, 0x3446285E}, {0xA5250, 0xA52F6, 0x7B2646AC},
                       {kPlainCode, 0xA399D, 0x380CE7D3}};

typedef void(__thiscall* WalkFn)(void* self, GameArray* found);
WalkFn g_original;
WalkFn* g_entry;
GcMarkGame g_game;
int g_threads;
volatile LONG g_looked;                  // the game's code was compared
const char* g_state = "a espera da primeira limpeza";

// Main thread only.
LONG g_runs, g_checks, g_missed, g_gaveUp;
LONGLONG g_ours, g_oursMost, g_theirs, g_theirsMost;
LONG g_walked[8], g_virtuals, g_objects;
struct Own { const BYTE* function; LONG count; } g_own[24];

DWORD Hash(const BYTE* p, const BYTE* end) {
    DWORD h = 2166136261u;
    for (; p < end; p++) h = (h ^ *p) * 16777619u;
    return h;
}

void SetEntry(WalkFn f) {
    DWORD old;
    if (!VirtualProtect(g_entry, sizeof(*g_entry), PAGE_READWRITE, &old)) return;
    InterlockedExchangePointer((void* volatile*)g_entry, (void*)f);
    VirtualProtect(g_entry, sizeof(*g_entry), old, &old);
}

// Which classes find references with code of their own, to judge what could be shared out.
void CountOwn(const GameArray& list) {
    for (int i = 0; i < list.count; i++) {
        const BYTE* f = (*(const BYTE* const* const*)list.data[i])[0x108 / 4];
        if (f[0] == 0xC2 || (f == g_game.plainCode && !(*(const DWORD*)((const char*)list.data[i] + 8) & kGcLinked))) continue;
        for (Own& o : g_own) {
            if (!o.function) o.function = f;
            if (o.function == f) { o.count++; break; }
        }
    }
}

void __thiscall Walk(void* self, GameArray* found) {
    GcMarkStats s;
    LONGLONG t0 = Now();
    GcMarkWalk(g_game, found, &s);
    LONGLONG t1 = Now();
    g_ours += t1 - t0; g_oursMost = std::max(g_oursMost, t1 - t0);
    for (int i = 0; i < 8; i++) g_walked[i] += s.walked[i];
    g_virtuals += s.virtuals;
    g_runs++;
    // The caller (a5250) only frees the list afterwards, so nothing else is owed to it.
    if (g_runs > kChecked && !s.gaveUp) return;
    // The game's walk goes over every object found, and adds what was missed.
    GcMarkList(g_game, found);
    int count = found->count;
    if (g_runs == kChecked) CountOwn(*found);
    LONGLONG t2 = Now();
    g_original(self, found);
    LONGLONG t3 = Now();
    int missed = found->count - count;
    g_checks++; g_missed += missed; g_gaveUp += s.gaveUp; g_objects = count;
    g_theirs += t3 - t2; g_theirsMost = std::max(g_theirsMost, t3 - t2);
    // On a processor with few or busy cores the helpers may cost more than they save.
    if (g_runs == kChecked && !missed && !s.gaveUp && g_ours > g_theirs) {
        SetEntry(g_original);
        g_state = "desligada: neste processador a busca do jogo e mais rapida";
        LogLine("busca em varios nucleos %s", g_state);
    }
    if (missed || s.gaveUp) {
        SetEntry(g_original);
        g_state = "desligada: o resultado nao foi igual ao do jogo";
        LogLine("busca em varios nucleos %s (faltaram %d de %d objetos%s)", g_state, missed, count, s.gaveUp ? ", formato desconhecido" : "");
    }
}

void Look(const BYTE* site) {
    const BYTE* base = (const BYTE*)GetModuleHandleW(nullptr);
    if (site != base + kSite) return;
    g_looked = 1;
    g_state = "desligada: o codigo do jogo nao e o esperado";
    if ((DWORD)(ULONG_PTR)base != kImageBase) return;
    for (const Known& k : kCode) if (Hash(base + k.begin, base + k.end) != k.hash) return;
    g_entry = (WalkFn*)(base + kTable) + 2;
    if (*g_entry != (WalkFn)(void*)(base + kWalk)) return;
    // The same addresses that the game's code uses.
    g_game.keepBegin = (const char* const*)0x1643CA4;
    g_game.keepEnd = (const char* const*)0x1643CA8;
    g_game.objects = (GameArray*)0x1643CE0;
    g_game.firstObject = (const int*)0x1643C9C;
    g_game.plainCode = base + kPlainCode;
    g_original = *g_entry;
    if (!GcMarkStart(g_threads - 1)) { g_state = "desligada: faltaram threads"; return; }
    SetEntry(&Walk);
    g_state = "ligada, com a busca do jogo conferindo as primeiras";
    LogLine("busca em varios nucleos %s, %d threads", g_state, g_threads);
}
}

int GcThreadsFor(int wanted, int processors) {
    int n = std::min({wanted, 8, processors / 2});
    return n < 2 ? 0 : n;
}

bool GcThreadsInit(int threads) {
    DWORD_PTR mine = 0, all = 0;
    GetProcessAffinityMask(GetCurrentProcess(), &mine, &all);
    const int processors = __builtin_popcount((unsigned)mine);
    g_threads = GcThreadsFor(threads, processors ? processors : 1);
    if (!g_threads) LogLine("busca em varios nucleos desligada: poucos processadores (%d)", processors);
    return g_threads != 0;
}

LONG WINAPI Gc_InterlockedIncrement(LONG volatile* p) {
    if (!g_looked && IsMainThread()) Look((const BYTE*)__builtin_return_address(0));
    return InterlockedIncrement(p);
}

void GcThreadsReport() {
    LogLine("busca em varios nucleos: %s", g_state);
    if (!g_runs) return;
    LARGE_INTEGER f; QueryPerformanceFrequency(&f);
    double ms = 1000.0 / f.QuadPart;
    LogLine("busca em varios nucleos: %ld limpezas, nova %.2f ms em media e %.2f no maximo, do jogo %.2f e %.2f; %ld objetos em uso; %ld conferidas, faltaram %ld, %ld vezes formato desconhecido",
            g_runs, g_ours * ms / g_runs, g_oursMost * ms, g_theirs * ms / std::max(1L, g_checks), g_theirsMost * ms, g_objects, g_checks, g_missed, g_gaveUp);
    LogLine("busca em varios nucleos: objetos por thread %ld %ld %ld %ld %ld %ld %ld %ld, %ld com codigo proprio", g_walked[0] / g_runs, g_walked[1] / g_runs, g_walked[2] / g_runs,
            g_walked[3] / g_runs, g_walked[4] / g_runs, g_walked[5] / g_runs, g_walked[6] / g_runs, g_walked[7] / g_runs, g_virtuals / g_runs);
    for (const Own& o : g_own)
        if (o.function) LogLine("  codigo proprio +%lx: %ld objetos, %02x %02x %02x %02x %02x %02x %02x %02x", (DWORD)(ULONG_PTR)o.function - kImageBase, o.count,
                                o.function[0], o.function[1], o.function[2], o.function[3], o.function[4], o.function[5], o.function[6], o.function[7]);
}
