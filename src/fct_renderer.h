#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>
#include "eq_offsets.h"
#include "fct_config.h"
#include "fct_physics.h"

namespace TriuneFCT3D {

struct FctVertex {
    float    x, y, z, rhw;
    D3DCOLOR color;
    float    u, v;
};

static constexpr DWORD kFctFvf = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1;

class FctRenderer {
public:
    FctRenderer() = default;
    ~FctRenderer();

    void RenderFrame(IDirect3DDevice9* pDevice, const CCamera* cam,
                     const FctParticlePool& pool, const FctConfig& cfg);
    void ReleaseResources();

    void InvalidateFont() { fontDirty_ = true; }

private:
    struct GlyphInfo {
        float u0 = 0.0f, v0 = 0.0f, u1 = 0.0f, v1 = 0.0f;
        float w = 0.0f, h = 0.0f;
        float advance = 0.0f;
        bool  valid = false;
    };

    static constexpr int kFirstChar = 0x20;
    static constexpr int kLastChar  = 0x7E;
    static constexpr int kCharCount = kLastChar - kFirstChar + 1;
    static constexpr int kAtlasSize = 512;
    static constexpr int kFontPx    = 36;
    static constexpr int kPadPx     = 4;

    IDirect3DDevice9*  lastDevice_ = nullptr;
    IDirect3DTexture9* atlasTex_   = nullptr;
    char               loadedFont_[64] = {};
    bool               fontDirty_  = true;
    float              lineHeight_ = 36.0f;
    GlyphInfo          glyphs_[kCharCount]{};

    bool EnsureAtlas(IDirect3DDevice9* pDevice, const char* fontName);
};

FctRenderer& GetRenderer();

} // namespace TriuneFCT3D
