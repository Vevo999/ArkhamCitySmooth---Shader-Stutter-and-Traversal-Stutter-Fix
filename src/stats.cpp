#include "stats.h"
#include "threads.h"
#include "fastevent.h"
#include "memcache.h"
#include "sampler.h"
#include "limiter.h"
#include "physxids.h"
#include "loadslice.h"
#include "objects.h"
#include "gcthreads.h"
#include "config.h"
#include <cstdarg>
#include <cstdio>

namespace {
const char* kNames[ST_COUNT] = {"leitura_principal", "leitura_render", "leitura_fundo", "abrir", "textura", "buffer", "shader", "memoria", "acordar_render"};
struct Counter { volatile LONGLONG ticks; volatile LONG count; volatile LONGLONG bytes; };
Counter g_c[ST_COUNT];
bool g_on;
bool g_exiting;
LONG g_small;
HANDLE g_file = INVALID_HANDLE_VALUE;
CRITICAL_SECTION g_cs;
std::string g_pending;
DWORD g_main, g_render;
LONGLONG g_freq = 1, g_start, g_last;
double g_avg = 0;

const int kBuckets = 5000;           // 0.1 ms each
LONG g_hist[kBuckets], g_total[kBuckets];
LONG g_hitches, g_totalHitches, g_frameNo;
LONGLONG g_minuteStart;
volatile LONG g_shaders, g_slowShaders;

// At process exit other threads are already gone and may have died holding the
// lock, so it is only taken when free.
bool Lock() {
    if (g_exiting) return TryEnterCriticalSection(&g_cs);
    EnterCriticalSection(&g_cs);
    return true;
}

LONGLONG g_presentTicks, g_presentCount;  // render thread only
double Ms(LONGLONG t) { return t * 1000.0 / g_freq; }

void Report(const char* label, const LONG* h, LONG hitches) {
    LONG n = 0; double sum = 0;
    for (int i = 0; i < kBuckets; i++) { n += h[i]; sum += h[i] * (i + 0.5) * 0.1; }
    if (n < 100) return;
    auto pct = [&](double p) {
        LONG want = (LONG)(n * p), acc = 0;
        for (int i = 0; i < kBuckets; i++) { acc += h[i]; if (acc > want) return (i + 0.5) * 0.1; }
        return kBuckets * 0.1;
    };
    LogLine("%s: quadros=%ld fps_medio=%.1f p50=%.1fms p99=%.1fms p99.9=%.1fms engasgos=%ld cache_memoria=%u",
            label, n, 1000.0 * n / sum, pct(.5), pct(.99), pct(.999), hitches, (unsigned)MemCacheHits());
    LogLine("trancos curtos desde o inicio: %ld", g_small);
    LogLine("shaders criados desde o inicio: %ld, demorados: %ld", g_shaders, g_slowShaders);
    FastEventReport();
    LimiterReport();
    if (g_cfg.gcThreads > 1) GcThreadsReport();
    PhysXIdsReport();
    LoadSliceReport();
    ObjectsReport();
}
}

LONGLONG Now() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }

void StatsInit(const std::wstring& path, DWORD mainThread, bool enabled) {
    LARGE_INTEGER f; QueryPerformanceFrequency(&f);
    g_freq = f.QuadPart; g_start = Now(); g_main = mainThread;
    InitializeCriticalSection(&g_cs);
    if (enabled) {
        std::wstring old = path + L".anterior";
        MoveFileExW(path.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING);
        g_file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
    }
    g_on = g_file != INVALID_HANDLE_VALUE;
}

void LogLine(const char* fmt, ...) {
    if (!g_on) return;
    char b[1024];
    int n = snprintf(b, 32, "[%9.3f] ", Ms(Now() - g_start) / 1000.0);
    va_list a; va_start(a, fmt);
    int m = vsnprintf(b + n, sizeof(b) - n - 2, fmt, a);
    va_end(a);
    if (m < 0) return;
    n += m; if (n > (int)sizeof(b) - 3) n = sizeof(b) - 3;
    b[n++] = '\r'; b[n++] = '\n';
    if (!Lock()) return;
    if (g_pending.size() < 1 << 20) g_pending.append(b, n);
    LeaveCriticalSection(&g_cs);
}

void StatAdd(StatKind k, LONGLONG ticks, DWORD bytes) {
    InterlockedExchangeAdd64(&g_c[k].ticks, ticks);
    InterlockedIncrement(&g_c[k].count);
    if (bytes) InterlockedExchangeAdd64(&g_c[k].bytes, bytes);
}

bool IsMainThread() { return GetCurrentThreadId() == g_main; }
DWORD RenderThread() { return g_render; }

StatKind ReadKindForThread() {
    DWORD t = GetCurrentThreadId();
    return t == g_main ? ST_READ_MAIN : t == g_render ? ST_READ_RENDER : ST_READ_OTHER;
}

void StatsPresent(LONGLONG ps, LONGLONG pe) {
    if (g_render != GetCurrentThreadId()) GiveOwnCore(GetCurrentThread(), OWN_RENDER);
    g_render = GetCurrentThreadId();
    if (!g_on) return;
    LONGLONG prev = g_last;
    g_last = pe;
    LONG frame = g_frameNo++;
    double tms[ST_COUNT], mb[ST_COUNT]; LONG cnt[ST_COUNT];
    for (int i = 0; i < ST_COUNT; i++) {
        tms[i] = Ms(InterlockedExchange64(&g_c[i].ticks, 0));
        cnt[i] = InterlockedExchange(&g_c[i].count, 0);
        mb[i] = InterlockedExchange64(&g_c[i].bytes, 0) / 1048576.0;
    }
    if (!prev) { g_minuteStart = pe; SamplerFrameEnd(g_render, false); return; }
    double ms = Ms(pe - prev);
    g_presentTicks += pe - ps; g_presentCount++;
    bool hitch = g_avg > 0 && ms > 20 && ms > g_avg * 2 && ms <= 1000;
    // Short ones still show as a jump at high frame rates. The log gets one per second.
    static LONGLONG lastSmall;
    bool small = !hitch && g_avg > 0 && ms > 7.5 && ms > g_avg * 1.5 && ms <= 50;
    if (small) g_small++;
    bool logSmall = small && Ms(pe - lastSmall) > 1000;
    if (logSmall) lastSmall = pe;
    SamplerFrameEnd(g_render, hitch || logSmall);
    if (logSmall) LogLine("tranco curto no quadro %ld: %.1fms (media %.1fms)", frame, ms, g_avg);
    if (ms > 1000) { LogLine("carregamento: %.0fms", ms); return; }
    int b = (int)(ms * 10); if (b >= kBuckets) b = kBuckets - 1;
    g_hist[b]++; g_total[b]++;
    if (hitch) {
        g_hitches++; g_totalHitches++;
        char d[600]; int n = 0; d[0] = 0;
        for (int i = 0; i < ST_COUNT && n < 500; i++)
            if (cnt[i]) n += snprintf(d + n, sizeof(d) - n, " %s=%ldx/%.1fms/%.1fMB", kNames[i], cnt[i], tms[i], mb[i]);
        LogLine("engasgo no quadro %ld: %.1fms (media %.1fms) present=%.1fms%s", frame, ms, g_avg, Ms(pe - ps), d);
    }
    double c = ms > 100 ? 100 : ms;
    g_avg = g_avg == 0 ? c : g_avg * 0.98 + c * 0.02;
    if (Ms(pe - g_minuteStart) > 60000) {
        Report("minuto", g_hist, g_hitches);
        LogLine("espera na entrega do quadro: %.2f ms em media", Ms(g_presentTicks) / g_presentCount);
        g_presentTicks = g_presentCount = 0;
        ZeroMemory(g_hist, sizeof(g_hist)); g_hitches = 0; g_minuteStart = pe;
    }
}

void StatsShader(LONGLONG ticks) {
    InterlockedIncrement(&g_shaders);
    if (Ms(ticks) > 0.5) InterlockedIncrement(&g_slowShaders);
}

void StatsWorkerTick() {
    if (!g_on) return;
    std::string s;
    if (!Lock()) return;
    s.swap(g_pending); LeaveCriticalSection(&g_cs);
    DWORD w;
    if (!s.empty()) WriteFile(g_file, s.data(), (DWORD)s.size(), &w, nullptr);
}

void StatsFinish() {
    if (!g_on) return;
    g_exiting = true;
    Report("sessao", g_total, g_totalHitches);
    StatsWorkerTick();
}
