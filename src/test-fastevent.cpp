#ifndef GENS
#define GENS 3
#define LATER 2500u
#endif
#include "fastevent.h"
#include "stats.h"
#include <cstdio>
#include <cstdarg>
static DWORD mainId; static volatile DWORD rid;
bool IsMainThread(){return GetCurrentThreadId()==mainId;} DWORD RenderThread(){return rid;}
void LogLine(const char*f,...){va_list a;va_start(a,f);vprintf(f,a);puts("");va_end(a);}
void StatAdd(StatKind,LONGLONG,DWORD){} LONGLONG Now(){LARGE_INTEGER q;QueryPerformanceCounter(&q);return q.QuadPart;} 
static HANDLE ev; static volatile LONG produced, consumed, stop; static volatile LONG waits;static volatile LONG heavy;static LONGLONG freq;
// a ring like the game's: sleep only when empty
static DWORD WINAPI R(void*){rid=GetCurrentThreadId();for(;;){while(consumed==produced){if(stop)return 0;InterlockedIncrement(&waits);if(Fast_WaitForSingleObject(ev,5000)==WAIT_TIMEOUT){printf("LOST SIGNAL %ld %ld\n",consumed,produced);ExitProcess(3);}}if(heavy){LONGLONG e=Now()+freq/20000;while(Now()<e);}InterlockedIncrement(&consumed);}}
int main(){mainId=GetCurrentThreadId();setvbuf(stdout,0,_IONBF,0);FastEventInit();ev=CreateEventA(0,0,0,0);
 for(int g=0;g<GENS;g++){stop=0;waits=0;heavy=g>0;{LARGE_INTEGER q;QueryPerformanceFrequency(&q);freq=q.QuadPart;}HANDLE t=CreateThread(0,0,R,0,0,0);
  DWORD t0=GetTickCount();int n=0;LARGE_INTEGER f,a,b;QueryPerformanceFrequency(&f);QueryPerformanceCounter(&a);
  while(GetTickCount()-t0<(g?LATER:3000u)){ // first: 3000+ waits a second; later: about 200, as in a heavy scene
   for(int i=0;i<(g?40:200);i++){InterlockedIncrement(&produced);Fast_SetEvent(ev);n++;}
   if(g==0){for(volatile int k=0;k<30000;k++);}else Sleep(4);}
  while(consumed!=produced)Sleep(1);QueryPerformanceCounter(&b);
  stop=1;Fast_SetEvent(ev);if(WaitForSingleObject(t,6000)){puts("STUCK");return 4;}
  printf("thread %d: %d signals, %ld waits, %.0f waits/s\n",g,n,waits,waits*(double)f.QuadPart/(b.QuadPart-a.QuadPart));}
 FastEventReport();return 0;}
