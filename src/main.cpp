// ArkhamSmooth: dinput8.dll proxy that reduces streaming hitches in
// Batman: Arkham City GOTY. It hooks the game's import table only and never
// modifies the game's code or files.
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>
#include "config.h"
#include "d3dhooks.h"
#include "default_ini.h"
#include "fastevent.h"
#include "memcache.h"
#include "missing.h"
#include "precompile.h"
#include "sampler.h"
#include "limiter.h"
#include "physxids.h"
#include "loadslice.h"
#include "objects.h"
#include "gcthreads.h"
#include "threads.h"
#include "codestudy.h"
#include "stats.h"

Config g_cfg;
static std::wstring g_dir, g_exeName, g_tempDir;
static HANDLE g_stop, g_worker, g_prefetch;
static volatile LONG g_stopping;

// ---------------------------------------------------------------- dinput8 proxy
static FARPROC RealDInput(const char* name) {
    static HMODULE m;
    if (!m) {
        wchar_t p[MAX_PATH];
        GetSystemDirectoryW(p, MAX_PATH);
        m = LoadLibraryW((std::wstring(p) + L"\\dinput8.dll").c_str());
    }
    return m ? GetProcAddress(m, name) : nullptr;
}
extern "C" {
HRESULT WINAPI Proxy_DirectInput8Create(HINSTANCE a, DWORD b, REFIID c, LPVOID* d, LPUNKNOWN e) {
    typedef HRESULT(WINAPI * Fn)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
    Fn f = (Fn)(void*)RealDInput("DirectInput8Create");
    return f ? f(a, b, c, d, e) : E_FAIL;
}
HRESULT WINAPI Proxy_DllCanUnloadNow() { return S_FALSE; }
HRESULT WINAPI Proxy_DllGetClassObject(REFCLSID a, REFIID b, LPVOID* c) {
    typedef HRESULT(WINAPI * Fn)(REFCLSID, REFIID, LPVOID*);
    Fn f = (Fn)(void*)RealDInput("DllGetClassObject");
    return f ? f(a, b, c) : CLASS_E_CLASSNOTAVAILABLE;
}
HRESULT WINAPI Proxy_DllRegisterServer() { return E_NOTIMPL; }
HRESULT WINAPI Proxy_DllUnregisterServer() { return E_NOTIMPL; }
}

// ---------------------------------------------------------------- renderer
// Overlays such as RivaTuner load the Windows dxgi.dll before the game asks for
// it, and Windows then hands that copy to the game. The DXVK d3d11.dll cannot
// create a swap chain with it and the game crashes. Loading both DXVK files by
// full path, and early, keeps them paired.
static HMODULE g_dxgi, g_d3d11;

// Runs the precompiler and waits for it. This happens before DXVK is loaded, as
// DXVK's cache file can only be open in one process.
static void Precompile() {
    std::wstring helper = g_dir + kHelperDir + g_exeName;
    if (!g_cfg.precompile || GetFileAttributesW(helper.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    PrecompileState s = CurrentPrecompileState(g_dir, g_exeName);
    if (PrecompileDone(s)) { LogLine("shaders ja preparados: %u", s.total); return; }
    if (s.failures >= 3) { LogLine("preparacao dos shaders desativada depois de %u falhas", s.failures); return; }
    std::wstring cmd = L"\"" + helper + L"\" --precompile";
    STARTUPINFOW si = {}; si.cb = sizeof(si);
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(helper.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, g_dir.c_str(), &si, &pi)) {
        LogLine("preparacao dos shaders nao iniciou, erro %lu", GetLastError());
        return;
    }
    AllowSetForegroundWindow(pi.dwProcessId);
    LONGLONG t = Now();
    WaitForSingleObject(pi.hProcess, INFINITE);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    LARGE_INTEGER f; QueryPerformanceFrequency(&f);
    s = LoadPrecompileState(g_dir);
    LogLine("preparacao dos shaders: %u de %u em %.0fs", s.next, s.total, (double)(Now() - t) / f.QuadPart);
}

// True when the helper knows how to probe. One from an older version would open a window.
static bool HelperProbes(const std::wstring& helper) {
    HANDLE h = CreateFileW(helper.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    std::string s(GetFileSize(h, nullptr), 0);
    DWORD got = 0;
    bool ok = s.size() < 16u << 20 && ReadFile(h, &s[0], (DWORD)s.size(), &got, nullptr) && s.find(PROBE_MARKER) != std::string::npos;
    CloseHandle(h);
    return ok;
}

// Runs in a process of its own, as a driver that does not get along with DXVK may crash.
// Returns the exit code, 0 when it did not end in time.
static DWORD Probe(const std::wstring& helper, const wchar_t* option) {
    std::wstring cmd = L"\"" + helper + L"\" " + option;
    STARTUPINFOW si = {}; si.cb = sizeof(si);
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(helper.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, g_dir.c_str(), &si, &pi)) return 0;
    DWORD code = 0;
    if (WaitForSingleObject(pi.hProcess, 30000) == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
    else TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return code;
}
static bool ProbeGood(DWORD code) { return (code & 0xFFFF0000) == kProbeOk; }

static bool ReadAll(const wchar_t* path, std::string& out, FILETIME* ft = nullptr);

// DXVK needs a recent Vulkan driver, which older video cards never got. There the DirectX of
// Windows does the drawing, as without this fix. A good answer is kept until the driver or
// DXVK changes, and a bad one is asked for again at every start.
enum Renderer { USE_DXVK, USE_WINDOWS, USE_WINDOWS_DX9 };
static Renderer PickRenderer(unsigned& videoMB) {
    videoMB = 0;
    const std::wstring helper = g_dir + kHelperDir + g_exeName;
    const bool probes = HelperProbes(helper);
    if (g_cfg.renderer == Config::DXVK || !probes) {
        if (g_cfg.renderer == Config::WINDOWS) return USE_WINDOWS;
        LogLine("DXVK usado sem teste: %s", probes ? "Renderer=dxvk" : "ArkhamSmooth\\BatmanAC.exe ausente ou antigo");
        return USE_DXVK;
    }
    if (g_cfg.renderer == Config::AUTO) {
        const std::wstring path = StateDir(g_dir) + L"video.txt";
        const std::string key = "1|" + FileStamp(g_dir + L"d3d11.dll") + "|" + FileStamp(g_dir + L"dxgi.dll") + "|" + DriverVersions() + "|";
        std::string known;
        // Wine does not tell when the video driver changes. Asking the driver itself here, inside
        // the game, could crash it before the probe, so there the probe runs at every start.
        if (!OnWine() && ReadAll(path.c_str(), known) && known.size() > key.size() && !known.compare(0, key.size(), key)) {
            videoMB = strtoul(known.c_str() + key.size(), nullptr, 10);
            return USE_DXVK;
        }
        DWORD code = Probe(helper, L"--probe");
        if (!ProbeGood(code) && code != kProbeNoDevice) { LogLine("teste do DXVK falhou (0x%lx), repetindo", code); code = Probe(helper, L"--probe"); }
        if (ProbeGood(code)) {
            videoMB = code & 0xFFFF;
            std::string text = key + std::to_string(videoMB);
            HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
            DWORD w;
            if (h != INVALID_HANDLE_VALUE) { WriteFile(h, text.data(), (DWORD)text.size(), &w, nullptr); CloseHandle(h); }
            LogLine("DXVK testado e aceito, %u MB de video", videoMB);
            return USE_DXVK;
        }
        LogLine("esta placa de video ou este driver nao serve para o DXVK 3.2.1 (0x%lx): usando o DirectX do Windows. Detalhes em BatmanAC_dxgi.log e BatmanAC_d3d11.log, na pasta %ls", code, StateDir(g_dir).c_str());
    }
    DWORD code = Probe(helper, L"--probe-windows");
    if (ProbeGood(code)) { videoMB = code & 0xFFFF; return USE_WINDOWS; }
    LogLine("o Windows tambem nao abriu o DirectX 11 (0x%lx): usando o DirectX 9", code);
    return USE_WINDOWS_DX9;
}

static HMODULE LoadSystem(const wchar_t* name) {
    wchar_t p[MAX_PATH];
    GetSystemDirectoryW(p, MAX_PATH);
    return LoadLibraryExW((std::wstring(p) + L"\\" + name).c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
}

static volatile LONG g_rendererOnce;
static void LoadRenderer() {
    if (g_rendererOnce || InterlockedExchange(&g_rendererOnce, 1)) return;
    DWORD e = GetLastError();
    const bool local11 = GetFileAttributesW((g_dir + L"dxgi.dll").c_str()) != INVALID_FILE_ATTRIBUTES && GetFileAttributesW((g_dir + L"d3d11.dll").c_str()) != INVALID_FILE_ATTRIBUTES;
    unsigned videoMB = 0;
    const Renderer use = local11 ? PickRenderer(videoMB) : USE_DXVK;
    if (use != USE_DXVK) {
        // Windows would find the DXVK files first, as they are next to the game. With its own
        // already loaded, and in this order, it takes those.
        g_dxgi = LoadSystem(L"dxgi.dll");
        g_d3d11 = LoadSystem(L"d3d11.dll");
        HMODULE d3d9 = LoadSystem(L"d3d9.dll");
        UseDirect3D9(d3d9);
        if (use == USE_WINDOWS_DX9) { g_cfg.dx11 = false; SetOverride(g_cfg.overrides, "SystemSettings", "AllowD3D11", "False"); }
        LogLine("DirectX do Windows: dxgi=%d d3d11=%d d3d9=%d, DirectX %d", g_dxgi != nullptr, g_d3d11 != nullptr, d3d9 != nullptr, g_cfg.dx11 ? 11 : 9);
    }
    MEMORYSTATUSEX ms; ms.dwLength = sizeof(ms);
    const unsigned ramMB = GlobalMemoryStatusEx(&ms) ? (unsigned)(ms.ullTotalPhys >> 20) : 0;
    const unsigned pool = FitTexturePool(g_cfg.overrides, videoMB, ramMB);
    if (pool) LogLine("memoria para texturas: %u MB (video %u MB, RAM %u MB)", pool, videoMB, ramMB);
    if (!g_cfg.dx11 || use != USE_DXVK) { SetLastError(e); return; }
    std::wstring dxgi = g_dir + L"dxgi.dll", d3d11 = g_dir + L"d3d11.dll";
    if (local11) {
        Precompile();
        if (!g_cfg.asyncPipelines) {
            // Read by the DXVK build that comes with this DLL.
            wchar_t v[1024];
            DWORD n = GetEnvironmentVariableW(L"DXVK_CONFIG", v, 1024);
            std::wstring c = n && n < 1024 ? std::wstring(v) + L";" : L"";
            SetEnvironmentVariableW(L"DXVK_CONFIG", (c + L"dxvk.enableAsyncPipelines = False").c_str());
        }
        bool early = !GetModuleHandleW(L"dxgi.dll");
        HMODULE a = LoadLibraryExW(dxgi.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        HMODULE b = a ? LoadLibraryExW(d3d11.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH) : nullptr;
        if (a && b) { g_d3d11 = b; g_dxgi = a;
            if (g_cfg.evenFrames) LimiterRenderer(b);
        }
        LogLine("DXVK local: dxgi=%d d3d11=%d dxgi_do_windows_ja_carregado=%d", a != nullptr, b != nullptr, !early);
    }
    SetLastError(e);
}

void BeforeDirect3D9() { LoadRenderer(); }

// ---------------------------------------------------------------- files
static bool ReadAll(const wchar_t* path, std::string& out, FILETIME* ft) {
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD n = GetFileSize(h, nullptr), got = 0;
    bool ok = n < 16u << 20;
    if (ok) {
        out.resize(n);
        ok = n == 0 || (ReadFile(h, &out[0], n, &got, nullptr) && got == n);
    }
    if (ft) GetFileTime(h, &ft[0], &ft[1], &ft[2]);
    CloseHandle(h);
    return ok;
}

// Opens a patched copy of an engine or input ini. Returns INVALID_HANDLE_VALUE when the
// original should be used.
static HANDLE OpenPatchedIni(const wchar_t* path, DWORD access, DWORD share) {
    const wchar_t* base = path;
    for (const wchar_t* p = path; *p; p++) if (*p == L'\\' || *p == L'/') base = p + 1;
    bool user = !_wcsicmp(base, L"BmEngine.ini") || !_wcsicmp(base, L"UserEngine.ini");
    bool stock = !_wcsicmp(base, L"DefaultEngine.ini") || !_wcsicmp(base, L"PCEngine.ini");
    bool input = !_wcsicmp(base, L"BmInput.ini") && !g_cfg.inputOverrides.empty();
    if (!user && !stock && !input) return INVALID_HANDLE_VALUE;
    std::string text;
    FILETIME ft[3];
    if (!ReadAll(path, text, ft)) return INVALID_HANDLE_VALUE;
    TextForm form;
    if (!DecodeText(text, form)) {
        LogLine("ini %ls em formato desconhecido, nao alterado", base);
        return INVALID_HANDLE_VALUE;
    }
    std::string patched = PatchIni(text, input ? g_cfg.inputOverrides : g_cfg.overrides, user, g_cfg.fpsCap != 0);
    EncodeText(patched, form);
    static volatile LONG seq;
    wchar_t name[80];
    swprintf(name, 80, L"\\ArkhamSmooth_%lu_%ld.ini", GetCurrentProcessId(), InterlockedIncrement(&seq));
    std::wstring tmp = g_tempDir + name;
    HANDLE w = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (w == INVALID_HANDLE_VALUE) return w;
    DWORD put = 0;
    bool ok = WriteFile(w, patched.data(), (DWORD)patched.size(), &put, nullptr) && put == patched.size();
    SetFileTime(w, &ft[0], &ft[1], &ft[2]);
    CloseHandle(w);
    HANDLE r = INVALID_HANDLE_VALUE;
    if (ok)
        r = CreateFileW(tmp.c_str(), access, share | FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (r == INVALID_HANDLE_VALUE) DeleteFileW(tmp.c_str());
    else LogLine("ini aplicado: %ls", path);
    return r;
}

static HANDLE WINAPI Hook_CreateFileW(LPCWSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags, HANDLE tmpl) {
    LoadRenderer();
    ScopedStat s(ST_OPEN);
    bool readOnly = !(access & (GENERIC_WRITE | GENERIC_ALL | FILE_WRITE_DATA | FILE_APPEND_DATA | DELETE)) && disp == OPEN_EXISTING;
    if (readOnly && path) {
        size_t n = wcslen(path);
        if (n > 10 && (!_wcsicmp(path + n - 10, L"Engine.ini") || !_wcsicmp(path + n - 9, L"Input.ini"))) {
            HANDLE h = OpenPatchedIni(path, access, share);
            if (h != INVALID_HANDLE_VALUE) { SetLastError(0); return h; }
        }
        // Unbuffered reads would bypass the file cache that the prefetch fills.
        if ((flags & FILE_FLAG_NO_BUFFERING) && !(flags & FILE_FLAG_OVERLAPPED)) flags &= ~FILE_FLAG_NO_BUFFERING;
    }
    if (!path) return CreateFileW(path, access, share, sa, disp, flags, tmpl);
    bool cacheable = readOnly && MissingEligible(path);
    if (cacheable && MissingKnown(path)) { SetLastError(ERROR_FILE_NOT_FOUND); return INVALID_HANDLE_VALUE; }
    HANDLE h = CreateFileW(path, access, share, sa, disp, flags, tmpl);
    DWORD e = GetLastError();
    bool missing = h == INVALID_HANDLE_VALUE && (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND);
    if (cacheable && missing) MissingAdd(path);
    if (!readOnly && h != INVALID_HANDLE_VALUE) MissingClear();
    if (g_cfg.log) OpenCount(path, missing);
    SetLastError(e);
    return h;
}

static DWORD WINAPI Hook_GetFileAttributesW(LPCWSTR path) {
    ScopedStat s(ST_OPEN);
    if (!path || !MissingEligible(path)) return GetFileAttributesW(path);
    if (MissingKnown(path)) { SetLastError(ERROR_FILE_NOT_FOUND); return INVALID_FILE_ATTRIBUTES; }
    DWORD r = GetFileAttributesW(path), e = GetLastError();
    bool missing = r == INVALID_FILE_ATTRIBUTES && (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND);
    if (missing) MissingAdd(path);
    if (g_cfg.log) OpenCount(path, missing);
    SetLastError(e);
    return r;
}
static BOOL WINAPI Hook_MoveFileW(LPCWSTR a, LPCWSTR b) { BOOL r = MoveFileW(a, b); DWORD e = GetLastError(); MissingClear(); SetLastError(e); return r; }
static BOOL WINAPI Hook_CopyFileW(LPCWSTR a, LPCWSTR b, BOOL f) { BOOL r = CopyFileW(a, b, f); DWORD e = GetLastError(); MissingClear(); SetLastError(e); return r; }
static BOOL WINAPI Hook_CreateDirectoryW(LPCWSTR a, LPSECURITY_ATTRIBUTES s) { BOOL r = CreateDirectoryW(a, s); DWORD e = GetLastError(); if (r) MissingClear(); SetLastError(e); return r; }

static BOOL WINAPI Hook_ReadFile(HANDLE h, LPVOID buf, DWORD n, LPDWORD got, LPOVERLAPPED ov) {
    LONGLONG t = Now();
    BOOL r = ReadFile(h, buf, n, got, ov);
    DWORD e = GetLastError();
    StatAdd(ReadKindForThread(), Now() - t, n);
    SetLastError(e);
    return r;
}

// ---------------------------------------------------------------- memory timing
static LPVOID WINAPI Timed_VirtualAlloc(LPVOID a, SIZE_T s, DWORD t, DWORD p) { LoadRenderer(); ScopedStat st(ST_MEMORY); return Hook_VirtualAlloc(a, s, t, p); }
static BOOL WINAPI Timed_VirtualFree(LPVOID a, SIZE_T s, DWORD t) { ScopedStat st(ST_MEMORY); return Hook_VirtualFree(a, s, t); }

// ---------------------------------------------------------------- gamepads
typedef DWORD(WINAPI* PadFn)(DWORD, void*);
static PadFn r_PadGet, r_PadSet;
static volatile LONG g_padMissing[4];
static DWORD WINAPI Hook_PadGet(DWORD i, void* st) {
    if (i < 4 && g_padMissing[i]) return ERROR_DEVICE_NOT_CONNECTED;
    DWORD r = r_PadGet(i, st);
    if (i < 4 && r == ERROR_DEVICE_NOT_CONNECTED) InterlockedExchange(&g_padMissing[i], 1);
    return r;
}
static DWORD WINAPI Hook_PadSet(DWORD i, void* v) {
    if (i < 4 && g_padMissing[i]) return ERROR_DEVICE_NOT_CONNECTED;
    return r_PadSet(i, v);
}
static void ProbePads() {
    unsigned char st[64];
    for (DWORD i = 0; i < 4; i++)
        if (g_padMissing[i] && r_PadGet && r_PadGet(i, st) == ERROR_SUCCESS) InterlockedExchange(&g_padMissing[i], 0);
}

// ---------------------------------------------------------------- affinity
static BOOL WINAPI Hook_SetProcessAffinityMask(HANDLE, DWORD_PTR m) { LogLine("afinidade de processo ignorada: 0x%lx", (unsigned long)m); return TRUE; }
static DWORD_PTR WINAPI Hook_SetThreadAffinityMask(HANDLE, DWORD_PTR) {
    DWORD_PTR p = 1, s = 1;
    GetProcessAffinityMask(GetCurrentProcess(), &p, &s);
    return p ? p : 1;
}

// ---------------------------------------------------------------- imports
static FARPROC WINAPI Hook_GetProcAddress(HMODULE m, LPCSTR name) {
    FARPROC p = GetProcAddress(m, name);
    if (p && (ULONG_PTR)name > 0xFFFF) {
        DWORD e = GetLastError();
        bool device = !strcmp(name, "D3D11CreateDevice"), factory = !strcmp(name, "CreateDXGIFactory");
        if (device || factory) {
            LoadRenderer();
            HMODULE local = device ? g_d3d11 : g_dxgi;
            FARPROC q = local ? GetProcAddress(local, name) : nullptr;
            if (q) p = q;
        }
        if (g_cfg.log || g_cfg.fastEvents) p = WrapD3DExport(name, p);
        SetLastError(e);
    }
    return p;
}

static void* PatchImport(const char* dll, const char* name, WORD ordinal, void* hook) {
    char* base = (char*)GetModuleHandleW(nullptr);
    auto nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return nullptr;
    for (auto d = (IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress); d->Name; d++) {
        if (_stricmp(base + d->Name, dll) || !d->OriginalFirstThunk) continue;
        auto n = (IMAGE_THUNK_DATA*)(base + d->OriginalFirstThunk);
        auto f = (IMAGE_THUNK_DATA*)(base + d->FirstThunk);
        for (; n->u1.AddressOfData; n++, f++) {
            bool byOrd = IMAGE_SNAP_BY_ORDINAL(n->u1.Ordinal);
            bool hit = byOrd ? (ordinal && IMAGE_ORDINAL(n->u1.Ordinal) == ordinal)
                             : (name && !strcmp(((IMAGE_IMPORT_BY_NAME*)(base + n->u1.AddressOfData))->Name, name));
            if (!hit) continue;
            DWORD old;
            if (!VirtualProtect(&f->u1.Function, sizeof(void*), PAGE_READWRITE, &old)) return nullptr;
            void* real = InterlockedExchangePointer((void**)&f->u1.Function, hook);
            VirtualProtect(&f->u1.Function, sizeof(void*), old, &old);
            return real;
        }
    }
    LogLine("importacao nao encontrada: %s!%s", dll, name ? name : "?");
    return nullptr;
}

// ---------------------------------------------------------------- prefetch
struct FileItem { std::wstring path; ULONGLONG size; int rank; };

static ULONGLONG ReadIntoCache(const std::wstring& path, void* buf, DWORD chunk, ULONGLONG budget) {
    typedef BOOL(WINAPI * SetInfoFn)(HANDLE, int, LPVOID, DWORD);
    static auto setInfo = (SetInfoFn)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetFileInformationByHandle");
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return 0;
    alignas(8) int low[2] = {1, 0};    // IoPriorityHintLow, so the game's own reads go first
    if (setInfo) setInfo(h, 12 /* FileIoPriorityHintInfo */, low, sizeof(int));
    ULONGLONG done = 0;
    DWORD got;
    while (!g_stopping && done < budget && ReadFile(h, buf, chunk, &got, nullptr) && got) done += got;
    CloseHandle(h);
    return done;
}

// The compiled shaders are read from disk when the game first uses them. After
// Windows restarts those reads are slow enough to notice.
static void PrefetchShaderCaches(void* buf, DWORD chunk) {
    const wchar_t* dirs[] = {L"%LOCALAPPDATA%\\dxvk\\", L"%LOCALAPPDATA%\\NVIDIA\\GLCache\\", L"%USERPROFILE%\\AppData\\LocalLow\\NVIDIA\\DXCache\\", L"%LOCALAPPDATA%\\NVIDIA\\DXCache\\",
                             L"%LOCALAPPDATA%\\AMD\\VkCache\\", L"%USERPROFILE%\\AppData\\LocalLow\\Intel\\ShaderCache\\"};
    ULONGLONG done = 0, budget = 2048ull << 20;
    LONGLONG t = Now();
    unsigned count = 0;
    std::vector<std::wstring> todo;
    for (auto d : dirs) {
        wchar_t p[MAX_PATH];
        DWORD n = ExpandEnvironmentStringsW(d, p, MAX_PATH);
        if (n && n <= MAX_PATH) todo.push_back(p);
    }
    for (size_t i = 0; i < todo.size() && i < 200 && !g_stopping; i++) {
        std::wstring dir = todo[i];
        WIN32_FIND_DATAW fd;
        HANDLE f = FindFirstFileW((dir + L"*").c_str(), &fd);
        if (f == INVALID_HANDLE_VALUE) continue;
        do {
            if (fd.cFileName[0] == L'.' || (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { todo.push_back(dir + fd.cFileName + L"\\"); continue; }
            ULONGLONG n = done < budget ? ReadIntoCache(dir + fd.cFileName, buf, chunk, budget - done) : 0;
            done += n;
            count += n != 0;
        } while (!g_stopping && done < budget && FindNextFileW(f, &fd));
        FindClose(f);
    }
    LARGE_INTEGER fr; QueryPerformanceFrequency(&fr);
    LogLine("shaders prontos na RAM: %u arquivos, %u MB em %.1fs", count, (unsigned)(done >> 20), (double)(Now() - t) / fr.QuadPart);
}

static int Rank(const wchar_t* n) {
    size_t l = wcslen(n);
    if (l < 5) return -1;
    if (!_wcsicmp(n + l - 4, L".tfc")) return 2;
    if (_wcsicmp(n + l - 4, L".upk") && _wcsicmp(n + l - 4, L".bin")) return -1;
    if (!_wcsnicmp(n, L"RefShaderCache", 14) || !_wcsnicmp(n, L"Global", 6)) {
        bool sm5 = wcsstr(n, L"SM5") != nullptr, sm3 = wcsstr(n, L"SM3") != nullptr;
        return (g_cfg.dx11 ? sm3 : sm5) ? -1 : 0;
    }
    return !_wcsnicmp(n, L"OW_", 3) ? 1 : 3;
}

static DWORD WINAPI PrefetchThread(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
    std::wstring dir = g_dir + L"..\\..\\BmGame\\CookedPCConsole\\";
    std::vector<FileItem> files;
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW((dir + L"*").c_str(), &fd);
    if (f == INVALID_HANDLE_VALUE) { LogLine("leitura antecipada: pasta nao encontrada"); return 0; }
    do {
        int r = fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ? -1 : Rank(fd.cFileName);
        if (r >= 0) files.push_back({dir + fd.cFileName, ((ULONGLONG)fd.nFileSizeHigh << 32) | fd.nFileSizeLow, r});
    } while (FindNextFileW(f, &fd));
    FindClose(f);
    std::stable_sort(files.begin(), files.end(), [](const FileItem& a, const FileItem& b) { return a.rank < b.rank; });

    MEMORYSTATUSEX ms;
    ms.dwLength = sizeof(ms);
    GlobalMemoryStatusEx(&ms);
    ULONGLONG budget = std::min<ULONGLONG>((ULONGLONG)g_cfg.prefetchMaxMB << 20, ms.ullAvailPhys / 2), done = 0;
    const DWORD chunk = 1 << 20;
    void* buf = VirtualAlloc(nullptr, chunk, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!buf) return 0;
    PrefetchShaderCaches(buf, chunk);

    LONGLONG t = Now();
    unsigned count = 0;
    for (auto& it : files) {
        if (g_stopping || done >= budget) break;
        ULONGLONG n = ReadIntoCache(it.path, buf, chunk, budget - done);
        done += n;
        count += n != 0;
    }
    VirtualFree(buf, 0, MEM_RELEASE);
    LARGE_INTEGER fr; QueryPerformanceFrequency(&fr);
    LogLine("leitura antecipada: %u de %u arquivos, %u MB em %.1fs", count, (unsigned)files.size(), (unsigned)(done >> 20), (double)(Now() - t) / fr.QuadPart);
    return 0;
}

// ---------------------------------------------------------------- frames
// The game looks at its message queue at the start of every frame.
static BOOL WINAPI Hook_PeekMessageW(MSG* m, HWND w, UINT lo, UINT hi, UINT remove) {
    if (!IsMainThread()) return PeekMessageW(m, w, lo, hi, remove);
    void* const* stack = (void* const*)__builtin_frame_address(0) + 1;   // where the return address is
    const QueueLook look = LimiterLook(stack[0], stack);
    if (LimiterFrame(look)) {
        // The main thread loads PhysX, so here that is finished.
        if (g_cfg.physxFix) PhysXIdsPoll();
        LoadSliceFrame();
        ObjectsFrame();
        // Waiting first lets this frame see the input that arrives meanwhile.
        LimiterWait();
    } else if (LimiterSkip(look)) {
        return FALSE;
    }
    BOOL r = PeekMessageW(m, w, lo, hi, remove);
    DWORD e = GetLastError();
    LimiterResult(look, r != 0);
    SetLastError(e);
    return r;
}

// ---------------------------------------------------------------- worker
static void CheckAddressSpace() {
    MEMORY_BASIC_INFORMATION mi;
    SIZE_T freeTotal = 0, largest = 0;
    SYSTEM_INFO si; GetSystemInfo(&si);
    for (char* p = nullptr; p < (char*)si.lpMaximumApplicationAddress && VirtualQuery(p, &mi, sizeof(mi));) {
        if (mi.State == MEM_FREE) { freeTotal += mi.RegionSize; if (mi.RegionSize > largest) largest = mi.RegionSize; }
        char* next = (char*)mi.BaseAddress + mi.RegionSize;
        if (next <= p) break;
        p = next;
    }
    static SIZE_T lastLogged;
    if (!lastLogged || (lastLogged > freeTotal ? lastLogged - freeTotal : freeTotal - lastLogged) > (100u << 20)) {
        LogLine("memoria do processo: %u MB livres, maior bloco %u MB", (unsigned)(freeTotal >> 20), (unsigned)(largest >> 20));
        lastLogged = freeTotal;
    }
    if (freeTotal < (400u << 20)) { MemCacheFlush(true); }
}

// The main thread signals the render thread many times per frame. When that
// stops for a few seconds, the log gets samples of what it is doing instead.
static void CheckMainThread() {
    static LONG last; static int still, reports;
    LONG n = MainSignals();
    still = n && n == last ? still + 1 : 0;
    last = n;
    if (still == 4 && reports < 3) {
        reports++;
        LogLine("thread principal sem avancar ha 4 segundos");
        SamplerStuck();
    }
}

static DWORD WINAPI WorkerThread(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    for (unsigned n = 0; WaitForSingleObject(g_stop, 1000) == WAIT_TIMEOUT; n++) {
        if (n % 2 == 0 && g_cfg.gamepadFix) ProbePads();
        if (n % 30 == 5) CheckAddressSpace();
        if (g_cfg.log) {
            CheckMainThread();
            SamplerReport();
            static LONG slow;
            SamplerSecond(slow != LimiterSlowSeconds());
            slow = LimiterSlowSeconds();
            if (n % 60 == 59) SamplerProfileReport();
            if (n % 20 == 19) OpenReport();
        }
        LimiterPoll();
        if (n == 40 && g_cfg.codeStudy) SaveCodeForStudy(g_dir + kHelperDir + L"trechos.bin");
        StatsWorkerTick();
    }
    return 0;
}

// Windows 11 ignores timer requests of throttled processes, which makes the
// game's frame limiter uneven.
static void DisableTimerThrottling() {
    struct { ULONG version, control, state; } s = {1, 0x1 | 0x4, 0};
    typedef BOOL(WINAPI * Fn)(HANDLE, int, LPVOID, DWORD);
    auto f = (Fn)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessInformation");
    if (f) f(GetCurrentProcess(), 4 /* ProcessPowerThrottling */, &s, sizeof(s));
}

static void Start(HMODULE self) {
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(self, p, MAX_PATH);
    g_dir = p; g_dir.resize(g_dir.find_last_of(L'\\') + 1);
    GetTempPathW(MAX_PATH, p);
    g_tempDir = p; if (!g_tempDir.empty() && g_tempDir.back() == L'\\') g_tempDir.pop_back();

    std::wstring ini = g_dir + L"ArkhamSmooth.ini";
    std::string text;
    if (!ReadAll(ini.c_str(), text)) {
        text = kDefaultIni;
        HANDLE h = CreateFileW(ini.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
        DWORD w;
        if (h != INVALID_HANDLE_VALUE) { WriteFile(h, text.data(), (DWORD)text.size(), &w, nullptr); CloseHandle(h); }
    }
    TextForm form;
    DecodeText(text, form);
    g_cfg = ParseConfig(text);
    // In a folder that only the administrator can change, the log goes to the state folder.
    std::wstring logDir = StateDir(g_dir) == g_dir + kHelperDir ? g_dir : StateDir(g_dir);
    StatsInit(logDir + L"ArkhamSmooth.log", GetCurrentThreadId(), g_cfg.log);
    LogLine("ArkhamSmooth 1.6.24 DX11=%d FpsCap=%u FastEvents=%d VSync=%d GcThreads=%u PhysXFix=%d LoadSliceUs=%u ObjectDistance=%u Prefetch=%d MemoryCache=%dMB", g_cfg.dx11, g_cfg.fpsCap, g_cfg.fastEvents, g_cfg.vsync, g_cfg.gcThreads, g_cfg.physxFix, g_cfg.loadSliceUs, g_cfg.objectDistance, g_cfg.prefetch, g_cfg.memoryCache ? g_cfg.memoryCacheMB : 0);

    if (OnWine()) LogLine("sistema: Wine ou Proton");

    const char k32[] = "KERNEL32.dll";
    PatchImport(k32, "CreateFileW", 0, (void*)&Hook_CreateFileW);
    PatchImport(k32, "GetFileAttributesW", 0, (void*)&Hook_GetFileAttributesW);
    PatchImport(k32, "MoveFileW", 0, (void*)&Hook_MoveFileW);
    PatchImport(k32, "CopyFileW", 0, (void*)&Hook_CopyFileW);
    PatchImport(k32, "CreateDirectoryW", 0, (void*)&Hook_CreateDirectoryW);
    if (g_cfg.log) PatchImport(k32, "ReadFile", 0, (void*)&Hook_ReadFile);
    if (g_cfg.log || g_cfg.dx11 || g_cfg.fastEvents) PatchImport(k32, "GetProcAddress", 0, (void*)&Hook_GetProcAddress);
    PatchImport("d3d9.dll", "Direct3DCreate9", 0, (void*)&Hook_Direct3DCreate9);
    if (g_cfg.memoryCache) MemCacheInit((size_t)g_cfg.memoryCacheMB << 20);
    if (g_cfg.memoryCache || g_cfg.log) {
        PatchImport(k32, "VirtualAlloc", 0, (void*)&Timed_VirtualAlloc);
        PatchImport(k32, "VirtualFree", 0, (void*)&Timed_VirtualFree);
    }
    if (g_cfg.affinityFix) {
        PatchImport(k32, "SetProcessAffinityMask", 0, (void*)&Hook_SetProcessAffinityMask);
        PatchImport(k32, "SetThreadAffinityMask", 0, (void*)&Hook_SetThreadAffinityMask);
    }
    if (g_cfg.gamepadFix) {
        // Resolve the real functions first: the hooks may run as soon as they are in place.
        HMODULE x = GetModuleHandleW(L"XINPUT1_3.dll");
        r_PadGet = x ? (PadFn)(void*)GetProcAddress(x, (LPCSTR)2) : nullptr;
        r_PadSet = x ? (PadFn)(void*)GetProcAddress(x, (LPCSTR)3) : nullptr;
        if (r_PadGet && r_PadSet) {
            PatchImport("XINPUT1_3.dll", nullptr, 2, (void*)&Hook_PadGet);
            PatchImport("XINPUT1_3.dll", nullptr, 3, (void*)&Hook_PadSet);
        } else g_cfg.gamepadFix = false;
    }
    if (g_cfg.fastEvents) {
        FastEventInit();
        // SetEvent goes last: until then every signal still reaches Windows.
        PatchImport(k32, "CloseHandle", 0, (void*)&Fast_CloseHandle);
        PatchImport(k32, "ResetEvent", 0, (void*)&Fast_ResetEvent);
        PatchImport(k32, "PulseEvent", 0, (void*)&Fast_PulseEvent);
        PatchImport(k32, "WaitForMultipleObjectsEx", 0, (void*)&Fast_WaitForMultipleObjectsEx);
        PatchImport(k32, "WaitForSingleObject", 0, (void*)&Fast_WaitForSingleObject);
    }
    // Also counts the signals of the main thread, which shows when it hangs.
    if (g_cfg.fastEvents || g_cfg.log) PatchImport(k32, "SetEvent", 0, (void*)&Fast_SetEvent);
    LimiterInit(g_cfg.fpsCap, g_cfg.vrrMargin);
    PatchImport("USER32.dll", "PeekMessageW", 0, (void*)&Hook_PeekMessageW);
    DisableTimerThrottling();
    LoadSliceInit(g_cfg.loadSliceUs);
    ObjectsInit(g_cfg.objectDistance);
    if (g_cfg.affinityFix) PreferCacheGroup(g_cfg.ownCores);
    if (g_cfg.gcThreads > 1) {
        if (GcThreadsInit(g_cfg.gcThreads)) PatchImport(k32, "InterlockedIncrement", 0, (void*)&Gc_InterlockedIncrement);
    }
    // Under Wine, stopping a thread to look at it costs several calls to another process,
    // and at 60 fps the sampler would do that in every frame.
    if (g_cfg.log && !OnWine()) SamplerStart(GetCurrentThreadId(), g_cfg.codeStudy);
    g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_worker = CreateThread(nullptr, 256 << 10, WorkerThread, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (g_cfg.prefetch) g_prefetch = CreateThread(nullptr, 256 << 10, PrefetchThread, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
}

static bool g_active;
extern "C" BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(self);
        wchar_t p[MAX_PATH];
        DWORD n = GetModuleFileNameW(nullptr, p, MAX_PATH);
        // Only the game itself is patched; any other program gets a plain proxy.
        if (n > 13 && n < MAX_PATH && !_wcsicmp(p + n - 13, L"\\BatmanAC.exe")) { g_active = true; g_exeName = p + n - 12; Start(self); }
    } else if (reason == DLL_PROCESS_DETACH && g_active) {
        InterlockedExchange(&g_stopping, 1);
        if (reserved) StatsFinish();
        else SetEvent(g_stop);
    }
    return TRUE;
}
