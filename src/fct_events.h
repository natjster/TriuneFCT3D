#pragma once
#include "eq_offsets.h"
#include "fct_physics.h"
#include <cstdint>

namespace TriuneFCT3D {

struct ParsedChatEvent {
    bool        valid      = false;
    bool        isCrit     = false;
    bool        isCritHeal = false;
    int         amount     = 0;
    FctCategory category   = FctCategory::You;
    FctKind     kind       = FctKind::Melee;
    char        targetName[64]{};
    char        displayText[48]{};
};

struct FctDiagnostics {
    uint32_t renderFrames     = 0;
    uint32_t hitsReceived     = 0;
    uint32_t chatLines        = 0;
    uint32_t particlesSpawned = 0;
    uint32_t drawCalls        = 0;
    HRESULT  lastDrawHr       = 0;
    int      lastGameState    = -1;
    uint32_t lastVpW          = 0;
    uint32_t lastVpH          = 0;
    bool     atlasReady       = false;
    bool     loggedFirstFrame = false;
    bool     loggedFirstSpawn = false;
    bool     loggedFirstDraw  = false;
    bool     loggedDrawError  = false;
    bool     loggedAtlasError = false;
};

FctDiagnostics& GetDiagnostics();

void SetLogModuleHandle(HMODULE hMod);
void LogFct(const char* fmt, ...);

void RegisterFctCommand();
void UnregisterFctCommand();
void PrintChat(const char* msg, DWORD color = 13);

void OnReportSuccessfulHit(const CombatDamage_Struct* hit);
void OnChatLine(const char* line, int color);
void __cdecl HandleFctCommand(void* pChar, const char* szLine);

// Client build status, set once by the init thread before /fct is registered.
// summary is short and shown in /fct status, e.g. "eqgame 4A456734, gfx 164FC072".
// When tested == false no hooks are installed and every /fct subcommand explains why.
void SetClientStatus(bool tested, const char* summary, const char* changedFiles);
bool IsClientTested();

// Called from the render hook (game thread). Prints the one-time
// "loaded" chat line ~3 s after the character is first in game.
void MaybeAnnounceLoaded(int gameState);

// Pure helpers exposed for unit testing
void FormatCommaInt(int value, const char* prefix, const char* suffix, char* out, size_t outSz);
bool ParseChatLineForTest(const char* line, ParsedChatEvent& outEv);

// Returns false (and starts nothing) when a hooked site was patched over by
// another module after TriuneFCT3D, so freeing the DLL would leave a dangling jump.
bool RequestUnload();

} // namespace TriuneFCT3D
