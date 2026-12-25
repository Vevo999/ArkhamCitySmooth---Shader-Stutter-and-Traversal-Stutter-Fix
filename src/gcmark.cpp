#include "gcmark.h"

namespace {
const DWORD kPendingKill = 0x8000000;
const int kMaxThreads = 7, kPerChunk = 254, kLoops = 128, kShareAbove = 24;

enum Kind { OBJECT = 1, KEPT_OBJECT, OBJECT_ARRAY, STRUCT_ARRAY, FIXED_ARRAY, END, DELEGATE };

struct Chunk { Chunk* next; LONG count; char* object[kPerChunk]; };
struct Loop { char* data; int stride, left; int start; };

// Everything here is guarded by g_lock.
volatile LONG g_lock;
Chunk *g_free, *g_work, *g_virtual;
bool g_open;                             // a walk is running
int g_active;                            // threads that hold work of it
volatile LONG g_inside;                  // helpers that may still touch the game's memory
volatile LONG g_waiting;                 // threads that look for work

HANDLE g_wake[kMaxThreads];
int g_threads;
const char *g_keepBegin, *g_keepEnd;
const BYTE* g_plainCode;
GcMarkStats* g_stats;
volatile bool g_gaveUp;

void Lock() { while (InterlockedExchange(&g_lock, 1)) while (g_lock) YieldProcessor(); }
void Unlock() { InterlockedExchange(&g_lock, 0); }

void MoreChunks() {
    const int kCount = 1024;
    Chunk* c = (Chunk*)VirtualAlloc(nullptr, kCount * sizeof(Chunk), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    for (int i = 0; c && i < kCount; i++) { c[i].next = g_free; g_free = c + i; }
}

Chunk* NewChunk() {
    Lock();
    if (!g_free) MoreChunks();
    Chunk* c = g_free;
    if (c) { g_free = c->next; c->count = 0; }
    Unlock();
    return c;
}

void Put(Chunk*& list, Chunk* c) {
    Lock();
    c->next = list; list = c;
    Unlock();
}

// Most classes add nothing of their own: their function only returns (ret 4), or it is
// the common one, which returns at once unless the object is linked.
bool HasOwnCode(const char* object) {
    const BYTE* f = (*(const BYTE* const* const*)object)[0x108 / 4];
    if (f == g_plainCode) return (*(const volatile DWORD*)(object + 8) & kGcLinked) != 0;
    return f[0] != 0xC2 || f[1] != 4 || f[2] != 0;
}

struct Walker {
    Chunk *work = nullptr, *own = nullptr;
    bool main;
    LONG walked = 0, virtuals = 0;

    void Push(Chunk*& to, Chunk*& list, char* object) {
        if (to && to->count == kPerChunk) { Put(list, to); to = nullptr; }
        if (!to && !(to = NewChunk())) { g_gaveUp = true; return; }
        to->object[to->count++] = object;
    }

    // One thread gets each object: the one that clears the mark.
    void Found(char* object) {
        volatile LONG* flags = (volatile LONG*)(object + 8);
        if (!(*flags & kGcUnused)) return;
        bool mine;
        __asm__ __volatile__("lock btrl $19, %0" : "+m"(*flags), "=@ccc"(mine) : : "memory");
        if (!mine) return;
        __builtin_prefetch(object + 0x40);
        __builtin_prefetch(object + 0x80);
        Push(work, g_work, object);
    }

    static bool Kept(const char* object) { return !object || (object >= g_keepBegin && object < g_keepEnd); }

    void Reference(char** at) {
        char* object = *at;
        if (Kept(object)) return;
        if (*(DWORD*)(object + 8) & kPendingKill) *at = nullptr;   // as the game does
        else Found(object);
    }

    void Walk(char* object) {
        walked++;
        const GameArray& list = *(const GameArray*)(*(char**)(object + 0x24) + 0x19C);
        const DWORD* tokens = (const DWORD*)list.data;
        const int count = list.count;
        Loop loops[kLoops], *top = loops;
        *top = {object, 0, -1, -1};
        char* data = object;
        int next = 0;
        DWORD ends = 0;
        for (;;) {
            for (; ends; ends--) {
                if (--top->left > 0) {
                    data = top->data += top->stride;
                    next = top->start;
                    break;
                }
                if (top == loops) { g_gaveUp = true; return; }
                data = (--top)->data;
            }
            if (next < 0 || next >= count) { g_gaveUp = true; return; }
            const DWORD token = tokens[next++];
            char* at = data + (token >> 16);
            ends = token & 0xFF;
            switch (token >> 8 & 0xFF) {
            case OBJECT:
                Reference((char**)at);
                break;
            case KEPT_OBJECT:
                if (!Kept(*(char**)at)) Found(*(char**)at);
                break;
            case OBJECT_ARRAY: {
                GameArray& a = *(GameArray*)at;
                for (int i = 0; i < a.count; i++) Reference((char**)&a.data[i]);
                break;
            }
            case STRUCT_ARRAY: {
                if (top == loops + kLoops - 1 || next + 2 > count) { g_gaveUp = true; return; }
                const GameArray& a = *(const GameArray*)at;
                const DWORD stride = tokens[next], skip = tokens[next + 1];
                const int behind = next + 1 + (int)(skip >> 8);      // the token after the loop
                next += 2;
                data = (char*)a.data;
                *++top = {data, (int)stride, a.count, next};
                ends = 0;
                if (!a.count) {
                    if (behind < 1 || behind > count) { g_gaveUp = true; return; }
                    next = behind;
                    ends = (tokens[behind - 1] & 0xFF) - (skip & 0xFF);
                }
                break;
            }
            case FIXED_ARRAY:
                if (top == loops + kLoops - 1 || next + 2 > count) { g_gaveUp = true; return; }
                *++top = {data, (int)tokens[next], (int)tokens[next + 1], next + 2};
                next += 2;
                ends = 0;
                break;
            case DELEGATE: {
                char* before = *(char**)at;
                Reference((char**)at);
                if (before && !*(char**)at) *(LONGLONG*)(at + 4) = 0;     // the name of its function
                break;
            }
            case END:
                return;
            default:
                break;                   // the game steps over it too
            }
        }
    }

    // Some classes find more references with code of their own. That code expects
    // the game's thread, and nobody else at work on the same object.
    void Object(char* object, GameArray* scratch) {
        if (HasOwnCode(object)) {
            if (!main) { Push(own, g_virtual, object); return; }
            virtuals++;
            typedef void(__thiscall * Fn)(void*, GameArray*);
            scratch->count = 0;
            (*(Fn**)object)[0x108 / 4](object, scratch);
            for (int i = 0; i < scratch->count; i++) if (scratch->data[i]) Push(work, g_work, (char*)scratch->data[i]);
        }
        Walk(object);
    }

    // Hands over what this thread has queued, then takes the next piece. False at the end.
    bool Next(Chunk*& c) {
        Lock();
        if (c) { c->next = g_free; g_free = c; c = nullptr; }
        if (own) { own->next = g_virtual; g_virtual = own; own = nullptr; }
        if (work) { c = work; work = nullptr; Unlock(); return true; }
        g_active--;
        g_waiting++;
        for (;;) {
            Chunk*& from = main && g_virtual ? g_virtual : g_work;
            if (from) { c = from; from = c->next; g_active++; break; }
            if (!g_open || (!g_active && !g_virtual)) { g_open = false; break; }
            Unlock();
            for (int i = 0; i < 8; i++) YieldProcessor();
            Lock();
        }
        g_waiting--;
        Unlock();
        return c != nullptr;
    }

    void Run(GameArray* scratch) {
        Chunk* c = nullptr;
        while (Next(c)) {
            while (c->count) {
                Object(c->object[--c->count], scratch);
                // A thread without work gets what this one has queued so far.
                if (g_waiting && work && work->count > kShareAbove && !g_work) { Put(g_work, work); work = nullptr; }
            }
        }
    }
};

DWORD WINAPI Helper(void* p) {
    const int index = (int)(INT_PTR)p;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    for (;;) {
        WaitForSingleObject(g_wake[index], INFINITE);
        // Too late for this walk: do not touch the game's memory.
        Lock();
        bool open = g_open;
        if (open) { g_active++; g_inside++; }
        Unlock();
        if (!open) continue;
        Walker w; w.main = false;
        w.Run(nullptr);
        Lock();
        g_stats->walked[index + 1] = w.walked;
        g_inside--;
        Unlock();
    }
}
}

bool GcMarkStart(int threads) {
    MoreChunks();
    if (!g_free) return false;
    for (int i = 0; i < threads && i < kMaxThreads; i++) {
        g_wake[i] = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        HANDLE t = g_wake[i] ? CreateThread(nullptr, 64 << 10, Helper, (void*)(INT_PTR)i, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr) : nullptr;
        if (!t) return false;
        CloseHandle(t);
        g_threads++;
    }
    return true;
}

void GcMarkWalk(const GcMarkGame& game, GameArray* found, GcMarkStats* stats) {
    *stats = GcMarkStats();
    g_stats = stats;
    g_gaveUp = false;
    g_keepBegin = *game.keepBegin; g_keepEnd = *game.keepEnd;
    g_plainCode = (const BYTE*)game.plainCode;
    Walker w; w.main = true;
    for (int i = 0; i < found->count; i++) if (found->data[i]) w.Push(w.work, g_work, (char*)found->data[i]);
    Lock();
    g_active = 1; g_open = true;
    Unlock();
    for (int i = 0; i < g_threads; i++) SetEvent(g_wake[i]);
    w.Run(found);
    while (g_inside) YieldProcessor();
    stats->walked[0] = w.walked; stats->virtuals = w.virtuals;
    stats->gaveUp = g_gaveUp;
}

void GcMarkList(const GcMarkGame& game, GameArray* found) {
    found->count = 0;
    for (int i = *game.firstObject; i < game.objects->count && found->count < found->capacity; i++) {
        char* object = (char*)game.objects->data[i];
        if (object && !(*(DWORD*)(object + 8) & kGcUnused)) found->data[found->count++] = object;
    }
}
