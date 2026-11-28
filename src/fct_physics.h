#pragma once
#include "eq_offsets.h"
#include "fct_config.h"
#include <cstdint>

namespace TriuneFCT3D {

enum class FctCategory : uint8_t {
    You   = 0,
    Self  = 1,
    Other = 2,
    Loot  = 3,
    Sell  = 4
};

enum class FctKind : uint8_t {
    Melee = 0,
    Spell,
    Dot,
    Crit,
    Pet,
    Incoming,
    Heal,
    HealCrit,
    Defense,
    Miss,
    Loot,
    Sell
};

struct FctParticle {
    bool        active        = false;
    uint16_t    anchorSpawnId = 0;
    FctCategory category      = FctCategory::You;
    FctKind     kind          = FctKind::Melee;
    uint32_t    argbColor     = 0xFFFFFFFF;
    float       baseX         = 0.0f;
    float       baseY         = 0.0f;
    float       baseZ         = 0.0f;
    float       offX          = 0.0f;
    float       offY          = 0.0f;
    float       offZ          = 0.0f;
    float       velX          = 0.0f;
    float       velY          = 0.0f;
    float       velZ          = 0.0f;
    float       age           = 0.0f;
    float       duration      = 1.50f;
    float       scale         = 1.25f;
    bool        isCrit        = false;
    char        text[48]      = {};
};

struct FctRenderSnapshot {
    float       wx        = 0.0f;
    float       wy        = 0.0f;
    float       wz        = 0.0f;
    uint32_t    argbColor = 0xFFFFFFFF;
    float       scale     = 1.0f;
    float       alpha     = 1.0f;
    bool        isCrit    = false;
    char        text[48]  = {};
};

class FctParticlePool {
public:
    static constexpr int kMaxParticles = 256;

    FctParticlePool();
    ~FctParticlePool();

    void SpawnParticle(const char* text, uint32_t argbColor, FctCategory cat, FctKind kind,
                       uint16_t anchorSpawnId, float wx, float wy, float wz,
                       const CCamera* cam, const FctConfig& cfg, bool isCrit = false);

    // Pure physics step (can be called from unit tests with resolveSpawn=false)
    void Step(float dt, const FctConfig& cfg, bool resolveSpawn = true);
    void Clear();

    int CopyRenderSnapshots(FctRenderSnapshot* out, int maxOut) const;
    int ActiveCount() const;

    // Exposed for unit tests
    static float ComputeAlpha(float age, float duration);
    static float ComputePopScale(float age, bool isCrit);

private:
    mutable CRITICAL_SECTION cs_;
    FctParticle particles_[kMaxParticles];
    float       accum_          = 0.0f;
    uint32_t    rngState_       = 0x13579BDFu;
    uint16_t    lastSpawnId_    = 0;
    DWORD       lastSpawnTick_  = 0;
    int         staggerLane_    = 0;
    const void* lastLocalPtr_   = nullptr;

    float NextRand01();
};

FctParticlePool& GetParticlePool();

} // namespace TriuneFCT3D
