#include "fct_config.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace TriuneFCT3D {

namespace {
FctConfig g_config;

float ClampFinite(float v, float lo, float hi, float defVal) {
    if (!std::isfinite(v)) return defVal;
    return std::clamp(v, lo, hi);
}

float ReadIniFloat(const char* iniPath, const char* key, float defVal) {
    char buf[64]{};
    GetPrivateProfileStringA("FloatingCombat", key, "", buf, sizeof(buf), iniPath);
    if (buf[0] == '\0') return defVal;
    char* endPtr = nullptr;
    float v = ::strtof(buf, &endPtr);
    if (endPtr == buf || !std::isfinite(v)) return defVal;
    return v;
}

void WriteIniFloat(const char* iniPath, const char* key, float val) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.4f", val);
    WritePrivateProfileStringA("FloatingCombat", key, buf, iniPath);
}

void WriteIniInt(const char* iniPath, const char* key, int val) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%d", val);
    WritePrivateProfileStringA("FloatingCombat", key, buf, iniPath);
}
} // namespace

FctConfig& GetFctConfig() {
    return g_config;
}

void FctConfig::Sanitize() {
    youHitText     = std::clamp(youHitText, 0, 2);
    selfHitText    = std::clamp(selfHitText, 0, 2);
    otherHitText   = std::clamp(otherHitText, 0, 2);

    minVelocity    = ClampFinite(minVelocity, 0.1f, 50.0f, 3.0f);
    maxVelocity    = ClampFinite(maxVelocity, minVelocity, 50.0f, 5.5f);
    gravity        = ClampFinite(gravity, 0.0f, 50.0f, 3.5f);
    minAngle       = ClampFinite(minAngle, 0.0f, 360.0f, 65.0f);
    maxAngle       = ClampFinite(maxAngle, minAngle, 360.0f, 115.0f);

    youFontScale   = ClampFinite(youFontScale, 0.4f, 4.0f, 1.25f);
    selfFontScale  = ClampFinite(selfFontScale, 0.4f, 4.0f, 1.25f);
    otherFontScale = ClampFinite(otherFontScale, 0.4f, 4.0f, 1.25f);

    maxDistance    = ClampFinite(maxDistance, 20.0f, 1000.0f, 200.0f);
    duration       = ClampFinite(duration, 0.3f, 8.0f, 1.50f);
    drag           = ClampFinite(drag, 0.50f, 1.0f, 0.98f);
    critScale      = ClampFinite(critScale, 1.0f, 3.0f, 1.45f);

    if (fontName[0] == '\0') {
        std::snprintf(fontName, sizeof(fontName), "%s", "Segoe UI");
    } else {
        fontName[sizeof(fontName) - 1] = '\0';
    }
}

std::string ResolveEqClientIniPath() {
    char exePath[MAX_PATH]{};
    DWORD n = GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return "eqclient.ini";
    std::string dir(exePath);
    size_t pos = dir.find_last_of("\\/");
    if (pos == std::string::npos) return "eqclient.ini";
    return dir.substr(0, pos + 1) + "eqclient.ini";
}

bool LoadFctConfig(FctConfig& cfg, const char* iniPath) {
    std::string resolved = iniPath ? std::string(iniPath) : ResolveEqClientIniPath();
    const char* path = resolved.c_str();

    cfg = FctConfig{};
    cfg.enabled        = GetPrivateProfileIntA("FloatingCombat", "Enabled", 1, path) != 0;
    cfg.occlude        = GetPrivateProfileIntA("FloatingCombat", "Occlude", 1, path) != 0;
    cfg.youHitText     = static_cast<int>(GetPrivateProfileIntA("FloatingCombat", "YouHitText", 1, path));
    cfg.selfHitText    = static_cast<int>(GetPrivateProfileIntA("FloatingCombat", "SelfHitText", 1, path));
    cfg.otherHitText   = static_cast<int>(GetPrivateProfileIntA("FloatingCombat", "OtherHitText", 0, path));
    cfg.lootText       = GetPrivateProfileIntA("FloatingCombat", "LootText", 1, path) != 0;
    cfg.sellText       = GetPrivateProfileIntA("FloatingCombat", "SellText", 1, path) != 0;

    cfg.minVelocity    = ReadIniFloat(path, "MinVelocity", 3.0f);
    cfg.maxVelocity    = ReadIniFloat(path, "MaxVelocity", 5.5f);
    cfg.gravity        = ReadIniFloat(path, "Gravity", 3.5f);
    cfg.minAngle       = ReadIniFloat(path, "MinAngle", 65.0f);
    cfg.maxAngle       = ReadIniFloat(path, "MaxAngle", 115.0f);
    cfg.youFontScale   = ReadIniFloat(path, "YouFontScale", 1.25f);
    cfg.selfFontScale  = ReadIniFloat(path, "SelfFontScale", 1.25f);
    cfg.otherFontScale = ReadIniFloat(path, "OtherFontScale", 1.25f);

    cfg.maxDistance    = ReadIniFloat(path, "MaxDistance", 200.0f);
    cfg.duration       = ReadIniFloat(path, "Duration", 1.50f);
    cfg.drag           = ReadIniFloat(path, "Drag", 0.98f);
    cfg.critScale      = ReadIniFloat(path, "CritScale", 1.45f);

    char fontBuf[64]{};
    GetPrivateProfileStringA("FloatingCombat", "FontName", "Segoe UI", fontBuf, sizeof(fontBuf), path);
    std::snprintf(cfg.fontName, sizeof(cfg.fontName), "%s", fontBuf);

    cfg.Sanitize();

    // Seed [FloatingCombat] on first run if missing so the user can inspect/edit it
    if (static_cast<int>(GetPrivateProfileIntA("FloatingCombat", "Enabled", -999, path)) == -999) {
        SaveFctConfig(cfg, path);
    }
    return true;
}

bool SaveFctConfig(const FctConfig& cfg, const char* iniPath) {
    FctConfig clean = cfg;
    clean.Sanitize();
    std::string resolved = iniPath ? std::string(iniPath) : ResolveEqClientIniPath();
    const char* path = resolved.c_str();

    WriteIniInt(path, "Enabled", clean.enabled ? 1 : 0);
    WriteIniInt(path, "Occlude", clean.occlude ? 1 : 0);
    WriteIniInt(path, "YouHitText", clean.youHitText);
    WriteIniInt(path, "SelfHitText", clean.selfHitText);
    WriteIniInt(path, "OtherHitText", clean.otherHitText);
    WriteIniInt(path, "LootText", clean.lootText ? 1 : 0);
    WriteIniInt(path, "SellText", clean.sellText ? 1 : 0);

    WriteIniFloat(path, "MinVelocity", clean.minVelocity);
    WriteIniFloat(path, "MaxVelocity", clean.maxVelocity);
    WriteIniFloat(path, "Gravity", clean.gravity);
    WriteIniFloat(path, "MinAngle", clean.minAngle);
    WriteIniFloat(path, "MaxAngle", clean.maxAngle);
    WriteIniFloat(path, "YouFontScale", clean.youFontScale);
    WriteIniFloat(path, "SelfFontScale", clean.selfFontScale);
    WriteIniFloat(path, "OtherFontScale", clean.otherFontScale);

    WriteIniFloat(path, "MaxDistance", clean.maxDistance);
    WriteIniFloat(path, "Duration", clean.duration);
    WriteIniFloat(path, "Drag", clean.drag);
    WriteIniFloat(path, "CritScale", clean.critScale);
    WritePrivateProfileStringA("FloatingCombat", "FontName", clean.fontName, path);
    return true;
}

} // namespace TriuneFCT3D
