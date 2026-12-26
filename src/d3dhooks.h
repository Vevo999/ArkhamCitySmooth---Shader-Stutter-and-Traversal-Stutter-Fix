#pragma once
#include <windows.h>
// Observe-only wrappers: they time resource creation and frames for the log.
FARPROC WrapD3DExport(const char* name, FARPROC real);
void* WINAPI Hook_Direct3DCreate9(UINT sdk);
// The d3d9.dll to use in place of the one that the game loaded, which may be DXVK.
void UseDirect3D9(HMODULE m);
void BeforeDirect3D9();                  // in main.cpp: picks the renderer if that has not happened yet
