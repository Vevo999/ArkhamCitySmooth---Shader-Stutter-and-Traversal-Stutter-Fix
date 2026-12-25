#include "threads.h"
#include "stats.h"
#include <algorithm>
#include <cpuid.h>
#include <cstring>
#include <vector>

namespace {
// SYSTEM_CPU_SET_INFORMATION, which the headers only have for Windows 10.
struct CpuSet {
    DWORD size, type, id;
    WORD group;
    BYTE logical, core, lastLevelCache, numaNode, efficiencyClass, flags;
    DWORD schedulingClass;
    DWORD64 allocationTag;
};

void Name(char* name) {
    unsigned r[12] = {}, top = 0, b, c, d;
    if (__get_cpuid(0x80000000, &top, &b, &c, &d) && top >= 0x80000004)
        for (unsigned i = 0; i < 3; i++) __get_cpuid(0x80000002 + i, &r[i * 4], &r[i * 4 + 1], &r[i * 4 + 2], &r[i * 4 + 3]);
    memcpy(name, r, 48);
    name[48] = 0;
}

DWORD CacheSize(ULONG_PTR mask) {
    DWORD bytes = 0;
    GetLogicalProcessorInformation(nullptr, &bytes);
    std::vector<SYSTEM_LOGICAL_PROCESSOR_INFORMATION> v(bytes / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION) + 1);
    bytes = (DWORD)(v.size() * sizeof(v[0]));
    if (!GetLogicalProcessorInformation(v.data(), &bytes)) return 0;
    DWORD best = 0;
    for (size_t i = 0; i < bytes / sizeof(v[0]); i++)
        if (v[i].Relationship == RelationCache && v[i].Cache.Level == 3 && (v[i].ProcessorMask & mask) && v[i].Cache.Size > best) best = v[i].Cache.Size;
    return best;
}
typedef BOOL(WINAPI* SetThreadFn)(HANDLE, const ULONG*, ULONG);
SetThreadFn g_setThread;
std::vector<ULONG> g_own[OWN_CORES];     // processors of the cores that belong to one thread each

// The threads that every frame waits for get a core each. The rest of the game,
// the driver and the shader compiler share the others, so that they neither push
// these aside nor run on the second half of their cores.
bool SplitCores(const std::vector<const CpuSet*>& cpus, std::vector<ULONG>& rest) {
    struct Core { BYTE core; DWORD rank; bool first; std::vector<ULONG> ids; };
    std::vector<Core> cores;
    for (const CpuSet* c : cpus) {
        size_t i = 0;
        while (i < cores.size() && cores[i].core != c->core) i++;
        if (i == cores.size()) cores.push_back({c->core, c->schedulingClass, false, {}});
        cores[i].rank = std::max(cores[i].rank, c->schedulingClass);
        cores[i].first |= c->logical == 0;   // Windows runs most of its device work here
        cores[i].ids.push_back(c->id);
    }
    if (cores.size() < 6) return false;
    std::stable_sort(cores.begin(), cores.end(), [](const Core& a, const Core& b) {
        return a.first != b.first ? b.first : a.rank > b.rank;
    });
    for (size_t i = 0; i < cores.size(); i++) {
        std::vector<ULONG>& to = i < OWN_CORES ? g_own[i] : rest;
        to.insert(to.end(), cores[i].ids.begin(), cores[i].ids.end());
    }
    return true;
}
}

void GiveOwnCore(HANDLE thread, OwnCore which) {
    if (!g_setThread || g_own[which].empty()) return;
    static const char* const kNames[] = {"principal", "de desenho", "do DXVK"};
    BOOL ok = g_setThread(thread, g_own[which].data(), (ULONG)g_own[which].size());
    LogLine("nucleo proprio para a thread %s%s", kNames[which], ok ? "" : ": recusado pelo Windows");
}

void PreferCacheGroup(bool ownCores) {
    typedef BOOL(WINAPI * GetFn)(void*, ULONG, ULONG*, HANDLE, ULONG);
    typedef BOOL(WINAPI * SetFn)(HANDLE, const ULONG*, ULONG);
    HMODULE k = GetModuleHandleW(L"kernel32.dll");
    auto get = (GetFn)(void*)GetProcAddress(k, "GetSystemCpuSetInformation");
    auto set = (SetFn)(void*)GetProcAddress(k, "SetProcessDefaultCpuSets");
    char name[49]; Name(name);
    alignas(8) static char buffer[64 * 1024];
    ULONG n = 0;
    if (!get || !set || !get(buffer, sizeof(buffer), &n, GetCurrentProcess(), 0)) { LogLine("processador: %s", name); return; }

    struct Group { BYTE cache; DWORD size; std::vector<ULONG> ids; std::vector<const CpuSet*> cpus; };
    std::vector<Group> groups;
    for (ULONG at = 0; at + sizeof(CpuSet) <= n;) {
        auto c = (const CpuSet*)(buffer + at);
        if (!c->size) break;
        at += c->size;
        // A 32-bit process only sees the first 32 processors of its group.
        if (c->type != 0 || c->group != 0 || c->logical >= 32) continue;
        size_t i = 0;
        while (i < groups.size() && groups[i].cache != c->lastLevelCache) i++;
        if (i == groups.size()) groups.push_back({c->lastLevelCache, CacheSize((ULONG_PTR)1 << c->logical), {}, {}});
        groups[i].ids.push_back(c->id);
        groups[i].cpus.push_back(c);
    }
    size_t best = 0;
    for (size_t i = 1; i < groups.size(); i++) if (groups[i].size > groups[best].size) best = i;
    if (groups.empty()) { LogLine("processador: %s", name); return; }
    bool use = groups.size() > 1 && groups[best].ids.size() >= 12;
    std::vector<ULONG> ids = groups[best].ids, rest;
    bool split = ownCores && (use || groups.size() == 1) && SplitCores(groups[best].cpus, rest);
    if (split) ids = rest;
    if (use || split) use = set(GetCurrentProcess(), ids.data(), (ULONG)ids.size());
    LogLine("processador: %s, %u grupos de cache%s", name, (unsigned)groups.size(), use ? "" : ", sem preferencia de nucleos");
    if (!use) return;
    LogLine("nucleos preferidos: grupo %u, %u threads, cache de %lu MB", (unsigned)best, (unsigned)ids.size(), groups[best].size >> 20);
    if (!split) return;
    g_setThread = (SetThreadFn)(void*)GetProcAddress(k, "SetThreadSelectedCpuSets");
    GiveOwnCore(GetCurrentThread(), OWN_MAIN);
}
