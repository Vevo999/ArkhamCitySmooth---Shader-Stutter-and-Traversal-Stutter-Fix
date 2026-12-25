#pragma once
#include <windows.h>
// Observe-only wrappers: they time resource creation and frames for the log.
FARPROC WrapD3DExport(const char* name, FARPROC real);
void* WINAPI Hook_Direct3DCreate9(UINT sdk);
