#pragma once
#include <windows.h>
#include <string>

// State shared by dinput8.dll and the precompiler. The precompiler writes it to
// precompile.txt in StateDir.
struct PrecompileState {
    std::string key;            // shader files and video driver versions
    unsigned next = 0;          // items before this one are done
    unsigned total = 0;         // 0 until the shader files were read once
    unsigned failures = 0;      // runs that ended with an error
    ULONGLONG cacheBytes = 0;   // size of DXVK's cache file when next was saved
};

const wchar_t kHelperDir[] = L"ArkhamSmooth\\";

// Where the state and the logs go: the folder above, or %LOCALAPPDATA%\ArkhamSmooth when
// this user cannot write there (Program Files, for example). Ends with a backslash. The DLL
// hands its choice to the helper in this environment variable, so that both use the same.
const wchar_t kStateDirVariable[] = L"ARKHAMSMOOTH_STATE";
std::wstring StateDir(const std::wstring& gameDir);

// The helper with --probe or --probe-windows tries to create a DirectX 11 device, with
// the DXVK files next to the game or with those of Windows. It ends with kProbeOk plus the
// MB of video memory, at most 0xFFFF. Helpers without the marker do not know --probe.
const DWORD kProbeOk = 0x41530000, kProbeNoDevice = 43;
#define PROBE_MARKER "ArkhamSmooth probe 1"
std::string FileStamp(const std::wstring& path);
std::string DriverVersions();

bool OnWine();   // Linux, through Wine or Proton
std::string PrecompileKey(const std::wstring& gameDir);
PrecompileState LoadPrecompileState(const std::wstring& gameDir);
void SavePrecompileState(const std::wstring& gameDir, const PrecompileState& s);

// DXVK names its cache after "\<exe file name>", so the precompiler must have
// the game's exact file name. ext is L"bin" or L"lut".
std::wstring DxvkCachePath(const std::wstring& exeName, const wchar_t* ext);
ULONGLONG FileBytes(const std::wstring& path);

// Returns the state to continue from (next is 0 when the cache was lost).
PrecompileState CurrentPrecompileState(const std::wstring& gameDir, const std::wstring& exeName);
inline bool PrecompileDone(const PrecompileState& s) { return s.total && s.next >= s.total; }
