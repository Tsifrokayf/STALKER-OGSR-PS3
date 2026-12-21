// PS Vita vitaGL 2D UI, Font, Environment, RenderFactory & Missing-Data Screen
// Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

#include "vita_ui_render.h"
#include "vita_world_render.h"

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

#include <psp2/ctrl.h>
#include <psp2/kernel/threadmgr.h>

#include <algorithm>
#include <cmath>
#include <cstring>

// Minimal 5x7 ASCII bitmap font for Vita on-screen status / FPS overlay (printable ASCII 32..95)
namespace
{
static const u8 kFont5x7[64][5] = {
    {0x00,0x00,0x00,0x00,0x00}, // ' '
    {0x00,0x00,0x5F,0x00,0x00}, // '!'
    {0x00,0x07,0x00,0x07,0x00}, // '"'
    {0x14,0x7F,0x14,0x7F,0x14}, // '#'
    {0x24,0x2A,0x7F,0x2A,0x12}, // '$'
    {0x23,0x13,0x08,0x64,0x62}, // '%'
    {0x36,0x49,0x55,0x22,0x50}, // '&'
    {0x00,0x05,0x03,0x00,0x00}, // '''
    {0x00,0x1C,0x22,0x41,0x00}, // '('
    {0x00,0x41,0x22,0x1C,0x00}, // ')'
    {0x14,0x08,0x3E,0x08,0x14}, // '*'
    {0x08,0x08,0x3E,0x08,0x08}, // '+'
    {0x00,0x50,0x30,0x00,0x00}, // ','
    {0x08,0x08,0x08,0x08,0x08}, // '-'
    {0x00,0x60,0x60,0x00,0x00}, // '.'
    {0x20,0x10,0x08,0x04,0x02}, // '/'
    {0x3E,0x51,0x49,0x45,0x3E}, // '0'
    {0x00,0x42,0x7F,0x40,0x00}, // '1'
    {0x42,0x61,0x51,0x49,0x46}, // '2'
    {0x21,0x41,0x45,0x4B,0x31}, // '3'
    {0x18,0x14,0x12,0x7F,0x10}, // '4'
    {0x27,0x45,0x45,0x45,0x39}, // '5'
    {0x3C,0x4A,0x49,0x49,0x30}, // '6'
    {0x01,0x71,0x09,0x05,0x03}, // '7'
    {0x36,0x49,0x49,0x49,0x36}, // '8'
    {0x06,0x49,0x49,0x29,0x1E}, // '9'
    {0x00,0x36,0x36,0x00,0x00}, // ':'
    {0x00,0x56,0x36,0x00,0x00}, // ';'
    {0x08,0x14,0x22,0x41,0x00}, // '<'
    {0x14,0x14,0x14,0x14,0x14}, // '='
    {0x00,0x41,0x22,0x14,0x08}, // '>'
    {0x02,0x01,0x51,0x09,0x06}, // '?'
    {0x32,0x49,0x79,0x41,0x3E}, // '@'
    {0x7E,0x11,0x11,0x11,0x7E}, // 'A'
    {0x7F,0x49,0x49,0x49,0x36}, // 'B'
    {0x3E,0x41,0x41,0x41,0x22}, // 'C'
    {0x7F,0x41,0x41,0x22,0x1C}, // 'D'
    {0x7F,0x49,0x49,0x49,0x41}, // 'E'
    {0x7F,0x09,0x09,0x09,0x01}, // 'F'
    {0x3E,0x41,0x49,0x49,0x7A}, // 'G'
    {0x7F,0x08,0x08,0x08,0x7F}, // 'H'
    {0x00,0x41,0x7F,0x41,0x00}, // 'I'
    {0x20,0x40,0x41,0x3F,0x01}, // 'J'
    {0x7F,0x08,0x14,0x22,0x41}, // 'K'
    {0x7F,0x40,0x40,0x40,0x40}, // 'L'
    {0x7F,0x02,0x0C,0x02,0x7F}, // 'M'
    {0x7F,0x04,0x08,0x10,0x7F}, // 'N'
    {0x3E,0x41,0x41,0x41,0x3E}, // 'O'
    {0x7F,0x09,0x09,0x09,0x06}, // 'P'
    {0x3E,0x41,0x51,0x21,0x5E}, // 'Q'
    {0x7F,0x09,0x19,0x29,0x46}, // 'R'
    {0x46,0x49,0x49,0x49,0x31}, // 'S'
    {0x01,0x01,0x7F,0x01,0x01}, // 'T'
    {0x3F,0x40,0x40,0x40,0x3F}, // 'U'
    {0x1F,0x20,0x40,0x20,0x1F}, // 'V'
    {0x3F,0x40,0x38,0x40,0x3F}, // 'W'
    {0x63,0x14,0x08,0x14,0x63}, // 'X'
    {0x07,0x08,0x70,0x08,0x07}, // 'Y'
    {0x61,0x51,0x49,0x45,0x43}, // 'Z'
    {0x00,0x7F,0x41,0x41,0x00}, // '['
    {0x02,0x04,0x08,0x10,0x20}, // '\'
    {0x00,0x41,0x41,0x7F,0x00}, // ']'
    {0x04,0x02,0x01,0x02,0x04}, // '^'
    {0x40,0x40,0x40,0x40,0x40}, // '_'
};
} // namespace

// ============================================================================
// vitaFontRender (global scope, friend of CGameFont)
// ============================================================================
void vitaFontRender::Initialize(LPCSTR /*cShader*/, LPCSTR cTexture)
{
    m_Tex = VitaGL::GetResourceManager().GetOrLoad(cTexture, true);
}

void vitaFontRender::OnRender(CGameFont& owner)
{
    if (!m_Tex || !m_Tex->GetGLId() || owner.strings.empty())
        return;

    const float w = float(Device.dwWidth ? Device.dwWidth : 960);
    const float h = float(Device.dwHeight ? Device.dwHeight : 544);
    const float tw = float(m_Tex->get_Width());
    const float th = float(m_Tex->get_Height());
    if (tw <= 0.f || th <= 0.f)
        return;

    xr_vector<VitaGL::VitaVert> verts;
    verts.reserve(owner.strings.size() * 64);

    for (const auto& str : owner.strings)
    {
        const u32 col = VitaGL::D3DColorToGL(str.color);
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
                const VitaGL::VitaVert v00{x,      y,       0.f, u0, v0, col};
                const VitaGL::VitaVert v10{x + cw, y,       0.f, u1, v0, col};
                const VitaGL::VitaVert v01{x,      y + chH, 0.f, u0, v1, col};
                const VitaGL::VitaVert v11{x + cw, y + chH, 0.f, u1, v1, col};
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
        VitaGL::GetUIRender().DrawTexturedVerts(m_Tex->GetGLId(), verts.data(), (u32)verts.size(), GL_TRIANGLES);
}

namespace VitaGL
{

// ============================================================================
// CVitaUIShader
// ============================================================================
void CVitaUIShader::Copy(IUIShader& _in)
{
    auto& other = static_cast<CVitaUIShader&>(_in);
    m_Tex = other.m_Tex;
    m_Inited = other.m_Inited;
}

void CVitaUIShader::create(LPCSTR /*sh*/, LPCSTR tex, bool /*no_cache*/)
{
    m_Tex = (tex && tex[0]) ? GetResourceManager().GetOrLoad(tex, true) : nullptr;
    m_Inited = true;
}

// ============================================================================
// CVitaUIRender
// ============================================================================
void CVitaUIRender::SetShader(IUIShader& shader)
{
    auto& s = static_cast<CVitaUIShader&>(shader);
    if (CVitaTexture* t = s.GetTexture())
    {
        if (!t->GetGLId() && IsGLThread())
            t->UploadPending();
        m_ActiveTex = t->GetGLId();
        m_ActiveTexW = t->get_Width();
        m_ActiveTexH = t->get_Height();
    }
    else
    {
        m_ActiveTex = 0;
        m_ActiveTexW = 1;
        m_ActiveTexH = 1;
    }
}

void CVitaUIRender::SetAlphaRef(int aref)
{
    m_AlphaRef = aref;
}

void CVitaUIRender::SetScissor(Irect* rect)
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

void CVitaUIRender::GetActiveTextureResolution(Fvector2& res)
{
    res.set(float(m_ActiveTexW), float(m_ActiveTexH));
}

void CVitaUIRender::StartPrimitive(u32 iMaxVerts, ePrimitiveType primType, ePointType pointType)
{
    m_Verts.clear();
    m_Verts.reserve(iMaxVerts);
    m_PrimType = primType;
    m_PointType = pointType;
}

void CVitaUIRender::PushPoint(float x, float y, float z, u32 C, float u, float v)
{
    m_Verts.push_back(VitaVert{x, y, z, u, v, D3DColorToGL(C)});
}

void CVitaUIRender::DrawTexturedVerts(GLuint texId, const VitaVert* verts, u32 count, GLenum glMode)
{
    if (!verts || count == 0 || !EnsureInitialized())
        return;

    const u32 w = Device.dwWidth ? Device.dwWidth : 960;
    const u32 h = Device.dwHeight ? Device.dwHeight : 544;

    glViewport(0, 0, (GLsizei)w, (GLsizei)h);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, double(w), double(h), 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_FOG);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    if (m_ScissorOn)
    {
        glEnable(GL_SCISSOR_TEST);
        const GLint sx = m_ScissorRect.x1;
        const GLint sy = int(h) - m_ScissorRect.y2;
        const GLsizei sw = std::max(0, m_ScissorRect.x2 - m_ScissorRect.x1);
        const GLsizei sh = std::max(0, m_ScissorRect.y2 - m_ScissorRect.y1);
        glScissor(sx, sy, sw, sh);
    }
    else
    {
        glDisable(GL_SCISSOR_TEST);
    }

    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glColor4f(1.f, 1.f, 1.f, 1.f);
    glBindTexture(GL_TEXTURE_2D, texId ? texId : GetResourceManager().GetWhiteTexture());

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);

    glVertexPointer(3, GL_FLOAT, sizeof(VitaVert), &verts[0].x);
    glTexCoordPointer(2, GL_FLOAT, sizeof(VitaVert), &verts[0].u);
    glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(VitaVert), &verts[0].abgr);

    glDrawArrays(glMode, 0, (GLsizei)count);

    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisable(GL_SCISSOR_TEST);
}

void CVitaUIRender::FlushPrimitive()
{
    if (m_Verts.empty())
        return;

    GLenum mode = GL_TRIANGLES;
    switch (m_PrimType)
    {
    case ptTriList:   mode = GL_TRIANGLES; break;
    case ptTriStrip:  mode = GL_TRIANGLE_STRIP; break;
    case ptLineStrip: mode = GL_LINE_STRIP; break;
    case ptLineList:  mode = GL_LINES; break;
    default:          m_Verts.clear(); return;
    }

    DrawTexturedVerts(m_ActiveTex, m_Verts.data(), (u32)m_Verts.size(), mode);
    m_Verts.clear();
}

void* CVitaUIRender::DynTextureCreate(const void* rgba, u32 w, u32 h)
{
    auto* tex = xr_new<CVitaTexture>();
    tex->CreateFromRGBA(rgba, w, h);
    if (!tex->GetGLId())
    {
        xr_delete(tex);
        return nullptr;
    }
    return tex;
}

void CVitaUIRender::DynTextureDestroy(void* handle)
{
    auto* tex = static_cast<CVitaTexture*>(handle);
    if (tex)
        xr_delete(tex);
}

void CVitaUIRender::SetDynTexture(void* handle)
{
    auto* tex = static_cast<CVitaTexture*>(handle);
    if (tex && tex->GetGLId())
    {
        m_ActiveTex = tex->GetGLId();
        m_ActiveTexW = tex->get_Width();
        m_ActiveTexH = tex->get_Height();
    }
    else
    {
        m_ActiveTex = 0;
        m_ActiveTexW = 1;
        m_ActiveTexH = 1;
    }
}

void DrawOverlayText(float x, float y, float scale, u32 rgba, const char* text)
{
    if (!text || !text[0] || !EnsureInitialized())
        return;

    xr_vector<VitaVert> verts;
    verts.reserve(strlen(text) * 60);
    float cx = x;
    for (const char* p = text; *p; ++p)
    {
        char ch = *p;
        if (ch >= 'a' && ch <= 'z') ch = char(ch - 'a' + 'A');
        if (ch < 32 || ch > 95) ch = ' ';
        const u8* glyph = kFont5x7[ch - 32];
        for (int col = 0; col < 5; ++col)
        {
            const u8 bits = glyph[col];
            for (int row = 0; row < 7; ++row)
            {
                if (bits & (1u << row))
                {
                    const float px = cx + float(col) * scale;
                    const float py = y + float(row) * scale;
                    const VitaVert v00{px,         py,         0.f, 0.f, 0.f, rgba};
                    const VitaVert v10{px + scale, py,         0.f, 1.f, 0.f, rgba};
                    const VitaVert v01{px,         py + scale, 0.f, 0.f, 1.f, rgba};
                    const VitaVert v11{px + scale, py + scale, 0.f, 1.f, 1.f, rgba};
                    verts.push_back(v00); verts.push_back(v10); verts.push_back(v11);
                    verts.push_back(v00); verts.push_back(v11); verts.push_back(v01);
                }
            }
        }
        cx += 6.0f * scale;
    }
    if (!verts.empty())
        GetUIRender().DrawTexturedVerts(GetResourceManager().GetWhiteTexture(), verts.data(), (u32)verts.size(), GL_TRIANGLES);
}

// ============================================================================
// RenderFactory subsystems (Environment sky gradient, minimal stats/effects)
// ============================================================================
namespace
{

class CVitaUISequenceVideoItem final : public IUISequenceVideoItem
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

class CVitaWallMarkArray final : public IWallMarkArray
{
public:
    void Copy(IWallMarkArray&) override {}
    void AppendMark(LPCSTR) override {}
    void clear() override {}
    bool empty() override { return true; }
    wm_shader GenerateWallmark() override { return wm_shader(); }
};

class CVitaStatsRender final : public IStatsRender
{
public:
    void Copy(IStatsRender&) override {}
    void OutData(CGameFont&) override {}
    void GuardVerts(CGameFont&) override {}
    void GuardDrawCalls(CGameFont&) override {}
    void SetDrawParams(IRenderDeviceRender*) override {}
};

class CVitaEnvDescriptorRender final : public IEnvDescriptorRender
{
public:
    void Copy(IEnvDescriptorRender&) override {}
    void OnDeviceCreate(CEnvDescriptor&) override {}
    void OnDeviceDestroy() override {}
    void OnPrepare(CEnvDescriptor&) override {}
    void OnUnload(CEnvDescriptor&) override {}
};

class CVitaEnvDescriptorMixerRender final : public IEnvDescriptorMixerRender
{
public:
    void Copy(IEnvDescriptorMixerRender&) override {}
    void Destroy() override {}
    void Clear() override {}
    void lerp(IEnvDescriptorRender*, IEnvDescriptorRender*) override {}
};

class CVitaEnvironmentRender final : public IEnvironmentRender
{
public:
    void Copy(IEnvironmentRender&) override {}
    void OnFrame(CEnvironment&) override {}
    void RenderSky(CBackend&, CEnvironment& env) override
    {
        if (!EnsureInitialized())
            return;
        // Fast potato sky clear using current environment sky/fog color (zero extra draw cost!)
        const Fvector& sc = env.CurrentEnv ? env.CurrentEnv->sky_color : Fvector().set(0.35f, 0.42f, 0.50f);
        glClearColor(std::clamp(sc.x, 0.f, 1.f), std::clamp(sc.y, 0.f, 1.f), std::clamp(sc.z, 0.f, 1.f), 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    }
    void RenderClouds(CBackend&, CEnvironment&) override {}
    void OnDeviceCreate() override {}
    void OnDeviceDestroy() override {}
};

class CVitaRainRender final : public IRainRender
{
    Fsphere m_Bounds{Fvector().set(0, 0, 0), 1.f};
public:
    void Copy(IRainRender&) override {}
    void Render(CBackend&, CEffect_Rain&) override {}
    void Calculate(CEffect_Rain&) override {}
    const Fsphere& GetDropBounds() const override { return m_Bounds; }
};

class CVitaFlareRender final : public IFlareRender
{
public:
    void Copy(IFlareRender&) override {}
    void CreateShader(LPCSTR, LPCSTR) override {}
    void DestroyShader() override {}
};

class CVitaLensFlareRender final : public ILensFlareRender
{
public:
    void Copy(ILensFlareRender&) override {}
    void Render(CBackend&, CLensFlare&, BOOL, BOOL, BOOL) override {}
    void OnDeviceCreate() override {}
    void OnDeviceDestroy() override {}
};

class CVitaThunderboltDescRender final : public IThunderboltDescRender
{
public:
    void Copy(IThunderboltDescRender&) override {}
    void CreateModel(LPCSTR) override {}
    void DestroyModel() override {}
};

class CVitaThunderboltRender final : public IThunderboltRender
{
public:
    void Copy(IThunderboltRender&) override {}
    void Render(CBackend&, CEffect_Thunderbolt&) override {}
};

class CVitaRenderFactory final : public IRenderFactory
{
public:
    IUISequenceVideoItem* CreateUISequenceVideoItem() override { return xr_new<CVitaUISequenceVideoItem>(); }
    void DestroyUISequenceVideoItem(IUISequenceVideoItem* p) override { xr_delete(p); }
    IUIShader* CreateUIShader() override { return xr_new<CVitaUIShader>(); }
    void DestroyUIShader(IUIShader* p) override { xr_delete(p); }
    IRenderDeviceRender* CreateRenderDeviceRender() override { return CreateVitaDeviceRender(); }
    void DestroyRenderDeviceRender(IRenderDeviceRender* p) override { DestroyVitaDeviceRender(p); }
    IWallMarkArray* CreateWallMarkArray() override { return xr_new<CVitaWallMarkArray>(); }
    void DestroyWallMarkArray(IWallMarkArray* p) override { xr_delete(p); }
    IStatsRender* CreateStatsRender() override { return xr_new<CVitaStatsRender>(); }
    void DestroyStatsRender(IStatsRender* p) override { xr_delete(p); }

    IEnvironmentRender* CreateEnvironmentRender() override { return xr_new<CVitaEnvironmentRender>(); }
    void DestroyEnvironmentRender(IEnvironmentRender* p) override { xr_delete(p); }
    IEnvDescriptorMixerRender* CreateEnvDescriptorMixerRender() override { return xr_new<CVitaEnvDescriptorMixerRender>(); }
    void DestroyEnvDescriptorMixerRender(IEnvDescriptorMixerRender* p) override { xr_delete(p); }
    IEnvDescriptorRender* CreateEnvDescriptorRender() override { return xr_new<CVitaEnvDescriptorRender>(); }
    void DestroyEnvDescriptorRender(IEnvDescriptorRender* p) override { xr_delete(p); }
    IRainRender* CreateRainRender() override { return xr_new<CVitaRainRender>(); }
    void DestroyRainRender(IRainRender* p) override { xr_delete(p); }
    ILensFlareRender* CreateLensFlareRender() override { return xr_new<CVitaLensFlareRender>(); }
    void DestroyLensFlareRender(ILensFlareRender* p) override { xr_delete(p); }
    IThunderboltRender* CreateThunderboltRender() override { return xr_new<CVitaThunderboltRender>(); }
    void DestroyThunderboltRender(IThunderboltRender* p) override { xr_delete(p); }
    IThunderboltDescRender* CreateThunderboltDescRender() override { return xr_new<CVitaThunderboltDescRender>(); }
    void DestroyThunderboltDescRender(IThunderboltDescRender* p) override { xr_delete(p); }
    IFlareRender* CreateFlareRender() override { return xr_new<CVitaFlareRender>(); }
    void DestroyFlareRender(IFlareRender* p) override { xr_delete(p); }

    IFontRender* CreateFontRender() override { return xr_new<vitaFontRender>(); }
    void DestroyFontRender(IFontRender* p) override { xr_delete(p); }
};

class CVitaDebugRender final : public IDebugRender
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

class CVitaDrawUtils final : public CDUInterface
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

CVitaUIRender&  GetUIRender()      { static CVitaUIRender s; return s; }
IRenderFactory& GetRenderFactory() { static CVitaRenderFactory s; return s; }
IDebugRender&   GetDebugRender()   { static CVitaDebugRender s; return s; }
CDUInterface&   GetDrawUtils()     { static CVitaDrawUtils s; return s; }

} // namespace VitaGL

// Shown if ux0:data/stalker_ogsr/ has no game data yet (prevents silent black screen on Vita!)
extern "C" void xr_vita_show_missing_data_screen()
{
    if (!VitaGL::EnsureInitialized())
        return;

    Device.dwWidth = 960;
    Device.dwHeight = 544;
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);

    while (true)
    {
        glClearColor(0.06f, 0.07f, 0.08f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        VitaGL::DrawOverlayText(40.f,  48.f, 3.0f, 0xFF33B8FFu, "S.T.A.L.K.E.R. OGSR - PS VITA");
        VitaGL::DrawOverlayText(40.f, 100.f, 2.0f, 0xFFCCCCCCu, "PORT BY TSIFROKAYF | THX: BABASHA, LESAD710, OGSR");
        VitaGL::DrawOverlayText(40.f, 165.f, 2.5f, 0xFF5566FFu, "GAME DATA NOT FOUND!");
        VitaGL::DrawOverlayText(40.f, 225.f, 2.0f, 0xFFFFFFFFu, "COPY SHADOW OF CHERNOBYL FILES TO:");
        VitaGL::DrawOverlayText(40.f, 265.f, 2.5f, 0xFF66FFAAu, "UX0:DATA/STALKER_OGSR/");
        VitaGL::DrawOverlayText(40.f, 325.f, 2.0f, 0xFFDDDDDDu, "REQUIRED: GAMEDATA.DB0..DB9 (OR GAMEDATA/) + FSGAME.LTX");
        VitaGL::DrawOverlayText(40.f, 370.f, 2.0f, 0xFFAAAAAAu, "VITAGL S3TC HARDWARE DDS + POTATO LOW-RAM MODE READY");
        VitaGL::DrawOverlayText(40.f, 455.f, 2.5f, 0xFF33DDFFu, "PRESS CROSS (X) OR START TO EXIT");

        vglSwapBuffers(GL_FALSE);

        SceCtrlData pad{};
        if (sceCtrlPeekBufferPositive(0, &pad, 1) >= 0)
        {
            if (pad.buttons & (SCE_CTRL_CROSS | SCE_CTRL_START))
                break;
        }
        sceKernelDelayThread(16 * 1000);
    }

    VitaGL::Shutdown();
}
