#include "fct_renderer.h"
#include "fct_events.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace TriuneFCT3D {

namespace {
FctRenderer g_renderer;

struct ProjectedItem {
    FctRenderSnapshot snap;
    float sx = 0.0f;
    float sy = 0.0f;
    float ndcZ = 0.5f;
    float rhw = 1.0f;
    float vz = 10.0f;
};

constexpr int kMaxVerts = 16384;
FctVertex         g_verts[kMaxVerts];
FctRenderSnapshot g_snapshots[FctParticlePool::kMaxParticles];
ProjectedItem     g_projected[FctParticlePool::kMaxParticles];
} // namespace

FctRenderer& GetRenderer() {
    return g_renderer;
}

FctRenderer::~FctRenderer() {
    ReleaseResources();
}

void FctRenderer::ReleaseResources() {
    if (atlasTex_) {
        atlasTex_->Release();
        atlasTex_ = nullptr;
    }
    lastDevice_ = nullptr;
    fontDirty_ = true;
}

bool FctRenderer::EnsureAtlas(IDirect3DDevice9* pDevice, const char* fontName) {
    if (!pDevice) return false;
    if (!fontName || !fontName[0]) fontName = "Segoe UI";

    if (pDevice != lastDevice_) {
        if (atlasTex_) {
            atlasTex_->Release();
            atlasTex_ = nullptr;
        }
        lastDevice_ = pDevice;
        fontDirty_ = true;
    }

    if (atlasTex_ && !fontDirty_ && _stricmp(loadedFont_, fontName) == 0) {
        return true;
    }

    if (atlasTex_) {
        atlasTex_->Release();
        atlasTex_ = nullptr;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = kAtlasSize;
    bmi.bmiHeader.biHeight      = -kAtlasSize;
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* dibBits = nullptr;
    HDC memDC = CreateCompatibleDC(nullptr);
    if (!memDC) return false;

    HBITMAP hBmp = CreateDIBSection(memDC, &bmi, DIB_RGB_COLORS, &dibBits, nullptr, 0);
    if (!hBmp || !dibBits) {
        DeleteDC(memDC);
        return false;
    }

    HGDIOBJ oldBmp = SelectObject(memDC, hBmp);
    std::memset(dibBits, 0, kAtlasSize * kAtlasSize * 4);

    HFONT hFont = CreateFontA(
        -kFontPx, 0, 0, 0, FW_HEAVY, FALSE, FALSE, FALSE,
        ANSI_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, fontName);
    if (!hFont) {
        SelectObject(memDC, oldBmp);
        DeleteObject(hBmp);
        DeleteDC(memDC);
        return false;
    }

    HGDIOBJ oldFont = SelectObject(memDC, hFont);
    SetBkMode(memDC, TRANSPARENT);
    SetTextColor(memDC, RGB(255, 255, 255));

    TEXTMETRICA tm{};
    GetTextMetricsA(memDC, &tm);
    int cellH = tm.tmHeight + kPadPx * 2;
    lineHeight_ = static_cast<float>(tm.tmHeight);

    int penX = kPadPx;
    int penY = kPadPx;

    for (int idx = 0; idx < kCharCount; ++idx) {
        char ch = static_cast<char>(kFirstChar + idx);
        SIZE sz{};
        GetTextExtentPoint32A(memDC, &ch, 1, &sz);

        int drawW = sz.cx;
        int boxW  = drawW + kPadPx * 2;
        int boxH  = cellH;

        if (penX + boxW + 2 >= kAtlasSize) {
            penX = kPadPx;
            penY += boxH + 2;
        }
        if (penY + boxH + 2 >= kAtlasSize) {
            glyphs_[idx].valid = false;
            continue;
        }

        TextOutA(memDC, penX + kPadPx, penY + kPadPx, &ch, 1);

        GlyphInfo& g = glyphs_[idx];
        g.u0 = static_cast<float>(penX) / static_cast<float>(kAtlasSize);
        g.v0 = static_cast<float>(penY) / static_cast<float>(kAtlasSize);
        g.u1 = static_cast<float>(penX + boxW) / static_cast<float>(kAtlasSize);
        g.v1 = static_cast<float>(penY + boxH) / static_cast<float>(kAtlasSize);
        g.w  = static_cast<float>(boxW);
        g.h  = static_cast<float>(boxH);
        g.advance = static_cast<float>(drawW) + 1.0f;
        g.valid = true;

        penX += boxW + 2;
    }
    GdiFlush();

    const auto* src = static_cast<const uint32_t*>(dibBits);
    std::vector<uint8_t> fillAlpha(kAtlasSize * kAtlasSize, 0);
    for (int i = 0; i < kAtlasSize * kAtlasSize; ++i) {
        uint32_t px = src[i];
        uint32_t r = (px >> 16) & 0xFF;
        uint32_t g = (px >> 8) & 0xFF;
        uint32_t b = px & 0xFF;
        fillAlpha[i] = static_cast<uint8_t>((r + g + b) / 3);
    }

    IDirect3DTexture9* tex = nullptr;
    HRESULT hr = pDevice->CreateTexture(
        kAtlasSize, kAtlasSize, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, nullptr);
    HRESULT lockHr = E_FAIL;

    if (SUCCEEDED(hr) && tex) {
        D3DLOCKED_RECT lr{};
        lockHr = tex->LockRect(0, &lr, nullptr, 0);
        if (SUCCEEDED(lockHr)) {
            for (int y = 0; y < kAtlasSize; ++y) {
                auto* dstRow = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(lr.pBits) + y * lr.Pitch);
                for (int x = 0; x < kAtlasSize; ++x) {
                    uint8_t fg = fillAlpha[y * kAtlasSize + x];
                    uint8_t maxNeigh = 0;
                    for (int dy = -2; dy <= 2; ++dy) {
                        int ny = y + dy;
                        if (ny < 0 || ny >= kAtlasSize) continue;
                        for (int dx = -2; dx <= 2; ++dx) {
                            if (dx * dx + dy * dy > 5) continue;
                            int nx = x + dx;
                            if (nx < 0 || nx >= kAtlasSize) continue;
                            uint8_t a = fillAlpha[ny * kAtlasSize + nx];
                            if (a > maxNeigh) maxNeigh = a;
                        }
                    }

                    uint8_t outA = (fg > maxNeigh) ? fg : maxNeigh;
                    uint8_t boostedOutA = static_cast<uint8_t>(std::min(255, static_cast<int>(outA) * 235 / 255 + (outA > 20 ? 25 : 0)));
                    if (fg > boostedOutA) boostedOutA = fg;
                    uint8_t lum = (boostedOutA > 0)
                                      ? static_cast<uint8_t>((static_cast<uint32_t>(fg) * 255u) / static_cast<uint32_t>(boostedOutA))
                                      : 0;
                    dstRow[x] = (static_cast<uint32_t>(boostedOutA) << 24) |
                                (static_cast<uint32_t>(lum) << 16) |
                                (static_cast<uint32_t>(lum) << 8) |
                                static_cast<uint32_t>(lum);
                }
            }
            tex->UnlockRect(0);
            atlasTex_ = tex;
            std::snprintf(loadedFont_, sizeof(loadedFont_), "%s", fontName);
            fontDirty_ = false;
        } else {
            tex->Release();
        }
    }

    SelectObject(memDC, oldFont);
    SelectObject(memDC, oldBmp);
    DeleteObject(hFont);
    DeleteObject(hBmp);
    DeleteDC(memDC);

    FctDiagnostics& diag = GetDiagnostics();
    diag.atlasReady = (atlasTex_ != nullptr);
    if (atlasTex_) {
        LogFct("Font atlas created (%dx%d, font=%s)", kAtlasSize, kAtlasSize, fontName);
    } else if (!diag.loggedAtlasError) {
        diag.loggedAtlasError = true;
        LogFct("ERROR: EnsureAtlas failed (CreateTexture hr=0x%08X, lockHr=0x%08X)",
               static_cast<unsigned>(hr), static_cast<unsigned>(lockHr));
    }

    return atlasTex_ != nullptr;
}

void FctRenderer::RenderFrame(IDirect3DDevice9* pDevice, const CCamera* cam,
                              const FctParticlePool& pool, const FctConfig& cfg) {
    if (!cfg.enabled || !pDevice || !cam) return;
    if (cam->viewportW <= 0 || cam->viewportH <= 0) return;

    int snapCount = pool.CopyRenderSnapshots(g_snapshots, FctParticlePool::kMaxParticles);
    if (snapCount <= 0) return;

    if (!EnsureAtlas(pDevice, cfg.fontName)) return;

    float maxDistSq = cfg.maxDistance * cfg.maxDistance;
    float minX = cam->viewLeft - 200.0f;
    float maxX = cam->viewLeft + static_cast<float>(cam->viewportW) + 200.0f;
    float minY = cam->viewTop - 120.0f;
    float maxY = cam->viewTop + static_cast<float>(cam->viewportH) + 120.0f;

    int projCount = 0;
    for (int i = 0; i < snapCount; ++i) {
        const auto& s = g_snapshots[i];
        float dx = s.wx - cam->posX;
        float dy = s.wy - cam->posY;
        float dz = s.wz - cam->posZ;
        if (dx * dx + dy * dy + dz * dz > maxDistSq) continue;

        float sx = 0.0f, sy = 0.0f, ndcZ = 0.5f, rhw = 1.0f, vz = 10.0f;
        if (!ProjectWorldToScreen(cam, s.wx, s.wy, s.wz, sx, sy, ndcZ, rhw, vz)) continue;
        if (sx < minX || sx > maxX || sy < minY || sy > maxY) continue;

        ProjectedItem& item = g_projected[projCount++];
        item.snap = s;
        item.sx   = sx;
        item.sy   = sy;
        item.ndcZ = ndcZ;
        item.rhw  = rhw;
        item.vz   = vz;
    }
    if (projCount <= 0) return;

    std::sort(g_projected, g_projected + projCount,
              [](const ProjectedItem& a, const ProjectedItem& b) { return a.vz > b.vz; });

    int vertCount = 0;
    for (int i = 0; i < projCount; ++i) {
        const ProjectedItem& item = g_projected[i];
        const char* txt = item.snap.text;

        float persp = std::clamp(26.0f / (item.vz + 14.0f), 0.55f, 1.35f);
        float pxScale = (22.0f / static_cast<float>(kFontPx)) * item.snap.scale * persp;

        float totalW = 0.0f;
        for (const char* c = txt; *c; ++c) {
            int ci = static_cast<unsigned char>(*c) - kFirstChar;
            if (ci >= 0 && ci < kCharCount && glyphs_[ci].valid) {
                totalW += glyphs_[ci].advance * pxScale;
            }
        }
        if (totalW <= 0.0f) continue;

        uint32_t baseRgb = item.snap.argbColor & 0x00FFFFFFu;
        uint32_t baseA   = (item.snap.argbColor >> 24) & 0xFFu;
        uint32_t finalA  = static_cast<uint32_t>(std::clamp(item.snap.alpha * static_cast<float>(baseA), 0.0f, 255.0f));
        D3DCOLOR col     = (finalA << 24) | baseRgb;

        float curX = std::floor(item.sx - totalW * 0.5f) - 0.5f;
        float topY = std::floor(item.sy - (lineHeight_ * pxScale) * 0.5f) - 0.5f;

        for (const char* c = txt; *c; ++c) {
            int ci = static_cast<unsigned char>(*c) - kFirstChar;
            if (ci < 0 || ci >= kCharCount || !glyphs_[ci].valid) continue;
            if (vertCount + 6 > kMaxVerts) break;

            const GlyphInfo& g = glyphs_[ci];
            float x0 = curX - static_cast<float>(kPadPx) * pxScale;
            float y0 = topY - static_cast<float>(kPadPx) * pxScale;
            float x1 = x0 + g.w * pxScale;
            float y1 = y0 + g.h * pxScale;

            g_verts[vertCount + 0] = { x0, y0, item.ndcZ, item.rhw, col, g.u0, g.v0 };
            g_verts[vertCount + 1] = { x1, y0, item.ndcZ, item.rhw, col, g.u1, g.v0 };
            g_verts[vertCount + 2] = { x1, y1, item.ndcZ, item.rhw, col, g.u1, g.v1 };

            g_verts[vertCount + 3] = { x0, y0, item.ndcZ, item.rhw, col, g.u0, g.v0 };
            g_verts[vertCount + 4] = { x1, y1, item.ndcZ, item.rhw, col, g.u1, g.v1 };
            g_verts[vertCount + 5] = { x0, y1, item.ndcZ, item.rhw, col, g.u0, g.v1 };
            vertCount += 6;

            curX += g.advance * pxScale;
        }
    }
    if (vertCount <= 0) return;

    IDirect3DBaseTexture9*        oldTex  = nullptr;
    IDirect3DVertexShader9*       oldVS   = nullptr;
    IDirect3DPixelShader9*        oldPS   = nullptr;
    IDirect3DVertexDeclaration9*  oldDecl = nullptr;
    IDirect3DVertexBuffer9*       oldVB   = nullptr;
    UINT oldVbOff = 0, oldVbStride = 0;
    DWORD oldFvf = 0;

    DWORD rsZEnable = 0, rsZWrite = 0, rsZFunc = 0;
    DWORD rsAlphaBlend = 0, rsSrcBlend = 0, rsDstBlend = 0, rsBlendOp = 0, rsSepAlpha = 0;
    DWORD rsAlphaTest = 0, rsAlphaRef = 0, rsAlphaFunc = 0;
    DWORD rsCull = 0, rsLighting = 0, rsFog = 0, rsClip = 0, rsScissor = 0, rsSrgb = 0;
    DWORD rsColorWrite = 0, rsStencil = 0, rsSpecular = 0, rsFillMode = 0;
    DWORD tss0ColorOp = 0, tss0ColorArg1 = 0, tss0ColorArg2 = 0;
    DWORD tss0AlphaOp = 0, tss0AlphaArg1 = 0, tss0AlphaArg2 = 0;
    DWORD tss0TexCoordIdx = 0, tss0TexTransform = 0;
    DWORD tss1ColorOp = 0, tss1AlphaOp = 0;
    DWORD sampMin = 0, sampMag = 0, sampU = 0, sampV = 0;

    pDevice->GetTexture(0, &oldTex);
    pDevice->GetVertexShader(&oldVS);
    pDevice->GetPixelShader(&oldPS);
    pDevice->GetVertexDeclaration(&oldDecl);
    pDevice->GetStreamSource(0, &oldVB, &oldVbOff, &oldVbStride);
    pDevice->GetFVF(&oldFvf);

    pDevice->GetRenderState(D3DRS_ZENABLE, &rsZEnable);
    pDevice->GetRenderState(D3DRS_ZWRITEENABLE, &rsZWrite);
    pDevice->GetRenderState(D3DRS_ZFUNC, &rsZFunc);
    pDevice->GetRenderState(D3DRS_ALPHABLENDENABLE, &rsAlphaBlend);
    pDevice->GetRenderState(D3DRS_SRCBLEND, &rsSrcBlend);
    pDevice->GetRenderState(D3DRS_DESTBLEND, &rsDstBlend);
    pDevice->GetRenderState(D3DRS_BLENDOP, &rsBlendOp);
    pDevice->GetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, &rsSepAlpha);
    pDevice->GetRenderState(D3DRS_ALPHATESTENABLE, &rsAlphaTest);
    pDevice->GetRenderState(D3DRS_ALPHAREF, &rsAlphaRef);
    pDevice->GetRenderState(D3DRS_ALPHAFUNC, &rsAlphaFunc);
    pDevice->GetRenderState(D3DRS_CULLMODE, &rsCull);
    pDevice->GetRenderState(D3DRS_LIGHTING, &rsLighting);
    pDevice->GetRenderState(D3DRS_FOGENABLE, &rsFog);
    pDevice->GetRenderState(D3DRS_CLIPPING, &rsClip);
    pDevice->GetRenderState(D3DRS_SCISSORTESTENABLE, &rsScissor);
    pDevice->GetRenderState(D3DRS_SRGBWRITEENABLE, &rsSrgb);
    pDevice->GetRenderState(D3DRS_COLORWRITEENABLE, &rsColorWrite);
    pDevice->GetRenderState(D3DRS_STENCILENABLE, &rsStencil);
    pDevice->GetRenderState(D3DRS_SPECULARENABLE, &rsSpecular);
    pDevice->GetRenderState(D3DRS_FILLMODE, &rsFillMode);

    pDevice->GetTextureStageState(0, D3DTSS_COLOROP, &tss0ColorOp);
    pDevice->GetTextureStageState(0, D3DTSS_COLORARG1, &tss0ColorArg1);
    pDevice->GetTextureStageState(0, D3DTSS_COLORARG2, &tss0ColorArg2);
    pDevice->GetTextureStageState(0, D3DTSS_ALPHAOP, &tss0AlphaOp);
    pDevice->GetTextureStageState(0, D3DTSS_ALPHAARG1, &tss0AlphaArg1);
    pDevice->GetTextureStageState(0, D3DTSS_ALPHAARG2, &tss0AlphaArg2);
    pDevice->GetTextureStageState(0, D3DTSS_TEXCOORDINDEX, &tss0TexCoordIdx);
    pDevice->GetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, &tss0TexTransform);
    pDevice->GetTextureStageState(1, D3DTSS_COLOROP, &tss1ColorOp);
    pDevice->GetTextureStageState(1, D3DTSS_ALPHAOP, &tss1AlphaOp);

    pDevice->GetSamplerState(0, D3DSAMP_MINFILTER, &sampMin);
    pDevice->GetSamplerState(0, D3DSAMP_MAGFILTER, &sampMag);
    pDevice->GetSamplerState(0, D3DSAMP_ADDRESSU, &sampU);
    pDevice->GetSamplerState(0, D3DSAMP_ADDRESSV, &sampV);

    pDevice->SetVertexShader(nullptr);
    pDevice->SetPixelShader(nullptr);
    pDevice->SetFVF(kFctFvf);
    pDevice->SetTexture(0, atlasTex_);

    pDevice->SetRenderState(D3DRS_ZENABLE, cfg.occlude ? D3DZB_TRUE : D3DZB_FALSE);
    pDevice->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    pDevice->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    pDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    pDevice->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    pDevice->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_ALPHATESTENABLE, TRUE);
    pDevice->SetRenderState(D3DRS_ALPHAREF, 4);
    pDevice->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_GREATER);
    pDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    pDevice->SetRenderState(D3DRS_LIGHTING, FALSE);
    pDevice->SetRenderState(D3DRS_FOGENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_CLIPPING, FALSE);
    pDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_COLORWRITEENABLE, 0x0Fu);
    pDevice->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_SPECULARENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);

    pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
    pDevice->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
    pDevice->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    pDevice->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);

    pDevice->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    pDevice->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    pDevice->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    pDevice->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);

    HRESULT hr = pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(vertCount / 3), g_verts, sizeof(FctVertex));

    FctDiagnostics& diag = GetDiagnostics();
    ++diag.drawCalls;
    diag.lastDrawHr = hr;
    if (!diag.loggedFirstDraw) {
        diag.loggedFirstDraw = true;
        LogFct("First draw: verts=%d hr=0x%08X first=(%.1f,%.1f z=%.4f vz=%.1f) occlude=%d",
               vertCount, static_cast<unsigned>(hr),
               g_projected[0].sx, g_projected[0].sy, g_projected[0].ndcZ, g_projected[0].vz,
               cfg.occlude ? 1 : 0);
    }
    if (FAILED(hr) && !diag.loggedDrawError) {
        diag.loggedDrawError = true;
        LogFct("ERROR: DrawPrimitiveUP failed hr=0x%08X (verts=%d)", static_cast<unsigned>(hr), vertCount);
    }

    pDevice->SetSamplerState(0, D3DSAMP_MINFILTER, sampMin);
    pDevice->SetSamplerState(0, D3DSAMP_MAGFILTER, sampMag);
    pDevice->SetSamplerState(0, D3DSAMP_ADDRESSU, sampU);
    pDevice->SetSamplerState(0, D3DSAMP_ADDRESSV, sampV);

    pDevice->SetTextureStageState(1, D3DTSS_ALPHAOP, tss1AlphaOp);
    pDevice->SetTextureStageState(1, D3DTSS_COLOROP, tss1ColorOp);
    pDevice->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, tss0TexTransform);
    pDevice->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, tss0TexCoordIdx);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG2, tss0AlphaArg2);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, tss0AlphaArg1);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, tss0AlphaOp);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG2, tss0ColorArg2);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, tss0ColorArg1);
    pDevice->SetTextureStageState(0, D3DTSS_COLOROP, tss0ColorOp);

    pDevice->SetRenderState(D3DRS_FILLMODE, rsFillMode);
    pDevice->SetRenderState(D3DRS_SPECULARENABLE, rsSpecular);
    pDevice->SetRenderState(D3DRS_STENCILENABLE, rsStencil);
    pDevice->SetRenderState(D3DRS_COLORWRITEENABLE, rsColorWrite);
    pDevice->SetRenderState(D3DRS_SRGBWRITEENABLE, rsSrgb);
    pDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, rsScissor);
    pDevice->SetRenderState(D3DRS_CLIPPING, rsClip);
    pDevice->SetRenderState(D3DRS_FOGENABLE, rsFog);
    pDevice->SetRenderState(D3DRS_LIGHTING, rsLighting);
    pDevice->SetRenderState(D3DRS_CULLMODE, rsCull);
    pDevice->SetRenderState(D3DRS_ALPHAFUNC, rsAlphaFunc);
    pDevice->SetRenderState(D3DRS_ALPHAREF, rsAlphaRef);
    pDevice->SetRenderState(D3DRS_ALPHATESTENABLE, rsAlphaTest);
    pDevice->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, rsSepAlpha);
    pDevice->SetRenderState(D3DRS_BLENDOP, rsBlendOp);
    pDevice->SetRenderState(D3DRS_DESTBLEND, rsDstBlend);
    pDevice->SetRenderState(D3DRS_SRCBLEND, rsSrcBlend);
    pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, rsAlphaBlend);
    pDevice->SetRenderState(D3DRS_ZFUNC, rsZFunc);
    pDevice->SetRenderState(D3DRS_ZWRITEENABLE, rsZWrite);
    pDevice->SetRenderState(D3DRS_ZENABLE, rsZEnable);

    pDevice->SetTexture(0, oldTex);
    pDevice->SetStreamSource(0, oldVB, oldVbOff, oldVbStride);
    if (oldDecl) {
        pDevice->SetVertexDeclaration(oldDecl);
        oldDecl->Release();
    } else if (oldFvf != 0) {
        pDevice->SetFVF(oldFvf);
    }
    pDevice->SetVertexShader(oldVS);
    pDevice->SetPixelShader(oldPS);

    if (oldVB)  oldVB->Release();
    if (oldTex) oldTex->Release();
    if (oldVS)  oldVS->Release();
    if (oldPS)  oldPS->Release();
}

} // namespace TriuneFCT3D
