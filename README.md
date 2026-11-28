# TriuneFCT3D

3D floating combat text for the Project Triune EverQuest emulator server (Rain of Fear 2 client).

Your damage, heals, crits, misses, loot and coin from sales float up from the mob or player they belong to, in the 3D world. The text is anchored to that spawn's head, flies out in a small fan, falls back under gravity and fades. It can be hidden behind walls and terrain.

> **Status: 0.1.0 preview.** It works for **Project Triune only**, on one exact Triune client build (see [Compatibility](#compatibility)). This is a fan-made add-on: Daybreak Game Company and the Project Triune staff do not make or support it.

## How it works

TriuneFCT3D has two parts:

- **`TriuneFCT3DLoader.exe`**, a small 32-bit launcher. It waits for `eqgame.exe` to load its graphics and Triune add-on DLLs, checks that the client is a build TriuneFCT3D was tested against, and loads `TriuneFCT3D.dll` into the game (`CreateRemoteThread` + `LoadLibraryW`).
- **`TriuneFCT3D.dll`**, which hooks three functions in memory:
  - `CEverQuest::ReportSuccessfulHit`, for melee and spell hits;
  - `CEverQuest::dsp_chat`, for crits, DoTs, heals, resists, loot and sales (chained onto Triune's own detour);
  - the 3D text render call inside `CRender::RenderScene`, where it draws the text through the game's camera with a font atlas built from a Windows font (Segoe UI by default).

What it does **not** do:

- It never changes a file on disk except the `[FloatingCombat]` section of `eqclient.ini` (its settings) and its own two log files.
- It makes no network connections.
- It gives no gameplay advantage: it only shows numbers the client already has.
- It ships no game art, UI files or game data.

Every hook site is checked byte for byte before it is patched. If Triune updates `eqgame.exe` or `EQGraphicsDX9.dll`, the SHA-256 check fails, the loader shows a message, and nothing is hooked; the game runs normally without the FCT.

**Antivirus:** loading a DLL into another process is a technique some antivirus programs flag. The source is here so you can read it and build it yourself, and each release lists the SHA-256 of every file.

**Ask before you use it on other servers.** Some EverQuest servers treat any injected DLL as bannable. TriuneFCT3D is built for Project Triune's client and does not run anywhere else.

## Install (players)

1. Close EverQuest.
2. Download `TriuneFCT3D-<version>.zip` from [Releases](../../releases) and extract it into your Project Triune folder (the one that contains `eqgame.exe` and `nmspatcher.exe`). You should then have:
   ```
   <Triune folder>\Play_Triune_FCT.bat
   <Triune folder>\extra\TriuneFCT3D\TriuneFCT3DLoader.exe
   <Triune folder>\extra\TriuneFCT3D\TriuneFCT3D.dll
   ```
3. Start the game with `Play_Triune_FCT.bat` instead of `nmspatcher.exe`. It starts the loader and then the normal Triune patcher.
4. A few seconds after you enter the world, chat shows `[TriuneFCT3D] Version <version> loaded - type /fct help for options.` Type `/fct test` to see sample numbers.

The Triune patcher does not manage these files, so it leaves them alone.

**Uninstall:** close EverQuest, delete `<Triune folder>\extra\TriuneFCT3D\` and `Play_Triune_FCT.bat`, and optionally the `[FloatingCombat]` section of `eqclient.ini`.

## Commands

```
/fct status                    version, client check and current settings
/fct test                      sample numbers over your target (or you)
/fct on | off                  turn the text on or off
/fct occlude on|off            hide text behind walls and terrain
/fct you|self|other 0|1|2      your hits / hits on you / other players' hits (0 off, 1 all, 2 numbers only)
/fct loot on|off               looted items and coin
/fct sell on|off               coin from selling
/fct gravity <n>               how fast text falls back
/fct velocity <min> <max>      how fast text flies up
/fct angle <min> <max>         spread of the fan, in degrees (90 = straight up)
/fct scale you|self|other <n>  text size, e.g. 1.25
/fct distance <n>              hide text further away than this
/fct duration <seconds>        how long text stays up
/fct reload                    re-read [FloatingCombat] from eqclient.ini
/fct unload                    remove TriuneFCT3D from the running game
```

## Compatibility

| | |
| --- | --- |
| Server | Project Triune only (needs Triune's `dinput8.dll` client add-on for the `/fct` command and chat output) |
| Client | The exact `eqgame.exe` and `EQGraphicsDX9.dll` builds listed in [`src/client_build.cpp`](src/client_build.cpp) |
| Tested | Native DX9 renderer, 1920x1080, UI scale 100% |
| Not tested yet | The `nmsdx11` renderer, other UI scales and resolutions |
| OS | Windows 10/11 (uses the Universal C Runtime that ships with Windows) |

## Building from source

The build has one dependency, the LLVM-MinGW toolchain:

```powershell
winget install MartinStorsjo.LLVM-MinGW.UCRT
```

Clone the repository **into your Triune folder** as `extra\TriuneFCT3D`, because the loader, the tests and the release script look for `eqgame.exe` two folders up:

```powershell
git clone <this repository's URL> "<Triune folder>\extra\TriuneFCT3D"
```

Then, from that folder:

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1
```

```powershell
.\TriuneFCT3D_Tests.exe
```

`build.ps1` produces 32-bit, statically linked `TriuneFCT3D.dll`, `TriuneFCT3DLoader.exe` and `TriuneFCT3D_Tests.exe`. The binaries depend only on Windows system DLLs. If the game is running, locked outputs are renamed to `*.prev` instead of being overwritten.

The tests include signature checks against your real `eqgame.exe` / `EQGraphicsDX9.dll`. On a different Triune client build they fail and print the new hashes, which makes them a quick compatibility check.

To build a release zip (build, tests, import and ABI checks, privacy scan, zip, checksums, draft notes in `dist\`):

```powershell
powershell -ExecutionPolicy Bypass -File release\make_release.ps1
```

[`docs/DEVELOPMENT.md`](docs/DEVELOPMENT.md) covers the hooks, the offsets and what to do when Triune updates the client.

## Repository layout

```
build.ps1                    builds the DLL, the loader and the tests
src\                         C++20 source (DLL, loader, unit tests, version resource)
launcher\Play_Triune_FCT.bat the launcher that goes in the Triune folder
release\make_release.ps1     builds and checks a release zip into dist\
release\README.template.txt  the README.txt shipped in the zip
docs\DEVELOPMENT.md          internals and maintenance notes
LICENSE.txt                  MIT
```

## License

MIT; see [LICENSE.txt](LICENSE.txt). EverQuest is a registered trademark of Daybreak Game Company LLC. This project is not affiliated with Daybreak Game Company or Project Triune.
