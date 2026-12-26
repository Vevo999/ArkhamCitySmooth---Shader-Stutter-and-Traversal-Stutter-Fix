#!/bin/sh
# Requires mingw-w64 (i686). Produces dinput8.dll and ArkhamSmooth/BatmanAC.exe in ../install.
set -e
cd "$(dirname "$0")"
CXX="i686-w64-mingw32-g++ -std=c++17 -O2 -Wall -Wextra -Wno-cast-function-type -msse2 -mstackrealign -D_WIN32_WINNT=0x0601 -static -s -Wl,--dynamicbase -Wl,--nxcompat"
$CXX -shared -Wl,--enable-stdcall-fixup \
  -o ../install/dinput8.dll main.cpp config.cpp memcache.cpp stats.cpp d3dhooks.cpp missing.cpp sampler.cpp precompile.cpp fastevent.cpp limiter.cpp gcmark.cpp gcthreads.cpp physxids.cpp loadslice.cpp objects.cpp threads.cpp codestudy.cpp dinput8.def -lole32 -luuid -ladvapi32
mkdir -p ../install/ArkhamSmooth
$CXX -municode -mwindows -Wl,--large-address-aware \
  -o ../install/ArkhamSmooth/BatmanAC.exe precompiler.cpp precompile.cpp shaderpack.cpp -lcomctl32 -lgdi32 -luser32 -ladvapi32 -luuid
