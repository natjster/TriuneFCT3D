#pragma once
#include <string>

namespace TriuneFCT3D {

struct FctConfig {
    bool enabled         = true;
    bool occlude         = true;
    int  youHitText      = 1;     // 0 = Off, 1 = All, 2 = NumbersOnly
    int  selfHitText     = 1;     // 0 = Off, 1 = All, 2 = NumbersOnly
    int  otherHitText    = 0;     // 0 = Off, 1 = All, 2 = NumbersOnly
    bool lootText        = true;
    bool sellText        = true;

    float minVelocity    = 3.0f;
    float maxVelocity    = 5.5f;
    float gravity        = 3.5f;
    float minAngle       = 65.0f;
    float maxAngle       = 115.0f;
    float youFontScale   = 1.25f;
    float selfFontScale  = 1.25f;
    float otherFontScale = 1.25f;

    float maxDistance    = 200.0f; // 40000.0f sq culling
    float duration       = 1.50f;
    float drag           = 0.98f;
    float critScale      = 1.45f;
    char  fontName[64]   = "Segoe UI";

    void Sanitize();
};

std::string ResolveEqClientIniPath();
bool LoadFctConfig(FctConfig& cfg, const char* iniPath = nullptr);
bool SaveFctConfig(const FctConfig& cfg, const char* iniPath = nullptr);

FctConfig& GetFctConfig();

} // namespace TriuneFCT3D
