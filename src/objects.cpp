#include "objects.h"
#include "stats.h"
#include <cstring>

// The game hides each object beyond a distance of its own, and swaps groups of far
// buildings for one simple model until the player gets close. Both checks are in the same
// loop, on the render thread, and both compare squared distances.
namespace {
const DWORD kCheck = 0x5A7AB6, kCompare = 0x5A7B0D, kScale = 0x11771B8;   // offsets from the base of BatmanAC.exe
unsigned g_percent;
bool g_done;
float* g_scale;                          // the game's number for buildings, when its use was recognized
float g_written, g_theirs;               // what this put there, and what the game had
LONG g_changes;                          // times the game wrote it again
bool g_objects;

void Hex(const BYTE* p, int n, char* out) { for (int i = 0; i < n; i++) wsprintfA(out + 3 * i, "%02x ", p[i]); }
}

extern "C" {
__attribute__((used)) float ObjectsSquare = 1;
// Stands in for movss xmm0, [esi+28h], the square of the distance the object has.
__attribute__((naked, used)) void ObjectsDistance() {
    __asm__("movss 0x28(%esi), %xmm0\n mulss _ObjectsSquare, %xmm0\n ret\n");
}
}

bool ObjectsPatch(BYTE* check, float distance) {
    // mov eax, [esp+14h]; movss xmm0, [esi+28h]; movss xmm1, [eax+0C4h]; comiss xmm1, xmm0;
    // jae; movaps xmm0, xmm1; comiss xmm2, xmm0; jbe
    static const BYTE kCode[] = {0x8B, 0x44, 0x24, 0x14, 0xF3, 0x0F, 0x10, 0x46, 0x28, 0xF3, 0x0F, 0x10, 0x88, 0xC4, 0, 0, 0,
                                 0x0F, 0x2F, 0xC8, 0x73, 0x03, 0x0F, 0x28, 0xC1, 0x0F, 0x2F, 0xD0, 0x76, 0x0A};
    BYTE code[sizeof(kCode)] = {};
    const HANDLE me = GetCurrentProcess();
    if (!ReadProcessMemory(me, check, code, sizeof(code), nullptr) || memcmp(code, kCode, sizeof(code))) {
        char hex[3 * sizeof(code) + 1] = "";
        Hex(code, sizeof(code), hex);
        LogLine("distancia dos objetos: outro codigo (%s)", hex);
        return false;
    }
    // The render thread may be running this code, so all five bytes change at once. That
    // needs them inside one aligned group of eight.
    BYTE* load = check + 4;
    BYTE* group = (BYTE*)((ULONG_PTR)load & ~7u);
    if (load + 5 > group + 8) return false;
    ObjectsSquare = distance * distance;
    DWORD old;
    if (!VirtualProtect(group, 8, PAGE_EXECUTE_READWRITE, &old)) { LogLine("distancia dos objetos: memoria protegida (%lu)", GetLastError()); return false; }
    LONGLONG bytes;
    memcpy(&bytes, group, 8);
    const LONGLONG before = bytes;
    const DWORD to = (DWORD)(ULONG_PTR)&ObjectsDistance - (DWORD)(ULONG_PTR)(load + 5);
    BYTE* at = (BYTE*)&bytes + (load - group);
    at[0] = 0xE8;
    memcpy(at + 1, &to, 4);
    const bool ok = InterlockedCompareExchange64((volatile LONGLONG*)group, bytes, before) == before;
    VirtualProtect(group, 8, old, &old);
    FlushInstructionCache(me, group, 8);
    return ok;
}

bool BuildingsFind(const BYTE* compare, float* scale) {
    // mulss xmm0, [scale]
    BYTE use[8] = {0xF3, 0x0F, 0x59, 0x05}, found[8] = {};
    memcpy(use + 4, &scale, 4);
    const HANDLE me = GetCurrentProcess();
    float value = 0;
    if (!ReadProcessMemory(me, compare, found, sizeof(found), nullptr) || memcmp(found, use, sizeof(use))) {
        char hex[25] = "";
        Hex(found, 8, hex);
        LogLine("distancia dos predios: outro codigo (%s)", hex);
        return false;
    }
    if (!ReadProcessMemory(me, scale, &value, 4, nullptr)) return false;
    g_scale = scale;
    return true;
}

// The game may set its number again, as when a map opens, so this looks every frame.
void BuildingsFrame(float distance) {
    if (!g_scale) return;
    const float now = *g_scale;
    if (g_written && now == g_written) return;
    // 1024 is what its developers use to always show everything. Nothing to add there.
    if (!(now > 0 && now < 1024)) return;
    if (g_written) g_changes++;
    g_theirs = now;
    g_written = now * distance * distance;
    *g_scale = g_written;
}

void ObjectsInit(unsigned percent) { g_percent = percent; }

void ObjectsFrame() {
    if (g_percent <= 100) return;
    if (!g_done) {
        g_done = true;
        BYTE* base = (BYTE*)GetModuleHandleW(nullptr);
        g_objects = ObjectsPatch(base + kCheck, g_percent / 100.0f);
        const bool buildings = BuildingsFind(base + kCompare, (float*)(base + kScale));
        const float had = buildings ? *g_scale : 0;
        LogLine("mais longe, %u%%: objetos %s, predios %s (numero do jogo %g)", g_percent, g_objects ? "ligado" : "desligado", buildings ? "ligado" : "desligado", had);
    }
    BuildingsFrame(g_percent / 100.0f);
}

void ObjectsReport() {
    if (!g_done) return;
    LogLine("mais longe: objetos %s, predios %g no lugar de %g, o jogo escreveu de novo %ld vezes", g_objects ? "ligado" : "desligado", g_written, g_theirs, g_changes);
}
