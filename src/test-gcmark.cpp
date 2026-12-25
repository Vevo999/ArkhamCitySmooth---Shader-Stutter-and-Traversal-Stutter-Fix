// Runs the game's own walk (its captured code) and ours over the same random objects.
#include "gcmark.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <vector>
typedef unsigned U;
static U seed=1;static U rnd(U n){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed%n;}
static char*IM;
// stand-ins for the few helpers the walk calls
extern "C" __attribute__((noinline)) void __cdecl s_assert(){printf("ASSERT %x\n",(U)__builtin_return_address(0)-(U)IM);fflush(stdout);ExitProcess(9);}
extern "C" int __cdecl s_grow(int n,int,int){return n+3*n/8+16;}
extern "C" void* __cdecl s_realloc(void*p,U n,int){return realloc(p,n);}
static volatile LONG adds;
extern "C" int __thiscall s_add(GameArray*a,void**p){if(a->count+1>a->capacity){a->capacity=a->count*2+16;a->data=(void**)realloc(a->data,a->capacity*4);}a->data[a->count]=*p;return a->count++;}
static void jmp(U at,void*to){IM[at]=(char)0xE9;*(int*)(IM+at+1)=(int)to-(int)(IM+at+5);}
static GameArray objs;static int first;static void*vt0[80],*vt1[80],*vt2[80];
extern "C" void __thiscall own(char*o,GameArray*a){ // like a class with references of its own
  static DWORD mainId=0;if(!mainId)mainId=GetCurrentThreadId();if(mainId!=GetCurrentThreadId()){printf("WRONG THREAD\n");ExitProcess(8);}
  char*t=*(char**)(o+0x3c);if(t&&(*(U*)(t+8)&kGcUnused)){*(U*)(t+8)&=~kGcUnused;void*q=t;s_add(a,&q);}}
// the lookup inside the common function (a3950), for linked objects
extern "C" void* __thiscall s_linker(void*,char*o){return *(char**)(o+0x3c);}
struct Cls{char pad[0x19c];GameArray tok;};
static std::vector<Cls*> cls;static std::vector<int> kindOf;
static U T(U ret,U kind,U off){return ret|kind<<8|off<<16;}
static void addcls(std::vector<U> t){Cls*c=(Cls*)calloc(1,sizeof(Cls));c->tok.count=c->tok.capacity=t.size();c->tok.data=(void**)malloc(t.size()*4);memcpy(c->tok.data,t.data(),t.size()*4);cls.push_back(c);}
static char*heap;static const int SZ=0x240;static char*arrs;static size_t arrsUsed;
static char* pick(int n){U r=rnd(100);if(r<25)return 0;return heap+(size_t)rnd(n)*SZ;}
static void* arr(size_t bytes){void*p=arrs+arrsUsed;arrsUsed+=(bytes+7)&~7;return p;}
static void setarr(char*at,int n,void*d){*(void**)at=d;((int*)at)[1]=n;((int*)at)[2]=n;}
int main(int ac,char**av){
  FILE*f=fopen("trechos.bin","rb");U h[3];IM=(char*)VirtualAlloc(0,0x1300000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE);
  while(fread(h,4,3,f)==3){U n=(h[2]-h[1]+4095)&~4095u;fread(IM+h[1],1,n,f);}
  for(auto&r:{std::pair<U,U>{0xa53b0,0xa5c62},{0xab480,0xab5a0},{0xa3950,0xa399d}})for(U i=r.first;i<r.second-3;i++){U&v=*(U*)(IM+i);if(i!=0xa5620&&((v>=0x15b0000&&v<0x1700000)||(v>=0x1140000&&v<0x1300000&&IM[i-1]==0x68)||v==0x158fbf0)){v+=(U)IM-0x400000;i+=3;}}
  jmp(0x76b10,(void*)s_assert);jmp(0x2cf0,(void*)s_grow);jmp(0x1fbe0,(void*)s_realloc);jmp(0x2d1050,(void*)s_add);jmp(0x90780,(void*)s_linker);IM[0x833820]=(char)0xC3;
  static const BYTE ret4[]={0xC2,4,0};DWORD op;void*r4=VirtualAlloc(0,4096,MEM_COMMIT,PAGE_EXECUTE_READWRITE);memcpy(r4,ret4,3);(void)op;
  for(auto&v:vt0)v=r4;for(auto&v:vt1)v=(void*)own;for(auto&v:vt2)v=IM+0xa3950;
  int N=ac>1?atoi(av[1]):60000,rounds=ac>2?atoi(av[2]):10,threads=ac>3?atoi(av[3]):3;
  addcls({T(0,1,0x10),T(0,1,0x14),T(0,6,0)});
  addcls({T(0,1,0x10),T(0,3,0x40),T(0,2,0x18),T(0,6,0)});
  // array of structs {obj, array of obj}; its last token ends the loop
  addcls({T(0,4,0x40),20,(2u<<8)|0,0,0});cls.pop_back();
  // skip is relative to the token that holds it: index 2; the body is 3..4, so the token after is 5 = 2+3
  addcls({T(0,4,0x40),20,(3u<<8)|0,T(0,1,0),T(1,3,4),T(0,1,0x1c),T(0,6,0)});
  // nested: array of struct{obj, array of struct{obj,obj}}, both loops end at the same token
  addcls({T(0,4,0x40),20,(7u<<8)|1,T(0,1,0),T(0,4,4),8,(3u<<8)|0,T(0,1,0),T(2,1,4),T(0,1,0x1c),T(0,6,0)});
  // fixed array of 5 x 16 bytes, and a delegate
  addcls({T(0,5,0),16,5,T(0,1,0x100),T(1,3,0x104),T(0,7,0x60),T(0,1,0x20),T(0,6,0)});
  int K=cls.size();
  size_t A=(size_t)N*400+(64<<20);heap=(char*)VirtualAlloc(0,(size_t)N*SZ,MEM_RESERVE|MEM_COMMIT,4);arrs=(char*)VirtualAlloc(0,A,MEM_RESERVE|MEM_COMMIT,4);
  char*snapH=(char*)VirtualAlloc(0,(size_t)N*SZ,MEM_RESERVE|MEM_COMMIT,4),*snapA=(char*)VirtualAlloc(0,A,MEM_RESERVE|MEM_COMMIT,4),*resH=(char*)VirtualAlloc(0,(size_t)N*SZ,MEM_RESERVE|MEM_COMMIT,4),*resA=(char*)VirtualAlloc(0,A,MEM_RESERVE|MEM_COMMIT,4);
  if(!heap||!arrs||!snapH||!snapA||!resH||!resA){printf("no memory\n");return 1;}
  objs.data=(void**)malloc(N*4);objs.count=objs.capacity=N;*(GameArray*)(IM+0x1243ce0)=objs;
  GcMarkGame g={(const char**)(IM+0x1243ca4),(const char**)(IM+0x1243ca8),&objs,&first,IM+0xa3950};
  GcMarkStart(threads);LARGE_INTEGER q0,q1,q2,fr;QueryPerformanceFrequency(&fr);double ta=0,tb=0,tl=0;std::vector<double> ot;int bad=0;long long reached=0,help=0,virt=0;
  for(int R=0;R<rounds;R++){seed=12345+R*777;arrsUsed=0;memset(heap,0,(size_t)N*SZ);memset(arrs,0,A);first=N/50;
    *(char**)g.keepBegin=heap;*(char**)g.keepEnd=heap+(size_t)first*SZ;std::vector<int> pos(N);for(int i=0;i<N;i++)pos[i]=i;
    int reach=R%3==0?N:R%3==1?N/3:2000;
    for(int i=0;i<N;i++){char*o=heap+(size_t)i*SZ;objs.data[i]=o;int k=rnd(K);*(void**)o=rnd(100)<(R%2?3u:0u)?(void*)vt1:rnd(10)?(void*)vt2:(void*)vt0;*(Cls**)(o+0x24)=cls[k];*(U*)(o+8)=0x40|(i>=first?kGcUnused:0)|(rnd(50)==0?0x8000000:0)|(rnd(30)==0?kGcLinked:0);
      auto p=[&]{return pick(reach);};*(char**)(o+0x10)=p();*(char**)(o+0x14)=k?0:p();*(char**)(o+0x18)=p();*(char**)(o+0x1c)=p();*(char**)(o+0x20)=p();*(char**)(o+0x3c)=p();*(char**)(o+0x60)=p();*(LONGLONG*)(o+0x64)=0x1122334455667788LL;
      if(k==1){int n=rnd(12);char**a=(char**)arr(n*4);for(int j=0;j<n;j++)a[j]=p();setarr(o+0x40,n,a);}
      if(k==2||k==3){int n=rnd(6);char*a=(char*)arr(n*20);for(int j=0;j<n;j++){*(char**)(a+j*20)=p();int m=rnd(5);char**b=(char**)arr(m*8);for(int l=0;l<m*(k==3?2:1);l++)b[l]=p();setarr(a+j*20+4,m,b);}setarr(o+0x40,n,a);}
      if(k==4)for(int j=0;j<5;j++){*(char**)(o+0x100+j*16)=p();int m=rnd(4);char**b=(char**)arr(m*4);for(int l=0;l<m;l++)b[l]=p();setarr(o+0x104+j*16,m,b);}
    }
    std::vector<void*> roots;for(int i=first;i<N;i++)if(rnd(400)==0){char*o=heap+(size_t)i*SZ;*(U*)(o+8)&=~kGcUnused;roots.push_back(o);}
    memcpy(snapH,heap,(size_t)N*SZ);memcpy(snapA,arrs,A);
    auto mk=[&]{GameArray a;a.capacity=N+2;a.data=(void**)malloc(a.capacity*4);a.count=roots.size();memcpy(a.data,roots.data(),roots.size()*4);return a;};
    GameArray a=mk();char self[32]={};typedef void(__thiscall*Fn)(void*,GameArray*);
    QueryPerformanceCounter(&q0);((Fn)(IM+0xab480))(self,&a);QueryPerformanceCounter(&q1);ta+=double(q1.QuadPart-q0.QuadPart);int na=a.count;free(a.data);
    memcpy(resH,heap,(size_t)N*SZ);memcpy(resA,arrs,A);memcpy(heap,snapH,(size_t)N*SZ);memcpy(arrs,snapA,A);
    a=mk();GcMarkStats st;QueryPerformanceCounter(&q0);GcMarkWalk(g,&a,&st);QueryPerformanceCounter(&q1);GcMarkList(g,&a);QueryPerformanceCounter(&q2);tb+=double(q1.QuadPart-q0.QuadPart);ot.push_back((q1.QuadPart-q0.QuadPart)*1000.0/fr.QuadPart);tl+=double(q2.QuadPart-q1.QuadPart);
    int nb=a.count;((Fn)(IM+0xab480))(self,&a);int extra=a.count-nb;free(a.data);
    bool same=!memcmp(resH,heap,(size_t)N*SZ)&&!memcmp(resA,arrs,A);LONG w=0;for(int i=0;i<8;i++)w+=st.walked[i];reached+=w;help+=w-st.walked[0];virt+=st.virtuals;
    if(!same||st.gaveUp||extra||na!=nb){bad++;printf("round %d: same=%d gaveUp=%d missed=%d theirs=%d ours=%d walked=%ld\n",R,same,st.gaveUp,extra,na,nb,w);}
  }
  std::sort(ot.begin(),ot.end());printf("ours median %.2f, 80%% %.2f, max %.2f\n",ot[ot.size()/2],ot[ot.size()*4/5],ot.back());double k=1000.0/fr.QuadPart/rounds;printf("%d rounds, %d wrong; game %.2f ms, ours %.2f ms, list %.2f ms; walked %lld, by helpers %lld, on the game's thread %lld\n",rounds,bad,ta*k,tb*k,tl*k,reached/rounds,help/rounds,virt/rounds);return bad!=0;}
