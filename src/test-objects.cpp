// Runs the check of the captured game code, before and after the change.
// Usage: test-objects.exe <trechos.bin>
#include "objects.h"
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cfloat>
void LogLine(const char* f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); puts(""); }
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); return 1; } } while (0)
extern "C" { __attribute__((used)) DWORD espBefore, espAfter, ecxAfter, edxAfter; }
static float Limit(BYTE* code, float object, float scene) {
    static BYTE info[64], sc[256];
    memcpy(info + 0x28, &object, 4); memcpy(sc + 0xC4, &scene, 4);
    alignas(16) float out[4];
    __asm__ __volatile__(
        "movl %%esp, _espBefore\n pushl %[sc]\n pushl $0\n pushl $0\n pushl $0\n pushl $0\n"
        "movl $77, %%ecx\n movl $88, %%edx\n call *%%edi\n addl $20, %%esp\n"
        "movl %%esp, _espAfter\n movl %%ecx, _ecxAfter\n movl %%edx, _edxAfter\n movaps %%xmm0, %[out]\n"
        : [out] "=m"(out) : "D"(code), "S"(info), [sc] "b"(sc) : "eax", "ecx", "edx", "memory", "cc", "xmm0", "xmm1");
    return out[0];
}
int main(int, char** v) {
    FILE* f = fopen(v[1], "rb");
    CHECK(f);
    DWORD h[3]; BYTE* m = nullptr; DWORD from = 0;
    while (fread(h, 1, 12, f) == 12) {
        DWORD n = (h[2] - h[1] + 4095) / 4096 * 4096;
        if (h[1] <= 0x5A7AB6 && h[2] > 0x5A7AB6) { m = (BYTE*)VirtualAlloc(nullptr, n, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE); from = h[1]; fread(m, 1, n, f); break; }
        fseek(f, n, SEEK_CUR);
    }
    CHECK(m);
    BYTE *check = m + 0x5A7AB6 - from, *compare = m + 0x5A7B0D - from;
    static float scale = 0.5f;
    CHECK(!BuildingsFind(compare, &scale));      // reads another number
    BuildingsFrame(1.5f);
    CHECK(scale == 0.5f);
    float* p = &scale; memcpy(compare + 4, &p, 4);
    CHECK(BuildingsFind(compare, &scale));
    BuildingsFrame(1.5f); BuildingsFrame(1.5f);
    CHECK(scale == 1.125f);
    scale = 1;                                   // the game sets it again
    BuildingsFrame(1.5f); BuildingsFrame(1.5f);
    CHECK(scale == 2.25f);
    scale = 1024; BuildingsFrame(1.5f);
    CHECK(scale == 1024);
    // The check up to its last comparison, then back here.
    BYTE keep = check[25]; check[25] = 0xC3;
    CHECK(Limit(check, 100, 1e9f) == 100 && Limit(check, 100, 50) == 50);
    CHECK(!ObjectsPatch(check, 1.5f));
    check[25] = keep;
    CHECK(ObjectsPatch(check, 1.5f));
    CHECK(!ObjectsPatch(check, 1.5f));
    check[25] = 0xC3;
    CHECK(Limit(check, 100, 1e9f) == 225 && ecxAfter == 77 && edxAfter == 88 && espBefore == espAfter);
    CHECK(Limit(check, 100, 50) == 50);
    CHECK(Limit(check, FLT_MAX, FLT_MAX) == FLT_MAX);
    puts("ok");
    return 0;
}
