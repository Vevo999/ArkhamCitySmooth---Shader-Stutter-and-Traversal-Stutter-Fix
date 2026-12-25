#include "missing.h"
#include "stats.h"
#include <algorithm>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {
SRWLOCK g_lock = SRWLOCK_INIT, g_countLock = SRWLOCK_INIT;
std::unordered_set<std::wstring> g_missing;
struct Uses { unsigned count = 0, failed = 0; };
std::unordered_map<std::wstring, Uses> g_uses;

std::wstring Key(const wchar_t* p) {
    std::wstring k(p);
    for (auto& c : k) c = c == L'/' ? L'\\' : (c < 128 ? (wchar_t)towlower(c) : c);
    return k;
}
}

bool MissingEligible(const wchar_t* path) {
    // Saves and logs can appear at any time, also from Steam Cloud.
    std::wstring k = Key(path);
    return k.find(L"save") == std::wstring::npos && k.find(L"\\logs\\") == std::wstring::npos &&
           k.compare(0, 4, L"\\\\.\\") != 0 && k.compare(0, 9, L"\\\\?\\pipe\\") != 0;
}

bool MissingKnown(const wchar_t* path) {
    std::wstring k = Key(path);
    AcquireSRWLockShared(&g_lock);
    bool r = g_missing.count(k) != 0;
    ReleaseSRWLockShared(&g_lock);
    return r;
}

void MissingAdd(const wchar_t* path) {
    std::wstring k = Key(path);
    AcquireSRWLockExclusive(&g_lock);
    if (g_missing.size() > 20000) g_missing.clear();
    g_missing.insert(std::move(k));
    ReleaseSRWLockExclusive(&g_lock);
}

void MissingClear() {
    AcquireSRWLockExclusive(&g_lock);
    g_missing.clear();
    ReleaseSRWLockExclusive(&g_lock);
}

void OpenCount(const wchar_t* path, bool failed) {
    std::wstring k = Key(path);
    AcquireSRWLockExclusive(&g_countLock);
    if (g_uses.size() < 20000 || g_uses.count(k)) {
        Uses& u = g_uses[std::move(k)];
        u.count++;
        if (failed) u.failed++;
    }
    ReleaseSRWLockExclusive(&g_countLock);
}

void OpenReport() {
    std::unordered_map<std::wstring, Uses> all;
    AcquireSRWLockExclusive(&g_countLock);
    all.swap(g_uses);
    ReleaseSRWLockExclusive(&g_countLock);
    unsigned total = 0, failed = 0;
    std::vector<std::pair<unsigned, const std::wstring*>> top;
    for (auto& e : all) { total += e.second.count; failed += e.second.failed; top.push_back({e.second.count, &e.first}); }
    if (!total) return;
    size_t n = std::min<size_t>(top.size(), 8);
    std::partial_sort(top.begin(), top.begin() + n, top.end(), [](auto& a, auto& b) { return a.first > b.first; });
    LogLine("arquivos: %u aberturas ao disco, %u inexistentes, %u nomes", total, failed, (unsigned)all.size());
    for (size_t i = 0; i < n; i++) LogLine("   %ux (%u inexistente) %ls", top[i].first, all[*top[i].second].failed, top[i].second->c_str());
}
