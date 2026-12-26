<p align="center"><img src="docs/cover.jpg" alt="ArkhamSmooth, stutter fix for Batman: Arkham City GOTY"></p>

**English** | [Português](README.pt-BR.md)

# ArkhamSmooth

A DLL that reduces stutter in Batman: Arkham City GOTY on PC, made for the game's DirectX 11 mode.

## Download

### [⬇ Windows: ArkhamSmooth-Windows.zip](https://github.com/Vevo999/ArkhamCitySmooth---Shader-Stutter-and-Traversal-Stutter-Fix/raw/main/download/ArkhamSmooth-Windows.zip)

Version 1.6.25, 9 MB. To update, extract it over the old version, `ArkhamSmooth.ini` included.

### [⬇ Linux and Steam Deck: ArkhamSmooth-Linux.zip](https://github.com/Vevo999/ArkhamCitySmooth---Shader-Stutter-and-Traversal-Stutter-Fix/raw/main/download/ArkhamSmooth-Linux.zip)

Version 1.6.25, 6 MB. **Not yet tested with the real game on Linux**: see [Linux and Steam Deck](#linux-and-steam-deck).

> [!WARNING]
> **Do not use any other fps limiter.** Turn off limits in RivaTuner (RTSS), the NVIDIA or AMD panel and any other tool. ArkhamSmooth has its own limiter, and two limiters get in each other's way: in a test with both on, fps stayed at 165, RivaTuner's limit, instead of 200.

> [!IMPORTANT]
> **Wait for the shaders the first time.** A window prepares all of the game's shaders before the game opens. Let it finish, and the game opens by itself. It took 6 minutes on a Ryzen 7 9800X3D with an RTX 5090, and other PCs will vary. It runs again after a video driver update.

## Install on Windows

1. Close the game. In Steam, right-click it and choose **Manage > Browse local files**.
2. Open `Binaries\Win32`. If `dinput8.dll`, `d3d11.dll`, `dxgi.dll` or `d3d9.dll` are already there, save a copy of them first.
3. Extract everything in the zip into `Binaries\Win32`.
4. Keep **DirectX 11 on** in the launcher.
5. Turn off every other fps limiter.
6. Open the game and wait for the shaders.

You need 64-bit Windows. The shader preparation and the even frame pacing need a video driver that [DXVK supports](https://github.com/doitsujin/dxvk/wiki/Driver-support). Without one, ArkhamSmooth uses the DirectX of Windows and goes on without those two.

> [!NOTE]
> **Version 1.6.25 has not run in the real game yet.** Its only change in behavior from 1.6.24 is that the fps limiter ignores the launcher's limit, which passed in a simulator. Version 1.6.24 has run in the real game on one PC only: Windows, the Steam version, a Ryzen 7 9800X3D and an RTX 5090. What the mod does on other PCs (older video cards, less memory, fewer processor cores) has only been tested in a simulator, with a small program in place of the game. Reports are welcome in [Issues](https://github.com/Vevo999/ArkhamCitySmooth---Shader-Stutter-and-Traversal-Stutter-Fix/issues).

## Linux and Steam Deck

> [!CAUTION]
> **Nobody has run this package with the real game on Linux yet.** In GE-Proton 11-19, with version 1.6.21 and a small test program in place of the game, the DLL loaded, all 79,660 of the game's shader items were prepared without a rejection, and the limiter held 200 fps. That test used a software renderer, not a video card. The later changes only had a smaller test of the same kind. The changes to the game's own code (map loading, memory cleaning, PhysX, object distance) could not be tested there. Reports are welcome in [Issues](https://github.com/Vevo999/ArkhamCitySmooth---Shader-Stutter-and-Traversal-Stutter-Fix/issues).

1. Close the game. On the Steam Deck, switch to Desktop Mode.
2. In Steam, right-click the game and choose **Properties > Compatibility**, then **Proton 11** or **GE-Proton 11**.
3. In **General > Launch Options**, paste:
   ```
   WINEDLLOVERRIDES="dinput8,dxgi,d3d11=n,b" %command%
   ```
4. Choose **Manage > Browse local files** and open `Binaries/Win32`. If `dinput8.dll`, `d3d11.dll` or `dxgi.dll` are already there, save a copy of them first.
5. Extract everything in the Linux zip into `Binaries/Win32`.
6. Keep **DirectX 11 on** in the launcher.
7. Turn off every other fps limiter, the Steam Deck's frame limit and MangoHud's included.
8. Open the game and wait for the shaders.

- **Video driver:** DXVK 3 asks for Mesa 25.0 or newer on AMD, 25.1 on Intel, and 575.51.02 on NVIDIA ([DXVK's list](https://github.com/doitsujin/dxvk/wiki/Driver-support)).
- **Steam Deck screen:** set `VrrMargin=0` and `FpsCap=60` (90 on the OLED model) in `ArkhamSmooth.ini`.
- **Object distance:** the Linux package comes with `ObjectDistance=100`, the game's own distance, to spare weaker video cards. The Windows one uses 150.
- **The game does not open:** delete `d3d11.dll` and `dxgi.dll`. The game then uses Proton's own, without the shader preparation.
- **Uninstall:** as on Windows, and remove the launch option.

## Works with the Advanced Launcher

ArkhamSmooth is compatible with the [Advanced Launcher](https://www.nexusmods.com/batmanarkhamcity/mods/406) by Neato ([source](https://github.com/neatodev/CityLauncher)), and the two are used together on the test PC. Choose your graphics options in the launcher as usual.

These are the settings that ArkhamSmooth decides instead of the launcher. Change them in `ArkhamSmooth.ini`:

| Setting | With ArkhamSmooth | In `ArkhamSmooth.ini` |
|---|---|---|
| DirectX 11 | On | `DX11` |
| VSync | Off. Without G-Sync or FreeSync, set it to 1 if the image tears | `VSync` |
| Fps limit | ArkhamSmooth's limiter replaces the game's: 5% below your monitor's Hz, 200 at most. The launcher's limit is ignored, unless `FpsCap=0` turns this limiter off | `FpsCap`, `VrrMargin` |
| Mouse smoothing | Off | `DirectMouse` |
| Texture memory | 2047 MB, the most the game accepts, and less on cards with little memory | `PoolSize` |
| Detail distance of characters, effects, decals and debris | Increased | `[Override:SystemSettings]` |
| Distance at which objects and buildings appear | 150% of the game's on Windows, unchanged on Linux | `ObjectDistance` |
| Time between memory cleanings | 300 s | `[Override:Engine.Engine]` |

## What it does

- Prepares all of the game's shaders before the first play, and builds new combinations in the background.
- Reads the game files into RAM ahead of time.
- Limits fps precisely and evens out the time between frames.
- Speeds up the signals between the game's threads.
- Loads the map in smaller slices per frame, so loading does not take up a whole frame.
- Runs the search of the game's memory cleaning on several threads.
- With PhysX on, shortens the stalls on entering a new area.
- Shows objects and buildings from farther away, so fewer of them pop in.
- Adapts to the PC: video card, memory, processor cores and fps limit.
- Skips the pauses caused by disconnected gamepads and by repeated searches for missing files.

It changes the game only in memory, never its files on disk. If a part of the game's code is not what it expects, that change stays off.

It does not remove every stutter. On the test PC (4K, MSAA 4x, PhysX off, `OwnCores=1`), with a limit of 200 fps, a full minute of crossing the map gave:

| Version | Average fps | Short jumps in the minute |
|---|---|---|
| 1.6.22, objects at the game's distance | 199.7 | 13 to 21 |
| 1.6.24, `ObjectDistance=150` | 197.0, with a worst second of 155 | 17 |

Earlier versions had about 60 jumps. The lower fps probably comes from the farther objects, which give the video card more work. `ObjectDistance=100` turns that change off. PhysX also lowers the fps in heavy scenes.

## If something goes wrong

- **An object flickers:** `AsyncPipelines=0`
- **The game freezes:** `FpsCap=120`. If it still freezes, `FastEvents=0`
- **Areas appear late:** `LoadSliceUs=0`
- **The game crashes:** try `GcThreads=0`, then `PhysXFix=0`, `LoadSliceUs=0` and `ObjectDistance=100`
- **Low or uneven fps:** check that no other fps limiter is on, try `ObjectDistance=100`, and try turning PhysX off in the launcher
- **Prepare the shaders again:** delete `ArkhamSmooth\precompile.txt`

`ArkhamSmooth.log` lists the stutters and what was happening in each one. It contains folder paths, which can include your Windows user name, so check it before sharing. The log is in Portuguese. If the game folder cannot be written to, the log goes to `%LOCALAPPDATA%\ArkhamSmooth`.

**Uninstall:** delete the `ArkhamSmooth` folder, `ArkhamSmooth.ini`, `ArkhamSmooth.log`, `README-LEIAME.txt`, `dinput8.dll`, `d3d11.dll`, `dxgi.dll` and `d3d9.dll`, then put back the files you saved in step 2.

## Build

`src/build.sh` builds `dinput8.dll` and the shader preparer with mingw-w64 (i686). `d3d11.dll` and `dxgi.dll` are DXVK 3.2.1 with [this patch](third-party/dxvk/dxvk-3.2.1-async.patch), built for 32-bit as DXVK's own instructions describe. `test-gcmark.cpp` needs a capture of the game's code and `test-physxids.cpp` needs a copy of PhysX, and neither is included.

## Credits and legal

This is an unofficial fan project. It is not affiliated with or endorsed by Warner Bros., Rocksteady or DC. Batman: Arkham City and the art on the cover belong to their owners. No game files are included, and you need your own copy of the game.

[DXVK](https://github.com/doitsujin/dxvk) is by Philip Rebohle and contributors, under the [zlib license](third-party/dxvk/LICENSE). The `d3d11.dll` and `dxgi.dll` here are modified versions, so please do not report their problems to DXVK.
