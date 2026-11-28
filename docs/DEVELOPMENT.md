# TriuneFCT3D development notes

Internals and maintenance notes. See the [README](../README.md) for what the project is and how to build it.

## Rules

1. **Never modify the game's files on disk** (`eqgame.exe`, `EQGraphicsDX9.dll`, `dinput8.dll`, …). Triune's patcher verifies and overwrites them anyway. All patching happens in memory, at runtime, after the byte-signature checks.
2. **Build 32-bit (`coff-i386`) and statically linked** (`-static -static-libgcc -static-libstdc++`), so the binaries import only Windows system DLLs:
   - `TriuneFCT3D.dll`: `KERNEL32`, `GDI32`, UCRT `api-ms-win-crt-*`;
   - `TriuneFCT3DLoader.exe`: `KERNEL32`, `SHELL32`, `USER32`, `ADVAPI32`, UCRT.

   `release\make_release.ps1` enforces this allowlist.
3. **No persistent `IDirect3DStateBlock9` objects across frames.** They deadlock `IDirect3DDevice9::Reset()` on alt-tab or resize. Save and restore every D3D9 state the renderer touches explicitly on the stack, including the vertex declaration and stream source 0.
4. **Never kill a running `eqgame.exe` to rebuild.** `build.ps1` renames a locked output to `*.prev` instead.
5. **Do not link `fct_hooks.cpp` into the tests.** State the tests need (such as `GetDiagnostics()`) lives in `fct_events.cpp`.

## Architecture

- **Loader** (`src/loader.cpp`): finds `..\..\eqgame.exe` relative to itself, waits for `eqgame.exe` to load `EQGraphicsDX9.dll` and `dinput8.dll`, runs the client-build check, then injects with `CreateRemoteThread(LoadLibraryW)`. It shows a message box, once per run, for:
  - a missing DLL;
  - the wrong folder;
  - access denied (an elevation mismatch);
  - a failed injection;
  - an untested client.

  Flags: `--auto-exit`, `--inject-once`, `--quiet`. It holds one mutex per install: `Local\TriuneFCT3D_Loader_<FNV-1a of the eqgame path>`.
- **DLL init** (`src/dllmain.cpp`): a thread waits for the two modules, runs the client-build gate, loads the config, installs the hooks and registers `/fct`.
- **Client-build gate** (`src/client_build.*`): a self-contained SHA-256 (no bcrypt import) of the files `eqgame.exe` and `EQGraphicsDX9.dll` were loaded from, compared with `kTestedEqGame[]` / `kTestedEqGfx[]`. On a mismatch, no hooks are installed. `/fct` is still registered, because it uses only `dinput8.dll` exports, and it explains that the FCT is off. `dinput8.dll` is hashed and logged but not gated.
- **Hooks** (`src/fct_hooks.*`): three `__thiscall` hooks. Unloading drains in-flight calls, and `/fct unload` proceeds only if every site still holds the bytes we wrote. If another module patched over a site, the FCT just turns off for the session and stays loaded.
- **Events** (`src/fct_events.*`): `OnReportSuccessfulHit`, a fast chat-line parser with no regex (crits, DoTs, heals, resists, loot, sales including `[NMS] <Item> sold for <coins>.`), the `/fct` command, and diagnostics. The log is `triune_fct3d.log` next to the DLL.
- **Physics** (`src/fct_physics.*`): a 256-slot particle pool, a fixed 1/60 s tick, gravity, 0.98 drag, a camera-aligned fan, a 200-unit cull, an alpha fade over 60–100 % of the lifetime, and live tracking of each spawn's head.
- **Renderer** (`src/fct_renderer.*`): a 512x512 GDI outline font atlas (`D3DPOOL_MANAGED`), drawn with `DrawPrimitiveUP` (`XYZRHW | DIFFUSE | TEX1`). `D3DRS_ZENABLE` is toggled for occlusion.
- **Config** (`src/fct_config.*`): the `[FloatingCombat]` section of the `eqclient.ini` next to `eqgame.exe`. It is seeded with defaults on first run.
- **Version** (`src/version.h`, `src/version.rc`): `TRIUNEFCT3D_VERSION` feeds the logs, `/fct status`, the load chat line and the VERSIONINFO resource. The release script parses it, so keep its format.

## Verifying a build

`release\make_release.ps1` runs all of these. To run them by hand, with `llvm-objdump.exe` from LLVM-MinGW:

- `TriuneFCT3D_Tests.exe` should print `0 failed`.
- `llvm-objdump -p TriuneFCT3D.dll` should show `coff-i386` and only system DLL imports.
- `llvm-objdump -d --demangle TriuneFCT3D.dll` should show these `__thiscall` stack cleanups:
  - `Hook_Render3DTextObjects`: `retl $0x8`
  - `Hook_ReportSuccessfulHit`: `retl $0xc`
  - `Hook_DspChat`: `retl $0x10`

## Offsets (tested client build)

### `eqgame.exe`

PE32, ASLR, preferred base `0x00400000`. SHA-256 `4A456734AF62B465660610794780E48AC3B0161F7B96E13AEE86267C45EA49A3`.

| Name | RVA | Notes |
| --- | --- | --- |
| `pinstSpawnManager` | `0x00A641D0` | |
| `pinstLocalPlayer` | `0x009D2630` | |
| `pinstTarget` | `0x009D2648` | |
| `pinstCDisplay` | `0x009D2660` | |
| `pinstCEverQuest` | `0x00A67CCC` | `+0x5C8` is `GameState`; `5` = in game |
| `EQPlayerManager::GetSpawnByID` | `0x001996E0` | `__thiscall` |
| `CEverQuest::ReportSuccessfulHit` | `0x0012EE40` | needs the stock bytes `B8 C4 13 00 00`; `ret 0x0C` |
| `CEverQuest::dsp_chat` | `0x0011F1A0` | stock bytes `64 A1 00 00 00 00`; `ret 0x10`. Chains onto `dinput8.dll`'s `E9` detour if present |

### `EQGraphicsDX9.dll`

PE32, ASLR, preferred base `0x10000000`. SHA-256 `164FC072547AAB752567BA88BF6936D0E328C44A16A1480F340D27AEF0BA6290`.

| Name | RVA | Notes |
| --- | --- | --- |
| `g_pSceneGraph` | `0x00179108` | `+0x34` is the `CCamera*` |
| `g_pRender` | `0x0017910C` | `+0x0F08` is the `IDirect3DDevice9*` |
| `g_pTextMgr` | `0x001B88B8` | |
| 3D text render call site | `0x00097817` | exact bytes `E8 54 6B 01 00`. It sits in `CRender::RenderScene` (vtable[42]) and calls `RenderTextObjects(1, 0)` right after the 3D world and before post-effects and the 2D UI |

`0x00092170` is in `RenderBlind` (vtable[43]), which does not run during normal 3D play. Don't hook it.

### `dinput8.dll` (Triune's client add-on)

The add-on exports `AddCommand`, `RemoveCommand` and `WriteChatColor`, all `__cdecl`. It supports native DX9 (the default) and the `nmsdx11` DX9-over-DX11 wrapper. TriuneFCT3D has been verified only on native DX9.

## When Triune updates the client

1. Run `TriuneFCT3D_Tests.exe`. The signature tests and "Local client build is a tested build" fail, and the new hashes are printed.
2. Re-verify every RVA in `src/eq_offsets.h` and the byte signatures in `src/fct_hooks.cpp` against the new files.
3. Only then add the new hashes to `src/client_build.cpp`, bump `src/version.h`, rebuild, and run `release\make_release.ps1`.
