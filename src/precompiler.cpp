// ArkhamSmooth shader precompiler. dinput8.dll runs it before the game creates
// its graphics device. It has the game's file name, in a subfolder, because both
// DXVK and the video driver keep one shader cache per exe name.
//
// The first process shows the progress window and reads the shader files. It
// starts worker processes, one at a time, that create every shader through the
// same DXVK files the game uses. A worker ends when its 32-bit address space
// fills up and the next one continues from there.
#include <windows.h>
#include <commctrl.h>
#include <d3d11.h>
#include <dxgi1_4.h>
#include <x86intrin.h>
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>
#include "precompile.h"
#include "shaderpack.h"

namespace {
const int kMaxDevices = 3;
const LONG kChunk = 1500;              // items between two saved positions
const LONG kTessChunk = 300;           // the same for tessellation, which needs far more memory
const LONG kWorkerBudget = 16000;      // shaders per worker process at most
const LONG kTessCost = 16;             // a tessellation set counts as this many shaders
const SIZE_T kMinFree = (SIZE_T)1400 << 20;
const int kMaxSkips = 64;
enum { EXIT_OK = 0, EXIT_NO_DEVICE = kProbeNoDevice, EXIT_NO_DATA = 44 };   // abort() exits with 3

struct Shared {
    volatile LONG next;         // everything before this item is compiled
    volatile LONG created;      // items handed to DXVK by the current worker
    volatile LONG rejected;
    volatile LONG stop;
    volatile LONG closed;       // the worker released its devices
    volatile LONG current[kMaxDevices];
    LONG budget;                // for the next worker
    LONG skips, skip[kMaxSkips];
    DWORD shaders, tess, blobBytes, total;
    // followed by ShaderRef[shaders], TessSet[tess], blob bytes
};

std::wstring g_self, g_exeName, g_helperDir, g_gameDir, g_stateDir;
HANDLE g_log = INVALID_HANDLE_VALUE;

void Log(const char* fmt, ...) {
    if (g_log == INVALID_HANDLE_VALUE) return;
    char b[600];
    SYSTEMTIME t; GetLocalTime(&t);
    int n = snprintf(b, 40, "[%02d:%02d:%02d] ", t.wHour, t.wMinute, t.wSecond);
    va_list a; va_start(a, fmt);
    int m = vsnprintf(b + n, sizeof(b) - n - 2, fmt, a);
    va_end(a);
    n += m < 0 ? 0 : m; if (n > (int)sizeof(b) - 3) n = sizeof(b) - 3;
    b[n++] = '\r'; b[n++] = '\n';
    DWORD w; WriteFile(g_log, b, n, &w, nullptr);
}

void InitPaths() {
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    g_self = p;
    size_t s = g_self.find_last_of(L'\\');
    g_exeName = g_self.substr(s + 1);
    g_helperDir = g_self.substr(0, s + 1);
    g_gameDir = g_self.substr(0, g_self.find_last_of(L'\\', s - 1) + 1);
    g_stateDir = StateDir(g_gameDir);
}

// ---------------------------------------------------------------- worker
struct View {
    Shared* s; const ShaderRef* shaders; const TessSet* tess; const uint8_t* blobs;
    explicit View(void* p) {
        s = (Shared*)p;
        shaders = (const ShaderRef*)(s + 1);
        tess = (const TessSet*)(shaders + s->shaders);
        blobs = (const uint8_t*)(tess + s->tess);
    }
};

struct Gpu {
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    ID3D11Buffer* noDraw = nullptr;     // indirect arguments for zero vertices
    int undrawn = 0;
};

typedef HRESULT(WINAPI* CreateFactoryFn)(REFIID, void**);

bool CreateGpus(std::vector<Gpu>& gpus, int count) {
    // Loaded by full path and in this order, as the game does: overlays may have
    // loaded the Windows dxgi.dll already.
    HMODULE dxgi = LoadLibraryExW((g_gameDir + L"dxgi.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    HMODULE d3d = dxgi ? LoadLibraryExW((g_gameDir + L"d3d11.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH) : nullptr;
    if (!d3d) return false;
    auto cf = (CreateFactoryFn)(void*)GetProcAddress(dxgi, "CreateDXGIFactory");
    auto cd = (PFN_D3D11_CREATE_DEVICE)(void*)GetProcAddress(d3d, "D3D11CreateDevice");
    IDXGIFactory* f = nullptr;
    IDXGIAdapter* a = nullptr;
    if (!cf || !cd || FAILED(cf(__uuidof(IDXGIFactory), (void**)&f)) || FAILED(f->EnumAdapters(0, &a))) return false;
    for (int i = 0; i < count; i++) {
        Gpu g;
        D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
        if (FAILED(cd(a, D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_SINGLETHREADED, &fl, 1, D3D11_SDK_VERSION, &g.dev, nullptr, &g.ctx))) break;
        D3D11_TEXTURE2D_DESC td = {16, 16, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
        ID3D11Texture2D* tx = nullptr;
        if (SUCCEEDED(g.dev->CreateTexture2D(&td, nullptr, &tx))) { g.dev->CreateRenderTargetView(tx, nullptr, &g.rtv); tx->Release(); }
        static const UINT zero[4] = {};
        D3D11_BUFFER_DESC bd = {sizeof(zero), D3D11_USAGE_DEFAULT, 0, 0, D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS, 0};
        D3D11_SUBRESOURCE_DATA init = {zero, 0, 0};
        g.dev->CreateBuffer(&bd, &init, &g.noDraw);
        gpus.push_back(g);
    }
    a->Release(); f->Release();
    return !gpus.empty();
}

template <class T> void Drop(T*& p) { if (p) p->Release(); p = nullptr; }

bool CreateShader(ID3D11Device* d, int stage, const std::vector<uint8_t>& c, ID3D11DeviceChild** out) {
    *out = nullptr;
    HRESULT h = E_INVALIDARG;
    switch (stage) {
        case 0: h = d->CreatePixelShader(c.data(), c.size(), nullptr, (ID3D11PixelShader**)out); break;
        case 1: h = d->CreateVertexShader(c.data(), c.size(), nullptr, (ID3D11VertexShader**)out); break;
        case 2: h = d->CreateGeometryShader(c.data(), c.size(), nullptr, (ID3D11GeometryShader**)out); break;
        case 3: h = d->CreateHullShader(c.data(), c.size(), nullptr, (ID3D11HullShader**)out); break;
        case 4: h = d->CreateDomainShader(c.data(), c.size(), nullptr, (ID3D11DomainShader**)out); break;
        case 5: h = d->CreateComputeShader(c.data(), c.size(), nullptr, (ID3D11ComputeShader**)out); break;
    }
    return SUCCEEDED(h) && *out;
}

// DXVK can only prepare a vertex shader ahead of time when the input layout
// provides all of its inputs, so one is made from the shader's own signature.
ID3D11InputLayout* MakeLayout(ID3D11Device* d, const std::vector<uint8_t>& vs) {
    uint32_t n;
    const uint8_t* c = FindChunk(vs.data(), vs.size(), "ISGN", n);
    if (!c || n < 8) return nullptr;
    auto u32 = [&](size_t o) { uint32_t v; memcpy(&v, c + o, 4); return v; };
    std::vector<D3D11_INPUT_ELEMENT_DESC> e;
    uint32_t cnt = u32(0);
    for (uint32_t i = 0; i < cnt && i < 32 && 8 + 24 * (size_t)(i + 1) <= n; i++) {
        size_t o = 8 + 24 * i;
        if (u32(o + 8) != 0 || u32(o) >= n) continue;      // system value, or bad name
        DXGI_FORMAT f = u32(o + 12) == 1 ? DXGI_FORMAT_R32G32B32A32_UINT : u32(o + 12) == 2 ? DXGI_FORMAT_R32G32B32A32_SINT : DXGI_FORMAT_R32G32B32A32_FLOAT;
        e.push_back({(const char*)c + u32(o), u32(o + 4), f, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0});
    }
    ID3D11InputLayout* l = nullptr;
    if (!e.empty()) d->CreateInputLayout(e.data(), (UINT)e.size(), vs.data(), vs.size(), &l);
    return l;
}

int PatchPoints(const std::vector<uint8_t>& hs) {
    uint32_t n;
    const uint8_t* c = FindChunk(hs.data(), hs.size(), "SHEX", n);
    if (!c) return 0;
    for (uint32_t o = 8; o + 4 <= n;) {
        uint32_t t; memcpy(&t, c + o, 4);
        if ((t & 0x7FF) == 147) return (t >> 11) & 0x3F;   // dcl_input_control_point_count
        uint32_t len = (t >> 24) & 0x7F;
        if ((t & 0x7FF) == 53) { if (o + 8 > n) break; memcpy(&len, c + o + 4, 4); }
        if (!len) break;
        o += len * 4;
    }
    return 0;
}

// Tessellation stages are compiled together, and only when something is drawn.
// The draw takes its size from a buffer that says zero, so the pipeline is made
// but the video card never runs these shaders without the data they expect.
bool DrawTess(Gpu& g, const View& v, const TessSet& t) {
    std::vector<uint8_t> vsc, hsc, dsc;
    ID3D11DeviceChild *vs = nullptr, *hs = nullptr, *ds = nullptr;
    ID3D11InputLayout* il = nullptr;
    int points = 0;
    bool ok = g.noDraw && ReadShader(v.blobs, v.s->blobBytes, v.shaders[t.vs], vsc) && ReadShader(v.blobs, v.s->blobBytes, v.shaders[t.hs], hsc)
           && ReadShader(v.blobs, v.s->blobBytes, v.shaders[t.ds], dsc) && (points = PatchPoints(hsc)) >= 1 && points <= 32
           && CreateShader(g.dev, 1, vsc, &vs) && CreateShader(g.dev, 3, hsc, &hs) && CreateShader(g.dev, 4, dsc, &ds);
    if (ok) {
        il = MakeLayout(g.dev, vsc);
        D3D11_VIEWPORT vp = {0, 0, 16, 16, 0, 1};
        g.ctx->OMSetRenderTargets(1, &g.rtv, nullptr);
        g.ctx->RSSetViewports(1, &vp);
        g.ctx->IASetInputLayout(il);
        g.ctx->IASetPrimitiveTopology((D3D11_PRIMITIVE_TOPOLOGY)(D3D11_PRIMITIVE_TOPOLOGY_1_CONTROL_POINT_PATCHLIST + points - 1));
        g.ctx->VSSetShader((ID3D11VertexShader*)vs, nullptr, 0);
        g.ctx->HSSetShader((ID3D11HullShader*)hs, nullptr, 0);
        g.ctx->DSSetShader((ID3D11DomainShader*)ds, nullptr, 0);
        g.ctx->DrawInstancedIndirect(g.noDraw, 0);
        if (++g.undrawn >= 16) { g.ctx->Flush(); g.undrawn = 0; }
    }
    Drop(il); Drop(vs); Drop(hs); Drop(ds);
    return ok;
}

SIZE_T FreeAddressSpace() {
    MEMORYSTATUSEX m; m.dwLength = sizeof(m);
    return GlobalMemoryStatusEx(&m) ? (SIZE_T)m.ullAvailVirtual : 0;
}

struct Feed { View* v; Gpu* gpu; int slot; volatile LONG* cursor; LONG end; };

DWORD WINAPI FeedThread(void* p) {
    Feed& f = *(Feed*)p;
    Shared* s = f.v->s;
    std::vector<uint8_t> code;
    for (unsigned n = 1; !s->stop; n++) {
        if (n % 16 == 0 && FreeAddressSpace() < kMinFree) break;
        LONG i = InterlockedIncrement(f.cursor) - 1;
        if (i >= f.end) break;
        s->current[f.slot] = i;
        bool skip = false;
        for (LONG k = 0; k < s->skips; k++) skip = skip || s->skip[k] == i;
        bool ok = !skip;
        if (ok && (DWORD)i < s->shaders) {
            const ShaderRef& r = f.v->shaders[i];
            ID3D11DeviceChild* sh = nullptr;
            ok = ReadShader(f.v->blobs, s->blobBytes, r, code) && CreateShader(f.gpu->dev, r.stage, code, &sh);
            Drop(sh);
        } else if (ok) ok = DrawTess(*f.gpu, *f.v, f.v->tess[i - s->shaders]);
        if (!ok) InterlockedIncrement(&s->rejected);
        InterlockedIncrement(&s->created);
        s->current[f.slot] = -1;
    }
    f.gpu->ctx->Flush();
    return 0;
}

ULONGLONG CpuTime() {
    FILETIME c, e, k, u;
    GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u);
    return (((ULONGLONG)k.dwHighDateTime << 32) | k.dwLowDateTime) + (((ULONGLONG)u.dwHighDateTime << 32) | u.dwLowDateTime);
}

// DXVK compiles in its own threads and does not say when they finish. They are
// done when the process stops using the processor.
void WaitCompiled() {
    typedef BOOL(WINAPI * CyclesFn)(HANDLE, PULONG64);
    static CyclesFn cycles = (CyclesFn)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "QueryProcessCycleTime");
    ULONGLONG start = GetTickCount64();
    for (int quiet = 0; quiet < 4 && GetTickCount64() - start < 300000;) {
        ULONG64 c0 = 0, c1 = 0;
        ULONGLONG t0 = CpuTime(), w0 = __rdtsc();
        if (cycles) cycles(GetCurrentProcess(), &c0);
        Sleep(30);
        if (cycles) cycles(GetCurrentProcess(), &c1);
        bool busy = CpuTime() != t0 || (c1 - c0) * 33 > __rdtsc() - w0;     // over 3% of one core
        quiet = busy ? 0 : quiet + 1;
    }
}

int Worker(const wchar_t* mapName) {
    HANDLE h = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, mapName);
    void* p = h ? MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, 0) : nullptr;
    if (!p) return EXIT_NO_DATA;
    View v(p);
    Shared* s = v.s;
    SYSTEM_INFO si; GetSystemInfo(&si);
    int want = si.dwNumberOfProcessors >= 16 ? 3 : si.dwNumberOfProcessors >= 8 ? 2 : 1;
    std::vector<Gpu> gpus;
    if (!CreateGpus(gpus, want)) return EXIT_NO_DEVICE;
    LONG used = 0, total = (LONG)s->total;
    while (s->next < total && !s->stop) {
        LONG a = s->next, b = a < (LONG)s->shaders ? std::min(a + kChunk, (LONG)s->shaders) : std::min(a + kTessChunk, total);
        volatile LONG cursor = a;
        std::vector<Feed> feeds;
        for (size_t i = 0; i < gpus.size(); i++) feeds.push_back({&v, &gpus[i], (int)i, &cursor, b});
        std::vector<HANDLE> t;
        for (auto& f : feeds) t.push_back(CreateThread(nullptr, 0, FeedThread, &f, 0, nullptr));
        WaitForMultipleObjects((DWORD)t.size(), t.data(), TRUE, INFINITE);
        for (HANDLE x : t) CloseHandle(x);
        WaitCompiled();
        InterlockedExchange(&s->next, cursor < b ? cursor : b);
        used += (s->next - a) * (a < (LONG)s->shaders ? 1 : kTessCost);
        if (used >= s->budget || FreeAddressSpace() < kMinFree) break;
    }
    // Releasing the devices writes DXVK's cache file and the driver's cache.
    for (auto& g : gpus) {
        g.ctx->ClearState(); g.ctx->Flush();
        Drop(g.rtv); Drop(g.noDraw); Drop(g.ctx); Drop(g.dev);
    }
    InterlockedExchange(&s->closed, 1);
    return EXIT_OK;
}

// ---------------------------------------------------------------- probe
int Probe(bool windows) {
    static const char kMarker[] = PROBE_MARKER;
    __asm__ __volatile__("" : : "r"(kMarker));     // keeps it in the file
    SetEnvironmentVariableW(L"DXVK_LOG_PATH", g_stateDir.c_str());
    std::wstring dir = g_gameDir;
    if (windows) {
        wchar_t p[MAX_PATH];
        GetSystemDirectoryW(p, MAX_PATH);
        dir = std::wstring(p) + L"\\";
    }
    HMODULE dxgi = LoadLibraryExW((dir + L"dxgi.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    HMODULE d3d = dxgi ? LoadLibraryExW((dir + L"d3d11.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH) : nullptr;
    auto cf = d3d ? (CreateFactoryFn)(void*)GetProcAddress(dxgi, "CreateDXGIFactory") : nullptr;
    auto cd = d3d ? (PFN_D3D11_CREATE_DEVICE)(void*)GetProcAddress(d3d, "D3D11CreateDevice") : nullptr;
    IDXGIFactory* f = nullptr;
    IDXGIAdapter* a = nullptr;
    if (!cf || !cd || FAILED(cf(__uuidof(IDXGIFactory), (void**)&f)) || !f || FAILED(f->EnumAdapters(0, &a))) return EXIT_NO_DEVICE;
    ID3D11Device* dev = nullptr;
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
    if (FAILED(cd(a, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, &fl, 1, D3D11_SDK_VERSION, &dev, nullptr, nullptr)) || !dev) return EXIT_NO_DEVICE;
    // A 32-bit program sees at most 3 or 4 GB in the description. The budget has the real
    // number, minus what other programs use, and for a card inside the processor it counts
    // the RAM that the card may use.
    ULONGLONG bytes = 0;
    DXGI_ADAPTER_DESC d;
    if (SUCCEEDED(a->GetDesc(&d))) bytes = d.DedicatedVideoMemory;
    IDXGIAdapter3* a3 = nullptr;
    DXGI_QUERY_VIDEO_MEMORY_INFO m = {};
    if (SUCCEEDED(a->QueryInterface(__uuidof(IDXGIAdapter3), (void**)&a3)) && SUCCEEDED(a3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &m)))
        bytes = std::max<ULONGLONG>(bytes, m.Budget);
    dev->Release();
    // Nothing else is closed: a driver that crashes while it unloads would spoil the answer.
    TerminateProcess(GetCurrentProcess(), kProbeOk | (DWORD)std::min<ULONGLONG>(bytes >> 20, 0xFFFF));
    return EXIT_NO_DEVICE;
}

// ---------------------------------------------------------------- window
// The window speaks Portuguese on a Windows in Portuguese and English on all others.
const wchar_t* Say(const wchar_t* pt, const wchar_t* en) {
    static const bool portuguese = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_PORTUGUESE;
    return portuguese ? pt : en;
}
HWND g_wnd, g_text, g_bar, g_button;
volatile LONG g_skip, g_finished;

LRESULT CALLBACK WndProc(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m == WM_CLOSE || (m == WM_COMMAND && (HWND)b == g_button)) {
        InterlockedExchange(&g_skip, 1);
        EnableWindow(g_button, FALSE);
        SetWindowTextW(g_text, Say(L"Salvando o que j\u00e1 foi preparado...", L"Saving what is ready..."));
        return 0;
    }
    if (m == WM_CTLCOLORSTATIC) return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    return DefWindowProcW(w, m, a, b);
}

void CreateUi() {
    INITCOMMONCONTROLSEX ic = {sizeof(ic), ICC_PROGRESS_CLASS};
    InitCommonControlsEx(&ic);
    SetProcessDPIAware();
    HDC dc = GetDC(nullptr); int dpi = GetDeviceCaps(dc, LOGPIXELSY); ReleaseDC(nullptr, dc);
    auto px = [&](int v) { return MulDiv(v, dpi, 96); };
    WNDCLASSW c = {};
    c.lpfnWndProc = WndProc; c.hInstance = GetModuleHandleW(nullptr); c.lpszClassName = L"ArkhamSmoothPrecompile";
    c.hbrBackground = GetSysColorBrush(COLOR_WINDOW); c.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassW(&c);
    RECT r = {0, 0, px(480), px(180)};
    DWORD style = WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRect(&r, style, FALSE);
    int cw = r.right - r.left, ch = r.bottom - r.top;
    g_wnd = CreateWindowExW(WS_EX_APPWINDOW, c.lpszClassName, Say(L"ArkhamSmooth: preparando os shaders", L"ArkhamSmooth: preparing the shaders"), style, (GetSystemMetrics(SM_CXSCREEN) - cw) / 2,
                            (GetSystemMetrics(SM_CYSCREEN) - ch) / 2, cw, ch, nullptr, nullptr, c.hInstance, nullptr);
    g_text = CreateWindowW(L"STATIC", Say(L"Lendo os shaders do jogo...", L"Reading the game's shaders..."), WS_CHILD | WS_VISIBLE, px(20), px(16), px(440), px(70), g_wnd, nullptr, c.hInstance, nullptr);
    g_bar = CreateWindowW(PROGRESS_CLASSW, L"", WS_CHILD | WS_VISIBLE, px(20), px(92), px(440), px(22), g_wnd, nullptr, c.hInstance, nullptr);
    g_button = CreateWindowW(L"BUTTON", Say(L"Jogar agora e continuar na pr\u00f3xima vez", L"Play now and continue next time"), WS_CHILD | WS_VISIBLE | WS_TABSTOP, px(180), px(130), px(280), px(32), g_wnd, nullptr, c.hInstance, nullptr);
    HFONT f = CreateFontW(-px(14), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    for (HWND w : {g_text, g_button}) SendMessageW(w, WM_SETFONT, (WPARAM)f, TRUE);
    SendMessageW(g_bar, PBM_SETRANGE32, 0, 1000);
    ShowWindow(g_wnd, SW_SHOW);
    SetForegroundWindow(g_wnd);
}

void ShowProgress(LONG done, LONG total, LONG base, ULONGLONG since) {
    static ULONGLONG last;
    ULONGLONG now = GetTickCount64();
    if (now - last < 500 || g_skip) return;
    last = now;
    wchar_t eta[80], t[400];
    wcscpy(eta, Say(L"calculando o tempo restante", L"working out the time left"));
    if (now - since > 15000 && done > base) {
        double s = (double)(now - since) / 1000 * (total - done) / (done - base);
        if (s < 60) wcscpy(eta, Say(L"falta menos de 1 minuto", L"less than 1 minute left"));
        else swprintf(eta, 80, Say(L"faltam cerca de %d min", L"about %d min left"), (int)(s / 60 + 0.5));
    }
    swprintf(t, 400, Say(L"%ld de %ld (%d%%), %ls.\n\nIsto acontece s\u00f3 na primeira vez e depois de atualizar o driver de v\u00eddeo. O jogo abre sozinho no final.",
             L"%ld of %ld (%d%%), %ls.\n\nThis happens only the first time and after a video driver update. The game opens by itself at the end."),
             done, total, (int)(100.0 * done / total), eta);
    SetWindowTextW(g_text, t);
    SendMessageW(g_bar, PBM_SETPOS, (WPARAM)(1000.0 * done / total), 0);
}

// ---------------------------------------------------------------- coordinator
bool ReadAll(const std::wstring& path, std::vector<uint8_t>& o) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD n = GetFileSize(h, nullptr), got = 0;
    o.resize(n);
    bool ok = n && ReadFile(h, o.data(), n, &got, nullptr) && got == n;
    CloseHandle(h);
    return ok;
}

HANDLE LoadShaders(const wchar_t* mapName, Shared*& s) {
    std::wstring cooked = g_gameDir + L"..\\..\\BmGame\\CookedPCConsole\\";
    ShaderIndex x;
    {
        std::vector<uint8_t> file;
        if (ReadAll(cooked + L"GlobalShaderCache-PC-D3D-SM5.bin", file)) IndexShaders(file.data(), file.size(), x);
        unsigned global = x.found;
        if (!ReadAll(cooked + L"RefShaderCache-PC-D3D-SM5.upk", file)) { Log("RefShaderCache nao encontrado"); return nullptr; }
        uint8_t* big = nullptr;
        size_t n = UnpackPackage(file.data(), file.size(), [&](size_t size) { return big = (uint8_t*)VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); });
        std::vector<uint8_t>().swap(file);
        ShaderIndex y;
        if (n) IndexShaders(big, n, y);
        if (big) VirtualFree(big, 0, MEM_RELEASE);
        if (y.shaders.empty()) { Log("RefShaderCache em formato desconhecido"); return nullptr; }
        // Join both lists.
        uint32_t base = (uint32_t)x.shaders.size(), at = (uint32_t)x.blobs.size();
        for (auto& r : y.shaders) { r.offset += at; x.shaders.push_back(r); }
        for (auto& t : y.tess) x.tess.push_back({t.vs + base, t.hs + base, t.ds + base});
        SIZE_T size = sizeof(Shared) + x.shaders.size() * sizeof(ShaderRef) + x.tess.size() * sizeof(TessSet) + at + y.blobs.size();
        HANDLE h = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, (DWORD)size, mapName);
        uint8_t* p = h ? (uint8_t*)MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, 0) : nullptr;
        if (!p) { Log("sem memoria para a lista de shaders"); return nullptr; }
        s = (Shared*)p;
        s->shaders = (DWORD)x.shaders.size(); s->tess = (DWORD)x.tess.size(); s->blobBytes = at + (DWORD)y.blobs.size();
        s->total = s->shaders + s->tess;
        for (auto& c : s->current) c = -1;
        s->budget = kWorkerBudget;
        p += sizeof(Shared);
        auto put = [&](const void* d, size_t n) { if (n) memcpy(p, d, n); p += n; };
        put(x.shaders.data(), x.shaders.size() * sizeof(ShaderRef));
        put(x.tess.data(), x.tess.size() * sizeof(TessSet));
        put(x.blobs.data(), x.blobs.size());
        put(y.blobs.data(), y.blobs.size());
        Log("%u shaders no jogo, %lu diferentes, %lu conjuntos de tesselacao", global + y.found, s->shaders, s->tess);
        return h;
    }
}

void AppendEnv(const wchar_t* name, const wchar_t* add) {
    wchar_t v[1024];
    DWORD n = GetEnvironmentVariableW(name, v, 1024);
    std::wstring r = n && n < 1024 ? std::wstring(v) + L";" + add : add;
    SetEnvironmentVariableW(name, r.c_str());
}

// Undoes a cache write that a crashed worker may have left half done, which
// would make DXVK discard the whole cache.
bool RestoreLut(ULONGLONG good) {
    std::wstring path = DxvkCachePath(g_exeName, L"lut");
    if (FileBytes(path) <= good) return true;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER p; p.QuadPart = (LONGLONG)good;
    bool ok = SetFilePointerEx(h, p, nullptr, FILE_BEGIN) && SetEndOfFile(h);
    CloseHandle(h);
    return ok;
}

DWORD WINAPI CoordinatorThread(void*) {
    ULONGLONG t0 = GetTickCount64();
    PrecompileState st = CurrentPrecompileState(g_gameDir, g_exeName);
    wchar_t mapName[64];
    swprintf(mapName, 64, L"Local\\ArkhamSmooth_%lu", GetCurrentProcessId());
    Shared* s = nullptr;
    HANDLE map = LoadShaders(mapName, s);
    if (!map) { st.failures++; SavePrecompileState(g_gameDir, st); InterlockedExchange(&g_finished, 1); return 0; }
    st.total = s->total;
    if (st.next > st.total) st.next = 0;
    InterlockedExchange(&s->next, (LONG)st.next);
    LONG base = s->next;
    ULONGLONG since = GetTickCount64();
    Log("inicio em %ld de %lu, leitura em %.1fs", base, s->total, (since - t0) / 1000.0);

    AppendEnv(L"DXVK_CONFIG", L"dxvk.enableGraphicsPipelineLibrary = True");   // only the parts the game links, not full pipelines
    SetEnvironmentVariableW(L"DXVK_LOG_PATH", g_stateDir.c_str());
    // Workers end together with this process.
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = {};
    li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof(li));

    int crashes = 0, sameSpot = 0;
    bool failed = false;
    while (s->next < (LONG)s->total && !g_skip) {
        LONG start = s->next;
        ULONGLONG lut = FileBytes(DxvkCachePath(g_exeName, L"lut"));
        InterlockedExchange(&s->created, 0);
        InterlockedExchange(&s->closed, 0);
        for (auto& c : s->current) c = -1;
        std::wstring cmd = L"\"" + g_self + L"\" --worker " + mapName;
        STARTUPINFOW si = {}; si.cb = sizeof(si);
        PROCESS_INFORMATION pi;
        if (!CreateProcessW(g_self.c_str(), &cmd[0], nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr, g_gameDir.c_str(), &si, &pi)) {
            Log("nao foi possivel iniciar, erro %lu", GetLastError()); failed = true; break;
        }
        AssignProcessToJobObject(job, pi.hProcess);
        ResumeThread(pi.hThread); CloseHandle(pi.hThread);
        ULONGLONG moved = GetTickCount64(); LONG seen = -1;
        bool hung = false;
        while (WaitForSingleObject(pi.hProcess, 100) == WAIT_TIMEOUT) {
            if (g_skip) InterlockedExchange(&s->stop, 1);
            LONG c = s->created + s->next;
            if (c != seen) { seen = c; moved = GetTickCount64(); }
            else if (GetTickCount64() - moved > 360000) { hung = true; TerminateProcess(pi.hProcess, 99); }
            LONG done = start + s->created;
            ShowProgress(done > (LONG)s->total ? (LONG)s->total : done, (LONG)s->total, base, since);
        }
        DWORD code = 0;
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hProcess);
        if (code == EXIT_NO_DEVICE || code == EXIT_NO_DATA) { Log("falha ao iniciar o DXVK, codigo %lu", code); failed = true; break; }
        if (code != EXIT_OK || !s->closed || (s->next == start && !g_skip)) {
            LONG reached = s->next;
            Log("interrompido entre %ld e %ld, em %ld %ld %ld, codigo 0x%lx%s", reached, reached + kChunk, s->current[0], s->current[1], s->current[2], code, hung ? " (travado)" : "");
            if (lut) RestoreLut(lut);
            for (LONG c : s->current) if (c >= 0 && s->skips < kMaxSkips) s->skip[s->skips++] = c;
            sameSpot = reached == start ? sameSpot + 1 : 1;
            // The entries of this worker were undone, so it starts over, except when
            // one group keeps failing: then that group is left out.
            if (sameSpot >= 3) { InterlockedExchange(&s->next, reached + kChunk < (LONG)s->total ? reached + kChunk : (LONG)s->total); sameSpot = 0; }
            else InterlockedExchange(&s->next, start);
            s->budget = std::max(s->budget / 2, 1000L);      // it may have run out of memory
            if (++crashes >= 12) { failed = true; break; }
            continue;
        }
        ULONGLONG bin = FileBytes(DxvkCachePath(g_exeName, L"bin"));
        if (bin < st.cacheBytes) {
            // This DXVK did not accept the old cache and began a new one.
            Log("o DXVK descartou o cache antigo, preparando tudo de novo");
            InterlockedExchange(&s->next, 0);
            base = 0; since = GetTickCount64();
            st.next = 0; st.cacheBytes = 0;
            SavePrecompileState(g_gameDir, st);
            continue;
        }
        st.next = (unsigned)s->next;
        st.cacheBytes = bin;
        SavePrecompileState(g_gameDir, st);
        Log("%u de %lu prontos em %.0fs, %ld recusados, cache %u MB", st.next, s->total, (GetTickCount64() - since) / 1000.0, s->rejected, (unsigned)(st.cacheBytes >> 20));
    }
    st.failures = failed ? st.failures + 1 : 0;
    SavePrecompileState(g_gameDir, st);
    Log(failed ? "terminou com erro" : g_skip ? "adiado pelo usuario" : "concluido");
    InterlockedExchange(&g_finished, 1);
    return 0;
}
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);   // a crash must not stop on a dialog
    InitPaths();
    if (__argc == 3 && !wcscmp(__wargv[1], L"--worker")) return Worker(__wargv[2]);
    if (__argc == 2 && !wcscmp(__wargv[1], L"--probe")) return Probe(false);
    if (__argc == 2 && !wcscmp(__wargv[1], L"--probe-windows")) return Probe(true);
    if (__argc != 2 || wcscmp(__wargv[1], L"--precompile")) {
        MessageBoxW(nullptr, Say(L"Este programa \u00e9 aberto pelo jogo. Abra o Batman: Arkham City.", L"The game opens this program. Start Batman: Arkham City instead."), L"ArkhamSmooth", MB_ICONINFORMATION);
        return 1;
    }
    CreateMutexW(nullptr, FALSE, L"Local\\ArkhamSmoothPrecompile");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 1;
    g_log = CreateFileW((g_stateDir + L"precompile.log").c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
    CreateUi();
    HANDLE t = CreateThread(nullptr, 0, CoordinatorThread, nullptr, 0, nullptr);
    while (!g_finished) {
        MsgWaitForMultipleObjects(1, &t, FALSE, 200, QS_ALLINPUT);
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
    }
    return 0;
}
