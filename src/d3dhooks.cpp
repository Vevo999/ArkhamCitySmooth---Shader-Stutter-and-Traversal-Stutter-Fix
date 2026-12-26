#define COBJMACROS
#include "d3dhooks.h"
#include "config.h"
#include "limiter.h"
#include "stats.h"
#include <d3d11.h>
#include <d3d9.h>
#include <dxgi.h>

namespace {
template <class T> bool PatchSlot(void* obj, int slot, T hook, T* real) {
    void** vt = *(void***)obj;
    // Hook each slot once: an overlay may chain on top of this hook, and hooking
    // again would make the two call each other forever.
    if (*real) return true;
    DWORD old;
    if (!VirtualProtect(&vt[slot], sizeof(void*), PAGE_READWRITE, &old)) return false;
    *real = (T)vt[slot];
    InterlockedExchangePointer(&vt[slot], (void*)hook);
    VirtualProtect(&vt[slot], sizeof(void*), old, &old);
    return true;
}

typedef HRESULT(WINAPI* PresentFn)(void*, UINT, UINT);
PresentFn r_Present;
HRESULT WINAPI H_Present(void* t, UINT s, UINT f) {
    if (f & DXGI_PRESENT_TEST) return r_Present(t, s, f);
    if (!g_cfg.vsync) s = 0;
    LimiterPresent(s != 0);
    LONGLONG a = Now(); HRESULT h = r_Present(t, s, f); StatsPresent(a, Now()); return h;
}

typedef HRESULT(WINAPI* CreateSwapChainFn)(void*, IUnknown*, DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**);
CreateSwapChainFn r_CreateSwapChain;
HRESULT WINAPI H_CreateSwapChain(void* t, IUnknown* d, DXGI_SWAP_CHAIN_DESC* desc, IDXGISwapChain** o) {
    HRESULT h = r_CreateSwapChain(t, d, desc, o);
    if (FAILED(h)) LogLine("DX11: falha ao criar a imagem, resultado=0x%08lx", h);
    if (SUCCEEDED(h) && o && *o) {
        PatchSlot(*o, 8, &H_Present, &r_Present);
        if (desc) LimiterWindow(desc->OutputWindow);
        if (desc) LogLine("DX11: imagem %ux%u MSAA=%u janela=%d", desc->BufferDesc.Width, desc->BufferDesc.Height, desc->SampleDesc.Count, desc->Windowed);
    }
    return h;
}

typedef HRESULT(WINAPI* CreateFactoryFn)(REFIID, void**);
CreateFactoryFn r_CreateFactory;
HRESULT WINAPI H_CreateFactory(REFIID id, void** o) {
    HRESULT h = r_CreateFactory(id, o);
    if (SUCCEEDED(h) && o && *o) PatchSlot(*o, 10, &H_CreateSwapChain, &r_CreateSwapChain);
    return h;
}

typedef HRESULT(WINAPI* CreateResFn)(void*, const void*, const D3D11_SUBRESOURCE_DATA*, void**);
CreateResFn r_Buffer, r_Tex2D;
HRESULT WINAPI H_Buffer(void* t, const void* d, const D3D11_SUBRESOURCE_DATA* i, void** o) { ScopedStat s(ST_BUFFER); return r_Buffer(t, d, i, o); }
HRESULT WINAPI H_Tex2D(void* t, const void* d, const D3D11_SUBRESOURCE_DATA* i, void** o) { ScopedStat s(ST_TEXTURE); return r_Tex2D(t, d, i, o); }

// A shader that DXVK already has in its cache takes about 0.02 ms to create and
// a new one over 1 ms, so slow ones are those the precompiler missed.
struct ShaderStat {
    LONGLONG t = Now();
    ~ShaderStat() { LONGLONG d = Now() - t; StatAdd(ST_SHADER, d); StatsShader(d); }
};
typedef HRESULT(WINAPI* ShaderFn)(void*, const void*, SIZE_T, void*, void**);
ShaderFn r_VS, r_PS, r_HS, r_DS;
HRESULT WINAPI H_VS(void* t, const void* c, SIZE_T n, void* l, void** o) { ShaderStat s; return r_VS(t, c, n, l, o); }
HRESULT WINAPI H_PS(void* t, const void* c, SIZE_T n, void* l, void** o) { ShaderStat s; return r_PS(t, c, n, l, o); }
HRESULT WINAPI H_HS(void* t, const void* c, SIZE_T n, void* l, void** o) { ShaderStat s; return r_HS(t, c, n, l, o); }
HRESULT WINAPI H_DS(void* t, const void* c, SIZE_T n, void* l, void** o) { ShaderStat s; return r_DS(t, c, n, l, o); }

typedef HRESULT(WINAPI* CreateDevice11Fn)(IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL*, UINT, UINT, ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);
CreateDevice11Fn r_CreateDevice11;
HRESULT WINAPI H_CreateDevice11(IDXGIAdapter* a, D3D_DRIVER_TYPE t, HMODULE m, UINT f, const D3D_FEATURE_LEVEL* l, UINT n, UINT v, ID3D11Device** d, D3D_FEATURE_LEVEL* fl, ID3D11DeviceContext** c) {
    HRESULT h = r_CreateDevice11(a, t, m, f, l, n, v, d, fl, c);
    LogLine("DX11: criar dispositivo flags=0x%x resultado=0x%08lx", f, h);
    if (SUCCEEDED(h) && d && *d) {
        PatchSlot(*d, 3, &H_Buffer, &r_Buffer);
        PatchSlot(*d, 5, &H_Tex2D, &r_Tex2D);
        PatchSlot(*d, 12, &H_VS, &r_VS);
        PatchSlot(*d, 15, &H_PS, &r_PS);
        PatchSlot(*d, 16, &H_HS, &r_HS);
        PatchSlot(*d, 17, &H_DS, &r_DS);
    }
    return h;
}

typedef HRESULT(WINAPI* Present9Fn)(void*, const RECT*, const RECT*, HWND, const RGNDATA*);
Present9Fn r_Present9;
bool g_synced9;
HRESULT WINAPI H_Present9(void* t, const RECT* a, const RECT* b, HWND w, const RGNDATA* r) {
    LimiterPresent(g_synced9);
    LONGLONG s = Now(); HRESULT h = r_Present9(t, a, b, w, r); StatsPresent(s, Now()); return h;
}
typedef HRESULT(WINAPI* Tex9Fn)(void*, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, void**, HANDLE*);
Tex9Fn r_Tex9;
HRESULT WINAPI H_Tex9(void* t, UINT w, UINT h, UINT l, DWORD u, D3DFORMAT f, D3DPOOL p, void** o, HANDLE* s) { ScopedStat st(ST_TEXTURE); return r_Tex9(t, w, h, l, u, f, p, o, s); }
typedef HRESULT(WINAPI* Shader9Fn)(void*, const DWORD*, void**);
Shader9Fn r_VS9, r_PS9;
HRESULT WINAPI H_VS9(void* t, const DWORD* c, void** o) { ScopedStat s(ST_SHADER); return r_VS9(t, c, o); }
HRESULT WINAPI H_PS9(void* t, const DWORD* c, void** o) { ScopedStat s(ST_SHADER); return r_PS9(t, c, o); }
typedef HRESULT(WINAPI* CreateDevice9Fn)(void*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*, IDirect3DDevice9**);
CreateDevice9Fn r_CreateDevice9;
HRESULT WINAPI H_CreateDevice9(void* t, UINT a, D3DDEVTYPE ty, HWND w, DWORD f, D3DPRESENT_PARAMETERS* p, IDirect3DDevice9** o) {
    if (p && !g_cfg.vsync) p->PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    g_synced9 = p && p->PresentationInterval != D3DPRESENT_INTERVAL_IMMEDIATE;
    HRESULT h = r_CreateDevice9(t, a, ty, w, f, p, o);
    LimiterWindow(p && p->hDeviceWindow ? p->hDeviceWindow : w);
    LogLine("DX9: criar dispositivo resultado=0x%08lx", h);
    if (SUCCEEDED(h) && o && *o) {
        PatchSlot(*o, 17, &H_Present9, &r_Present9);
        PatchSlot(*o, 23, &H_Tex9, &r_Tex9);
        PatchSlot(*o, 91, &H_VS9, &r_VS9);
        PatchSlot(*o, 106, &H_PS9, &r_PS9);
    }
    return h;
}
}

FARPROC WrapD3DExport(const char* name, FARPROC real) {
    if (!real) return real;
    if (!lstrcmpA(name, "D3D11CreateDevice")) { r_CreateDevice11 = (CreateDevice11Fn)(void*)real; return (FARPROC)(void*)&H_CreateDevice11; }
    if (!lstrcmpA(name, "CreateDXGIFactory")) { r_CreateFactory = (CreateFactoryFn)(void*)real; return (FARPROC)(void*)&H_CreateFactory; }
    return real;
}

static HMODULE g_d3d9;
void UseDirect3D9(HMODULE m) { g_d3d9 = m; }

void* WINAPI Hook_Direct3DCreate9(UINT sdk) {
    BeforeDirect3D9();
    typedef void*(WINAPI * Fn)(UINT);
    static Fn real = (Fn)(void*)GetProcAddress(g_d3d9 ? g_d3d9 : GetModuleHandleW(L"d3d9.dll"), "Direct3DCreate9");
    void* o = real ? real(sdk) : nullptr;
    if (o && g_cfg.log) PatchSlot(o, 16, &H_CreateDevice9, &r_CreateDevice9);
    return o;
}
