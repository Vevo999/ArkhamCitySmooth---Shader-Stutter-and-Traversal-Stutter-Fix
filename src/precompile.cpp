#include "precompile.h"
#include <cstdio>
#include <cstdlib>
#include <set>

std::string FileStamp(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a)) return "0";
    char b[80];
    snprintf(b, sizeof(b), "%lx%08lx.%lx%08lx", a.nFileSizeHigh, a.nFileSizeLow, a.ftLastWriteTime.dwHighDateTime, a.ftLastWriteTime.dwLowDateTime);
    return b;
}

ULONGLONG FileBytes(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a)) return 0;
    return (ULONGLONG)a.nFileSizeHigh << 32 | a.nFileSizeLow;
}

// A new video driver discards its shader cache, so its version is part of the key.
std::string DriverVersions() {
    const wchar_t cls[] = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}";
    std::set<std::string> v;
    for (int i = 0; i < 32; i++) {
        wchar_t sub[160], val[64];
        swprintf(sub, 160, L"%ls\\%04d", cls, i);
        HKEY k;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, sub, 0, KEY_READ, &k)) continue;
        DWORD n = sizeof(val) - sizeof(wchar_t), type = 0;
        ZeroMemory(val, sizeof(val));
        if (!RegQueryValueExW(k, L"DriverVersion", nullptr, &type, (BYTE*)val, &n) && type == REG_SZ) {
            std::string s;
            for (wchar_t* p = val; *p; p++) s += *p > 32 && *p < 127 ? (char)*p : '_';
            v.insert(s);
        }
        RegCloseKey(k);
    }
    std::string r;
    for (auto& s : v) r += s + ",";
    return r;
}

bool OnWine() {
    static const bool wine = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr;
    return wine;
}

// Wine and Proton report a fixed driver version in the registry, so on Linux the
// video driver is asked. Each build of a driver has its own cache identifier.
static std::string LinuxDrivers() {
    typedef int(WINAPI * CreateFn)(const void*, const void*, void**);
    typedef int(WINAPI * ListFn)(void*, UINT32*, void**);
    typedef void(WINAPI * PropertiesFn)(void*, void*);
    typedef void(WINAPI * DestroyFn)(void*, const void*);
    struct { int type; const void* next; UINT32 flags; const void* app; UINT32 layers; const void* const* layerNames; UINT32 extensions; const void* const* extensionNames; }
        info = {1 /* VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO */, nullptr, 0, nullptr, 0, nullptr, 0, nullptr};
    std::set<std::string> found;
    HMODULE m = LoadLibraryW(L"vulkan-1.dll");
    if (!m) return "vk?";
    auto create = (CreateFn)(void*)GetProcAddress(m, "vkCreateInstance");
    auto list = (ListFn)(void*)GetProcAddress(m, "vkEnumeratePhysicalDevices");
    auto properties = (PropertiesFn)(void*)GetProcAddress(m, "vkGetPhysicalDeviceProperties");
    auto destroy = (DestroyFn)(void*)GetProcAddress(m, "vkDestroyInstance");
    void* instance = nullptr;
    if (create && list && properties && destroy && create(&info, nullptr, &instance) == 0) {
        void* gpu[16];
        UINT32 n = 16;
        if (list(instance, &n, gpu) >= 0) {
            for (UINT32 i = 0; i < n; i++) {
                alignas(8) BYTE p[4096] = {};           // VkPhysicalDeviceProperties, 824 bytes
                properties(gpu[i], p);
                char id[33];
                for (int k = 0; k < 16; k++) snprintf(id + 2 * k, 3, "%02x", p[276 + k]);   // pipelineCacheUUID
                found.insert(id);
            }
        }
        destroy(instance, nullptr);
    }
    FreeLibrary(m);
    std::string r = "vk";
    for (auto& s : found) r += "," + s;
    return r;
}

// The DXVK version is not part of the key: a new one discards its cache file,
// which CurrentPrecompileState notices by the size.
std::string PrecompileKey(const std::wstring& dir) {
    std::wstring cooked = dir + L"..\\..\\BmGame\\CookedPCConsole\\";
    return "2|" + FileStamp(cooked + L"RefShaderCache-PC-D3D-SM5.upk") + "|" + FileStamp(cooked + L"GlobalShaderCache-PC-D3D-SM5.bin")
         + "|" + (OnWine() ? LinuxDrivers() : DriverVersions());
}

static bool CanWrite(const std::wstring& dir) {
    HANDLE h = CreateFileW((dir + L"write.tmp").c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
}

std::wstring StateDir(const std::wstring& gameDir) {
    static std::wstring known;
    if (!known.empty()) return known;
    wchar_t p[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(kStateDirVariable, p, MAX_PATH);
    if (n && n < MAX_PATH) return known = p;
    std::wstring dir = gameDir + kHelperDir;
    if (GetFileAttributesW(dir.c_str()) == INVALID_FILE_ATTRIBUTES) CreateDirectoryW(dir.c_str(), nullptr);
    if (!CanWrite(dir)) {
        n = GetEnvironmentVariableW(L"LOCALAPPDATA", p, MAX_PATH);
        std::wstring own = n && n < MAX_PATH ? std::wstring(p) + L"\\ArkhamSmooth\\" : std::wstring();
        if (!own.empty()) CreateDirectoryW(own.c_str(), nullptr);
        if (!own.empty() && CanWrite(own)) dir = own;
    }
    SetEnvironmentVariableW(kStateDirVariable, dir.c_str());
    return known = dir;
}

static std::wstring StatePath(const std::wstring& dir) { return StateDir(dir) + L"precompile.txt"; }

PrecompileState LoadPrecompileState(const std::wstring& dir) {
    PrecompileState s;
    HANDLE h = CreateFileW(StatePath(dir).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return s;
    char b[4096]; DWORD n = 0;
    if (!ReadFile(h, b, sizeof(b) - 1, &n, nullptr)) n = 0;
    CloseHandle(h);
    b[n] = 0;
    std::string t = b;
    for (size_t p = 0; p < t.size();) {
        size_t e = t.find("\r\n", p); if (e == std::string::npos) break;
        std::string l = t.substr(p, e - p); p = e + 2;
        size_t q = l.find('='); if (q == std::string::npos) continue;
        std::string k = l.substr(0, q), v = l.substr(q + 1);
        if (k == "key") s.key = v;
        else if (k == "next") s.next = strtoul(v.c_str(), nullptr, 10);
        else if (k == "total") s.total = strtoul(v.c_str(), nullptr, 10);
        else if (k == "failures") s.failures = strtoul(v.c_str(), nullptr, 10);
        else if (k == "cache") s.cacheBytes = strtoull(v.c_str(), nullptr, 10);
    }
    return s;
}

void SavePrecompileState(const std::wstring& dir, const PrecompileState& s) {
    char n[200];
    snprintf(n, sizeof(n), "next=%u\r\ntotal=%u\r\nfailures=%u\r\ncache=%llu\r\n", s.next, s.total, s.failures, s.cacheBytes);
    std::string t = "key=" + s.key + "\r\n" + n;
    std::wstring path = StatePath(dir), tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD w = 0;
    bool ok = WriteFile(h, t.data(), (DWORD)t.size(), &w, nullptr) && w == t.size();
    CloseHandle(h);
    if (ok) MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
}

std::wstring DxvkCachePath(const std::wstring& exeName, const wchar_t* ext) {
    wchar_t p[MAX_PATH];
    std::wstring dir;
    DWORD n = GetEnvironmentVariableW(L"DXVK_SHADER_CACHE_PATH", p, MAX_PATH);
    if (n && n < MAX_PATH) dir = p;
    else {
        n = GetEnvironmentVariableW(L"LOCALAPPDATA", p, MAX_PATH);
        if (!n || n >= MAX_PATH) return std::wstring();
        dir = std::wstring(p) + L"\\dxvk";
    }
    ULONGLONG h = 0xcbf29ce484222325ull;
    for (wchar_t c : L"\\" + exeName) h = (h ^ (BYTE)c) * 0x100000001b3ull;
    wchar_t name[48];
    swprintf(name, 48, L"\\%08lx%08lx.dxvk.%ls", (unsigned long)(h >> 32), (unsigned long)h, ext);
    return dir + name;
}

PrecompileState CurrentPrecompileState(const std::wstring& dir, const std::wstring& exeName) {
    PrecompileState s = LoadPrecompileState(dir);
    std::string key = PrecompileKey(dir);
    if (s.key != key) { s = PrecompileState(); s.key = key; }
    // DXVK discards its whole cache when the file is damaged, e.g. by a crash.
    if (FileBytes(DxvkCachePath(exeName, L"bin")) < s.cacheBytes) { s.next = 0; s.cacheBytes = 0; }
    return s;
}
