#pragma once
#include <windows.h>
#include <string>

// State shared by dinput8.dll and the precompiler. The precompiler writes it to
// ArkhamSmooth\precompile.txt next to the game's exe.
struct PrecompileState {
    std::string key;            // shader files and video driver versions
    unsigned next = 0;          // items before this one are done
    unsigned total = 0;         // 0 until the shader files were read once
    unsigned failures = 0;      // runs that ended with an error
    ULONGLONG cacheBytes = 0;   // size of DXVK's cache file when next was saved
};

const wchar_t kHelperDir[] = L"ArkhamSmooth\\";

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
