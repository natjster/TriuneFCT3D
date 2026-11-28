#include "fct_hooks.h"
#include "eq_offsets.h"
#include "fct_config.h"
#include "fct_events.h"
#include "fct_physics.h"
#include "fct_renderer.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <atomic>
#include <cstring>

namespace TriuneFCT3D {

namespace {

using Render3DTextFn = void(__attribute__((thiscall))*)(void* textMgr, int b3DNames, int bFlag2);
using ReportHitFn    = void(__attribute__((thiscall))*)(void* pEq, const CombatDamage_Struct* hit, int arg2, int arg3);
using DspChatFn      = void(__attribute__((thiscall))*)(void* pEq, const char* line, int color, int bLog, int bUnk);

Render3DTextFn g_origRender3DText = nullptr;
ReportHitFn    g_origReportHit    = nullptr;
DspChatFn      g_origDspChat      = nullptr;

uint8_t* g_trampReportHit = nullptr;
uint8_t* g_trampDspChat   = nullptr;

// Original bytes saved for clean uninstall, plus the exact bytes we wrote so
// uninstall can tell whether another module has since patched over us.
uintptr_t g_renderCallSite = 0;
int32_t   g_origRenderRel  = 0;
int32_t   g_ourRenderRel   = 0;
bool      g_renderHooked   = false;

uintptr_t g_reportSite     = 0;
uint8_t   g_origReportBytes[5]{};
uint8_t   g_ourReportBytes[5]{};
bool      g_reportHooked   = false;

uintptr_t g_dspSite        = 0;
bool      g_dspChained     = false;
int32_t   g_origDspRel     = 0;
uint8_t   g_origDspBytes[6]{};
uint8_t   g_ourDspBytes[6]{};   // chained: bytes 1..4 hold our rel32; standalone: all 6
bool      g_dspHooked      = false;

// Set when a site could not be restored on unload: hooks then only forward to the originals.
volatile bool g_passThrough = false;

std::atomic<long> g_activeHookCalls{0};
LARGE_INTEGER     g_qpcFreq{};
LARGE_INTEGER     g_qpcLast{};
bool              g_qpcInit = false;

struct HookScopeGuard {
    HookScopeGuard()  { g_activeHookCalls.fetch_add(1, std::memory_order_acquire); }
    ~HookScopeGuard() { g_activeHookCalls.fetch_sub(1, std::memory_order_release); }
};

bool WriteCodeBytes(uintptr_t addr, const void* src, size_t len) {
    DWORD oldProt = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(addr), len, PAGE_EXECUTE_READWRITE, &oldProt)) {
        return false;
    }
    std::memcpy(reinterpret_cast<void*>(addr), src, len);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<const void*>(addr), len);
    DWORD dummy = 0;
    VirtualProtect(reinterpret_cast<void*>(addr), len, oldProt, &dummy);
    return true;
}

uint8_t* AllocTrampoline(const uint8_t* stolen, size_t stolenLen, uintptr_t resumeAddr) {
    auto* mem = static_cast<uint8_t*>(
        VirtualAlloc(nullptr, stolenLen + 5, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!mem) return nullptr;
    std::memcpy(mem, stolen, stolenLen);
    mem[stolenLen] = 0xE9;
    int32_t rel = static_cast<int32_t>(resumeAddr - (reinterpret_cast<uintptr_t>(mem) + stolenLen + 5));
    std::memcpy(mem + stolenLen + 1, &rel, 4);
    FlushInstructionCache(GetCurrentProcess(), mem, stolenLen + 5);
    return mem;
}

float ComputeDeltaSeconds() {
    if (!g_qpcInit) {
        QueryPerformanceFrequency(&g_qpcFreq);
        QueryPerformanceCounter(&g_qpcLast);
        g_qpcInit = true;
        return 1.0f / 60.0f;
    }
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    double dt = static_cast<double>(now.QuadPart - g_qpcLast.QuadPart) / static_cast<double>(g_qpcFreq.QuadPart);
    g_qpcLast = now;
    if (dt <= 0.0 || dt > 0.25) return 1.0f / 60.0f;
    return static_cast<float>(dt);
}

IDirect3DDevice9* GetD3DDeviceFromGfx() {
    uintptr_t gfx = EqGfxBase();
    if (!gfx) return nullptr;
    auto** ppRender = reinterpret_cast<uint8_t**>(gfx + RVA_g_pRender);
    if (!IsValidPtr(ppRender) || !IsValidPtr(*ppRender)) return nullptr;
    auto* pDev = *reinterpret_cast<IDirect3DDevice9**>(*ppRender + OFF_CRender_pD3DDevice);
    return IsValidPtr(pDev) ? pDev : nullptr;
}

void __attribute__((thiscall)) Hook_Render3DTextObjects(void* textMgr, int b3DNames, int bFlag2) {
    HookScopeGuard guard;
    if (g_origRender3DText) {
        g_origRender3DText(textMgr, b3DNames, bFlag2);
    }
    if (b3DNames != 0 && !g_passThrough) {
        FctDiagnostics& diag = GetDiagnostics();
        ++diag.renderFrames;
        diag.lastGameState = GetGameState();
        MaybeAnnounceLoaded(diag.lastGameState);

        const FctConfig& cfg = GetFctConfig();
        float dt = ComputeDeltaSeconds();
        IDirect3DDevice9* pDev = GetD3DDeviceFromGfx();
        CCamera* pCam = GetCamera();

        if (!diag.loggedFirstFrame) {
            diag.loggedFirstFrame = true;
            D3DVIEWPORT9 vp{};
            if (pDev && SUCCEEDED(pDev->GetViewport(&vp))) {
                diag.lastVpW = vp.Width;
                diag.lastVpH = vp.Height;
            }
            LogFct("First 3D frame: gs=%d dev=%p cam=%p vp=%ux%u camVp=%dx%d",
                   diag.lastGameState, static_cast<void*>(pDev), static_cast<void*>(pCam),
                   diag.lastVpW, diag.lastVpH,
                   pCam ? pCam->viewportW : -1, pCam ? pCam->viewportH : -1);
        }

        if (cfg.enabled) {
            GetParticlePool().Step(dt, cfg, true);
            if (pDev && pCam) {
                GetRenderer().RenderFrame(pDev, pCam, GetParticlePool(), cfg);
            }
        }
    }
}

void __attribute__((thiscall)) Hook_ReportSuccessfulHit(void* pEq, const CombatDamage_Struct* hit, int arg2, int arg3) {
    HookScopeGuard guard;
    if (!g_passThrough) OnReportSuccessfulHit(hit);
    if (g_origReportHit) {
        g_origReportHit(pEq, hit, arg2, arg3);
    }
}

void __attribute__((thiscall)) Hook_DspChat(void* pEq, const char* line, int color, int bLog, int bUnk) {
    HookScopeGuard guard;
    if (!g_passThrough) OnChatLine(line, color);
    if (g_origDspChat) {
        g_origDspChat(pEq, line, color, bLog, bUnk);
    }
}

} // namespace

bool InstallHooks() {
    uintptr_t gfxBase = EqGfxBase();
    uintptr_t eqBase  = EqGameBase();
    if (!gfxBase || !eqBase) {
        LogFct("ERROR: Missing module base (eqgame=0x%08X, EQGraphicsDX9=0x%08X)",
               static_cast<unsigned>(eqBase), static_cast<unsigned>(gfxBase));
        return false;
    }

    // 1. EQGraphicsDX9 + 0x097817: E8 54 6B 01 00 -> call g_TextMgr::RenderTextObjects(1, 0) in CRender::RenderScene
    g_renderCallSite = gfxBase + RVA_Render3DTextCall;
    const auto* rBytes = reinterpret_cast<const uint8_t*>(g_renderCallSite);
    static constexpr uint8_t kExpectedRenderCall[5] = { 0xE8, 0x54, 0x6B, 0x01, 0x00 };
    // Exact bytes only: any other E8 here could be an unrelated call after a client update.
    if (std::memcmp(rBytes, kExpectedRenderCall, 5) == 0) {
        int32_t origRel = 0;
        std::memcpy(&origRel, rBytes + 1, 4);
        g_origRenderRel = origRel;
        g_origRender3DText = reinterpret_cast<Render3DTextFn>(g_renderCallSite + 5 + origRel);
        int32_t newRel = static_cast<int32_t>(
            reinterpret_cast<uintptr_t>(&Hook_Render3DTextObjects) - (g_renderCallSite + 5));
        g_ourRenderRel = newRel;
        if (WriteCodeBytes(g_renderCallSite + 1, &newRel, 4)) {
            g_renderHooked = true;
            LogFct("Hooked Render3DTextObjects at 0x%08X (orig=0x%08X)",
                   static_cast<unsigned>(g_renderCallSite),
                   static_cast<unsigned>(reinterpret_cast<uintptr_t>(g_origRender3DText)));
        }
    } else {
        LogFct("WARNING: Render3DTextObjects signature mismatch at 0x%08X (%02X %02X %02X %02X %02X); hook skipped",
               static_cast<unsigned>(g_renderCallSite), rBytes[0], rBytes[1], rBytes[2], rBytes[3], rBytes[4]);
    }

    // 2. eqgame + 0x12EE40: B8 C4 13 00 00 -> ReportSuccessfulHit
    g_reportSite = eqBase + RVA_ReportSuccessfulHit;
    const auto* hBytes = reinterpret_cast<const uint8_t*>(g_reportSite);
    static constexpr uint8_t kExpectedHit[5] = { 0xB8, 0xC4, 0x13, 0x00, 0x00 };
    if (std::memcmp(hBytes, kExpectedHit, 5) == 0) {
        std::memcpy(g_origReportBytes, hBytes, 5);
        g_trampReportHit = AllocTrampoline(hBytes, 5, g_reportSite + 5);
        if (g_trampReportHit) {
            g_origReportHit = reinterpret_cast<ReportHitFn>(g_trampReportHit);
            uint8_t patch[5]{ 0xE9, 0, 0, 0, 0 };
            int32_t rel = static_cast<int32_t>(
                reinterpret_cast<uintptr_t>(&Hook_ReportSuccessfulHit) - (g_reportSite + 5));
            std::memcpy(patch + 1, &rel, 4);
            std::memcpy(g_ourReportBytes, patch, 5);
            if (WriteCodeBytes(g_reportSite, patch, 5)) {
                g_reportHooked = true;
                LogFct("Hooked ReportSuccessfulHit at 0x%08X", static_cast<unsigned>(g_reportSite));
            }
        }
    } else {
        LogFct("WARNING: ReportSuccessfulHit signature mismatch at 0x%08X", static_cast<unsigned>(g_reportSite));
    }

    // 3. eqgame + 0x11F1A0: CEverQuest::dsp_chat (chain cleanly onto dinput8.dll's E9 detour if present!)
    g_dspSite = eqBase + RVA_dsp_chat;
    const auto* dBytes = reinterpret_cast<const uint8_t*>(g_dspSite);
    static constexpr uint8_t kExpectedDsp[6] = { 0x64, 0xA1, 0x00, 0x00, 0x00, 0x00 };
    if (dBytes[0] == 0xE9) {
        int32_t prevRel = 0;
        std::memcpy(&prevRel, dBytes + 1, 4);
        g_origDspRel = prevRel;
        g_origDspChat = reinterpret_cast<DspChatFn>(g_dspSite + 5 + prevRel);
        int32_t newRel = static_cast<int32_t>(
            reinterpret_cast<uintptr_t>(&Hook_DspChat) - (g_dspSite + 5));
        g_ourDspBytes[0] = 0xE9;
        std::memcpy(g_ourDspBytes + 1, &newRel, 4);
        if (WriteCodeBytes(g_dspSite + 1, &newRel, 4)) {
            g_dspChained = true;
            g_dspHooked = true;
            LogFct("Hooked dsp_chat (chained before dinput8 detour 0x%08X) at 0x%08X",
                   static_cast<unsigned>(reinterpret_cast<uintptr_t>(g_origDspChat)),
                   static_cast<unsigned>(g_dspSite));
        }
    } else if (std::memcmp(dBytes, kExpectedDsp, 6) == 0) {
        std::memcpy(g_origDspBytes, dBytes, 6);
        g_trampDspChat = AllocTrampoline(dBytes, 6, g_dspSite + 6);
        if (g_trampDspChat) {
            g_origDspChat = reinterpret_cast<DspChatFn>(g_trampDspChat);
            uint8_t patch[6]{ 0xE9, 0, 0, 0, 0, 0x90 };
            int32_t rel = static_cast<int32_t>(
                reinterpret_cast<uintptr_t>(&Hook_DspChat) - (g_dspSite + 5));
            std::memcpy(patch + 1, &rel, 4);
            std::memcpy(g_ourDspBytes, patch, 6);
            if (WriteCodeBytes(g_dspSite, patch, 6)) {
                g_dspChained = false;
                g_dspHooked = true;
                LogFct("Hooked dsp_chat (standalone trampoline) at 0x%08X", static_cast<unsigned>(g_dspSite));
            }
        }
    } else {
        LogFct("WARNING: dsp_chat signature mismatch at 0x%08X (byte0=0x%02X)",
               static_cast<unsigned>(g_dspSite), dBytes[0]);
    }

    return g_renderHooked && (g_reportHooked || g_dspHooked);
}

namespace {

bool RenderSiteIsOurs() {
    const auto* p = reinterpret_cast<const uint8_t*>(g_renderCallSite);
    return p[0] == 0xE8 && std::memcmp(p + 1, &g_ourRenderRel, 4) == 0;
}

bool ReportSiteIsOurs() {
    return std::memcmp(reinterpret_cast<const void*>(g_reportSite), g_ourReportBytes, 5) == 0;
}

bool DspSiteIsOurs() {
    return std::memcmp(reinterpret_cast<const void*>(g_dspSite), g_ourDspBytes, g_dspChained ? 5 : 6) == 0;
}

} // namespace

bool HooksStillOurs() {
    if (g_renderHooked && !RenderSiteIsOurs()) return false;
    if (g_reportHooked && !ReportSiteIsOurs()) return false;
    if (g_dspHooked && !DspSiteIsOurs()) return false;
    return true;
}

bool UninstallHooks() {
    bool keptRender = false, keptReport = false, keptDsp = false;

    if (g_renderHooked) {
        if (RenderSiteIsOurs()) {
            WriteCodeBytes(g_renderCallSite + 1, &g_origRenderRel, 4);
            g_renderHooked = false;
        } else {
            keptRender = true;
        }
    }
    if (g_reportHooked) {
        if (ReportSiteIsOurs()) {
            WriteCodeBytes(g_reportSite, g_origReportBytes, 5);
            g_reportHooked = false;
        } else {
            keptReport = true;
        }
    }
    if (g_dspHooked) {
        if (DspSiteIsOurs()) {
            if (g_dspChained) {
                WriteCodeBytes(g_dspSite + 1, &g_origDspRel, 4);
            } else {
                WriteCodeBytes(g_dspSite, g_origDspBytes, 6);
            }
            g_dspHooked = false;
        } else {
            keptDsp = true;
        }
    }

    if (keptRender || keptReport || keptDsp) {
        // Someone patched over us: their code may jump into our hook, so it must stay
        // valid. Forward only, keep the trampolines, and tell the caller not to unload.
        g_passThrough = true;
        LogFct("WARNING: left hooks in place (render=%d hit=%d dsp_chat=%d): another module patched over them. "
               "Staying loaded in pass-through mode.",
               keptRender ? 1 : 0, keptReport ? 1 : 0, keptDsp ? 1 : 0);
        return false;
    }

    // Drain any in-flight hook calls before freeing trampolines
    for (int i = 0; i < 200 && g_activeHookCalls.load(std::memory_order_acquire) > 0; ++i) {
        Sleep(10);
    }

    if (g_trampReportHit) {
        VirtualFree(g_trampReportHit, 0, MEM_RELEASE);
        g_trampReportHit = nullptr;
    }
    if (g_trampDspChat) {
        VirtualFree(g_trampDspChat, 0, MEM_RELEASE);
        g_trampDspChat = nullptr;
    }

    GetRenderer().ReleaseResources();
    LogFct("Uninstalled all hooks cleanly.");
    return true;
}

} // namespace TriuneFCT3D
