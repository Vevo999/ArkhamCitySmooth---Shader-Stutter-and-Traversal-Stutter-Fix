// A stand-in for the game: a call site with the same bytes and a loader that works until its limit.
#include "loadslice.h"
#include <cstdarg>
#include <cstdio>
#include <cstring>
void LogLine(const char* f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); puts(""); }
LONGLONG Now() { LARGE_INTEGER q; QueryPerformanceCounter(&q); return q.QuadPart; }
extern "C" { __attribute__((used)) DWORD k[8], keptEsp, keptOk; }
float gotLimit;
int gotUse, left;
static LONGLONG freq;
extern "C" void __cdecl Loader(int use, float limit) {
    gotUse = use; gotLimit = limit;
    LONGLONG t = Now();
    while (left && Now() - t < (LONGLONG)(limit * freq)) {}
}
// Changes nothing but the flags, to see that the way in and out keeps every register.
extern "C" __attribute__((naked)) void Quiet() { __asm__("ret\n"); }
static float limit = 6, thousandth = 0.001f;
static BYTE* Site(BYTE* m, void* loader) {
    // push ecx; movss xmm0, [limit]; mulss xmm0, [0.001]; movss [esp], xmm0; push 1; call; add esp, 8; ret
    const BYTE c[] = {0x51, 0xF3, 0x0F, 0x10, 0x05, 0, 0, 0, 0, 0xF3, 0x0F, 0x59, 0x05, 0, 0, 0, 0, 0xF3, 0x0F, 0x11, 0x04, 0x24, 0x6A, 1, 0xE8, 0, 0, 0, 0, 0x83, 0xC4, 8, 0xC3};
    memcpy(m, c, sizeof(c));
    DWORD a = (DWORD)&limit, r = (DWORD)loader - (DWORD)(m + 29), th = (DWORD)&thousandth;
    memcpy(m + 5, &a, 4); memcpy(m + 13, &th, 4); memcpy(m + 25, &r, 4);
    return m + 24;
}
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main() {
    LARGE_INTEGER f; QueryPerformanceFrequency(&f); freq = f.QuadPart;
    BYTE* m = (BYTE*)VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    LoadSliceInit(2000);
    // Any other code, or a call to somewhere else, stays as it is.
    BYTE* call = Site(m, (void*)&Loader), copy[40];
    m[23] = 0; memcpy(copy, m, 40);
    CHECK(!LoadSlicePatch(call, (BYTE*)&Loader) && !memcmp(copy, m, 40));
    Site(m, (void*)&Loader);
    CHECK(!LoadSlicePatch(call, (BYTE*)&Quiet));
    // Registers.
    BYTE* q = Site(m + 64, (void*)&Quiet);
    CHECK(LoadSlicePatch(q, (BYTE*)&Quiet));
    DWORD r[8]; static float in[4] = {1, 2, 3, 4}, out[4];
    __asm__ __volatile__(
        "pushl %%ebp\n movups %[in], %%xmm5\n movl $1, %%ebx\n movl $2, %%ecx\n movl $3, %%edx\n movl $4, %%esi\n movl $5, %%edi\n movl %%esp, _keptEsp\n"
        "call *%%eax\n cmpl %%esp, _keptEsp\n sete _keptOk\n popl %%ebp\n movups %%xmm5, %[out]\n"
        "movl %%ebx, _k\n movl %%ecx, _k+4\n movl %%edx, _k+8\n movl %%esi, _k+12\n movl %%edi, _k+16\n"
        "movl _keptOk, %%eax\n"
        : "=a"(r[0]), [out] "=m"(out) : "a"(q - 24), [in] "m"(in) : "ebx", "ecx", "edx", "esi", "edi", "memory", "cc", "xmm5");
    CHECK(r[0] == 1 && k[0] == 1 && k[1] == 2 && k[2] == 3 && k[3] == 4 && k[4] == 5 && !memcmp(in, out, 16));
    // The limit that arrives, and a second patch of the same place.
    call = Site(m, (void*)&Loader);
    CHECK(LoadSlicePatch(call, (BYTE*)&Loader));
    CHECK(!LoadSlicePatch(call, (BYTE*)&Loader));
    ((void(*)())m)();
    CHECK(gotUse == 1 && gotLimit > 0.0019f && gotLimit < 0.0021f);
    limit = 1;                          // a smaller limit of the game stays
    ((void(*)())m)();
    CHECK(gotLimit > 0.0009f && gotLimit < 0.0011f);
    puts("ok");
    return 0;
}
