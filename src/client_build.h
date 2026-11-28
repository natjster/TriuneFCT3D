#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstddef>
#include <cstdint>

// Identifies the Triune client files TriuneFCT3D runs against. Shared by the DLL
// (which refuses to hook an untested build) and the loader (which refuses to
// inject into one). Self-contained SHA-256 so neither binary imports bcrypt.

namespace TriuneFCT3D {

struct Sha256 {
    uint32_t state[8];
    uint8_t  block[64];
    uint64_t totalBytes;
    size_t   blockLen;

    Sha256();
    void Update(const void* data, size_t len);
    void Final(uint8_t out[32]);

private:
    void Transform(const uint8_t* chunk);
};

// Uppercase hex, 64 chars + NUL.
void Sha256ToHex(const uint8_t digest[32], char outHex[65]);
bool Sha256FileHex(const wchar_t* path, char outHex[65]);

struct ModuleIdentity {
    bool  found         = false; // file could be opened and hashed
    char  sha256[65]    = {};
    DWORD timeDateStamp = 0;     // PE FileHeader.TimeDateStamp
    DWORD sizeOfImage   = 0;     // PE OptionalHeader.SizeOfImage
};

ModuleIdentity IdentifyFile(const wchar_t* path);

// Hashes of the client files this release was tested against. eqgame.exe and
// EQGraphicsDX9.dll gate hooking; dinput8.dll is only logged, because the hooks
// do not depend on its code layout and Triune updates it more often.
bool IsTestedEqGameHash(const char* hex);
bool IsTestedEqGfxHash(const char* hex);

struct ClientCheck {
    ModuleIdentity eqgame;
    ModuleIdentity gfx;
    ModuleIdentity dinput;
    bool eqgameTested = false;
    bool gfxTested    = false;

    bool Ok() const { return eqgameTested && gfxTested; }
    // "eqgame.exe", "EQGraphicsDX9.dll" or "eqgame.exe and EQGraphicsDX9.dll"
    const char* ChangedFiles() const;
};

// dinputPath may be null.
ClientCheck CheckClientFiles(const wchar_t* eqgamePath, const wchar_t* gfxPath, const wchar_t* dinputPath);

} // namespace TriuneFCT3D
