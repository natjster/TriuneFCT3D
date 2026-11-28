#include "client_build.h"
#include "eq_offsets.h"
#include "fct_config.h"
#include "fct_events.h"
#include "fct_hooks.h"
#include "fct_physics.h"
#include "fct_renderer.h"
#include "version.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>

namespace {

HMODULE g_hSelf = nullptr;
volatile bool g_stopping = false;

void ModulePath(HMODULE mod, wchar_t* out, DWORD cap) {
    out[0] = L'\0';
    DWORD n = mod ? GetModuleFileNameW(mod, out, cap) : 0;
    if (n == 0 || n >= cap) out[0] = L'\0';
}

void LogModuleIdentity(const char* name, const TriuneFCT3D::ModuleIdentity& id, HMODULE mod, const char* verdict) {
    if (!id.found) {
        TriuneFCT3D::LogFct("Client %s: could not read file (base=0x%08X) [%s]",
                            name, static_cast<unsigned>(reinterpret_cast<uintptr_t>(mod)), verdict);
        return;
    }
    TriuneFCT3D::LogFct("Client %s: sha256=%s timestamp=0x%08lX image=0x%08lX base=0x%08X [%s]",
                        name, id.sha256, id.timeDateStamp, id.sizeOfImage,
                        static_cast<unsigned>(reinterpret_cast<uintptr_t>(mod)), verdict);
}

// Identifies the running client from the files the loaded modules were mapped from.
TriuneFCT3D::ClientCheck CheckRunningClient() {
    HMODULE hExe = GetModuleHandleW(nullptr);
    HMODULE hGfx = GetModuleHandleW(L"EQGraphicsDX9.dll");
    HMODULE hDin = GetModuleHandleW(L"dinput8.dll");
    wchar_t exePath[MAX_PATH], gfxPath[MAX_PATH], dinPath[MAX_PATH];
    ModulePath(hExe, exePath, MAX_PATH);
    ModulePath(hGfx, gfxPath, MAX_PATH);
    ModulePath(hDin, dinPath, MAX_PATH);

    TriuneFCT3D::ClientCheck chk = TriuneFCT3D::CheckClientFiles(exePath, gfxPath, dinPath);
    LogModuleIdentity("eqgame.exe", chk.eqgame, hExe, chk.eqgameTested ? "tested" : "NOT TESTED");
    LogModuleIdentity("EQGraphicsDX9.dll", chk.gfx, hGfx, chk.gfxTested ? "tested" : "NOT TESTED");
    LogModuleIdentity("dinput8.dll", chk.dinput, hDin, "logged only");
    return chk;
}

DWORD WINAPI InitThread(LPVOID) {
    TriuneFCT3D::SetLogModuleHandle(g_hSelf);
    TriuneFCT3D::LogFct("TriuneFCT3D " TRIUNEFCT3D_VERSION " initializing...");

    // Wait up to 30 seconds for both EQGraphicsDX9.dll and dinput8.dll
    bool ready = false;
    for (int i = 0; i < 300 && !g_stopping; ++i) {
        if (GetModuleHandleA("EQGraphicsDX9.dll") && GetModuleHandleA("dinput8.dll")) {
            ready = true;
            break;
        }
        Sleep(100);
    }

    if (!ready || g_stopping) {
        TriuneFCT3D::LogFct("Aborted init (stopping=%d)", g_stopping ? 1 : 0);
        return 0;
    }

    // Give dinput8.dll a moment to finish installing its own dsp_chat detour
    Sleep(500);

    TriuneFCT3D::ClientCheck chk = CheckRunningClient();
    char summary[96];
    std::snprintf(summary, sizeof(summary), "eqgame %.8s, gfx %.8s",
                  chk.eqgame.found ? chk.eqgame.sha256 : "unknown",
                  chk.gfx.found ? chk.gfx.sha256 : "unknown");
    TriuneFCT3D::SetClientStatus(chk.Ok(), summary, chk.ChangedFiles());

    if (!chk.Ok()) {
        // Fail safe: an untested client may have moved any of the offsets in eq_offsets.h.
        // Patch nothing; /fct (a dinput8.dll export, independent of those offsets) explains.
        TriuneFCT3D::LogFct("Client build not tested with TriuneFCT3D " TRIUNEFCT3D_VERSION
                            " (%s changed). FCT disabled: no hooks installed.", chk.ChangedFiles());
        TriuneFCT3D::RegisterFctCommand();
        TriuneFCT3D::LogFct("Startup complete (hooks=NONE, untested client build)");
        return 0;
    }

    TriuneFCT3D::LoadFctConfig(TriuneFCT3D::GetFctConfig());
    bool ok = TriuneFCT3D::InstallHooks();
    TriuneFCT3D::RegisterFctCommand();

    TriuneFCT3D::LogFct("Startup complete (hooks=%s)", ok ? "OK" : "PARTIAL/FAILED");
    return 0;
}

DWORD WINAPI UnloadThread(LPVOID) {
    // Started from the /fct handler on the game thread: let that handler return into
    // dinput8.dll before the command is unregistered and our code is freed.
    Sleep(250);
    g_stopping = true;
    TriuneFCT3D::UnregisterFctCommand();
    if (!TriuneFCT3D::UninstallHooks()) {
        // A hook site was patched over between the /fct unload check and now.
        // Freeing the DLL would leave someone else's jump pointing into freed memory.
        TriuneFCT3D::LogFct("Unload cancelled; DLL stays loaded until the game exits.");
        return 0;
    }
    Sleep(100);
    FreeLibraryAndExitThread(g_hSelf, 0);
    return 0;
}

} // namespace

namespace TriuneFCT3D {
bool RequestUnload() {
    if (!HooksStillOurs()) {
        LogFct("Unload refused: a hook site was patched over by another module after TriuneFCT3D.");
        return false;
    }
    HANDLE h = CreateThread(nullptr, 0, UnloadThread, nullptr, 0, nullptr);
    if (h) CloseHandle(h);
    return h != nullptr;
}
} // namespace TriuneFCT3D

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        g_hSelf = hModule;
        DisableThreadLibraryCalls(hModule);
        HANDLE h = CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
        if (h) CloseHandle(h);
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        g_stopping = true;
        if (lpReserved == nullptr) {
            TriuneFCT3D::UnregisterFctCommand();
            TriuneFCT3D::UninstallHooks();
        }
    }
    return TRUE;
}
