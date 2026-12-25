#include "codestudy.h"
#include "stats.h"

namespace {
struct Range { DWORD begin, end; };      // offsets from the base of BatmanAC.exe
const Range kRanges[] = {
    {0x022000, 0x030000},                // loading in the background, a slice per frame
    {0x055000, 0x056000},                // references that a class adds with code of its own
    {0x088000, 0x092000},                // objects: loading, creating and destroying
    {0x0a3000, 0x0a5000},
    {0x0a5000, 0x0b2000},                // garbage collection and its worker threads
    {0x169000, 0x18d000},                // script calls and object ticks
    {0x1b0000, 0x1b2000},                // waits for the render thread
    {0x320000, 0x340000},                // one step of the world, which starts the garbage collection
    {0x470000, 0x4b8000},                // world, map areas and their loading
    {0x50a000, 0x511000},                // script functions called by the engine
    {0x520000, 0x540000},                // drawing materials
    {0x560000, 0x5c0000},                // choosing what to draw and drawing it
    {0x780000, 0x7f0000},                // the drawing side of Direct3D and the end of a frame
};
}

void SaveCodeForStudy(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    char* base = (char*)GetModuleHandleW(nullptr);
    static BYTE page[4096];
    unsigned saved = 0;
    DWORD w;
    for (const Range& r : kRanges) {
        DWORD header[3] = {(DWORD)(ULONG_PTR)base, r.begin, r.end};
        WriteFile(f, header, sizeof(header), &w, nullptr);
        for (DWORD at = r.begin; at < r.end; at += sizeof(page)) {
            SIZE_T got = 0;
            ZeroMemory(page, sizeof(page));
            ReadProcessMemory(GetCurrentProcess(), base + at, page, sizeof(page), &got);
            WriteFile(f, page, sizeof(page), &w, nullptr);
            saved += (unsigned)got;
        }
    }
    CloseHandle(f);
    LogLine("trechos do codigo salvos para estudo: %u KB", saved >> 10);
}
