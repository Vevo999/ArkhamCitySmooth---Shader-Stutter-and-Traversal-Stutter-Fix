#pragma once
#include <windows.h>
#include <string>

enum StatKind { ST_READ_MAIN, ST_READ_RENDER, ST_READ_OTHER, ST_OPEN, ST_TEXTURE, ST_BUFFER, ST_SHADER, ST_MEMORY, ST_SIGNAL, ST_COUNT };

void StatsInit(const std::wstring& logPath, DWORD mainThread, bool enabled);
void LogLine(const char* fmt, ...);
void StatAdd(StatKind k, LONGLONG ticks, DWORD bytes = 0);
StatKind ReadKindForThread();
void StatsPresent(LONGLONG presentStart, LONGLONG presentEnd);
void StatsShader(LONGLONG ticks);
void StatsWorkerTick();   // flushes the log; called from the worker thread only
void StatsFinish();
LONGLONG Now();
bool IsMainThread();
DWORD RenderThread();     // 0 until the first Present

struct ScopedStat {
    StatKind k; LONGLONG t;
    explicit ScopedStat(StatKind kind) : k(kind), t(Now()) {}
    ~ScopedStat() { StatAdd(k, Now() - t); }
};
