// PlayStation 3 RSX 2D UI, Font, Environment, RenderFactory & Missing-Data Screen
// Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

#include "rsx_ui_render.h"
#include "rsx_world_render.h"

#include "../../xr_3da/GameFont.h"
#include "../../xr_3da/MbHelpers.h"
#include "../../xr_3da/Environment.h"
#include "../../Include/xrRender/StatsRender.h"
#include "../../Include/xrRender/WallMarkArray.h"
#include "../../Include/xrRender/EnvironmentRender.h"
#include "../../Include/xrRender/RainRender.h"
#include "../../Include/xrRender/LensFlareRender.h"
#include "../../Include/xrRender/ThunderboltRender.h"
#include "../../Include/xrRender/ThunderboltDescRender.h"

#include <io/pad.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
static const u8 kFont5x7[64][5] = {
    {0x00,0x00,0x00,0x00,0x00}, {0x00,0x00,0x5F,0x00,0x00}, {0x00,0x07,0x00,0x07,0x00}, {0x14,0x7F,0x14,0x7F,0x14},
    {0x24,0x2A,0x7F,0x2A,0x12}, {0x23,0x13,0x08,0x64,0x62}, {0x36,0x49,0x55,0x22,0x50}, {0x00,0x05,0x03,0x00,0x00},
    {0x00,0x1C,0x22,0x41,0x00}, {0x00,0x41,0x22,0x1C,0x00}, {0x14,0x08,0x3E,0x08,0x14}, {0x08,0x08,0x3E,0x08,0x08},
    {0x00,0x50,0x30,0x00,0x00}, {0x08,0x08,0x08,0x08,0x08}, {0x00,0x60,0x60,0x00,0x00}, {0x20,0x10,0x08,0x04,0x02},
    {0x3E,0x51,0x49,0x45,0x3E}, {0x00,0x42,0x7F,0x40,0x00}, {0x42,0x61,0x51,0x49,0x46}, {0x21,0x41,0x45,0x4B,0x31},
    {0x18,0x14,0x12,0x7F,0x10}, {0x27,0x45,0x45,0x45,0x39}, {0x3C,0x4A,0x49,0x49,0x30}, {0x01,0x71,0x09,0x05,0x03},
    {0x36,0x49,0x49,0x49,0x36}, {0x06,0x49,0x49,0x29,0x1E}, {0x00,0x36,0x36,0x00,0x00}, {0x00,0x56,0x36,0x00,0x00},
    {0x08,0x14,0x22,0x41,0x00}, {0x14,0x14,0x14,0x14,0x14}, {0x00,0x41,0x22,0x14,0x08}, {0x02,0x01,0x51,0x09,0x06},
    {0x32,0x49,0x79,0x41,0x3E}, {0x7E,0x11,0x11,0x11,0x7E}, {0x7F,0x49,0x49,0x49,0x36}, {0x3E,0x41,0x41,0x41,0x22},
    {0x7F,0x41,0x41,0x22,0x1C}, {0x7F,0x49,0x49,0x49,0x41}, {0x7F,0x09,0x09,0x09,0x01}, {0x3E,0x41,0x49,0x49,0x7A},
    {0x7F,0x08,0x08,0x08,0x7F}, {0x00,0x41,0x7F,0x41,0x00}, {0x20,0x40,0x41,0x3F,0x01}, {0x7F,0x08,0x14,0x22,0x41},
    {0x7F,0x40,0x40,0x40,0x40}, {0x7F,0x02,0x0C,0x02,0x7F}, {0x7F,0x04,0x08,0x10,0x7F}, {0x3E,0x41,0x41,0x41,0x3E},
    {0x7F,0x09,0x09,0x09,0x06}, {0x3E,0x41,0x51,0x21,0x5E}, {0x7F,0x09,0x19,0x29,0x46}, {0x46,0x49,0x49,0x49,0x31},
    {0x01,0x01,0x7F,0x01,0x01}, {0x3F,0x40,0x40,0x40,0x3F}, {0x1F,0x20,0x40,0x20,0x1F}, {0x3F,0x40,0x38,0x40,0x3F},
    {0x63,0x14,0x08,0x14,0x63}, {0x07,0x08,0x70,0x08,0x07}, {0x61,0x51,0x49,0x45,0x43}, {0x00,0x7F,0x41,0x41,0x00},
    {0x02,0x04,0x08,0x10,0x20}, {0x00,0x41,0x41,0x7F,0x00}, {0x04,0x02,0x01,0x02,0x04}, {0x40,0x40,0x40,0x40,0x40},
};
} // namespace

// ============================================================================
// rsxFontRender (global scope, friend of CGameFont)
// ============================================================================
void rsxFontRender::Initialize(LPCSTR /*cShader*/, LPCSTR cTexture)
{
    m_Tex = RsxRender::GetResourceManager().GetOrLoad(cTexture, true);
}

void rsxFontRender::OnRender(CGameFont& owner)
{
    if (!m_Tex || !m_Tex->GetHandle() || owner.strings.empty())
        return;

    const float w = float(Device.dwWidth ? Device.dwWidth : RsxRender::GetDevice().GetWidth());
    const float h = float(Device.dwHeight ? Device.dwHeight : RsxRender::GetDevice().GetHeight());
    const float tw = float(m_Tex->get_Width());
    const float th = float(m_Tex->get_Height());
    if (tw <= 0.f || th <= 0.f)
        return;

    xr_vector<RsxRender::RsxVert> verts;
    verts.reserve(owner.strings.size() * 64);

    for (const auto& str : owner.strings)
    {
        const u32 col = RsxRender::D3DColorToRSX(str.color);
        const float chH = str.height * (owner.uFlags & CGameFont::fsDeviceIndependent ? h : 1.f);
        const float scale = (owner.fTCHeight > 0.f) ? (chH / owner.fTCHeight) : 1.f;
        float x = (owner.uFlags & CGameFont::fsDeviceIndependent) ? (str.x * w) : str.x;
        const float y = (owner.uFlags & CGameFont::fsDeviceIndependent) ? (str.y * h) : str.y;

        const size_t len = strlen(str.string);
        for (size_t i = 0; i < len; ++i)
        {
            const u8 c = (u8)str.string[i];
            const Fvector& tc = owner.GetCharTC(c);
            const float cw = tc.z * scale;
            const float u0 = tc.x / tw;
            const float v0 = tc.y / th;
            const float u1 = (tc.x + tc.z) / tw;
            const float v1 = (tc.y + owner.fTCHeight) / th;

            if (cw > 0.f)
            {
                const RsxRender::RsxVert v00{x,      y,       0.f, u0, v0, col};
                const RsxRender::RsxVert v10{x + cw, y,       0.f, u1, v0, col};
                const RsxRender::RsxVert v01{x,      y + chH, 0.f, u0, v1, col};
                const RsxRender::RsxVert v11{x + cw, y + chH, 0.f, u1, v1, col};
                verts.push_back(v00); verts.push_back(v10); verts.push_back(v11);
                verts.push_back(v00); verts.push_back(v11); verts.push_back(v01);
                x += cw;
            }
            else
            {
                x += chH * 0.35f;
            }
        }
    }

    if (!verts.empty())
        RsxRender::GetUIRender().DrawTexturedVerts(m_Tex->GetHandle(), verts.data(), (u32)verts.size(), GCM_TYPE_TRIANGLES);
}

namespace RsxRender
{

void CRsxUIShader::Copy(IUIShader& _in)
{
    auto& other = static_cast<CRsxUIShader&>(_in);
    m_Tex = other.m_Tex;
    m_Inited = other.m_Inited;
}

void CRsxUIShader::create(LPCSTR /*sh*/, LPCSTR tex, bool /*no_cache*/)
{
    m_Tex = (tex && tex[0]) ? GetResourceManager().GetOrLoad(tex, true) : nullptr;
    m_Inited = true;
}

void CRsxUIRender::SetShader(IUIShader& shader)
{
    auto& s = static_cast<CRsxUIShader&>(shader);
    if (CRsxTexture* t = s.GetTexture())
    {
        if (!t->GetHandle() && IsRenderThread())
            t->UploadPending();
        m_ActiveTex = t->GetHandle();
        m_ActiveTexW = t->get_Width();
        m_ActiveTexH = t->get_Height();
    }
    else
    {
        m_ActiveTex = nullptr;
        m_ActiveTexW = 1;
        m_ActiveTexH = 1;
    }
}

void CRsxUIRender::SetAlphaRef(int aref)
{
    m_AlphaRef = aref;
}

void CRsxUIRender::SetScissor(Irect* rect)
{
    if (rect)
    {
        m_ScissorOn = true;
        m_ScissorRect = *rect;
    }
    else
    {
        m_ScissorOn = false;
    }
}

void CRsxUIRender::GetActiveTextureResolution(Fvector2& res)
{
    res.set(float(m_ActiveTexW), float(m_ActiveTexH));
}

void CRsxUIRender::StartPrimitive(u32 iMaxVerts, ePrimitiveType primType, ePointType pointType)
{
    m_Verts.clear();
    m_Verts.reserve(iMaxVerts);
    m_PrimType = primType;
    m_PointType = pointType;
}

void CRsxUIRender::PushPoint(float x, float y, float z, u32 C, float u, float v)
{
    m_Verts.push_back(RsxVert{x, y, z, u, v, D3DColorToRSX(C)});
}

void CRsxUIRender::DrawTexturedVerts(const RsxTexHandle* tex, const RsxVert* verts, u32 count, u32 gcmPrim)
{
    if (!verts || count == 0 || !EnsureInitialized())
        return;

    CRsxDevice& dev = GetDevice();
    const u32 w = Device.dwWidth ? Device.dwWidth : dev.GetWidth();
    const u32 h = Device.dwHeight ? Device.dwHeight : dev.GetHeight();

    dev.SetViewport(0, 0, u16(w), u16(h), 0.0f, 1.0f);
    dev.SetDepthState(false, false);
    dev.SetCullState(false, true);
    dev.SetBlendState(true, false);
    dev.SetAlphaTestState(m_AlphaRef > 0, u32(std::clamp(m_AlphaRef, 0, 255)));

    if (m_ScissorOn)
    {
        // RSX scissor uses top-left origin (matching X-Ray Irect directly!)
        const int sx = m_ScissorRect.x1;
        const int sy = m_ScissorRect.y1;
        const int sw = std::max(0, m_ScissorRect.x2 - m_ScissorRect.x1);
        const int sh = std::max(0, m_ScissorRect.y2 - m_ScissorRect.y1);
        dev.SetScissor(true, sx, sy, sw, sh);
    }
    else
    {
        dev.SetScissor(false, 0, 0, int(w), int(h));
    }

    dev.BindUIPipeline(w, h);
    dev.DrawUIVerts((tex && tex->valid) ? tex : GetResourceManager().GetWhiteTexture(), verts, count, gcmPrim);

    if (m_ScissorOn)
        dev.SetScissor(false, 0, 0, int(w), int(h));
    if (m_AlphaRef > 0)
        dev.SetAlphaTestState(false, 0);
}

void CRsxUIRender::FlushPrimitive()
{
    if (m_Verts.empty())
        return;

    u32 mode = GCM_TYPE_TRIANGLES;
    switch (m_PrimType)
    {
    case ptTriList:   mode = GCM_TYPE_TRIANGLES; break;
    case ptTriStrip:  mode = GCM_TYPE_TRIANGLE_STRIP; break;
    case ptLineStrip: mode = GCM_TYPE_LINE_STRIP; break;
    case ptLineList:  mode = GCM_TYPE_LINES; break;
    default:          m_Verts.clear(); return;
    }

    DrawTexturedVerts(m_ActiveTex, m_Verts.data(), (u32)m_Verts.size(), mode);
    m_Verts.clear();
}

void* CRsxUIRender::DynTextureCreate(const void* rgba, u32 w, u32 h)
{
    auto* tex = xr_new<CRsxTexture>();
    tex->CreateFromRGBA(rgba, w, h, true);
    if (!tex->GetHandle())
    {
        xr_delete(tex);
        return nullptr;
    }
    return tex;
}

void CRsxUIRender::DynTextureDestroy(void* handle)
{
    auto* tex = static_cast<CRsxTexture*>(handle);
    if (tex)
        xr_delete(tex);
}

void CRsxUIRender::SetDynTexture(void* handle)
{
    auto* tex = static_cast<CRsxTexture*>(handle);
    if (tex && tex->GetHandle())
    {
        m_ActiveTex = tex->GetHandle();
        m_ActiveTexW = tex->get_Width();
        m_ActiveTexH = tex->get_Height();
    }
    else
    {
        m_ActiveTex = nullptr;
        m_ActiveTexW = 1;
        m_ActiveTexH = 1;
    }
}

void DrawOverlayText(float x, float y, float scale, u32 d3dColor, const char* text)
{
    if (!text || !text[0] || !EnsureInitialized())
        return;

    const u32 col = D3DColorToRSX(d3dColor);
    static xr_vector<RsxVert> verts;
    verts.clear();
    const size_t est = strlen(text) * 42;
    if (verts.capacity() < est)
        verts.reserve(est);
    float cx = x;
    for (const char* p = text; *p; ++p)
    {
        char ch = *p;
        if (ch >= 'a' && ch <= 'z') ch = char(ch - 'a' + 'A');
        if (ch < 32 || ch > 95) ch = ' ';
        const u8* glyph = kFont5x7[ch - 32];
        for (int c = 0; c < 5; ++c)
        {
            const u8 bits = glyph[c];
            for (int r = 0; r < 7; ++r)
            {
                if (bits & (1u << r))
                {
                    const float px = cx + float(c) * scale;
                    const float py = y + float(r) * scale;
                    const RsxVert v00{px,         py,         0.f, 0.f, 0.f, col};
                    const RsxVert v10{px + scale, py,         0.f, 1.f, 0.f, col};
                    const RsxVert v01{px,         py + scale, 0.f, 0.f, 1.f, col};
                    const RsxVert v11{px + scale, py + scale, 0.f, 1.f, 1.f, col};
                    verts.push_back(v00); verts.push_back(v10); verts.push_back(v11);
                    verts.push_back(v00); verts.push_back(v11); verts.push_back(v01);
                }
            }
        }
        cx += 6.0f * scale;
    }
    if (!verts.empty())
        GetUIRender().DrawTexturedVerts(GetResourceManager().GetWhiteTexture(), verts.data(), (u32)verts.size(), GCM_TYPE_TRIANGLES);
}

namespace
{

class CRsxUISequenceVideoItem final : public IUISequenceVideoItem
{
public:
    void Copy(IUISequenceVideoItem&) override {}
    bool HasTexture() override { return false; }
    void CaptureTexture() override {}
    void ResetTexture() override {}
    BOOL video_IsPlaying() override { return FALSE; }
    void video_Sync(u32) override {}
    void video_Play(BOOL, u32) override {}
    void video_Stop() override {}
};

class CRsxWallMarkArray final : public IWallMarkArray
{
public:
    void Copy(IWallMarkArray&) override {}
    void AppendMark(LPCSTR) override {}
    void clear() override {}
    bool empty() override { return true; }
    wm_shader GenerateWallmark() override { return wm_shader(); }
};

class CRsxStatsRender final : public IStatsRender
{
public:
    void Copy(IStatsRender&) override {}
    void OutData(CGameFont&) override {}
    void GuardVerts(CGameFont&) override {}
    void GuardDrawCalls(CGameFont&) override {}
    void SetDrawParams(IRenderDeviceRender*) override {}
};

class CRsxEnvDescriptorRender final : public IEnvDescriptorRender
{
public:
    void Copy(IEnvDescriptorRender&) override {}
    void OnDeviceCreate(CEnvDescriptor&) override {}
    void OnDeviceDestroy() override {}
    void OnPrepare(CEnvDescriptor&) override {}
    void OnUnload(CEnvDescriptor&) override {}
};

class CRsxEnvDescriptorMixerRender final : public IEnvDescriptorMixerRender
{
public:
    void Copy(IEnvDescriptorMixerRender&) override {}
    void Destroy() override {}
    void Clear() override {}
    void lerp(IEnvDescriptorRender*, IEnvDescriptorRender*) override {}
};

class CRsxEnvironmentRender final : public IEnvironmentRender
{
public:
    void Copy(IEnvironmentRender&) override {}
    void OnFrame(CEnvironment&) override {}
    void RenderSky(CBackend&, CEnvironment& env) override
    {
        if (!EnsureInitialized())
            return;
        const Fvector& sc = env.CurrentEnv ? env.CurrentEnv->sky_color : Fvector().set(0.35f, 0.42f, 0.50f);
        GetDevice().Clear(true, true, std::clamp(sc.x, 0.f, 1.f), std::clamp(sc.y, 0.f, 1.f), std::clamp(sc.z, 0.f, 1.f));
    }
    void RenderClouds(CBackend&, CEnvironment&) override {}
    void OnDeviceCreate() override {}
    void OnDeviceDestroy() override {}
};

class CRsxRainRender final : public IRainRender
{
    Fsphere m_Bounds{Fvector().set(0, 0, 0), 1.f};
public:
    void Copy(IRainRender&) override {}
    void Render(CBackend&, CEffect_Rain&) override {}
    void Calculate(CEffect_Rain&) override {}
    const Fsphere& GetDropBounds() const override { return m_Bounds; }
};

class CRsxFlareRender final : public IFlareRender
{
public:
    void Copy(IFlareRender&) override {}
    void CreateShader(LPCSTR, LPCSTR) override {}
    void DestroyShader() override {}
};

class CRsxLensFlareRender final : public ILensFlareRender
{
public:
    void Copy(ILensFlareRender&) override {}
    void Render(CBackend&, CLensFlare&, BOOL, BOOL, BOOL) override {}
    void OnDeviceCreate() override {}
    void OnDeviceDestroy() override {}
};

class CRsxThunderboltDescRender final : public IThunderboltDescRender
{
public:
    void Copy(IThunderboltDescRender&) override {}
    void CreateModel(LPCSTR) override {}
    void DestroyModel() override {}
};

class CRsxThunderboltRender final : public IThunderboltRender
{
public:
    void Copy(IThunderboltRender&) override {}
    void Render(CBackend&, CEffect_Thunderbolt&) override {}
};

class CRsxRenderFactory final : public IRenderFactory
{
public:
    IUISequenceVideoItem* CreateUISequenceVideoItem() override { return xr_new<CRsxUISequenceVideoItem>(); }
    void DestroyUISequenceVideoItem(IUISequenceVideoItem* p) override { xr_delete(p); }
    IUIShader* CreateUIShader() override { return xr_new<CRsxUIShader>(); }
    void DestroyUIShader(IUIShader* p) override { xr_delete(p); }
    IRenderDeviceRender* CreateRenderDeviceRender() override { return CreateRsxDeviceRender(); }
    void DestroyRenderDeviceRender(IRenderDeviceRender* p) override { DestroyRsxDeviceRender(p); }
    IWallMarkArray* CreateWallMarkArray() override { return xr_new<CRsxWallMarkArray>(); }
    void DestroyWallMarkArray(IWallMarkArray* p) override { xr_delete(p); }
    IStatsRender* CreateStatsRender() override { return xr_new<CRsxStatsRender>(); }
    void DestroyStatsRender(IStatsRender* p) override { xr_delete(p); }

    IEnvironmentRender* CreateEnvironmentRender() override { return xr_new<CRsxEnvironmentRender>(); }
    void DestroyEnvironmentRender(IEnvironmentRender* p) override { xr_delete(p); }
    IEnvDescriptorMixerRender* CreateEnvDescriptorMixerRender() override { return xr_new<CRsxEnvDescriptorMixerRender>(); }
    void DestroyEnvDescriptorMixerRender(IEnvDescriptorMixerRender* p) override { xr_delete(p); }
    IEnvDescriptorRender* CreateEnvDescriptorRender() override { return xr_new<CRsxEnvDescriptorRender>(); }
    void DestroyEnvDescriptorRender(IEnvDescriptorRender* p) override { xr_delete(p); }
    IRainRender* CreateRainRender() override { return xr_new<CRsxRainRender>(); }
    void DestroyRainRender(IRainRender* p) override { xr_delete(p); }
    ILensFlareRender* CreateLensFlareRender() override { return xr_new<CRsxLensFlareRender>(); }
    void DestroyLensFlareRender(ILensFlareRender* p) override { xr_delete(p); }
    IThunderboltRender* CreateThunderboltRender() override { return xr_new<CRsxThunderboltRender>(); }
    void DestroyThunderboltRender(IThunderboltRender* p) override { xr_delete(p); }
    IThunderboltDescRender* CreateThunderboltDescRender() override { return xr_new<CRsxThunderboltDescRender>(); }
    void DestroyThunderboltDescRender(IThunderboltDescRender* p) override { xr_delete(p); }
    IFlareRender* CreateFlareRender() override { return xr_new<CRsxFlareRender>(); }
    void DestroyFlareRender(IFlareRender* p) override { xr_delete(p); }

    IFontRender* CreateFontRender() override { return xr_new<rsxFontRender>(); }
    void DestroyFontRender(IFontRender* p) override { xr_delete(p); }
};

class CRsxDebugRender final : public IDebugRender
{
public:
    void Render() override {}
    void add_lines(Fvector const*, u32 const&, u16 const*, u32 const&, u32 const&, bool) override {}
    void OnFrameEnd() override {}
    void SetShader(const debug_shader&) override {}
    void CacheSetXformWorld(const Fmatrix&) override {}
    void CacheSetCullMode(CullMode) override {}
    void SetDebugShader(dbgShaderHandle) override {}
    void DestroyDebugShader(dbgShaderHandle) override {}
    void dbg_DrawTRI(Fmatrix&, Fvector&, Fvector&, Fvector&, u32) override {}
};

class CRsxDrawUtils final : public CDUInterface
{
public:
    void DrawCross(const Fvector&, float, float, float, float, float, float, u32, BOOL) override {}
    void DrawCross(const Fvector&, float, u32, BOOL) override {}
    void DrawFlag(const Fvector&, float, float, float, float, u32, BOOL) override {}
    void DrawRomboid(const Fvector&, float, u32) override {}
    void DrawJoint(const Fvector&, float, u32) override {}
    void DrawSpotLight(const Fvector&, const Fvector&, float, float, u32) override {}
    void DrawDirectionalLight(const Fvector&, const Fvector&, float, float, u32) override {}
    void DrawPointLight(const Fvector&, float, u32) override {}
    void DrawSound(const Fvector&, float, u32) override {}
    void DrawLineSphere(const Fvector&, float, u32, BOOL) override {}
    void dbgDrawPlacement(const Fvector&, int, u32, LPCSTR, u32) override {}
    void dbgDrawVert(const Fvector&, u32, LPCSTR) override {}
    void dbgDrawEdge(const Fvector&, const Fvector&, u32, LPCSTR) override {}
    void dbgDrawFace(const Fvector&, const Fvector&, const Fvector&, u32, LPCSTR) override {}
    void DrawFace(const Fvector&, const Fvector&, const Fvector&, u32, u32, BOOL, BOOL) override {}
    void DrawLine(const Fvector&, const Fvector&, u32) override {}
    void DrawLink(const Fvector&, const Fvector&, float, u32) override {}
    void DrawFaceNormal(const Fvector&, const Fvector&, const Fvector&, float, u32) override {}
    void DrawFaceNormal(const Fvector*, float, u32) override {}
    void DrawFaceNormal(const Fvector&, const Fvector&, float, u32) override {}
    void DrawSelectionBox(const Fvector&, const Fvector&, u32*) override {}
    void DrawSelectionBoxB(const Fbox&, u32*) override {}
    void DrawIdentSphere(BOOL, BOOL, u32, u32) override {}
    void DrawIdentSpherePart(BOOL, BOOL, u32, u32) override {}
    void DrawIdentCone(BOOL, BOOL, u32, u32) override {}
    void DrawIdentCylinder(BOOL, BOOL, u32, u32) override {}
    void DrawIdentBox(BOOL, BOOL, u32, u32) override {}
    void DrawBox(const Fvector&, const Fvector&, BOOL, BOOL, u32, u32) override {}
    void DrawAABB(const Fvector&, const Fvector&, u32, u32, BOOL, BOOL) override {}
    void DrawAABB(const Fmatrix&, const Fvector&, const Fvector&, u32, u32, BOOL, BOOL) override {}
    void DrawOBB(const Fmatrix&, const Fobb&, u32, u32) override {}
    void DrawSphere(const Fmatrix&, const Fvector&, float, u32, u32, BOOL, BOOL) override {}
    void DrawSphere(const Fmatrix&, const Fsphere&, u32, u32, BOOL, BOOL) override {}
    void DrawCylinder(const Fmatrix&, const Fvector&, const Fvector&, float, float, u32, u32, BOOL, BOOL) override {}
    void DrawCone(const Fmatrix&, const Fvector&, const Fvector&, float, float, u32, u32, BOOL, BOOL) override {}
    void DrawPlane(const Fvector&, const Fvector2&, const Fvector&, u32, u32, BOOL, BOOL, BOOL) override {}
    void DrawPlane(const Fvector&, const Fvector&, const Fvector2&, u32, u32, BOOL, BOOL, BOOL) override {}
    void DrawRectangle(const Fvector&, const Fvector&, const Fvector&, u32, u32, BOOL, BOOL) override {}
    void DrawGrid() override {}
    void DrawPivot(const Fvector&, float) override {}
    void DrawAxis(const Fmatrix&) override {}
    void DrawObjectAxis(const Fmatrix&, float, BOOL) override {}
    void DrawSelectionRect(const Ivector2&, const Ivector2&) override {}
    void DrawIndexedPrimitive(int, u32, const Fvector&, const Fvector*, const u32&, const u32*, const u32&, const u32&, float) override {}
    void OutText(const Fvector&, LPCSTR, u32, u32) override {}
    void OnDeviceDestroy() override {}
};

} // namespace

CRsxUIRender&   GetUIRender()      { static CRsxUIRender s; return s; }
IRenderFactory& GetRenderFactory() { static CRsxRenderFactory s; return s; }
IDebugRender&   GetDebugRender()   { static CRsxDebugRender s; return s; }
CDUInterface&   GetDrawUtils()     { static CRsxDrawUtils s; return s; }

} // namespace RsxRender

// Shown if /dev_hdd0/stalker_ogsr/ has no game data yet
extern "C" void xr_ps3_show_missing_data_screen()
{
    if (!RsxRender::EnsureInitialized())
        return;

    auto& dev = RsxRender::GetDevice();
    Device.dwWidth = dev.GetWidth();
    Device.dwHeight = dev.GetHeight();
    ioPadInit(7);

    while (true)
    {
        dev.BeginFrame(0.06f, 0.07f, 0.08f);

        RsxRender::DrawOverlayText(60.f,  72.f, 3.5f, 0xFFFFB833u, "S.T.A.L.K.E.R. OGSR - PLAYSTATION 3");
        RsxRender::DrawOverlayText(60.f, 132.f, 2.2f, 0xFFCCCCCCu, "PORT BY TSIFROKAYF | THX: BABASHA, LESAD710, OGSR");
        RsxRender::DrawOverlayText(60.f, 210.f, 3.0f, 0xFFFF6655u, "GAME DATA NOT FOUND!");
        RsxRender::DrawOverlayText(60.f, 285.f, 2.4f, 0xFFFFFFFFu, "COPY SHADOW OF CHERNOBYL FILES TO:");
        RsxRender::DrawOverlayText(60.f, 332.f, 3.0f, 0xFFAAFF66u, "/DEV_HDD0/STALKER_OGSR/");
        RsxRender::DrawOverlayText(60.f, 405.f, 2.2f, 0xFFDDDDDDu, "REQUIRED: GAMEDATA.DB0..DB9 (OR GAMEDATA/) + FSGAME.LTX");
        RsxRender::DrawOverlayText(60.f, 455.f, 2.2f, 0xFFAAAAAAu, "RSX 720P HARDWARE S3TC DXT1/3/5 + CELL PPU PORT READY");
        RsxRender::DrawOverlayText(60.f, 550.f, 2.8f, 0xFFFFDD33u, "PRESS CROSS (X) OR START TO EXIT");

        dev.EndFrameAndFlip();

        padInfo pinfo{};
        if (ioPadGetInfo(&pinfo) == 0)
        {
            for (int i = 0; i < 7; ++i)
            {
                if (!pinfo.status[i]) continue;
                padData pd{};
                if (ioPadGetData(i, &pd) == 0 && (pd.BTN_CROSS || pd.BTN_START))
                {
                    RsxRender::Shutdown();
                    return;
                }
            }
        }
        usleep(16 * 1000);
    }
}
