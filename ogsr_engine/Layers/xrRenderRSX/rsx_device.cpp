// PlayStation 3 RSX Device, Swapchain, Shaders, State & Scratch Ring Manager
// Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

#include "rsx_device.h"
#include "shaders/rsx_shaders_bin.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <malloc.h>
#include <mutex>
#include <thread>
#include <unistd.h>

extern "C" void xr_ps3_set_vram_free(uint64_t free_vram);

namespace
{
std::mutex            s_VramHeapMtx;
std::atomic<uintptr_t> s_VramBase{0};
std::atomic<uintptr_t> s_VramEnd{0};
std::atomic<u32>       s_VramSpillBytes{0};
std::atomic<int>       s_VramSpillPause{0};
constexpr u32          kVramSpillMagic    = 0x5652414Du; // 'VRAM'
constexpr size_t       kVramSpillHdrSz    = 64u;
constexpr u32          kVramGpuReserve    = 8u << 20;    // normal direct-routing reserve (8 MB for late GPU textures & UI)
constexpr u32          kVramEmergReserve  = 1u << 20;    // emergency XDR-OOM reserve (never fail while VRAM is free!)

struct VramSpillHeader
{
    u32 magic;
    u32 totalBytes;
    u64 userBytes;
};
} // namespace

namespace RsxRender
{

static std::thread::id s_RenderThreadId{};
static bool            s_ExitFlag = false;

static void ps3_sysutil_cb(u64 status, u64 /*param*/, void* /*userdata*/)
{
    if (status == SYSUTIL_EXIT_GAME)
        s_ExitFlag = true;
}

bool CRsxDevice::Init()
{
    if (m_Inited)
        return true;

    s_RenderThreadId = std::this_thread::get_id();
    sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, ps3_sysutil_cb, nullptr);

    // 4 MB host IO buffer (1 MB FIFO + 3 MB IO) keeps XDR main RAM footprint minimal
    constexpr u32 kCmdSize = 1u << 20;
    constexpr u32 kIoSize  = 4u << 20;
    m_IoMem = memalign(1u << 20, kIoSize);
    if (!m_IoMem)
    {
        fprintf(stderr, "[ogsr/ps3] RSX memalign(4MB) failed!\n");
        return false;
    }
    memset(m_IoMem, 0, kIoSize);

    if (rsxInit(&m_Ctx, kCmdSize, kIoSize, m_IoMem) != 0 || !m_Ctx)
    {
        fprintf(stderr, "[ogsr/ps3] rsxInit failed!\n");
        return false;
    }

    gcmConfiguration cfg{};
    gcmGetConfiguration(&cfg);
    if (cfg.localSize > 0)
    {
        m_TotalLocalVram = cfg.localSize;
        // ATTRIBUTE_PRXPTR uses mode(SI) (32-bit); zero-extend explicitly so 0xC0000000
        // never sign-extends to 0xFFFFFFFFC0000000 on 64-bit Cell PPU!
        const uintptr_t base = static_cast<uintptr_t>(static_cast<u32>(reinterpret_cast<uintptr_t>(cfg.localAddress)));
        s_VramBase.store(base, std::memory_order_release);
        s_VramEnd.store(base + static_cast<uintptr_t>(cfg.localSize), std::memory_order_release);
    }

    // Configure 1280x720p HD video output (or fall back to active display resolution)
    videoState vstate{};
    videoResolution vres{1280, 720};
    videoGetState(VIDEO_PRIMARY, 0, &vstate);

    videoConfiguration vcfg{};
    memset(&vcfg, 0, sizeof(vcfg));
    u8 targetRes = VIDEO_RESOLUTION_720;
    if (videoGetResolutionAvailability(VIDEO_PRIMARY, VIDEO_RESOLUTION_720, VIDEO_ASPECT_16_9, 0) <= 0)
        targetRes = vstate.displayMode.resolution;

    videoGetResolution(targetRes, &vres);
    if (vres.width == 0 || vres.height == 0)
    {
        vres.width = 1280;
        vres.height = 720;
    }
    m_Width = vres.width;
    m_Height = vres.height;
    m_ColorPitch = rsxAlign(64, m_Width * 4);
    m_DepthPitch = rsxAlign(64, m_Width * 4);

    vcfg.resolution = targetRes;
    vcfg.format = VIDEO_BUFFER_FORMAT_XRGB;
    vcfg.aspect = VIDEO_ASPECT_AUTO;
    vcfg.pitch = m_ColorPitch;
    videoConfigure(VIDEO_PRIMARY, &vcfg, nullptr, 1);

    gcmSetFlipMode(GCM_FLIP_VSYNC);

    // Allocate double-buffered color buffers + Z24S8 depth buffer in GDDR3 VRAM
    const u32 colorBytes = m_ColorPitch * m_Height;
    for (u32 i = 0; i < kNumBuffers; ++i)
    {
        m_ColorBuf[i] = rsxMemalign(64, colorBytes);
        if (!m_ColorBuf[i])
        {
            fprintf(stderr, "[ogsr/ps3] rsxMemalign color buffer %u failed!\n", i);
            return false;
        }
        rsxAddressToOffset(m_ColorBuf[i], &m_ColorOff[i]);
        gcmSetDisplayBuffer(u8(i), m_ColorOff[i], m_ColorPitch, m_Width, m_Height);
        m_TrackedVramBytes += colorBytes;
    }

    const u32 depthBytes = m_DepthPitch * m_Height;
    m_DepthBuf = rsxMemalign(64, depthBytes);
    if (!m_DepthBuf)
    {
        fprintf(stderr, "[ogsr/ps3] rsxMemalign depth buffer failed!\n");
        return false;
    }
    rsxAddressToOffset(m_DepthBuf, &m_DepthOff);
    m_TrackedVramBytes += depthBytes;

    // Allocate double-buffered dynamic scratch ring in GDDR3 VRAM (4 MB per frame)
    for (u32 i = 0; i < kNumBuffers; ++i)
    {
        m_ScratchBase[i] = static_cast<u8*>(rsxMemalign(128, kScratchBytes));
        if (!m_ScratchBase[i])
        {
            fprintf(stderr, "[ogsr/ps3] rsxMemalign scratch ring %u failed!\n", i);
            return false;
        }
        rsxAddressToOffset(m_ScratchBase[i], &m_ScratchOff[i]);
        m_TrackedVramBytes += kScratchBytes;
    }

    m_LabelAddr = gcmGetLabelAddress(kSyncLabel);
    if (m_LabelAddr)
        *m_LabelAddr = 0;

    LoadShaders();
    gcmResetFlipStatus();
    m_CurBuf = 0;
    m_FirstFrame = true;
    m_FrameSeq = 0;
    m_Inited = true;

    // Initial RSX default state
    SetupSurface(m_CurBuf);
    SetViewport(0, 0, u16(m_Width), u16(m_Height), 0.0f, 1.0f);
    rsxSetColorMask(m_Ctx, GCM_COLOR_MASK_A | GCM_COLOR_MASK_R | GCM_COLOR_MASK_G | GCM_COLOR_MASK_B);
    rsxSetColorMaskMrt(m_Ctx, 0);
    rsxSetShadeModel(m_Ctx, GCM_SHADE_MODEL_SMOOTH);
    rsxSetDepthFunc(m_Ctx, GCM_LEQUAL);
    rsxSetZMinMaxControl(m_Ctx, GCM_TRUE, GCM_FALSE, GCM_FALSE);
    rsxSetBlendEquation(m_Ctx, GCM_FUNC_ADD, GCM_FUNC_ADD);
    rsxSetFrontPolygonMode(m_Ctx, GCM_POLYGON_MODE_FILL);
    rsxSetBackPolygonMode(m_Ctx, GCM_POLYGON_MODE_FILL);
    rsxSetClearDepthStencil(m_Ctx, 0xFFFFFF00u);
    rsxSetClearColor(m_Ctx, PackClearARGB(0.05f, 0.06f, 0.07f, 1.0f));
    rsxClearSurface(m_Ctx, GCM_CLEAR_M);
    rsxFlushBuffer(m_Ctx);

    xr_ps3_set_vram_free(GetFreeVramBytes());
    fprintf(stderr, "[ogsr/ps3] RSX initialized: %ux%u (localVRAM=%u MB, freeVRAM=%u MB, scratch=2x%u MB)\n",
            m_Width, m_Height, m_TotalLocalVram >> 20, GetFreeVramBytes() >> 20, kScratchBytes >> 20);
    fflush(stderr);
    return true;
}

void CRsxDevice::LoadShaders()
{
    u32 ucodeSize = 0;
    void* fpSrc = nullptr;

    // 1. UI shaders
    m_UiVp = reinterpret_cast<const rsxVertexProgram*>(g_rsx_ui_vpo);
    m_UiFp = reinterpret_cast<const rsxFragmentProgram*>(g_rsx_ui_fpo);
    rsxVertexProgramGetUCode(m_UiVp, &m_UiVpUcode, &ucodeSize);
    rsxFragmentProgramGetUCode(m_UiFp, &fpSrc, &ucodeSize);
    m_UiFpVram = rsxMemalign(64, rsxAlign(64, ucodeSize));
    memcpy(m_UiFpVram, fpSrc, ucodeSize);
    rsxAddressToOffset(m_UiFpVram, &m_UiFpOffset);
    m_TrackedVramBytes += rsxAlign(64, ucodeSize);

    // 2. World shaders
    m_WorldVp = reinterpret_cast<const rsxVertexProgram*>(g_rsx_world_vpo);
    m_WorldFp = reinterpret_cast<const rsxFragmentProgram*>(g_rsx_world_fpo);
    rsxVertexProgramGetUCode(m_WorldVp, &m_WorldVpUcode, &ucodeSize);
    rsxFragmentProgramGetUCode(m_WorldFp, &fpSrc, &ucodeSize);
    m_WorldFpVram = rsxMemalign(64, rsxAlign(64, ucodeSize));
    memcpy(m_WorldFpVram, fpSrc, ucodeSize);
    rsxAddressToOffset(m_WorldFpVram, &m_WorldFpOffset);
    m_TrackedVramBytes += rsxAlign(64, ucodeSize);
}

void CRsxDevice::Shutdown()
{
    if (!m_Inited)
        return;
    WaitIdle();
    FlushDeferredFrees(true);
    std::lock_guard<std::mutex> lk(s_VramHeapMtx);
    for (u32 i = 0; i < kNumBuffers; ++i)
    {
        if (m_ColorBuf[i])   { rsxFree(m_ColorBuf[i]);   m_ColorBuf[i] = nullptr; }
        if (m_ScratchBase[i]) { rsxFree(m_ScratchBase[i]); m_ScratchBase[i] = nullptr; }
    }
    if (m_DepthBuf)   { rsxFree(m_DepthBuf);   m_DepthBuf = nullptr; }
    if (m_UiFpVram)   { rsxFree(m_UiFpVram);   m_UiFpVram = nullptr; }
    if (m_WorldFpVram) { rsxFree(m_WorldFpVram); m_WorldFpVram = nullptr; }
    sysUtilUnregisterCallback(SYSUTIL_EVENT_SLOT0);
    m_Inited = false;
}

u32 CRsxDevice::GetFreeVramBytes() const
{
    const u32 used = m_TrackedVramBytes + s_VramSpillBytes.load(std::memory_order_relaxed);
    return (m_TotalLocalVram > used) ? (m_TotalLocalVram - used) : 0u;
}

void CRsxDevice::SetupSurface(u32 bufIdx)
{
    gcmSurface sf{};
    sf.colorFormat      = GCM_SURFACE_A8R8G8B8;
    sf.colorTarget      = GCM_SURFACE_TARGET_0;
    sf.colorLocation[0] = GCM_LOCATION_RSX;
    sf.colorOffset[0]   = m_ColorOff[bufIdx];
    sf.colorPitch[0]    = m_ColorPitch;
    for (int i = 1; i < GCM_MAX_MRT_COUNT; ++i)
    {
        sf.colorLocation[i] = GCM_LOCATION_RSX;
        sf.colorOffset[i]   = 0;
        sf.colorPitch[i]    = 64;
    }
    sf.depthFormat      = GCM_SURFACE_ZETA_Z24S8;
    sf.depthLocation    = GCM_LOCATION_RSX;
    sf.depthOffset      = m_DepthOff;
    sf.depthPitch       = m_DepthPitch;
    sf.type             = GCM_SURFACE_TYPE_LINEAR;
    sf.antiAlias        = GCM_SURFACE_CENTER_1;
    sf.width            = u16(m_Width);
    sf.height           = u16(m_Height);
    sf.x                = 0;
    sf.y                = 0;
    rsxSetSurface(m_Ctx, &sf);
}

void CRsxDevice::WaitIdle()
{
    if (!m_Inited || !m_Ctx)
        return;
    const u32 seq = ++m_FrameSeq;
    rsxSetWriteBackendLabel(m_Ctx, kSyncLabel, seq);
    rsxSetWaitForIdle(m_Ctx);
    rsxFlushBuffer(m_Ctx);
    if (m_LabelAddr)
    {
        for (int i = 0; i < 10000 && *m_LabelAddr != seq; ++i)
            usleep(100);
    }
}

void CRsxDevice::BeginFrame(float clearR, float clearG, float clearB)
{
    if (!m_Inited)
        return;

    sysUtilCheckCallback();
    if (s_ExitFlag)
    {
        m_ExitRequested = true;
        PostQuitMessage(0);
    }

    // Ensure GPU has finished reading the scratch ring buffer of m_CurBuf (2 frames ago)
    if (m_LabelAddr && m_FrameSeq >= kNumBuffers)
    {
        const u32 waitSeq = m_FrameSeq - (kNumBuffers - 1);
        for (int i = 0; i < 20000 && *m_LabelAddr < waitSeq; ++i)
            usleep(100);
    }

    FlushDeferredFrees(false);
    m_ScratchPos = 0;
    m_ActivePipe = ActivePipe::None;

    SetupSurface(m_CurBuf);
    SetViewport(0, 0, u16(m_Width), u16(m_Height), 0.0f, 1.0f);
    rsxSetScissor(m_Ctx, 0, 0, u16(m_Width), u16(m_Height));
    rsxSetColorMask(m_Ctx, GCM_COLOR_MASK_A | GCM_COLOR_MASK_R | GCM_COLOR_MASK_G | GCM_COLOR_MASK_B);
    rsxSetDepthWriteEnable(m_Ctx, GCM_TRUE);
    rsxSetClearDepthStencil(m_Ctx, 0xFFFFFF00u);
    rsxSetClearColor(m_Ctx, PackClearARGB(clearR, clearG, clearB, 1.0f));
    rsxClearSurface(m_Ctx, GCM_CLEAR_M);
    rsxInvalidateVertexCache(m_Ctx);
}

void CRsxDevice::Clear(bool clearColor, bool clearDepth, float r, float g, float b)
{
    if (!m_Inited)
        return;
    u32 mask = 0;
    if (clearColor)
    {
        rsxSetClearColor(m_Ctx, PackClearARGB(r, g, b, 1.0f));
        mask |= GCM_CLEAR_R | GCM_CLEAR_G | GCM_CLEAR_B | GCM_CLEAR_A;
    }
    if (clearDepth)
    {
        rsxSetDepthWriteEnable(m_Ctx, GCM_TRUE);
        rsxSetClearDepthStencil(m_Ctx, 0xFFFFFF00u);
        mask |= GCM_CLEAR_Z | GCM_CLEAR_S;
    }
    if (mask)
        rsxClearSurface(m_Ctx, mask);
}

void CRsxDevice::EndFrameAndFlip()
{
    if (!m_Inited)
        return;

    const u32 seq = ++m_FrameSeq;
    rsxSetWriteBackendLabel(m_Ctx, kSyncLabel, seq);

    if (!m_FirstFrame)
    {
        while (gcmGetFlipStatus() != 0)
        {
            sysUtilCheckCallback();
            usleep(200);
        }
        gcmResetFlipStatus();
    }
    m_FirstFrame = false;

    gcmSetFlip(m_Ctx, u8(m_CurBuf));
    rsxFlushBuffer(m_Ctx);
    gcmSetWaitFlip(m_Ctx);

    m_CurBuf = (m_CurBuf + 1u) % kNumBuffers;
    m_ActivePipe = ActivePipe::None;
    xr_ps3_set_vram_free(GetFreeVramBytes());
}

RsxGpuBuffer CRsxDevice::AllocStaticBuffer(const void* data, u32 size, u32 align)
{
    RsxGpuBuffer buf{};
    if (!m_Inited || size == 0)
        return buf;
    const u32 a = std::max(16u, align);
    const u32 alignedSz = rsxAlign(a, size);
    void* p = nullptr;
    {
        std::lock_guard<std::mutex> lk(s_VramHeapMtx);
        p = rsxMemalign(a, alignedSz);
        if (p)
            m_TrackedVramBytes += alignedSz;
    }
    if (!p)
        return buf;
    if (data)
        memcpy(p, data, size);
    rsxAddressToOffset(p, &buf.offset);
    buf.ptr = p;
    buf.size = alignedSz;
    return buf;
}

void CRsxDevice::DeferFreeVram(void* vramPtr, u32 size)
{
    if (!vramPtr)
        return;
    m_PendingFrees.push_back(PendingFree{vramPtr, size, m_FrameSeq});
}

void CRsxDevice::FlushDeferredFrees(bool forceAll)
{
    if (m_PendingFrees.empty())
        return;
    const u32 doneSeq = m_LabelAddr ? *m_LabelAddr : m_FrameSeq;
    size_t writeIdx = 0;
    std::lock_guard<std::mutex> lk(s_VramHeapMtx);
    for (size_t i = 0; i < m_PendingFrees.size(); ++i)
    {
        const PendingFree& pf = m_PendingFrees[i];
        if (forceAll || doneSeq >= pf.frameSeq)
        {
            rsxFree(pf.ptr);
            m_TrackedVramBytes = (m_TrackedVramBytes > pf.size) ? (m_TrackedVramBytes - pf.size) : 0u;
        }
        else
        {
            m_PendingFrees[writeIdx++] = pf;
        }
    }
    m_PendingFrees.resize(writeIdx);
}

void CRsxDevice::InvalidateTexCache()
{
    if (m_Inited && m_Ctx)
        rsxInvalidateTextureCache(m_Ctx, GCM_INVALIDATE_TEXTURE);
}

void* CRsxDevice::AllocScratch(u32 bytes, u32 align, u32& outOffset)
{
    if (!m_Inited || bytes == 0)
        return nullptr;
    const u32 a = std::max(16u, align);
    const u32 alignedPos = rsxAlign(a, m_ScratchPos);
    if (alignedPos + bytes > kScratchBytes)
        return nullptr;
    u8* ptr = m_ScratchBase[m_CurBuf] + alignedPos;
    outOffset = m_ScratchOff[m_CurBuf] + alignedPos;
    m_ScratchPos = alignedPos + bytes;
    return ptr;
}

void CRsxDevice::SetViewport(u16 x, u16 y, u16 w, u16 h, float zmin, float zmax)
{
    if (!m_Inited)
        return;
    // OpenGL-style Y-up clip space (+1 = top, -1 = bottom), Z [-1, +1] -> [zmin, zmax]
    f32 scale[4]  = {f32(w) * 0.5f, f32(h) * -0.5f, (zmax - zmin) * 0.5f, 0.0f};
    f32 offset[4] = {f32(x) + f32(w) * 0.5f, f32(y) + f32(h) * 0.5f, (zmax + zmin) * 0.5f, 0.0f};
    rsxSetViewport(m_Ctx, x, y, w, h, zmin, zmax, scale, offset);
}

void CRsxDevice::SetScissor(bool enable, int x, int y, int w, int h)
{
    if (!m_Inited)
        return;
    if (!enable)
    {
        rsxSetScissor(m_Ctx, 0, 0, u16(m_Width), u16(m_Height));
        return;
    }
    const int sx = std::clamp(x, 0, int(m_Width));
    const int sy = std::clamp(y, 0, int(m_Height));
    const int sw = std::clamp(w, 0, int(m_Width) - sx);
    const int sh = std::clamp(h, 0, int(m_Height) - sy);
    rsxSetScissor(m_Ctx, u16(sx), u16(sy), u16(sw), u16(sh));
}

void CRsxDevice::SetDepthState(bool testEnable, bool writeEnable)
{
    if (!m_Inited) return;
    rsxSetDepthTestEnable(m_Ctx, testEnable ? GCM_TRUE : GCM_FALSE);
    rsxSetDepthWriteEnable(m_Ctx, writeEnable ? GCM_TRUE : GCM_FALSE);
    rsxSetDepthFunc(m_Ctx, GCM_LEQUAL);
}

void CRsxDevice::SetCullState(bool enable, bool frontCW)
{
    if (!m_Inited) return;
    rsxSetCullFaceEnable(m_Ctx, enable ? GCM_TRUE : GCM_FALSE);
    if (enable)
    {
        rsxSetFrontFace(m_Ctx, frontCW ? GCM_FRONTFACE_CW : GCM_FRONTFACE_CCW);
        rsxSetCullFace(m_Ctx, GCM_CULL_BACK);
    }
}

void CRsxDevice::SetBlendState(bool enable, bool additive)
{
    if (!m_Inited) return;
    rsxSetBlendEnable(m_Ctx, enable ? GCM_TRUE : GCM_FALSE);
    if (enable)
    {
        rsxSetBlendEquation(m_Ctx, GCM_FUNC_ADD, GCM_FUNC_ADD);
        if (additive)
            rsxSetBlendFunc(m_Ctx, GCM_SRC_ALPHA, GCM_ONE, GCM_SRC_ALPHA, GCM_ONE);
        else
            rsxSetBlendFunc(m_Ctx, GCM_SRC_ALPHA, GCM_ONE_MINUS_SRC_ALPHA, GCM_SRC_ALPHA, GCM_ONE_MINUS_SRC_ALPHA);
    }
}

void CRsxDevice::SetAlphaTestState(bool enable, u32 refByte)
{
    if (!m_Inited) return;
    rsxSetAlphaTestEnable(m_Ctx, enable ? GCM_TRUE : GCM_FALSE);
    if (enable)
        rsxSetAlphaFunc(m_Ctx, GCM_GREATER, refByte);
}

void CRsxDevice::BindUIPipeline(u32 screenW, u32 screenH)
{
    if (!m_Inited) return;
    if (m_ActivePipe != ActivePipe::UI)
    {
        rsxLoadVertexProgram(m_Ctx, m_UiVp, m_UiVpUcode);
        rsxLoadFragmentProgramLocation(m_Ctx, m_UiFp, m_UiFpOffset, GCM_LOCATION_RSX);
        m_ActivePipe = ActivePipe::UI;
    }
    const f32 w = f32(screenW ? screenW : m_Width);
    const f32 h = f32(screenH ? screenH : m_Height);
    alignas(16) const f32 scale[4] = {2.0f / w, -2.0f / h, -1.0f, 1.0f};
    // Note: use rsxLoadVertexProgramParameterBlock (PSL1GHT rsxSetVertexProgramConstants has fctidz + double-advance bugs!)
    rsxLoadVertexProgramParameterBlock(m_Ctx, 0, 1, scale);
}

void CRsxDevice::BindWorldPipeline()
{
    if (!m_Inited) return;
    if (m_ActivePipe != ActivePipe::World)
    {
        rsxLoadVertexProgram(m_Ctx, m_WorldVp, m_WorldVpUcode);
        rsxLoadFragmentProgramLocation(m_Ctx, m_WorldFp, m_WorldFpOffset, GCM_LOCATION_RSX);
        m_ActivePipe = ActivePipe::World;
    }
}

void CRsxDevice::SetWorldConstants(const WorldShaderParams& p)
{
    if (!m_Inited) return;
    const Fmatrix& M = p.mvp;
    const f32 invFog = 1.0f / std::max(1.0f, p.fogEnd - p.fogStart);
    // Registers c[0..6] match world.vcg exactly (columns of X-Ray row-major Fmatrix for dot(p, uMvp*))
    alignas(16) const f32 regs[7 * 4] = {
        M._11, M._21, M._31, M._41,                                    // c[0]: uMvp0
        M._12, M._22, M._32, M._42,                                    // c[1]: uMvp1
        M._13, M._23, M._33, M._43,                                    // c[2]: uMvp2
        M._14, M._24, M._34, M._44,                                    // c[3]: uMvp3
        p.fogStart, invFog, p.fogEnable, p.useD3DZ,                    // c[4]: uFogParams
        p.fogR, p.fogG, p.fogB, p.colorMul,                            // c[5]: uFogColor
        p.lmEnable, p.detailEnable, p.detailScale, p.detailStrength    // c[6]: uTexMode
    };
    rsxLoadVertexProgramParameterBlock(m_Ctx, 0, 7, regs);
}

void CRsxDevice::BindTexture(u8 unit, const RsxTexHandle* tex)
{
    if (!m_Inited || !tex || !tex->valid)
        return;
    rsxLoadTexture(m_Ctx, unit, &tex->gcm);
    const u16 maxLod = (tex->mipCount > 1) ? u16((tex->mipCount - 1) << 8) : 0;
    rsxTextureControl(m_Ctx, unit, GCM_TRUE, 0, maxLod, tex->maxAniso);
    rsxTextureFilter(m_Ctx, unit, 0, tex->minFilt, tex->magFilt, GCM_TEXTURE_CONVOLUTION_QUINCUNX);
    rsxTextureWrapMode(m_Ctx, unit, tex->wrap, tex->wrap, GCM_TEXTURE_CLAMP_TO_EDGE,
                       GCM_TEXTURE_UNSIGNED_REMAP_NORMAL, GCM_TEXTURE_ZFUNC_LESS, 0);
}

void CRsxDevice::DrawUIVerts(const RsxTexHandle* tex, const RsxVert* verts, u32 count, u32 gcmPrimType)
{
    if (!m_Inited || !verts || count == 0 || !tex || !tex->valid)
        return;
    const u32 bytes = count * sizeof(RsxVert);
    u32 vOff = 0;
    void* dst = AllocScratch(bytes, 16, vOff);
    if (!dst)
        return;
    memcpy(dst, verts, bytes);

    BindTexture(0, tex);
    rsxBindVertexArrayAttrib(m_Ctx, GCM_VERTEX_ATTRIB_POS,    0, vOff + offsetof(RsxVert, x),    sizeof(RsxVert), 3, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
    rsxBindVertexArrayAttrib(m_Ctx, GCM_VERTEX_ATTRIB_TEX0,   0, vOff + offsetof(RsxVert, u),    sizeof(RsxVert), 2, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
    rsxBindVertexArrayAttrib(m_Ctx, GCM_VERTEX_ATTRIB_COLOR0, 0, vOff + offsetof(RsxVert, rgba), sizeof(RsxVert), 4, GCM_VERTEX_DATA_TYPE_U8,  GCM_LOCATION_RSX);
    rsxDrawVertexArray(m_Ctx, gcmPrimType, 0, count);
}

void CRsxDevice::DrawWorldIndexed(u32 vbOffset, u32 vbStride, bool hasUv1, u32 ibOffset, u32 indexCount)
{
    if (!m_Inited || indexCount == 0)
        return;
    if (hasUv1)
    {
        rsxBindVertexArrayAttrib(m_Ctx, GCM_VERTEX_ATTRIB_POS,    0, vbOffset + offsetof(RsxLevelVert, x),    vbStride, 3, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
        rsxBindVertexArrayAttrib(m_Ctx, GCM_VERTEX_ATTRIB_TEX0,   0, vbOffset + offsetof(RsxLevelVert, u),    vbStride, 2, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
        rsxBindVertexArrayAttrib(m_Ctx, GCM_VERTEX_ATTRIB_TEX1,   0, vbOffset + offsetof(RsxLevelVert, lu),   vbStride, 2, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
        rsxBindVertexArrayAttrib(m_Ctx, GCM_VERTEX_ATTRIB_COLOR0, 0, vbOffset + offsetof(RsxLevelVert, rgba), vbStride, 4, GCM_VERTEX_DATA_TYPE_U8,  GCM_LOCATION_RSX);
    }
    else
    {
        rsxBindVertexArrayAttrib(m_Ctx, GCM_VERTEX_ATTRIB_POS,    0, vbOffset + offsetof(RsxVert, x),    vbStride, 3, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
        rsxBindVertexArrayAttrib(m_Ctx, GCM_VERTEX_ATTRIB_TEX0,   0, vbOffset + offsetof(RsxVert, u),    vbStride, 2, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
        rsxBindVertexArrayAttrib(m_Ctx, GCM_VERTEX_ATTRIB_TEX1,   0, vbOffset + offsetof(RsxVert, u),    vbStride, 2, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
        rsxBindVertexArrayAttrib(m_Ctx, GCM_VERTEX_ATTRIB_COLOR0, 0, vbOffset + offsetof(RsxVert, rgba), vbStride, 4, GCM_VERTEX_DATA_TYPE_U8,  GCM_LOCATION_RSX);
    }
    rsxDrawIndexArray(m_Ctx, GCM_TYPE_TRIANGLES, ibOffset, indexCount, GCM_INDEX_TYPE_16B, GCM_LOCATION_RSX);
}

void CRsxDevice::DrawWorldScratch(const RsxVert* verts, u32 vCount, const u16* indices, u32 iCount, u32 staticIbOffset)
{
    if (!m_Inited || !verts || vCount == 0 || iCount == 0)
        return;

    const u32 vBytes = vCount * sizeof(RsxVert);
    u32 vOff = 0;
    void* vDst = AllocScratch(vBytes, 16, vOff);
    if (!vDst)
        return;
    memcpy(vDst, verts, vBytes);

    u32 iOff = staticIbOffset;
    if (iOff == 0xFFFFFFFFu)
    {
        if (!indices)
            return;
        const u32 iBytes = iCount * sizeof(u16);
        void* iDst = AllocScratch(iBytes, 16, iOff);
        if (!iDst)
            return;
        memcpy(iDst, indices, iBytes);
    }

    DrawWorldIndexed(vOff, sizeof(RsxVert), false, iOff, iCount);
}

CRsxDevice& GetDevice()
{
    static CRsxDevice s_dev;
    return s_dev;
}

bool EnsureInitialized()
{
    return GetDevice().Init();
}

void Shutdown()
{
    GetDevice().Shutdown();
}

bool IsInitialized()
{
    return GetDevice().IsReady();
}

bool IsRenderThread()
{
    return IsInitialized() && (std::this_thread::get_id() == s_RenderThreadId);
}

} // namespace RsxRender

extern "C" int xr_ps3_is_vram_ptr(const void* p)
{
    if (!p)
        return 0;
    const uintptr_t base = s_VramBase.load(std::memory_order_acquire);
    const uintptr_t end  = s_VramEnd.load(std::memory_order_acquire);
    const uintptr_t addr = reinterpret_cast<uintptr_t>(p);
    return (base != 0 && addr >= base && addr < end) ? 1 : 0;
}

static void* ps3_vram_alloc_with_reserve(size_t sz, u32 reserveBytes)
{
    if (sz == 0)
        sz = 1;
    if (!RsxRender::IsInitialized())
        return nullptr;
    const size_t total = ((sz + kVramSpillHdrSz + 63u) & ~size_t(63u));
    if (total > (200u << 20))
        return nullptr;

    std::lock_guard<std::mutex> lk(s_VramHeapMtx);
    const u32 freeNow = RsxRender::GetDevice().GetFreeVramBytes();
    if (freeNow < total + reserveBytes)
        return nullptr;

    u8* raw = static_cast<u8*>(rsxMemalign(64, static_cast<u32>(total)));
    if (!raw)
        return nullptr;
    auto* hdr = reinterpret_cast<VramSpillHeader*>(raw);
    hdr->magic      = kVramSpillMagic;
    hdr->totalBytes = static_cast<u32>(total);
    hdr->userBytes  = static_cast<u64>(sz);
    s_VramSpillBytes.fetch_add(static_cast<u32>(total), std::memory_order_relaxed);
    xr_ps3_set_vram_free(RsxRender::GetDevice().GetFreeVramBytes());
    return raw + kVramSpillHdrSz;
}

extern "C" void xr_ps3_vram_spill_pause(int paused)
{
    if (paused)
        s_VramSpillPause.fetch_add(1, std::memory_order_acq_rel);
    else
        s_VramSpillPause.fetch_sub(1, std::memory_order_acq_rel);
}

extern "C" void* xr_ps3_vram_alloc(size_t sz)
{
    if (s_VramSpillPause.load(std::memory_order_acquire) > 0)
        return nullptr;
    return ps3_vram_alloc_with_reserve(sz, kVramGpuReserve);
}

extern "C" void* xr_ps3_vram_alloc_emergency(size_t sz)
{
    return ps3_vram_alloc_with_reserve(sz, kVramEmergReserve);
}

extern "C" void xr_ps3_vram_free(void* p)
{
    if (!p || !xr_ps3_is_vram_ptr(p))
        return;
    u8* raw = static_cast<u8*>(p) - kVramSpillHdrSz;
    std::lock_guard<std::mutex> lk(s_VramHeapMtx);
    auto* hdr = reinterpret_cast<VramSpillHeader*>(raw);
    if (hdr->magic != kVramSpillMagic)
        return;
    const u32 total = hdr->totalBytes;
    hdr->magic = 0;
    rsxFree(raw);
    const u32 prev = s_VramSpillBytes.load(std::memory_order_relaxed);
    s_VramSpillBytes.store((prev > total) ? (prev - total) : 0u, std::memory_order_relaxed);
    xr_ps3_set_vram_free(RsxRender::GetDevice().GetFreeVramBytes());
}

extern "C" void* xr_ps3_vram_realloc(void* p, size_t new_sz)
{
    if (!p)
        return xr_ps3_vram_alloc(new_sz);
    if (new_sz == 0)
    {
        xr_ps3_vram_free(p);
        return nullptr;
    }
    u8* raw = static_cast<u8*>(p) - kVramSpillHdrSz;
    auto* hdr = reinterpret_cast<VramSpillHeader*>(raw);
    const size_t old_sz = (hdr->magic == kVramSpillMagic) ? static_cast<size_t>(hdr->userBytes) : 0u;
    void* dst = (new_sz < (4u << 10)) ? malloc(new_sz) : nullptr;
    if (!dst)
        dst = xr_ps3_vram_alloc(new_sz);
    if (!dst)
        dst = malloc(new_sz);
    if (!dst)
        dst = xr_ps3_vram_alloc_emergency(new_sz);
    if (!dst)
        return nullptr;
    if (old_sz > 0)
        memcpy(dst, p, std::min(old_sz, new_sz));
    xr_ps3_vram_free(p);
    return dst;
}
