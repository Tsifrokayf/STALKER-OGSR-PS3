#pragma once
// PlayStation 3 RSX 2D UI, Font, Debug, Environment & RenderFactory
// Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

#include "rsx_common.h"
#include "rsx_device.h"
#include "rsx_texture.h"

#include "../../Include/xrRender/UIRender.h"
#include "../../Include/xrRender/UIShader.h"
#include "../../Include/xrRender/UISequenceVideoItem.h"
#include "../../Include/xrRender/FontRender.h"
#include "../../Include/xrRender/DebugRender.h"
#include "../../Include/xrRender/DrawUtils.h"
#include "../../Include/xrRender/RenderFactory.h"

// Global scope so CGameFont's `friend struct rsxFontRender;` grants access to protected fields
struct rsxFontRender final : public IFontRender
{
    RsxRender::CRsxTexture* m_Tex = nullptr;
    void Initialize(LPCSTR cShader, LPCSTR cTexture) override;
    void OnRender(CGameFont& owner) override;
};

namespace RsxRender
{

class CRsxUIShader final : public IUIShader
{
public:
    void Copy(IUIShader& _in) override;
    void create(LPCSTR sh, LPCSTR tex = nullptr, bool no_cache = false) override;
    bool inited() override { return m_Inited; }

    CRsxTexture* GetTexture() const { return m_Tex; }

private:
    CRsxTexture* m_Tex    = nullptr;
    bool         m_Inited = false;
};

class CRsxUIRender final : public IUIRender
{
public:
    void CreateUIGeom() override {}
    void DestroyUIGeom() override {}

    void SetShader(IUIShader& shader) override;
    void SetAlphaRef(int aref) override;

    void SetScissor(Irect* rect = nullptr) override;
    void GetActiveTextureResolution(Fvector2& res) override;

    void PushPoint(float x, float y, float z, u32 C, float u, float v) override;
    void StartPrimitive(u32 iMaxVerts, ePrimitiveType primType, ePointType pointType) override;
    void FlushPrimitive() override;

    LPCSTR UpdateShaderName(LPCSTR tex_name, LPCSTR sh_name) override { (void)tex_name; return sh_name; }

    void CacheSetXformWorld(const Fmatrix& M) override { m_World = M; }
    void CacheSetCullMode(CullMode) override {}

    void* DynTextureCreate(const void* rgba, u32 w, u32 h) override;
    void  DynTextureDestroy(void* handle) override;
    void  SetDynTexture(void* handle) override;

    void DrawTexturedVerts(const RsxTexHandle* tex, const RsxVert* verts, u32 count, u32 gcmPrim);

private:
    xr_vector<RsxVert>  m_Verts;
    ePrimitiveType      m_PrimType    = ptNone;
    ePointType          m_PointType   = pttNone;
    const RsxTexHandle* m_ActiveTex   = nullptr;
    u32                 m_ActiveTexW  = 1;
    u32                 m_ActiveTexH  = 1;
    int                 m_AlphaRef    = 0;
    bool                m_ScissorOn   = false;
    Irect               m_ScissorRect{};
    Fmatrix             m_World       = Fidentity;
};

CRsxUIRender&   GetUIRender();
IRenderFactory& GetRenderFactory();
IDebugRender&   GetDebugRender();
CDUInterface&   GetDrawUtils();

void DrawOverlayText(float x, float y, float scale, u32 d3dColor, const char* text);

} // namespace RsxRender
