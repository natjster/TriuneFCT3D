#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace TriuneFCT3D {

// ---------------------------------------------------------------------------
// Verified RVAs in eqgame.exe (RoF2 May 11, 2013, preferred base 0x00400000)
// ---------------------------------------------------------------------------
constexpr uintptr_t RVA_pinstSpawnManager    = 0x00A641D0;
constexpr uintptr_t RVA_pinstLocalPlayer     = 0x009D2630;
constexpr uintptr_t RVA_pinstTarget          = 0x009D2648;
constexpr uintptr_t RVA_pinstCDisplay        = 0x009D2660;
constexpr uintptr_t RVA_pinstCEverQuest      = 0x00A67CCC;
constexpr uintptr_t RVA_GetSpawnByID         = 0x001996E0;
constexpr uintptr_t RVA_ReportSuccessfulHit  = 0x0012EE40;
constexpr uintptr_t RVA_dsp_chat             = 0x0011F1A0;

constexpr uintptr_t OFF_CEverQuest_GameState = 0x5C8;
constexpr int       GAME_STATE_INGAME        = 5;

// ---------------------------------------------------------------------------
// Verified RVAs in EQGraphicsDX9.dll (preferred base 0x10000000)
// ---------------------------------------------------------------------------
constexpr uintptr_t RVA_g_pSceneGraph        = 0x00179108;
constexpr uintptr_t RVA_g_pRender            = 0x0017910C;
constexpr uintptr_t RVA_g_pTextMgr           = 0x001B88B8;
constexpr uintptr_t RVA_Render3DTextCall     = 0x00097817;

constexpr uintptr_t OFF_CSceneGraph_pCamera  = 0x34;
constexpr uintptr_t OFF_CRender_pD3DDevice   = 0x0F08;
constexpr uintptr_t OFF_CActor_pNameSprite   = 0x204;
constexpr uintptr_t OFF_CNameSprite_pDag     = 0x8C;
constexpr uintptr_t OFF_CDag_WorldX          = 0xD0;
constexpr uintptr_t OFF_CDag_WorldY          = 0xD4;
constexpr uintptr_t OFF_CDag_WorldZ          = 0xD8;

// ---------------------------------------------------------------------------
// Packed CombatDamage_Struct (eqgame + 0x12EE40 / HandleDeath + 0x132E40)
// ---------------------------------------------------------------------------
#pragma pack(push, 1)
struct CombatDamage_Struct {
    uint16_t target;    // +0x00
    uint16_t source;    // +0x02
    uint8_t  type;      // +0x04 (0xE7 = 231 = non-melee spell/heal; < 0xE7 = melee skill)
    int32_t  spell_id;  // +0x05
    int32_t  damage;    // +0x09 (> 0 = damage; < 0 & type==0xE7 = heal; <= 0 & melee = miss/deflect)
    uint8_t  pad[12];   // +0x0D..+0x18
    uint8_t  flag19;    // +0x19
    int32_t  extra1a;   // +0x1A
};
#pragma pack(pop)

static_assert(offsetof(CombatDamage_Struct, target) == 0x00, "target offset");
static_assert(offsetof(CombatDamage_Struct, source) == 0x02, "source offset");
static_assert(offsetof(CombatDamage_Struct, type) == 0x04, "type offset");
static_assert(offsetof(CombatDamage_Struct, spell_id) == 0x05, "spell_id offset");
static_assert(offsetof(CombatDamage_Struct, damage) == 0x09, "damage offset");
static_assert(offsetof(CombatDamage_Struct, flag19) == 0x19, "flag19 offset");
static_assert(offsetof(CombatDamage_Struct, extra1a) == 0x1A, "extra1a offset");

// ---------------------------------------------------------------------------
// EQPlayer (spawn struct in eqgame.exe)
// ---------------------------------------------------------------------------
struct EQPlayer {
    uint8_t   pad00[0x08];
    EQPlayer* pNext;            // +0x008
    uint8_t   pad0C[0x64 - 0x0C];
    float     WorldX;           // +0x064 (EQ Y, matches CCamera coord 0)
    float     WorldY;           // +0x068 (EQ X, matches CCamera coord 1)
    float     WorldZ;           // +0x06C (EQ Z, matches CCamera coord 2)
    uint8_t   pad70[0xA4 - 0x70];
    char      Name[64];         // +0x0A4
    char      DisplayedName[64];// +0x0E4
    uint8_t   pad124[1];
    uint8_t   Type;             // +0x125 (0=PC, 1=NPC, 2=Corpse)
    uint8_t   pad126[0x138 - 0x126];
    float     AvatarHeight;     // +0x138
    uint8_t   pad13C[0x148 - 0x13C];
    uint32_t  SpawnID;          // +0x148
    uint8_t   pad14C[0x2B4 - 0x14C];
    uint32_t  PetID;            // +0x2B4
    uint8_t   pad2B8[0x38C - 0x2B8];
    uint32_t  MasterID;         // +0x38C
    uint8_t   pad390[0x3DC - 0x390];
    uint8_t   HasMaster;        // +0x3DC
    uint8_t   pad3DD[0x101C - 0x3DD];
    void*     pActor;           // +0x101C
};

static_assert(offsetof(EQPlayer, pNext) == 0x008, "pNext offset");
static_assert(offsetof(EQPlayer, WorldX) == 0x064, "WorldX offset");
static_assert(offsetof(EQPlayer, WorldY) == 0x068, "WorldY offset");
static_assert(offsetof(EQPlayer, WorldZ) == 0x06C, "WorldZ offset");
static_assert(offsetof(EQPlayer, Name) == 0x0A4, "Name offset");
static_assert(offsetof(EQPlayer, DisplayedName) == 0x0E4, "DisplayedName offset");
static_assert(offsetof(EQPlayer, Type) == 0x125, "Type offset");
static_assert(offsetof(EQPlayer, AvatarHeight) == 0x138, "AvatarHeight offset");
static_assert(offsetof(EQPlayer, SpawnID) == 0x148, "SpawnID offset");
static_assert(offsetof(EQPlayer, PetID) == 0x2B4, "PetID offset");
static_assert(offsetof(EQPlayer, MasterID) == 0x38C, "MasterID offset");
static_assert(offsetof(EQPlayer, HasMaster) == 0x3DC, "HasMaster offset");
static_assert(offsetof(EQPlayer, pActor) == 0x101C, "pActor offset");

// ---------------------------------------------------------------------------
// CCamera (EQGraphicsDX9.dll)
// ---------------------------------------------------------------------------
struct CCamera {
    uint8_t pad00[0x0C];
    float   nearClip;   // +0x0C
    float   projQ;      // +0x10 (F / (F - N))
    float   farClip;    // +0x14
    uint8_t pad18[0x30 - 0x18];
    float   viewLeft;   // +0x30
    float   viewTop;    // +0x34
    float   halfW;      // +0x38
    float   halfH;      // +0x3C
    uint8_t pad40[0x48 - 0x40];
    float   m48;        // +0x48 (forward.x)
    uint8_t pad4C[0x54 - 0x4C];
    float   m54;        // +0x54 (forward.y)
    uint8_t pad58[0x60 - 0x58];
    float   m60;        // +0x60 (forward.z)
    uint8_t pad64[0x6C - 0x64];
    float   m6c;        // +0x6C (FOV-scaled right.x)
    float   m70;        // +0x70 (FOV-scaled right.y)
    float   m74;        // +0x74 (FOV-scaled right.z)
    float   m78;        // +0x78 (FOV-scaled up.x)
    float   m7c;        // +0x7C (FOV-scaled up.y)
    float   m80;        // +0x80 (FOV-scaled up.z)
    uint8_t pad84[0xBC - 0x84];
    float   posX;       // +0xBC
    float   posY;       // +0xC0
    float   posZ;       // +0xC4
    int32_t viewportW;  // +0xC8
    int32_t viewportH;  // +0xCC
};

static_assert(offsetof(CCamera, nearClip) == 0x0C, "nearClip offset");
static_assert(offsetof(CCamera, projQ) == 0x10, "projQ offset");
static_assert(offsetof(CCamera, farClip) == 0x14, "farClip offset");
static_assert(offsetof(CCamera, viewLeft) == 0x30, "viewLeft offset");
static_assert(offsetof(CCamera, viewTop) == 0x34, "viewTop offset");
static_assert(offsetof(CCamera, halfW) == 0x38, "halfW offset");
static_assert(offsetof(CCamera, halfH) == 0x3C, "halfH offset");
static_assert(offsetof(CCamera, m48) == 0x48, "m48 offset");
static_assert(offsetof(CCamera, m54) == 0x54, "m54 offset");
static_assert(offsetof(CCamera, m60) == 0x60, "m60 offset");
static_assert(offsetof(CCamera, m6c) == 0x6C, "m6c offset");
static_assert(offsetof(CCamera, m78) == 0x78, "m78 offset");
static_assert(offsetof(CCamera, posX) == 0xBC, "posX offset");
static_assert(offsetof(CCamera, viewportW) == 0xC8, "viewportW offset");
static_assert(offsetof(CCamera, viewportH) == 0xCC, "viewportH offset");

// ---------------------------------------------------------------------------
// Module bases & runtime accessors
// ---------------------------------------------------------------------------
inline uintptr_t EqGameBase() {
    static uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    return base;
}

inline uintptr_t EqGfxBase() {
    uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleA("EQGraphicsDX9.dll"));
    return base;
}

inline bool IsValidPtr(const void* p) {
    return reinterpret_cast<uintptr_t>(p) >= 0x10000u;
}

inline int GetGameState() {
    auto** ppEq = reinterpret_cast<uint8_t**>(EqGameBase() + RVA_pinstCEverQuest);
    if (!IsValidPtr(ppEq) || !IsValidPtr(*ppEq)) return -1;
    return *reinterpret_cast<const int*>(*ppEq + OFF_CEverQuest_GameState);
}

inline EQPlayer* GetLocalPlayer() {
    auto** pp = reinterpret_cast<EQPlayer**>(EqGameBase() + RVA_pinstLocalPlayer);
    return (IsValidPtr(pp) && IsValidPtr(*pp)) ? *pp : nullptr;
}

inline EQPlayer* GetTarget() {
    auto** pp = reinterpret_cast<EQPlayer**>(EqGameBase() + RVA_pinstTarget);
    return (IsValidPtr(pp) && IsValidPtr(*pp)) ? *pp : nullptr;
}

inline EQPlayer* GetSpawnByID(uint16_t id) {
    if (id == 0) return nullptr;
    auto** ppMgr = reinterpret_cast<void**>(EqGameBase() + RVA_pinstSpawnManager);
    if (!IsValidPtr(ppMgr) || !IsValidPtr(*ppMgr)) return nullptr;
    using GetSpawnByIDFn = EQPlayer*(__attribute__((thiscall))*)(void* pMgr, int spawnId);
    auto fn = reinterpret_cast<GetSpawnByIDFn>(EqGameBase() + RVA_GetSpawnByID);
    return fn(*ppMgr, static_cast<int>(id));
}

inline bool NameMatchesSpawn(const EQPlayer* pSpawn, const char* name) {
    if (!IsValidPtr(pSpawn) || !name || !name[0]) return false;
    if (_stricmp(pSpawn->DisplayedName, name) == 0) return true;
    if (_stricmp(pSpawn->Name, name) == 0) return true;
    // EQ DisplayedName replaces '_' with ' ', whereas Name may have trailing digits like "a_goblin00"
    char clean[64];
    size_t i = 0;
    for (; i < 63 && pSpawn->Name[i]; ++i) {
        char c = pSpawn->Name[i];
        clean[i] = (c == '_') ? ' ' : c;
    }
    clean[i] = '\0';
    while (i > 0 && clean[i - 1] >= '0' && clean[i - 1] <= '9') {
        clean[--i] = '\0';
    }
    return _stricmp(clean, name) == 0;
}

inline EQPlayer* FindSpawnByName(const char* name, bool preferTarget = true) {
    if (!name || !name[0]) return nullptr;
    if (preferTarget) {
        EQPlayer* tgt = GetTarget();
        if (tgt && NameMatchesSpawn(tgt, name)) return tgt;
    }
    auto** ppMgr = reinterpret_cast<uint8_t**>(EqGameBase() + RVA_pinstSpawnManager);
    if (!IsValidPtr(ppMgr) || !IsValidPtr(*ppMgr)) return nullptr;
    EQPlayer* cur = *reinterpret_cast<EQPlayer**>(*ppMgr + 0x08);
    EQPlayer* best = nullptr;
    float bestDistSq = 1e30f;
    EQPlayer* me = GetLocalPlayer();
    for (int iter = 0; iter < 4096 && IsValidPtr(cur); ++iter) {
        if (NameMatchesSpawn(cur, name)) {
            if (!me) return cur;
            float dx = cur->WorldX - me->WorldX;
            float dy = cur->WorldY - me->WorldY;
            float dz = cur->WorldZ - me->WorldZ;
            float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 < bestDistSq) {
                bestDistSq = d2;
                best = cur;
            }
        }
        cur = cur->pNext;
    }
    return best;
}

inline CCamera* GetCamera() {
    uintptr_t gfx = EqGfxBase();
    if (!gfx) return nullptr;
    auto** ppSG = reinterpret_cast<uint8_t**>(gfx + RVA_g_pSceneGraph);
    if (!IsValidPtr(ppSG) || !IsValidPtr(*ppSG)) return nullptr;
    auto* pCam = *reinterpret_cast<CCamera**>(*ppSG + OFF_CSceneGraph_pCamera);
    return IsValidPtr(pCam) ? pCam : nullptr;
}

inline bool TryGetSpawnHeadPos(const EQPlayer* pSpawn, float& wx, float& wy, float& wz) {
    if (!IsValidPtr(pSpawn)) return false;
    float baseX = pSpawn->WorldX;
    float baseY = pSpawn->WorldY;
    float baseZ = pSpawn->WorldZ;
    if (!std::isfinite(baseX) || !std::isfinite(baseY) || !std::isfinite(baseZ)) return false;

    float h = (std::isfinite(pSpawn->AvatarHeight) && pSpawn->AvatarHeight > 0.5f && pSpawn->AvatarHeight < 100.0f)
                  ? pSpawn->AvatarHeight
                  : 5.5f;
    wx = baseX;
    wy = baseY;
    wz = baseZ + h + 1.5f;

    // Try exact HEAD_NAME bone position from EQGraphicsDX9 CActor -> CNameStringSprite -> CDag
    const auto* actor = static_cast<const uint8_t*>(pSpawn->pActor);
    if (IsValidPtr(actor)) {
        const auto* pNameSprite = *reinterpret_cast<const uint8_t* const*>(actor + OFF_CActor_pNameSprite);
        if (IsValidPtr(pNameSprite)) {
            const auto* pDag = *reinterpret_cast<const uint8_t* const*>(pNameSprite + OFF_CNameSprite_pDag);
            if (IsValidPtr(pDag)) {
                float hx = *reinterpret_cast<const float*>(pDag + OFF_CDag_WorldX);
                float hy = *reinterpret_cast<const float*>(pDag + OFF_CDag_WorldY);
                float hz = *reinterpret_cast<const float*>(pDag + OFF_CDag_WorldZ);
                if (std::isfinite(hx) && std::isfinite(hy) && std::isfinite(hz)) {
                    float dx = hx - baseX;
                    float dy = hy - baseY;
                    float dz = hz - baseZ;
                    if (dx * dx + dy * dy + dz * dz < 1600.0f) { // within 40 units of spawn
                        wx = hx;
                        wy = hy;
                        wz = hz + 0.5f;
                    }
                }
            }
        }
    }
    return true;
}

inline bool ProjectWorldToScreen(const CCamera* cam, float wx, float wy, float wz,
                                 float& outScreenX, float& outScreenY,
                                 float& outNdcZ, float& outRhw, float& outVz) {
    if (!cam || cam->halfW <= 0.0f || cam->halfH <= 0.0f) return false;
    float dx = wx - cam->posX;
    float dy = wy - cam->posY;
    float dz = wz - cam->posZ;
    float vx = dx * cam->m6c + dy * cam->m70 + dz * cam->m74;
    float vy = dx * cam->m78 + dy * cam->m7c + dz * cam->m80;
    float vz = dx * cam->m48 + dy * cam->m54 + dz * cam->m60;
    float minNear = (cam->nearClip > 1.0f) ? cam->nearClip : 1.0f;
    if (vz <= minNear) return false;
    float invZ = 1.0f / vz;
    outScreenX = cam->viewLeft + cam->halfW + (vx * cam->halfW) * invZ;
    outScreenY = cam->viewTop + cam->halfH - (vy * cam->halfH) * invZ;
    float zDepth = std::max(minNear + 0.05f, vz - 1.5f);
    float z = cam->projQ - (cam->nearClip * cam->projQ) / zDepth;
    outNdcZ = std::clamp(z, 0.0001f, 0.9999f);
    outRhw = invZ;
    outVz = vz;
    return std::isfinite(outScreenX) && std::isfinite(outScreenY);
}

} // namespace TriuneFCT3D
