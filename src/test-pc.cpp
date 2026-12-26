// The rules that adapt to the PC: monitor, processor, video memory, text files.
// i686-w64-mingw32-g++ -std=c++17 -O2 -msse2 -static -o test-pc.exe test-pc.cpp config.cpp limiter.cpp loadslice.cpp gcthreads.cpp gcmark.cpp
#include "config.h"
#include "gcthreads.h"
#include "limiter.h"
#include "loadslice.h"
#include <cstdarg>
#include <cstdio>
#include <cstring>
void LogLine(const char*, ...) {}
LONGLONG Now() { LARGE_INTEGER q; QueryPerformanceCounter(&q); return q.QuadPart; }
bool IsMainThread() { return true; }
Config g_cfg;
static int bad;
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); bad++; } } while (0)
static std::string Utf16(const char* s) { std::string r("\xFF\xFE"); for (; *s; s++) { r += *s; r += '\0'; } return r; }
int main() {
    // Monitor.
    CHECK(LimiterFps(200, 5, 0, 240, false) == 200);
    CHECK(LimiterFps(200, 5, 202, 240, false) == 200);
    CHECK(LimiterFps(200, 5, 0, 144, false) == 136);
    CHECK(LimiterFps(200, 5, 0, 60, false) == 57);
    CHECK(LimiterFps(200, 5, 0, 0, false) == 200);
    CHECK(LimiterFps(200, 0, 0, 60, false) == 200);
    CHECK(LimiterFps(200, 5, 30, 60, false) == 30);
    CHECK(LimiterFps(200, 5, 0, 59, true) > 60);        // 59.94 Hz with VSync
    CHECK(LimiterFps(200, 5, 0, 240, true) == 200);
    CHECK(LimiterFps(200, 5, 30, 60, true) == 30);
    // Loading time per frame.
    CHECK(LoadSliceFor(2000, 5000) == 2000);
    CHECK(LoadSliceFor(2000, 3000) == 2000);
    CHECK(LoadSliceFor(2000, 1e6 / 136) > 2900 && LoadSliceFor(2000, 1e6 / 136) < 3000);
    CHECK(LoadSliceFor(2000, 1e6 / 57) == 6000);
    CHECK(LoadSliceFor(8000, 5000) == 8000);
    // Threads.
    CHECK(GcThreadsFor(4, 16) == 4 && GcThreadsFor(4, 8) == 4 && GcThreadsFor(4, 6) == 3 && GcThreadsFor(4, 4) == 2);
    CHECK(GcThreadsFor(4, 2) == 0 && GcThreadsFor(4, 1) == 0 && GcThreadsFor(20, 32) == 8 && GcThreadsFor(0, 16) == 0);
    // Texture memory.
    struct { unsigned video, ram, want; } pools[] = {{32000, 32000, 2047}, {4096, 16000, 2047}, {3400, 16000, 1700}, {2048, 16000, 1024},
        {1024, 16000, 512}, {128, 16000, 256}, {0, 0, 2047}, {0, 16000, 2047}, {8000, 4000, 1000}};
    for (auto& p : pools) {
        std::vector<Override> ov = {{"TextureStreaming", "PoolSize", "2047"}};
        CHECK(FitTexturePool(ov, p.video, p.ram) == p.want && ov[0].value == std::to_string(p.want));
    }
    std::vector<Override> ov = {{"TextureStreaming", "PoolSize", "800"}};
    CHECK(FitTexturePool(ov, 8000, 16000) == 800);
    ov.clear();
    CHECK(FitTexturePool(ov, 1024, 16000) == 0 && ov.empty());
    // Settings.
    CHECK(ParseConfig("[Main]\nRenderer=Windows\n").renderer == Config::WINDOWS && ParseConfig("[Main]\nRenderer=dxvk\n").renderer == Config::DXVK);
    CHECK(ParseConfig("[Main]\nFpsCap=90\n").renderer == Config::AUTO && !ParseConfig("").ownCores);
    // Text forms: the same change arrives in each one.
    const char* ini = "[SystemSettings]\r\nAllowD3D11=False\r\nName=x\r\n";
    const std::string want = "[SystemSettings]\r\nAllowD3D11=True\r\nName=x\r\n";
    ov = {{"SystemSettings", "AllowD3D11", "True"}};
    std::string in[] = {ini, std::string("\xEF\xBB\xBF") + ini, Utf16(ini)}, out[] = {want, "\xEF\xBB\xBF" + want, Utf16(want.c_str())};
    for (int i = 0; i < 3; i++) {
        TextForm f; std::string t = in[i];
        CHECK(DecodeText(t, f) && f == i);
        t = PatchIni(t, ov, true, true);
        EncodeText(t, f);
        CHECK(t == out[i]);
    }
    const wchar_t* names = L"Path=C:\\Users\\\x0416\x0443\x043a\\\x738b\r\n";     // Cyrillic and Chinese
    std::string t("\xFF\xFE"); t.append((const char*)names, wcslen(names) * 2);
    const std::string before = t; TextForm f;
    CHECK(DecodeText(t, f)); EncodeText(t, f); CHECK(t == before);
    t = "\xE9t\xE9=1\r\n";                                // ANSI
    CHECK(DecodeText(t, f) && f == TEXT_PLAIN && t.size() == 7);
    puts(bad ? "wrong" : "ok");
    return bad;
}
