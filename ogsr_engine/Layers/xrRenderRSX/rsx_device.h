#pragma once
// PlayStation 3 RSX Device, Swapchain, Shaders, State & Scratch Ring Manager
// Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

#include "rsx_common.h"

namespace RsxRender
{

struct WorldShaderParams
{
    Fmatrix mvp = Fidentity;
    float   fogStart       = 58.0f;
    float   fogEnd         = 180.0f;
    float   fogEnable      = 0.0f;
    float   useD3DZ        = 1.0f;
    float   fogR           = 0.38f;
    float   fogG           = 0.43f;
    float   fogB           = 0.48f;
    float   colorMul       = 1.0f;
    float   lmEnable       = 0.0f;
    float   detailEnable   = 0.0f;
    float   detailScale    = 160.0f;
    float   detailStrength = 0.75f;
};

class CRsxDevice
{
public:
    bool Init();
    void Shutdown();
    bool IsReady() const { return m_Inited; }

    u32  GetWidth()  const { return m_Width; }
    u32  GetHeight() const { return m_Height; }
    u32  GetFreeVramBytes() const;
    u32  GetUsedVramBytes() const { return m_TrackedVramBytes; }

    gcmContextData* Ctx() const { return m_Ctx; }

    // Frame lifecycle
    void BeginFrame(float clearR, float clearG, float clearB);
    void Clear(bool clearColor, bool clearDepth, float r, float g, float b);
    void EndFrameAndFlip();
    void WaitIdle();

    // VRAM allocation (static VBO/IBO/textures + deferred safe release)
    RsxGpuBuffer AllocStaticBuffer(const void* data, u32 size, u32 align = 128);
    void         DeferFreeVram(void* vramPtr, u32 size);
    void         FlushDeferredFrees(bool forceAll = false);
    void         InvalidateTexCache();

    // Double-buffered per-frame scratch ring in GDDR3 VRAM (zero XDR main RAM cost)
    void*        AllocScratch(u32 bytes, u32 align, u32& outOffset);

    // Pipeline & render states
    void SetViewport(u16 x, u16 y, u16 w, u16 h, float zmin = 0.0f, float zmax = 1.0f);
    void SetScissor(bool enable, int x, int y, int w, int h);
    void SetDepthState(bool testEnable, bool writeEnable);
    void SetCullState(bool enable, bool frontCW = true);
    void SetBlendState(bool enable, bool additive = false);
    void SetAlphaTestState(bool enable, u32 refByte = 128);

    void BindUIPipeline(u32 screenW, u32 screenH);
    void BindWorldPipeline();
    void SetWorldConstants(const WorldShaderParams& p);
    void BindTexture(u8 unit, const RsxTexHandle* tex);

    // Drawing helpers
    void DrawUIVerts(const RsxTexHandle* tex, const RsxVert* verts, u32 count, u32 gcmPrimType);
    void DrawWorldIndexed(u32 vbOffset, u32 vbStride, bool hasUv1, u32 ibOffset, u32 indexCount);
    void DrawWorldScratch(const RsxVert* verts, u32 vCount, const u16* indices, u32 iCount, u32 staticIbOffset = 0xFFFFFFFFu);

private:
    enum class ActivePipe : u8 { None, UI, World };

    void SetupSurface(u32 bufIdx);
    void LoadShaders();

    static constexpr u32 kNumBuffers   = 2;
    static constexpr u32 kScratchBytes = 2u << 20; // 2 MB per frame in GDDR3 VRAM (4 MB total)
    static constexpr u8  kSyncLabel    = 64;

    bool            m_Inited           = false;
    void*           m_IoMem            = nullptr;
    gcmContextData* m_Ctx              = nullptr;
    u32             m_Width            = 1280;
    u32             m_Height           = 720;
    u32             m_ColorPitch       = 0;
    u32             m_DepthPitch       = 0;
    void*           m_ColorBuf[kNumBuffers]{};
    u32             m_ColorOff[kNumBuffers]{};
    void*           m_DepthBuf         = nullptr;
    u32             m_DepthOff         = 0;
    u32             m_CurBuf           = 0;
    bool            m_FirstFrame       = true;
    u32             m_FrameSeq         = 0;
    volatile u32*   m_LabelAddr        = nullptr;

    // Shaders (FP microcode lives permanently in GDDR3 VRAM; zero per-draw patching!)
    const rsxVertexProgram*   m_UiVp        = nullptr;
    const rsxFragmentProgram* m_UiFp        = nullptr;
    void*                     m_UiVpUcode   = nullptr;
    void*                     m_UiFpVram    = nullptr;
    u32                       m_UiFpOffset  = 0;

    const rsxVertexProgram*   m_WorldVp      = nullptr;
    const rsxFragmentProgram* m_WorldFp      = nullptr;
    void*                     m_WorldVpUcode = nullptr;
    void*                     m_WorldFpVram  = nullptr;
    u32                       m_WorldFpOffset = 0;

    // Double-buffered scratch ring in GDDR3 VRAM
    u8*             m_ScratchBase[kNumBuffers]{};
    u32             m_ScratchOff[kNumBuffers]{};
    u32             m_ScratchPos       = 0;

    // Deferred VRAM frees (safe 2-frame latency)
    struct PendingFree { void* ptr; u32 size; u32 frameSeq; };
    xr_vector<PendingFree> m_PendingFrees;
    u32                    m_TrackedVramBytes = 0;
    u32                    m_TotalLocalVram   = 249u << 20;

    ActivePipe      m_ActivePipe       = ActivePipe::None;
    bool            m_ExitRequested    = false;
};

CRsxDevice& GetDevice();

} // namespace RsxRender
