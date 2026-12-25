#include "memcache.h"
#include <cstring>
#include <map>
#include <vector>

namespace {
const size_t kMinBlock = 64 * 1024, kMaxBlock = 8 * 1024 * 1024, kMaxEntries = 512;
struct Block { char* p; size_t size; };
SRWLOCK g_lock = SRWLOCK_INIT;
std::map<char*, size_t>* g_live;     // blocks handed to the game, eligible for reuse
std::vector<Block>* g_free;          // oldest first
size_t g_budget, g_cached;
volatile LONG g_hits;
bool g_enabled;

size_t PageRound(size_t n) { return (n + 4095) & ~(size_t)4095; }

// The game changed part of a block (decommit or new protection), so the block
// can no longer be treated as plain read/write memory.
void Untrack(char* addr) {
    auto it = g_live->upper_bound(addr);
    if (it == g_live->begin()) return;
    --it;
    if (addr < it->first + it->second) g_live->erase(it);
}
}

void MemCacheInit(size_t budget) {
    g_live = new std::map<char*, size_t>;
    g_free = new std::vector<Block>;
    g_budget = budget;
    g_enabled = budget != 0;
}

void MemCacheFlush(bool disable) {
    std::vector<Block> drop;
    AcquireSRWLockExclusive(&g_lock);
    if (g_free) drop.swap(*g_free);
    g_cached = 0;
    if (disable) g_enabled = false;
    ReleaseSRWLockExclusive(&g_lock);
    for (auto& b : drop) VirtualFree(b.p, 0, MEM_RELEASE);
}

size_t MemCacheHits() { return (size_t)g_hits; }

LPVOID WINAPI Hook_VirtualAlloc(LPVOID addr, SIZE_T size, DWORD type, DWORD protect) {
    DWORD base = type & ~(DWORD)MEM_TOP_DOWN;
    size_t want = PageRound(size);
    bool plain = !addr && (base == MEM_COMMIT || base == (MEM_COMMIT | MEM_RESERVE)) &&
                 protect == PAGE_READWRITE && want >= kMinBlock && want <= kMaxBlock;
    if (plain && g_enabled) {
        char* hit = nullptr;
        AcquireSRWLockExclusive(&g_lock);
        for (size_t i = g_free->size(); i-- > 0;) {
            Block b = (*g_free)[i];
            if (b.size >= want && b.size <= want + want / 8) {
                hit = b.p;
                g_free->erase(g_free->begin() + i);
                g_cached -= b.size;
                (*g_live)[b.p] = b.size;
                break;
            }
        }
        ReleaseSRWLockExclusive(&g_lock);
        if (hit) {
            InterlockedIncrement(&g_hits);
            memset(hit, 0, want);    // VirtualAlloc guarantees zeroed memory
            return hit;
        }
    }
    LPVOID p = VirtualAlloc(addr, size, type, protect);
    if (!p && !addr) {
        DWORD err = GetLastError();
        MemCacheFlush(false);
        p = VirtualAlloc(addr, size, type, protect);
        if (!p) SetLastError(err);
    }
    if (g_live && p && (plain || addr)) {
        AcquireSRWLockExclusive(&g_lock);
        if (plain) { if (g_enabled) (*g_live)[(char*)p] = want; }
        else if (protect != PAGE_READWRITE) Untrack((char*)addr);
        ReleaseSRWLockExclusive(&g_lock);
    }
    return p;
}

BOOL WINAPI Hook_VirtualFree(LPVOID addr, SIZE_T size, DWORD type) {
    if (!g_live || !addr) return VirtualFree(addr, size, type);
    Block evict[8];
    int evicted = 0;
    bool kept = false;
    AcquireSRWLockExclusive(&g_lock);
    if (type == MEM_RELEASE && size == 0) {
        auto it = g_live->find((char*)addr);
        if (it != g_live->end()) {
            size_t n = it->second;
            g_live->erase(it);
            if (g_enabled && n <= g_budget) {
                while (!g_free->empty() && evicted < 8 &&
                       (g_cached + n > g_budget || g_free->size() >= kMaxEntries)) {
                    evict[evicted++] = g_free->front();
                    g_cached -= g_free->front().size;
                    g_free->erase(g_free->begin());
                }
                if (g_cached + n <= g_budget && g_free->size() < kMaxEntries) {
                    g_free->push_back({(char*)addr, n});
                    g_cached += n;
                    kept = true;
                }
            }
        }
    } else {
        Untrack((char*)addr);
    }
    ReleaseSRWLockExclusive(&g_lock);
    for (int i = 0; i < evicted; i++) VirtualFree(evict[i].p, 0, MEM_RELEASE);
    return kept ? TRUE : VirtualFree(addr, size, type);
}
