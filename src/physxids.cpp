#include "physxids.h"
#include "stats.h"
#include <immintrin.h>
#include <cstring>

// PhysX numbers its objects, and every new one takes the lowest free number. The free
// numbers are in a plain list that PhysX reads from end to end each time (b490 in the
// build of the RTX 50 drivers). After the game has unloaded a few map areas the list is
// long, and entering another area takes hundreds of numbers: a stall of 20-30 ms.
// This reads the same list many numbers at a time, with AVX2 or SSE4.1. The result and the list are the same.
struct PhysXIds { DWORD next; DWORD* begin; DWORD* end; DWORD* limit; };

namespace {
// The whole function. It holds no addresses, so it looks the same in every build.
const BYTE kCode[] = {
    0x55, 0x8B, 0xEC, 0x56, 0x8B, 0x75, 0x08, 0x8B, 0x56, 0x08, 0x2B, 0x56, 0x04, 0xC1, 0xFA, 0x02, 0x85, 0xD2, 0x74, 0x3C, 0x53, 0x33, 0xDB,
    0x57, 0x8B, 0x7E, 0x04, 0x8B, 0x07, 0x8D, 0x4B, 0x01, 0x3B, 0xD1, 0x76, 0x13, 0x8B, 0x34, 0x8F, 0x3B, 0xF0, 0x73, 0x04, 0x8B, 0xC6, 0x8B,
    0xD9, 0x41, 0x3B, 0xCA, 0x72, 0xF0, 0x8B, 0x75, 0x08, 0x4A, 0x3B, 0xDA, 0x74, 0x09, 0x8B, 0x4E, 0x08, 0x8B, 0x51, 0xFC, 0x89, 0x14, 0x9F,
    0x83, 0x46, 0x08, 0xFC, 0x5F, 0x5B, 0x5E, 0x5D, 0xC2, 0x04, 0x00, 0x8B, 0x06, 0x8D, 0x48, 0x01, 0x89, 0x0E, 0x5E, 0x5D, 0xC2, 0x04, 0x00};

HMODULE g_module;
const char* g_state;
volatile LONG g_taken, g_longest;
volatile LONGLONG g_read;

__attribute__((target("avx2"))) DWORD Lowest(const DWORD* p, int n) {
    __m256i a = _mm256_set1_epi32(-1), b = a, c = a, d = a;
    int i = 0;
    for (; i + 32 <= n; i += 32) {
        a = _mm256_min_epu32(a, _mm256_loadu_si256((const __m256i*)(p + i)));
        b = _mm256_min_epu32(b, _mm256_loadu_si256((const __m256i*)(p + i + 8)));
        c = _mm256_min_epu32(c, _mm256_loadu_si256((const __m256i*)(p + i + 16)));
        d = _mm256_min_epu32(d, _mm256_loadu_si256((const __m256i*)(p + i + 24)));
    }
    a = _mm256_min_epu32(_mm256_min_epu32(a, b), _mm256_min_epu32(c, d));
    __m128i m = _mm_min_epu32(_mm256_castsi256_si128(a), _mm256_extracti128_si256(a, 1));
    m = _mm_min_epu32(m, _mm_shuffle_epi32(m, 0x4E));
    m = _mm_min_epu32(m, _mm_shuffle_epi32(m, 0xB1));
    DWORD low = (DWORD)_mm_cvtsi128_si32(m);
    for (; i < n; i++) if (p[i] < low) low = p[i];
    return low;
}

// The same for processors without AVX2.
__attribute__((target("sse4.1"))) DWORD Lowest4(const DWORD* p, int n) {
    __m128i a = _mm_set1_epi32(-1), b = a;
    int i = 0;
    for (; i + 8 <= n; i += 8) {
        a = _mm_min_epu32(a, _mm_loadu_si128((const __m128i*)(p + i)));
        b = _mm_min_epu32(b, _mm_loadu_si128((const __m128i*)(p + i + 4)));
    }
    a = _mm_min_epu32(a, b);
    a = _mm_min_epu32(a, _mm_shuffle_epi32(a, 0x4E));
    a = _mm_min_epu32(a, _mm_shuffle_epi32(a, 0xB1));
    DWORD low = (DWORD)_mm_cvtsi128_si32(a);
    for (; i < n; i++) if (p[i] < low) low = p[i];
    return low;
}

int Where4(const DWORD* p, int n, DWORD value) {
    const __m128i v = _mm_set1_epi32((int)value);
    int i = 0;
    for (; i + 4 <= n; i += 4) {
        int hit = _mm_movemask_ps(_mm_castsi128_ps(_mm_cmpeq_epi32(v, _mm_loadu_si128((const __m128i*)(p + i)))));
        if (hit) return i + __builtin_ctz(hit);
    }
    while (p[i] != value) i++;
    return i;
}

// The first place that holds it, as the original picks.
__attribute__((target("avx2"))) int Where(const DWORD* p, int n, DWORD value) {
    const __m256i v = _mm256_set1_epi32((int)value);
    int i = 0;
    for (; i + 8 <= n; i += 8) {
        int hit = _mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpeq_epi32(v, _mm256_loadu_si256((const __m256i*)(p + i)))));
        if (hit) return i + __builtin_ctz(hit);
    }
    while (p[i] != value) i++;
    return i;
}
}

static inline DWORD Take(PhysXIds* ids, DWORD* p, int n, DWORD low, int at) {
    if (at != n - 1) p[at] = ids->end[-1];
    ids->end--;
    g_taken = g_taken + 1; g_read = g_read + n;
    if (n > g_longest) g_longest = n;
    return low;
}

static __attribute__((target("avx2"))) DWORD __cdecl TakeAvx2(PhysXIds* ids) {
    const int n = (int)(ids->end - ids->begin);
    if (!n) return ids->next++;
    const DWORD low = Lowest(ids->begin, n);
    const int at = Where(ids->begin, n, low);
    _mm256_zeroupper();
    return Take(ids, ids->begin, n, low, at);
}

static DWORD __cdecl TakeSse4(PhysXIds* ids) {
    const int n = (int)(ids->end - ids->begin);
    if (!n) return ids->next++;
    const DWORD low = Lowest4(ids->begin, n);
    return Take(ids, ids->begin, n, low, Where4(ids->begin, n, low));
}

extern "C" { __attribute__((used)) DWORD(__cdecl* PhysXTakeId)(PhysXIds*) = &TakeAvx2; }

bool PhysXIdsUse(int level) {
    __builtin_cpu_init();
    if (level >= 2 && __builtin_cpu_supports("avx2")) PhysXTakeId = &TakeAvx2;
    else if (level >= 1 && __builtin_cpu_supports("sse4.1")) PhysXTakeId = &TakeSse4;
    else return false;
    return true;
}

// PhysX's compiler knew that the original leaves the SSE registers alone, so they are kept.
extern "C" __attribute__((naked, used)) void PhysXTakeIdEntry() {
    __asm__(
        "pushl %ebp\n movl %esp, %ebp\n"
        "subl $144, %esp\n andl $-16, %esp\n"
        "movaps %xmm0, (%esp)\n movaps %xmm1, 16(%esp)\n movaps %xmm2, 32(%esp)\n movaps %xmm3, 48(%esp)\n"
        "movaps %xmm4, 64(%esp)\n movaps %xmm5, 80(%esp)\n movaps %xmm6, 96(%esp)\n movaps %xmm7, 112(%esp)\n"
        "subl $16, %esp\n movl 8(%ebp), %eax\n movl %eax, (%esp)\n"
        "call *_PhysXTakeId\n addl $16, %esp\n"
        "movaps (%esp), %xmm0\n movaps 16(%esp), %xmm1\n movaps 32(%esp), %xmm2\n movaps 48(%esp), %xmm3\n"
        "movaps 64(%esp), %xmm4\n movaps 80(%esp), %xmm5\n movaps 96(%esp), %xmm6\n movaps 112(%esp), %xmm7\n"
        "movl %ebp, %esp\n popl %ebp\n ret $4\n");
}

bool PhysXIdsPatch(BYTE* text, DWORD size) {
    BYTE* found = nullptr;
    for (BYTE *p = text, *end = text + size - sizeof(kCode); p <= end; p += 16) {
        if (memcmp(p, kCode, sizeof(kCode))) continue;
        if (found) return false;
        found = p;
    }
    if (!found) return false;
    // All five bytes change at once, for any other thread of PhysX.
    DWORD old;
    if (!VirtualProtect(found, 8, PAGE_EXECUTE_READWRITE, &old)) return false;
    LONGLONG code;
    memcpy(&code, found, 8);
    const LONGLONG before = code;
    const DWORD to = (DWORD)(ULONG_PTR)&PhysXTakeIdEntry - (DWORD)(ULONG_PTR)(found + 5);
    ((BYTE*)&code)[0] = 0xE9;
    memcpy((BYTE*)&code + 1, &to, 4);
    bool ok = InterlockedCompareExchange64((volatile LONGLONG*)found, code, before) == before;
    VirtualProtect(found, 8, old, &old);
    FlushInstructionCache(GetCurrentProcess(), found, 8);
    return ok;
}

void PhysXIdsPoll() {
    HMODULE m = GetModuleHandleW(L"PhysXCore.dll");
    if (!m || m == g_module) return;
    g_module = m;
    wchar_t path[MAX_PATH] = L"";
    GetModuleFileNameW(m, path, MAX_PATH);
    const BYTE* base = (const BYTE*)m;
    auto nt = (const IMAGE_NT_HEADERS32*)(base + ((const IMAGE_DOS_HEADER*)base)->e_lfanew);
    const IMAGE_SECTION_HEADER* text = IMAGE_FIRST_SECTION(nt);
    g_state = !PhysXIdsUse(2) ? "desligada: o processador nao tem AVX2 nem SSE4.1"
        : PhysXIdsPatch((BYTE*)m + text->VirtualAddress, text->Misc.VirtualSize) ? "ligada" : "desligada: esta versao do PhysX tem outro codigo";
    LogLine("procura rapida no PhysX %s (%ls)", g_state, path);
}

void PhysXIdsReport() {
    if (!g_state) return;
    LogLine("procura rapida no PhysX %s: %ld numeros pedidos, lista de %ld em media e %ld no maximo", g_state, g_taken, g_taken ? (LONG)(g_read / g_taken) : 0, g_longest);
}
