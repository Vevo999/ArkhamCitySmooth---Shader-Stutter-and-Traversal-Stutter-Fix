// Runs the search of a real PhysXCore.dll and ours over the same lists.
// Usage: test-physxids.exe <text section of PhysXCore.dll> <offset of the function in it> [1 = SSE4.1, 2 = AVX2]
#include "physxids.h"
#include <cstdio>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <emmintrin.h>
void LogLine(const char* f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); puts(""); }
LONGLONG Now() { LARGE_INTEGER q; QueryPerformanceCounter(&q); return q.QuadPart; }
struct Ids { DWORD next; DWORD *begin, *end, *limit; };
static unsigned seed = 7;
static unsigned rnd(unsigned n) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed % n; }
// Calls it and reports what it did to the registers it must keep.
static DWORD Call(void* f, Ids* ids, bool* kept) {
    alignas(16) float in[32], out[32]; DWORD r, b, s, d;
    for (int i = 0; i < 32; i++) in[i] = (float)rnd(1000);
    __asm__ __volatile__(
        "movups (%[in]), %%xmm0\n movups 16(%[in]), %%xmm1\n movups 32(%[in]), %%xmm2\n movups 48(%[in]), %%xmm3\n"
        "movups 64(%[in]), %%xmm4\n movups 80(%[in]), %%xmm5\n movups 96(%[in]), %%xmm6\n movups 112(%[in]), %%xmm7\n"
        "pushl %[out]\n movl %[ids], %%ecx\n movl $0x11111111, %%ebx\n movl $0x22222222, %%esi\n pushl %%ecx\n call *%%eax\n popl %%edx\n"
        "movups %%xmm0, (%%edx)\n movups %%xmm1, 16(%%edx)\n movups %%xmm2, 32(%%edx)\n movups %%xmm3, 48(%%edx)\n"
        "movups %%xmm4, 64(%%edx)\n movups %%xmm5, 80(%%edx)\n movups %%xmm6, 96(%%edx)\n movups %%xmm7, 112(%%edx)\n"
        : "=a"(r), "=b"(b), "=S"(s), "=D"(d) : "a"(f), [in] "D"(in), [out] "S"(out), [ids] "d"(ids) : "ecx", "memory", "cc",
          "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7");
    *kept = b == 0x11111111 && s == 0x22222222 && d == (DWORD)in && !memcmp(in, out, sizeof(in));
    return r;
}
int main(int c, char** v) {
    if (!PhysXIdsUse(c > 3 ? atoi(v[3]) : 2)) { puts("NOT SUPPORTED HERE"); return 1; }
    FILE* f = fopen(v[1], "rb"); fseek(f, 0, SEEK_END); DWORD size = ftell(f); rewind(f);
    BYTE* a = (BYTE*)VirtualAlloc(0, size, MEM_COMMIT, PAGE_EXECUTE_READWRITE); BYTE* b = (BYTE*)VirtualAlloc(0, size, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    fread(a, 1, size, f); memcpy(b, a, size);
    DWORD at = strtoul(v[2], 0, 16);
    if (!PhysXIdsPatch(b, size) || b[at] != 0xE9) { puts("NOT PATCHED"); return 1; }
    if (PhysXIdsPatch(b, size)) { puts("PATCHED TWICE"); return 1; }
    int bad = 0, calls = 0;
    for (int round = 0; round < 3000; round++) {
        int n = round < 200 ? round : rnd(3000);
        std::vector<DWORD> x(n + 1), y;
        for (int i = 0; i < n; i++) x[i] = round % 3 ? rnd(0x7FFFFFFF) * 2u + rnd(2) : rnd(50);   // also repeated numbers
        y = x;
        Ids p = {77, x.data(), x.data() + n, x.data() + n}, q = {77, y.data(), y.data() + n, y.data() + n};
        for (int k = 0; k < 20; k++, calls++) {
            bool k1, k2; DWORD r1 = Call(a + at, &p, &k1), r2 = Call(b + at, &q, &k2);
            if (r1 != r2 || !k1 || !k2 || p.next != q.next || p.end - p.begin != q.end - q.begin || x != y) { bad++; if (bad < 5) printf("n=%d k=%d %lu %lu kept %d %d\n", n, k, r1, r2, k1, k2); }
        }
    }
    printf("%d calls, %d wrong\n", calls, bad);
    LARGE_INTEGER fr; QueryPerformanceFrequency(&fr);
    for (int n : {100, 10000, 100000}) {
        std::vector<DWORD> x(n); for (int i = 0; i < n; i++) x[i] = rnd(0x7FFFFFFF);
        double t[2]; bool k;
        for (int w = 0; w < 2; w++) {
            std::vector<DWORD> y = x; Ids p = {0, y.data(), y.data() + n, 0};
            LONGLONG s = Now(); for (int i = 0; i < 90; i++) Call((w ? b : a) + at, &p, &k); t[w] = (Now() - s) * 1e6 / fr.QuadPart / 90;
        }
        printf("list of %d: PhysX %.2f us, ours %.2f us, %.1fx\n", n, t[0], t[1], t[0] / t[1]);
    }
    return bad != 0;
}
