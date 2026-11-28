#include "fct_physics.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace TriuneFCT3D {

namespace {
constexpr float kDegToRad = 0.017453292519943295f;
constexpr float kFixedTick = 1.0f / 60.0f;

FctParticlePool g_pool;
} // namespace

FctParticlePool& GetParticlePool() {
    return g_pool;
}

FctParticlePool::FctParticlePool() {
    InitializeCriticalSection(&cs_);
}

FctParticlePool::~FctParticlePool() {
    DeleteCriticalSection(&cs_);
}

float FctParticlePool::NextRand01() {
    uint32_t x = rngState_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rngState_ = x ? x : 0x9E3779B9u;
    return static_cast<float>(rngState_ & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

float FctParticlePool::ComputeAlpha(float age, float duration) {
    if (duration <= 0.0f) return 0.0f;
    float t = age / duration;
    if (t >= 1.0f) return 0.0f;
    if (t <= 0.6f) return 1.0f;
    return std::clamp(1.0f - (t - 0.6f) / 0.4f, 0.0f, 1.0f);
}

float FctParticlePool::ComputePopScale(float age, bool isCrit) {
    if (!isCrit) return 1.0f;
    if (age < 0.08f) {
        return 1.35f - (age / 0.08f) * 0.35f;
    }
    return 1.0f;
}

void FctParticlePool::Clear() {
    EnterCriticalSection(&cs_);
    for (auto& p : particles_) p.active = false;
    accum_ = 0.0f;
    LeaveCriticalSection(&cs_);
}

int FctParticlePool::ActiveCount() const {
    EnterCriticalSection(&cs_);
    int count = 0;
    for (const auto& p : particles_) {
        if (p.active) ++count;
    }
    LeaveCriticalSection(&cs_);
    return count;
}

void FctParticlePool::SpawnParticle(const char* text, uint32_t argbColor, FctCategory cat, FctKind kind,
                                    uint16_t anchorSpawnId, float wx, float wy, float wz,
                                    const CCamera* cam, const FctConfig& cfg, bool isCrit) {
    if (!text || !text[0] || !cfg.enabled) return;
    if (!std::isfinite(wx) || !std::isfinite(wy) || !std::isfinite(wz)) return;

    // 200-unit (40000.0 sq) distance culling against camera position
    if (cam) {
        float dx = wx - cam->posX;
        float dy = wy - cam->posY;
        float dz = wz - cam->posZ;
        float maxD = cfg.maxDistance;
        if (dx * dx + dy * dy + dz * dz > maxD * maxD) return;
    }

    // Camera right vector in XY plane for screen-readable fan arc
    float rx = 1.0f, ry = 0.0f;
    if (cam) {
        float len = std::sqrt(cam->m6c * cam->m6c + cam->m70 * cam->m70);
        if (len > 1e-4f) {
            rx = cam->m6c / len;
            ry = cam->m70 / len;
        }
    }

    EnterCriticalSection(&cs_);

    int slot = -1;
    int oldestIdx = 0;
    float maxAge = -1.0f;
    for (int i = 0; i < kMaxParticles; ++i) {
        if (!particles_[i].active) {
            slot = i;
            break;
        }
        if (particles_[i].age > maxAge) {
            maxAge = particles_[i].age;
            oldestIdx = i;
        }
    }
    if (slot < 0) slot = oldestIdx;

    // Stagger rapid simultaneous hits on the same mob so numbers don't stack identically
    DWORD now = GetTickCount();
    if (anchorSpawnId != 0 && anchorSpawnId == lastSpawnId_ && (now - lastSpawnTick_) < 140) {
        staggerLane_ = (staggerLane_ + 1) % 6;
    } else {
        staggerLane_ = 0;
    }
    lastSpawnId_ = anchorSpawnId;
    lastSpawnTick_ = now;

    static constexpr float kLaneNudge[6] = { -0.55f, 0.55f, -1.10f, 1.10f, -0.25f, 0.25f };
    float laneOffset = kLaneNudge[staggerLane_];

    float speed = cfg.minVelocity + NextRand01() * (cfg.maxVelocity - cfg.minVelocity);
    float angleDeg = cfg.minAngle + NextRand01() * (cfg.maxAngle - cfg.minAngle);
    float rad = (angleDeg - 90.0f) * kDegToRad;

    float sinA = std::sin(rad);
    float cosA = std::cos(rad);
    if (cosA < 0.25f) cosA = 0.25f;
    if (isCrit) speed *= 1.18f;

    float catScale = cfg.youFontScale;
    if (cat == FctCategory::Self) catScale = cfg.selfFontScale;
    else if (cat == FctCategory::Other) catScale = cfg.otherFontScale;
    else if (cat == FctCategory::Loot || cat == FctCategory::Sell) catScale = cfg.youFontScale * 0.92f;
    if (isCrit) catScale *= cfg.critScale;

    FctParticle& p = particles_[slot];
    p.active = true;
    p.anchorSpawnId = anchorSpawnId;
    p.category = cat;
    p.kind = kind;
    p.argbColor = argbColor;
    p.baseX = wx;
    p.baseY = wy;
    p.baseZ = wz;
    p.offX = rx * laneOffset * 0.45f;
    p.offY = ry * laneOffset * 0.45f;
    p.offZ = static_cast<float>(staggerLane_ % 3) * 0.35f;
    p.velX = rx * (sinA * speed + laneOffset * 0.8f);
    p.velY = ry * (sinA * speed + laneOffset * 0.8f);
    p.velZ = cosA * speed;
    p.age = 0.0f;
    p.duration = cfg.duration;
    p.scale = catScale;
    p.isCrit = isCrit;
    std::snprintf(p.text, sizeof(p.text), "%s", text);

    LeaveCriticalSection(&cs_);
}

void FctParticlePool::Step(float dt, const FctConfig& cfg, bool resolveSpawn) {
    if (resolveSpawn) {
        if (GetGameState() != GAME_STATE_INGAME) {
            Clear();
            return;
        }
        EQPlayer* me = GetLocalPlayer();
        if (me != lastLocalPtr_) {
            lastLocalPtr_ = me;
            Clear();
            return;
        }
    }

    if (dt <= 0.0f) return;
    if (dt > 0.1f) dt = 0.1f;

    EnterCriticalSection(&cs_);
    accum_ += dt;
    while (accum_ >= kFixedTick) {
        accum_ -= kFixedTick;
        float dragFactor = cfg.drag; // 0.98 per 1/60s tick
        for (auto& p : particles_) {
            if (!p.active) continue;
            p.age += kFixedTick;
            if (p.age >= p.duration) {
                p.active = false;
                continue;
            }
            p.velZ -= cfg.gravity * kFixedTick;
            p.velX *= dragFactor;
            p.velY *= dragFactor;
            p.offX += p.velX * kFixedTick;
            p.offY += p.velY * kFixedTick;
            p.offZ += p.velZ * kFixedTick;
        }
    }

    if (resolveSpawn) {
        for (auto& p : particles_) {
            if (!p.active || p.anchorSpawnId == 0) continue;
            EQPlayer* sp = GetSpawnByID(p.anchorSpawnId);
            if (sp && sp->Type != 2) { // Keep live tracking while alive; freeze at corpse/death spot
                float hx = 0.0f, hy = 0.0f, hz = 0.0f;
                if (TryGetSpawnHeadPos(sp, hx, hy, hz)) {
                    p.baseX = hx;
                    p.baseY = hy;
                    p.baseZ = hz;
                }
            }
        }
    }
    LeaveCriticalSection(&cs_);
}

int FctParticlePool::CopyRenderSnapshots(FctRenderSnapshot* out, int maxOut) const {
    if (!out || maxOut <= 0) return 0;
    EnterCriticalSection(&cs_);
    int n = 0;
    for (const auto& p : particles_) {
        if (!p.active) continue;
        float alpha = ComputeAlpha(p.age, p.duration);
        if (alpha <= 0.01f) continue;
        FctRenderSnapshot& s = out[n++];
        s.wx = p.baseX + p.offX;
        s.wy = p.baseY + p.offY;
        s.wz = p.baseZ + p.offZ;
        s.argbColor = p.argbColor;
        s.scale = p.scale * ComputePopScale(p.age, p.isCrit);
        s.alpha = alpha;
        s.isCrit = p.isCrit;
        std::snprintf(s.text, sizeof(s.text), "%s", p.text);
        if (n >= maxOut) break;
    }
    LeaveCriticalSection(&cs_);
    return n;
}

} // namespace TriuneFCT3D
