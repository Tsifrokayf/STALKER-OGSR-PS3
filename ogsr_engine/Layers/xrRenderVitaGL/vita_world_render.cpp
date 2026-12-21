// PS Vita vitaGL Forward World Renderer, OGF / Level Geometry Loader & CRenderVitaGL
// Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

#include "vita_world_render.h"
#include "vita_ui_render.h"

#include "../../xr_3da/device.h"
#include "../../xr_3da/Environment.h"
#include "../../xr_3da/Fmesh.h"
#include "../../xr_3da/xrLevel.h"
#include "../../xr_3da/bone.h"
#include "../../xr_3da/GameMtlLib.h"
#include "../../xr_3da/vismask.h"
#include "../../xr_3da/XR_IOConsole.h"
#include "../../xr_3da/xr_ioc_cmd.h"
#include "../../xr_3da/IRenderable.h"
#include "../../xr_3da/IGame_Level.h"
#include "../../xr_3da/xr_object.h"
#include "../../xr_3da/IGame_Persistent.h"
#include "../../xr_3da/CustomHUD.h"
#include "../../xr_3da/SkeletonMotions.h"
#include "../../xrCDB/ISpatial.h"
#include "../../Include/xrRender/Kinematics.h"
#include "../../Include/xrRender/KinematicsAnimated.h"
#include "../../Include/xrRender/animation_blend.h"
#include "../../Include/xrRender/ParticleCustom.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <malloc.h>
#include <psp2/kernel/sysmem.h>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>

extern "C" unsigned int _newlib_heap_size_user;

// ============================================================================
// Engine-referenced globals (normally defined in xrRenderVulkan)
// ============================================================================
bool     g_bDeviceLost = false;
Fvector4 ps_ssfx_grass_interactive = {0, 0, 0, 0};
Fvector4 ps_ssfx_int_grass_params_2 = {0, 0, 0, 0};
Fvector4 ps_ssfx_hud_drops_1 = {0, 0, 0, 0};
Fvector4 ps_ssfx_hud_drops_2 = {0, 0, 0, 0};
Fvector4 ps_ssfx_hud_drops_1_cfg = {0, 0, 0, 0};
Fvector4 ps_ssfx_hud_drops_2_cfg = {0, 0, 0, 0};
Fvector4 ps_ssfx_wetsurfaces_1 = {0, 0, 0, 0};
Fvector4 ps_ssfx_wetsurfaces_2 = {0, 0, 0, 0};
Fvector4 ps_ssfx_wetsurfaces_1_cfg = {0, 0, 0, 0};
Fvector4 ps_ssfx_wetsurfaces_2_cfg = {0, 0, 0, 0};
Fvector4 ps_ssfx_lightsetup_1 = {0, 0, 0, 0};
float    ps_ssfx_gloss_factor = 0.0f;
Fvector3 ps_ssfx_gloss_minmax = {0, 0, 0};

// CBackend dummy object (engine passes CBackend& through IRender_interface)
class CBackend
{
public:
    int dummy = 0;
};
static CBackend g_VitaImmCmdList;

static xr_token s_VitaVidModes[] = {
    {"960x544", 0},
    {"720x408", 1},
    {"640x368", 2},
    {"480x272", 3},
    {nullptr, -1}
};

namespace VitaGL
{

// Real PS Vita 30 FPS balanced defaults (444 MHz Cortex-A9 + SGX543MP4+, 306 MB heap + 96 MB CDRAM VRAM)
int   g_vita_tex_max_dim = 512;    // Crisp 512px S3TC textures + full mipmaps (auto-caps at 68 MB VRAM)
float g_vita_draw_dist   = 110.0f; // Real Vita static world visibility (110m; adjustable up to 300m)
float g_vita_dyn_dist    = 70.0f;  // Dynamic NPCs/props culling radius (70m)
float g_vita_fog_start   = 42.0f;  // Smooth atmospheric fog start
float g_vita_fog_end     = 110.0f; // Smooth atmospheric fog end
int   g_vita_fps_overlay = 1;      // Show compact FPS + Free RAM + DrawCalls counter
int   g_vita_wireframe   = 0;
int   g_vita_portals     = 1;      // Sector/portal occlusion culling (static + indoor dynamics)
int   g_vita_skinning    = 1;      // Live skeletal animation & distance-adaptive CPU skinning
int   g_vita_lightmaps   = 1;      // Hardware GL_TEXTURE1 baked X-Ray lightmaps (lamps + shadows + AO!)
int   g_vita_skybox      = 1;      // Live X-Ray weather DDS cubemap skybox
int   g_vita_trees       = 1;      // Level trees & foliage with OGF_TREEDEF2 world transforms
int   g_vita_dyn_lights  = 1;      // Live directional sun + campfire / flashlight dynamic lighting
int   g_vita_aniso       = 2;      // 2x hardware anisotropic filtering (real SGX543MP4+ sweet spot)

static bool s_VglInited = false;
static std::thread::id s_GlThreadId{};

bool EnsureInitialized()
{
    if (s_VglInited)
        return true;
    s_GlThreadId = std::this_thread::get_id();

    // Probe largest contiguous CDRAM block available BEFORE vitaGL allocates its display surfaces,
    // leaving 16 MB headroom for triple-buffered 960x544 color/depth/GXM ring buffers so
    // vitaGL's internal CDRAM pool allocation ALWAYS succeeds instead of silently falling back to newlib heap!
    int cdramPoolMB = 80;
    for (int tryMB = 124; tryMB >= 48; tryMB -= 4)
    {
        SceUID blk = sceKernelAllocMemBlock("ogsr_cdram_probe",
                                            SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW,
                                            tryMB * 1024 * 1024, nullptr);
        if (blk >= 0)
        {
            sceKernelFreeMemBlock(blk);
            cdramPoolMB = std::max(48, std::min(tryMB - 20, 92));
            fprintf(stderr, "[ogsr/vita] CDRAM probe: maxFree=%d MB -> using %d MB VRAM pool\n",
                    tryMB, cdramPoolMB);
            break;
        }
    }

    // Initialize vitaGL with explicit pools via vglInitWithCustomSizes:
    //   - 4 MB legacy/scratch pool for 2D UI/fonts/RmlUi & dynamic client arrays
    //   - 8 MB circular pool (safe 3-frame ring buffer for 60+ skinned dynamic models!)
    //   - 12 MB LPDDR2 RAM pool for vitaGL buffers/shaders (leaves 304 MB LPDDR2 for X-Ray ALife/CDB!)
    //   - cdramPoolMB (92 MB) dedicated CDRAM VRAM pool for textures (30 MB) & static level VBOs/IBs (50 MB)
    vglSetCircularPoolSize(8 * 1024 * 1024);
    vglUseCachedMem(GL_TRUE);
    const GLboolean ok = vglInitWithCustomSizes(
        4 * 1024 * 1024,
        960, 544,
        12 * 1024 * 1024,
        cdramPoolMB * 1024 * 1024,
        0, 0,
        SCE_GXM_MULTISAMPLE_NONE);
    void* probeVram = vglAlloc(4096, VGL_MEM_VRAM);
    void* probeRam  = vglAlloc(4096, VGL_MEM_RAM);
    fprintf(stderr, "[ogsr/vita] vglInitWithCustomSizes ok=%d (RAM=%u MB ptr=%p, VRAM=%u MB ptr=%p)\n",
            (int)ok,
            (unsigned)(vglMemTotal(VGL_MEM_RAM) >> 20), probeRam,
            (unsigned)(vglMemTotal(VGL_MEM_VRAM) >> 20), probeVram);
    if (probeVram) vglFree(probeVram);
    if (probeRam)  vglFree(probeRam);
    if (!ok && vglMemTotal(VGL_MEM_VRAM) == 0 && vglMemTotal(VGL_MEM_RAM) == 0)
    {
        fprintf(stderr, "[ogsr/vita] vglInitWithCustomSizes FAILED (no GPU pools)!\n");
        return false;
    }

    glViewport(0, 0, 960, 544);
    glClearColor(0.05f, 0.06f, 0.07f, 1.0f);
    glClearDepth(1.0f);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_TEXTURE_2D);

    s_VglInited = true;
    {
        uint64_t tot = 0, freeRam = 0, freeCdram = 0;
        xr_vita_get_mem_info(&tot, &freeRam, &freeCdram);
        fprintf(stderr, "[ogsr/vita] vitaGL initialized (960x544, real-vita-30fps max_tex=%d, dist=%.0fm dyn=%.0fm, lmap=%d sky=%d trees=%d aniso=%d, freeSysRAM=%u MB)\n",
                g_vita_tex_max_dim, g_vita_draw_dist, g_vita_dyn_dist, g_vita_lightmaps, g_vita_skybox, g_vita_trees, g_vita_aniso, (unsigned)(freeRam >> 20));
    }
    return true;
}

void Shutdown()
{
    if (!s_VglInited)
        return;
    GetResourceManager().ClearAll();
    glFinish();
    s_VglInited = false;
}

bool IsInitialized()
{
    return s_VglInited;
}

bool IsGLThread()
{
    return s_VglInited && (std::this_thread::get_id() == s_GlThreadId);
}

// ============================================================================
// X-Ray D3DVERTEXELEMENT9 minimal definitions for decoding level.geom
// ============================================================================
namespace
{
#pragma pack(push, 1)
struct D3DVertElem
{
    u16 Stream;
    u16 Offset;
    u8  Type;
    u8  Method;
    u8  Usage;
    u8  UsageIndex;
};
#pragma pack(pop)

constexpr u8 kD3DType_Float2   = 1;
constexpr u8 kD3DType_Float3   = 2;
constexpr u8 kD3DType_D3DColor = 4;
constexpr u8 kD3DType_UByte4   = 5;
constexpr u8 kD3DType_Short2   = 6;
constexpr u8 kD3DType_Short4   = 7;

constexpr u8 kD3DUsage_Position = 0;
constexpr u8 kD3DUsage_Normal   = 3;
constexpr u8 kD3DUsage_TexCoord = 5;
constexpr u8 kD3DUsage_Color    = 10;

u32 VertElemSize(u8 type)
{
    switch (type)
    {
    case 0:  return 4;  // FLOAT1
    case 1:  return 8;  // FLOAT2
    case 2:  return 12; // FLOAT3
    case 3:  return 16; // FLOAT4
    case 4:  return 4;  // D3DCOLOR
    case 5:  return 4;  // UBYTE4
    case 6:  return 4;  // SHORT2
    case 7:  return 8;  // SHORT4
    case 8:  return 4;  // UBYTE4N
    case 9:  return 4;  // SHORT2N
    case 10: return 8;  // SHORT4N
    case 11: return 4;  // USHORT2N
    case 12: return 8;  // USHORT4N
    case 15: return 4;  // FLOAT16_2
    case 16: return 8;  // FLOAT16_4
    default: return 4;
    }
}

struct LevelVB
{
    xr_vector<VitaLevelVert> verts;
    GLuint                   vbo = 0;
    bool                     hasLmapUV = false;
};

struct LevelIB
{
    xr_vector<u16> indices;
    GLuint         ibo = 0;
};

// Compact 32-byte skinned vertex (exact 1W/2W/3W/4W X-Ray weights + quantized normal for 3D lighting)
struct VitaSkinVert
{
    float x, y, z;
    float u, v;
    s8    nx, ny, nz, pad; // quantized bind-pose normal (-127..+127)
    u8    b[4];
    u8    w[4]; // quantized weights (sum = 255)
};

// Thread-safe deferred GL buffer deletion queue + VRAM cap for shared dynamic OGF meshes
static std::mutex       s_DynGpuMx;
static xr_vector<GLuint> s_DynDeferredDelBufs;
static u32              s_DynGpuBytes = 0;
constexpr u32           kMaxDynGpuBytes = 2u << 20; // 2 MB strict CDRAM cap (leaves plenty of VRAM for outdoor textures!)

static void FlushDeferredDynBuffers()
{
    xr_vector<GLuint> toDel;
    {
        std::lock_guard<std::mutex> lk(s_DynGpuMx);
        if (s_DynDeferredDelBufs.empty())
            return;
        toDel.swap(s_DynDeferredDelBufs);
    }
    if (IsInitialized() && !toDel.empty())
        glDeleteBuffers((GLsizei)toDel.size(), toDel.data());
}

// Immutable dynamic OGF geometry shared across all instances of the same .ogf (saves ~15-20 MB RAM)
struct VitaMeshBlob
{
    xr_vector<VitaVert>     localVerts;
    xr_vector<VitaSkinVert> skinVerts;
    xr_vector<u16>          localIndices;
    GLuint                  vbo = 0;
    GLuint                  ibo = 0;
    u32                     gpuBytes = 0;
    bool                    gpuTried = false;

    ~VitaMeshBlob()
    {
        if (vbo || ibo || gpuBytes)
        {
            std::lock_guard<std::mutex> lk(s_DynGpuMx);
            if (vbo) s_DynDeferredDelBufs.push_back(vbo);
            if (ibo) s_DynDeferredDelBufs.push_back(ibo);
            s_DynGpuBytes = (s_DynGpuBytes > gpuBytes) ? (s_DynGpuBytes - gpuBytes) : 0u;
        }
    }
};

static void EnsureMeshBlobGpu(VitaMeshBlob* M)
{
    if (!M || M->gpuTried || !IsInitialized() || M->localIndices.empty())
        return;
    M->gpuTried = true;

    const u32 ibBytes = u32(M->localIndices.size() * sizeof(u16));
    const bool uploadVb = M->skinVerts.empty() && !M->localVerts.empty();
    const u32 vbBytes = uploadVb ? u32(M->localVerts.size() * sizeof(VitaVert)) : 0u;
    const u32 needBytes = ibBytes + vbBytes;

    {
        std::lock_guard<std::mutex> lk(s_DynGpuMx);
        if (s_DynGpuBytes + needBytes > kMaxDynGpuBytes)
            return;
        s_DynGpuBytes += needBytes;
    }

    glGenBuffers(1, &M->ibo);
    if (M->ibo)
    {
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, M->ibo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(ibBytes), M->localIndices.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        M->gpuBytes += ibBytes;
    }
    if (uploadVb)
    {
        glGenBuffers(1, &M->vbo);
        if (M->vbo)
        {
            glBindBuffer(GL_ARRAY_BUFFER, M->vbo);
            glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(vbBytes), M->localVerts.data(), GL_STATIC_DRAW);
            glBindBuffer(GL_ARRAY_BUFFER, 0);
            M->gpuBytes += vbBytes;
        }
    }
    if (M->gpuBytes < needBytes)
    {
        std::lock_guard<std::mutex> lk(s_DynGpuMx);
        const u32 diff = needBytes - M->gpuBytes;
        s_DynGpuBytes = (s_DynGpuBytes > diff) ? (s_DynGpuBytes - diff) : 0u;
    }
}

struct VitaSwiLod
{
    FSlideWindow lod[3]{}; // 0: full (<35m), 1: mid (35..65m), 2: far (>65m)
};

struct VitaShaderInfo
{
    std::string   diffuseName;
    std::string   lmap1Name;
    std::string   lmap2Name;
    CVitaTexture* diffuseTex = nullptr;
    CVitaTexture* lmapTex    = nullptr;
    bool          alphaBlend = false;
    bool          additive   = false;
    bool          water      = false;
    bool          noAlphaTest = false;
    bool          isTerrain  = false;
};

// ============================================================================
// Visual hierarchy for static level & dynamic .ogf models
// ============================================================================
class CVitaVisual : public IRenderVisual
{
public:
    vis_data    vis{};
    u32         type = MT_NORMAL;
    shared_str  dbgName;

    // Optional mesh data (either pointing into level VB/IB or shared immutable local VB/IB)
    int                           levelVbIdx = -1;
    u32                           vBase = 0, vCount = 0;
    int                           levelIbIdx = -1;
    u32                           iBase = 0, iCount = 0;
    u32                           iBaseLod1 = 0, iCountLod1 = 0;
    u32                           iBaseLod2 = 0, iCountLod2 = 0;
    std::shared_ptr<VitaMeshBlob> mesh;
    xr_vector<u32>                childLevelIds; // OGF_CHILDREN_L indices into m_LevelVisuals
    CVitaTexture*                 texture = nullptr;
    CVitaTexture*                 lightmap = nullptr;
    Fmatrix                       treeXform = Fidentity;
    bool                          hasTreeXform = false;
    bool                          alphaBlend = false;
    bool                          additive = false;
    bool                          water = false;
    bool                          isTerrain = false;
    u32                           lastDrawFrame = 0;

    // Child visuals (MT_HIERRARHY / MT_SKELETON_*)
    xr_vector<CVitaVisual*> children;
    bool                    ownsChildren = true;

    ~CVitaVisual() override
    {
        if (ownsChildren)
        {
            for (CVitaVisual* c : children)
                xr_delete(c);
        }
        children.clear();
    }

    vis_data&  getVisData() override { return vis; }
    u32        getType() override { return type; }
    shared_str getDebugName() const override { return dbgName; }
    shared_str getDebugInfo() const override { return dbgName; }
};

// Safe X-Ray keyframe dequantizer (mirrors xrRender/AnimationKeyCalculate.h without VERIFY crashes)
static inline void VitaDequantizeKey(CKey& out, const CBlend& B, CMotion& M)
{
    const u32 count = M.get_count();
    if (count == 0 || M._keysR.size() == 0)
    {
        out.Q.identity();
        out.T.set(M._initT);
        return;
    }

    const float t = (B.timeCurrent > 0.f ? B.timeCurrent : 0.f) * float(SAMPLE_FPS);
    const u32 f0 = u32(iFloor(t)) % count;
    const u32 f1 = (f0 + 1u) % count;
    const float delta = std::clamp(t - float(iFloor(t)), 0.f, 1.f);

    auto qr2quat = [](const CKeyQR& kr, Fquaternion& q) {
        q.x = float(kr.x) * KEY_QuantI;
        q.y = float(kr.y) * KEY_QuantI;
        q.z = float(kr.z) * KEY_QuantI;
        q.w = float(kr.w) * KEY_QuantI;
    };

    if (M.test_flag(flRKeyAbsent) || M._keysR.size() <= f1)
    {
        qr2quat(M._keysR[0], out.Q);
    }
    else
    {
        Fquaternion q1, q2;
        qr2quat(M._keysR[f0], q1);
        qr2quat(M._keysR[f1], q2);
        out.Q.slerp(q1, q2, delta);
    }

    if (M.test_flag(flTKeyPresent))
    {
        if (M.test_flag(flTKey16IsBit) && M._keysT16.size() > f1)
        {
            const CKeyQT16& k1 = M._keysT16[f0];
            const CKeyQT16& k2 = M._keysT16[f1];
            Fvector t1{float(k1.x1) * M._sizeT.x + M._initT.x, float(k1.y1) * M._sizeT.y + M._initT.y, float(k1.z1) * M._sizeT.z + M._initT.z};
            Fvector t2{float(k2.x1) * M._sizeT.x + M._initT.x, float(k2.y1) * M._sizeT.y + M._initT.y, float(k2.z1) * M._sizeT.z + M._initT.z};
            out.T.lerp(t1, t2, delta);
        }
        else if (!M.test_flag(flTKey16IsBit) && M._keysT8.size() > f1)
        {
            const CKeyQT8& k1 = M._keysT8[f0];
            const CKeyQT8& k2 = M._keysT8[f1];
            Fvector t1{float(k1.x1) * M._sizeT.x + M._initT.x, float(k1.y1) * M._sizeT.y + M._initT.y, float(k1.z1) * M._sizeT.z + M._initT.z};
            Fvector t2{float(k2.x1) * M._sizeT.x + M._initT.x, float(k2.y1) * M._sizeT.y + M._initT.y, float(k2.z1) * M._sizeT.z + M._initT.z};
            out.T.lerp(t1, t2, delta);
        }
        else
        {
            out.T.set(M._initT);
        }
    }
    else
    {
        out.T.set(M._initT);
    }
}

// Full IKinematics + IKinematicsAnimated visual for PS Vita Stage 2:
// Parses real OGF_S_BONE_NAMES + OGF_S_IKDATA + OGF_S_MOTIONS / OGF_S_MOTION_REFS (.omf),
// evaluates CBlend animation tracks & bone hierarchy, and drives live CPU skinning!
class CVitaKinematics final : public CVitaVisual, public IKinematics, public IKinematicsAnimated
{
public:
    static constexpr u32 kMaxBlendPool = MAX_BLENDED_POOL; // 64 blends per skeleton

    struct MotionSlot
    {
        shared_motions        motions;
        xr_vector<MotionVec*> bone_motions;
    };

    xr_vector<shared_str>         boneNames;
    xr_vector<CBoneInstance>      boneInstances;
    xr_vector<CBoneData*>         boneData;
    xr_vector<Fobb>               boneBoxes;
    xr_vector<bool>               childFlags;
    VisMask                       visMask{};
    CInifile*                     userData = nullptr;
    UpdateCallback                updateCb = nullptr;
    void*                         updateParam = nullptr;
    u16                           rootBone = 0;
    IBlendDestroyCallback*        blendDestroyCb = nullptr;
    IUpdateTracksCallback*        updateTracksCb = nullptr;

    // Skeletal animation state (blend pool allocated lazily so rigid single-bone props cost ~0 bytes!)
    xr_vector<MotionSlot>         m_Motions;
    CPartition*                   m_Partition = nullptr;
    CPartition                    partitionsData{};
    shared_motions                emptyMotions{};
    std::unique_ptr<CBlend[]>     m_BlendPool;
    xr_vector<CBlend*>            m_PartBlends[MAX_PARTS];
    xr_vector<CBlend*>            m_FxBlends;
    xr_vector<xr_vector<CBlend*>> m_BoneBlends;
    float                         m_ChannelFactors[MAX_CHANNELS] = {1.f, 1.f, 1.f, 1.f};
    u32                           m_UpdateLastTime = 0;
    u32                           m_CalcFrame = u32(-1);
    bool                          m_BonesCalculated = false;
    bool                          m_BonesDirty = true;

    CVitaKinematics()
    {
        visMask.set_all();
    }

    ~CVitaKinematics() override
    {
        for (CBoneData* b : boneData)
            xr_delete(b);
        boneData.clear();
        if (userData)
            xr_delete(userData);
    }

    void EnsureAtLeastOneBone()
    {
        if (boneNames.empty())
        {
            boneNames.push_back("bip01");
            CBoneInstance bi{};
            bi.construct();
            boneInstances.push_back(bi);
            auto* bd = xr_new<CBoneData>(0);
            bd->name = "bip01";
            boneData.push_back(bd);
            Fobb obb{};
            obb.invalidate();
            boneBoxes.push_back(obb);
        }
    }

    void InitBindPoseMatrices()
    {
        if (!boneData.empty() && rootBone < boneData.size())
        {
            boneData[rootBone]->CalculateM2B(Fidentity);
            for (size_t i = 0; i < boneData.size() && i < boneInstances.size(); ++i)
            {
                boneInstances[i].mTransform.invert(boneData[i]->m2b_transform);
                boneInstances[i].mRenderTransform.identity();
            }
        }
        m_BonesDirty = true;
    }

    CBlend* AllocBlend()
    {
        if (!m_BlendPool)
        {
            m_BlendPool.reset(new CBlend[kMaxBlendPool]);
            for (u32 i = 0; i < kMaxBlendPool; ++i)
                m_BlendPool[i].set_free_state();
        }
        for (u32 i = 0; i < kMaxBlendPool; ++i)
            if (m_BlendPool[i].blend_state() == CBlend::eFREE_SLOT)
                return &m_BlendPool[i];
        // Recycle oldest active cycle blend if pool is saturated
        for (u16 p = 0; p < MAX_PARTS; ++p)
        {
            if (!m_PartBlends[p].empty())
            {
                CBlend* old = m_PartBlends[p].front();
                DestroyCycle(*old);
                m_PartBlends[p].erase(m_PartBlends[p].begin());
                return old;
            }
        }
        return nullptr;
    }

    void AttachBlendToBone(u16 boneId, CBlend* B)
    {
        if (boneId >= boneData.size() || !B) return;
        if (m_BoneBlends.size() < boneData.size())
            m_BoneBlends.resize(boneData.size());
        auto& vec = m_BoneBlends[boneId];
        if (std::find(vec.begin(), vec.end(), B) == vec.end())
        {
            if (vec.size() >= MAX_BLENDED)
                vec.erase(vec.begin());
            vec.push_back(B);
        }
    }

    void DetachBlendFromBone(u16 boneId, CBlend* B)
    {
        if (boneId >= m_BoneBlends.size() || !B) return;
        auto& vec = m_BoneBlends[boneId];
        auto it = std::find(vec.begin(), vec.end(), B);
        if (it != vec.end())
            vec.erase(it);
    }

    void AttachBlendRecursive(CBoneData* bd, CBlend* B)
    {
        if (!bd) return;
        AttachBlendToBone(bd->GetSelfID(), B);
        for (CBoneData* c : bd->children)
            AttachBlendRecursive(c, B);
    }

    void DetachBlendRecursive(CBoneData* bd, CBlend* B)
    {
        if (!bd) return;
        DetachBlendFromBone(bd->GetSelfID(), B);
        for (CBoneData* c : bd->children)
            DetachBlendRecursive(c, B);
    }

    void DestroyCycle(CBlend& B)
    {
        if (blendDestroyCb)
            blendDestroyCb->BlendDestroy(B);
        B.set_free_state();
        if (m_Partition && B.bone_or_part < MAX_PARTS)
        {
            const CPartDef& P = m_Partition->part(B.bone_or_part);
            if (!P.bones.empty())
            {
                for (u32 b : P.bones)
                    DetachBlendFromBone(u16(b), &B);
                return;
            }
        }
        for (u16 b = 0; b < u16(m_BoneBlends.size()); ++b)
            DetachBlendFromBone(b, &B);
    }

    void LoadMotionsFromOGF(IReader* data, LPCSTR modelName)
    {
        if (!data || boneData.empty())
            return;

        static std::mutex s_MotionsMx;
        std::lock_guard<std::mutex> lk(s_MotionsMx);
        if (!g_pMotionsContainer)
            g_pMotionsContainer = xr_new<motions_container>();

        xr_vector<xr_string> omfs;
        auto addOmf = [&](LPCSTR nm) {
            if (!nm || !nm[0]) return;
            xr_string s = nm;
            for (char& c : s)
                if (c == '/') c = '\\';
            if (s.find("*.omf") != xr_string::npos)
            {
                FS_FileSet fset;
                FS.file_list(fset, "$game_meshes$", FS_ListFiles, s.c_str());
                for (const auto& it : fset)
                    omfs.emplace_back(it.name.c_str());
            }
            else
            {
                if (!strext(s.c_str()))
                    s += ".omf";
                omfs.push_back(s);
            }
        };

        if (userData && userData->section_exist("omf_override"))
        {
            for (const auto& it : userData->r_section("omf_override").Ordered_Data)
                addOmf(it.first.c_str());
        }
        else if (data->find_chunk(OGF_S_MOTION_REFS))
        {
            string4096 items{};
            data->r_stringZ(items, sizeof(items));
            const u32 cnt = _GetItemCount(items);
            for (u32 k = 0; k < cnt; ++k)
            {
                string_path nm{};
                _GetItem(items, k, nm);
                addOmf(nm);
            }
        }
        else if (data->find_chunk(OGF_S_MOTION_REFS2))
        {
            const u32 cnt = data->r_u32();
            for (u32 k = 0; k < cnt && !data->eof(); ++k)
            {
                string_path nm{};
                data->r_stringZ(nm, sizeof(nm));
                addOmf(nm);
            }
        }

        if (!omfs.empty())
        {
            m_Motions.reserve(omfs.size());
            for (size_t oi = 0; oi < omfs.size(); ++oi)
            {
                const auto& s = omfs[oi];
                LPCSTR nm = s.c_str();
                // PS Vita RAM budget: slot 0 already carries the complete base animation set
                // (e.g. actors\stalker_animation.omf = 30 MB, actors\trader_animation.omf, monsters\*).
                // Skip optional secondary OMF banks (critical_hit_grup_*, soldiers_animation, bandits_animation)
                // to save ~45 MB RAM and keep all active CDB collision tiles resident without fragmentation!
                if (oi > 0 && !m_Motions.empty())
                    continue;
                bool ok = false;
                m_Motions.emplace_back();
                if (g_pMotionsContainer->has(nm))
                {
                    ok = m_Motions.back().motions.create(nm, nullptr, &boneData);
                }
                else
                {
                    string_path fn{};
                    if (FS.exist(fn, "$level$", nm) || FS.exist(fn, "$game_meshes$", nm))
                    {
                        const CLocatorAPI::file* fi = FS.exist(fn);
                        const struct mallinfo mi = mallinfo();
                        const size_t freeHeap = (_newlib_heap_size_user > size_t(mi.uordblks)) ? (_newlib_heap_size_user - size_t(mi.uordblks)) : 0;
                        if (fi && fi->size_real > (12u << 20) && freeHeap < (fi->size_real + (24u << 20)))
                        {
                            Msg("! [VitaGL] skip huge OMF '%s' (%u MB, freeHeap=%u MB)", nm, u32(fi->size_real >> 20), u32(freeHeap >> 20));
                        }
                        else if (IReader* MS = FS.r_open(fn))
                        {
                            ok = m_Motions.back().motions.create(nm, MS, &boneData);
                            FS.r_close(MS);
                            if (ok)
                            {
                                const struct mallinfo miAfter = mallinfo();
                                const size_t freeAfter = (_newlib_heap_size_user > size_t(miAfter.uordblks)) ? (_newlib_heap_size_user - size_t(miAfter.uordblks)) : 0;
                                Msg("~ [VitaGL] docked OMF '%s' for '%s' (freeHeap=%u->%u MB)", nm, modelName ? modelName : "", u32(freeHeap >> 20), u32(freeAfter >> 20));
                            }
                        }
                    }
                }
                if (!ok)
                    m_Motions.pop_back();
            }
        }
        else if (data->find_chunk(OGF_S_MOTIONS))
        {
            data->seek(0);
            string_path key{};
            strconcat(sizeof(key), key, modelName ? modelName : "inline", ".ogf");
            const bool already = g_pMotionsContainer->has(key);
            m_Motions.emplace_back();
            if (!m_Motions.back().motions.create(key, data, &boneData))
                m_Motions.pop_back();
            else if (!already)
                Msg("~ [VitaGL] docked inline motions for '%s'", modelName ? modelName : "");
        }

        if (!m_Motions.empty())
        {
            m_Partition = m_Motions[0].motions.partition();
            if (m_Partition)
                m_Partition->load(this, modelName ? modelName : "");
            u32 matchedBones = 0;
            for (auto& slot : m_Motions)
            {
                slot.bone_motions.resize(boneData.size(), nullptr);
                for (size_t b = 0; b < boneData.size(); ++b)
                {
                    slot.bone_motions[b] = slot.motions.bone_motions(boneData[b]->name);
                    if (slot.bone_motions[b]) ++matchedBones;
                }
            }
            if (modelName && strstr(modelName, "trader"))
                Msg("~ [VitaGL] trader skeleton ready: %u bones, %u slots, %u matched bone_motions, parts=%u",
                    (u32)boneData.size(), (u32)m_Motions.size(), matchedBones, m_Partition ? (u32)m_Partition->count() : 0u);
        }
    }

    IKinematics*         dcast_PKinematics() override { return this; }
    IKinematicsAnimated* dcast_PKinematicsAnimated() override { return this; }
    IRenderVisual*       dcast_RenderVisual() override { return this; }

    shared_str getDebugName() const override { return dbgName; }
    shared_str getDebugName() override { return dbgName; }

    void     SetRFlag(const u32 id, const bool v) override { if (id < childFlags.size()) childFlags[id] = v; }
    bool     GetRFlag(const u32 id) const override { return id < childFlags.size() ? childFlags[id] : true; }
    u32      RChildCount() const override { return (u32)children.size(); }
    Fvector3 RC_VisBox(const u32 id) override { Fvector3 s{}; if (id < children.size()) children[id]->vis.box.getsize(s); return s; }
    Fvector3 RC_VisCenter(const u32 id) override { Fvector3 c{}; if (id < children.size()) children[id]->vis.box.getcenter(c); return c; }
    Fvector3 RC_VisBorderMin(const u32 id) override { return id < children.size() ? children[id]->vis.box.min : vis.box.min; }
    Fvector3 RC_VisBorderMax(const u32 id) override { return id < children.size() ? children[id]->vis.box.max : vis.box.max; }
    void     RC_Dump() override {}

    void EvalBoneSingle(const CBoneData* bd, CBoneInstance& bi, const Fmatrix* parent, u8 mask_channel, bool ignore_callbacks)
    {
        if (!bd) return;
        const u16 id = bd->GetSelfID();
        const Fmatrix& parM = parent ? *parent : Fidentity;

        if (!visMask.is(id))
        {
            bi.mTransform.scale(0.f, 0.f, 0.f);
            bi.mTransform.c = parM.c;
            bi.mRenderTransform.mul_43(bi.mTransform, bd->m2b_transform);
            return;
        }

        const bool useOverwrite = !ignore_callbacks && bi.callback_overwrite();
        if (useOverwrite)
        {
            if (bi.callback())
                bi.callback()(&bi);
        }
        else
        {
            bool hasAnim = false;
            CKey resKey{};
            if (id < m_BoneBlends.size() && !m_BoneBlends[id].empty())
            {
                float wSum = 0.f;
                for (CBlend* B : m_BoneBlends[id])
                {
                    if (!B || B->blend_state() == CBlend::eFREE_SLOT) continue;
                    if (!(mask_channel & (1u << (B->channel & 3u)))) continue;
                    CMotion* M = LL_GetMotion(B->motionID, id);
                    if (!M || M->get_count() == 0) continue;
                    const float w = std::max(0.001f, B->blendAmount * m_ChannelFactors[B->channel < MAX_CHANNELS ? B->channel : 0]);
                    CKey k{};
                    VitaDequantizeKey(k, *B, *M);
                    if (!hasAnim)
                    {
                        resKey = k;
                        wSum = w;
                        hasAnim = true;
                    }
                    else
                    {
                        wSum += w;
                        const float frac = std::clamp(w / wSum, 0.f, 1.f);
                        resKey.Q.slerp(resKey.Q, k.Q, frac);
                        resKey.T.lerp(resKey.T, k.T, frac);
                    }
                }
            }

            if (hasAnim)
            {
                Fmatrix localM;
                localM.mk_xform(resKey.Q, resKey.T);
                bi.mTransform.mul_43(parM, localM);
            }
            else
            {
                bi.mTransform.mul_43(parM, bd->bind_transform);
            }

            if (!ignore_callbacks && bi.callback())
                bi.callback()(&bi);
        }

        if (!_valid(bi.mTransform.c))
            bi.mTransform.mul_43(parM, bd->bind_transform);

        bi.mRenderTransform.mul_43(bi.mTransform, bd->m2b_transform);
    }

    void BuildBoneRecursive(CBoneData* bd, const Fmatrix* parent)
    {
        if (!bd) return;
        const u16 id = bd->GetSelfID();
        if (id >= boneInstances.size()) return;

        CBoneInstance& bi = boneInstances[id];
        EvalBoneSingle(bd, bi, parent, u8(0xFFu), false);

        for (CBoneData* c : bd->children)
            BuildBoneRecursive(c, &bi.mTransform);
    }

    void BoneChain_Calculate(const CBoneData* bd, CBoneInstance& bi, u8 mask_channel, bool ignore_callbacks)
    {
        if (!bd) return;
        const u16 selfId = bd->GetSelfID();
        if (selfId == rootBone || bd->GetParentID() == BI_NONE || bd->GetParentID() >= boneData.size())
        {
            EvalBoneSingle(bd, bi, &Fidentity, mask_channel, ignore_callbacks);
            return;
        }
        const u16 parentId = bd->GetParentID();
        CBoneInstance parentBi = boneInstances[parentId];
        BoneChain_Calculate(boneData[parentId], parentBi, mask_channel, ignore_callbacks);
        EvalBoneSingle(bd, bi, &parentBi.mTransform, mask_channel, ignore_callbacks);
    }

    void Bone_Calculate(CBoneData* bd, Fmatrix* parent) override
    {
        if (!bd) return;
        const Fmatrix idM = Fidentity;
        BuildBoneRecursive(bd, parent ? parent : &idM);
    }

    // Real Bone_GetAnimPos (mirrors SkeletonRigid.cpp) so CIKLimbsController::Calculate / step_predict
    // receives valid foot matrices instead of uninitialized stack garbage!
    void Bone_GetAnimPos(Fmatrix& pos, u16 id, u8 mask_channel, bool ignore_callbacks) override
    {
        if (id >= boneData.size() || id >= boneInstances.size())
        {
            pos.identity();
            return;
        }
        CBoneInstance bi = boneInstances[id];
        const Fvector last_c = bi.mTransform.c;
        BoneChain_Calculate(boneData[id], bi, mask_channel, ignore_callbacks);
        pos.set(bi.mTransform);
        pos.c.set(last_c);
    }
    bool PickBone(const Fmatrix&, pick_result&, float, const Fvector&, const Fvector&, u16) override { return false; }
    void EnumBoneVertices(SEnumVerticesCallback&, u16) override {}

    u16 LL_BoneID(const char* B) const override
    {
        if (!B) return BI_NONE;
        for (u16 i = 0; i < boneNames.size(); ++i)
            if (boneNames[i].c_str() && _stricmp(boneNames[i].c_str(), B) == 0)
                return i;
        return BI_NONE;
    }
    u16 LL_BoneID(const shared_str& B) const override { return LL_BoneID(B.c_str()); }
    const char* LL_BoneName(const u16 ID) const override { return ID < boneNames.size() ? boneNames[ID].c_str() : ""; }
    CInifile* LL_UserData() override { return userData; }

    CBoneInstance& LL_GetBoneInstance(u16 id) override
    {
        EnsureAtLeastOneBone();
        return boneInstances[id < boneInstances.size() ? id : 0];
    }
    CBoneData& LL_GetData(u16 id) override
    {
        EnsureAtLeastOneBone();
        return *boneData[id < boneData.size() ? id : 0];
    }
    const IBoneData& GetBoneData(u16 id) const override
    {
        return *boneData[id < boneData.size() ? id : 0];
    }

    u16 LL_BoneCount() const override { return (u16)boneNames.size(); }
    u16 LL_VisibleBoneCount() override { return (u16)boneNames.size(); }

    Fmatrix& LL_GetTransform(u16 id) override { return LL_GetBoneInstance(id).mTransform; }
    const Fmatrix& LL_GetTransform(u16 id) const override
    {
        static const Fmatrix kId = Fidentity;
        return id < boneInstances.size() ? boneInstances[id].mTransform : kId;
    }
    Fmatrix& LL_GetTransform_R(u16 id) override { return LL_GetBoneInstance(id).mRenderTransform; }
    Fobb& LL_GetBox(u16 id) override
    {
        EnsureAtLeastOneBone();
        return boneBoxes[id < boneBoxes.size() ? id : 0];
    }
    const Fbox& GetBox() const override { return vis.box; }
    void LL_GetBindTransform(xr_vector<Fmatrix>& matrices) override
    {
        matrices.resize(boneData.size());
        for (size_t i = 0; i < boneData.size(); ++i)
            matrices[i].invert(boneData[i]->m2b_transform);
    }
    int LL_GetBoneGroups(xr_vector<xr_vector<u16>>& groups) override { groups.clear(); return 0; }

    u16  LL_GetBoneRoot() override { return rootBone; }
    void LL_SetBoneRoot(u16 id) override { rootBone = id; }
    BOOL LL_GetBoneVisible(u16 id) override { return id < boneNames.size() ? (visMask.is(id) ? TRUE : FALSE) : FALSE; }
    void LL_SetBoneVisible(u16 id, BOOL val, BOOL bRecursive) override
    {
        if (id >= boneNames.size()) return;
        if (id < 64) visMask.set(id, val != FALSE);
        m_BonesDirty = true;
        if (bRecursive && id < boneData.size())
            for (CBoneData* c : boneData[id]->children)
                LL_SetBoneVisible(c->GetSelfID(), val, bRecursive);
    }
    VisMask LL_GetBonesVisible() override { return visMask; }
    void LL_SetBonesVisible(VisMask mask) override { visMask = mask; m_BonesDirty = true; }

    void CalculateBones(BOOL bForceExact = FALSE) override
    {
        if (!bForceExact && !m_BonesDirty && m_CalcFrame == Device.dwFrame)
            return;
        OnCalculateBones();
        if (!boneData.empty() && rootBone < boneData.size())
        {
            const Fmatrix idM = Fidentity;
            BuildBoneRecursive(boneData[rootBone], &idM);
            m_BonesCalculated = true;
        }
        m_CalcFrame = Device.dwFrame;
        m_BonesDirty = false;
        if (updateCb) updateCb(this);
    }
    void CalculateBones_Invalidate() override { m_BonesDirty = true; }
    void Callback(UpdateCallback C, void* Param) override { updateCb = C; updateParam = Param; }
    void SetUpdateCallback(UpdateCallback p) override { updateCb = p; }
    void SetUpdateCallbackParam(void* p) override { updateParam = p; }
    UpdateCallback GetUpdateCallback() override { return updateCb; }
    void* GetUpdateCallbackParam() override { return updateParam; }

    // IKinematicsAnimated
    void OnCalculateBones() override { UpdateTracks(); }

    std::pair<LPCSTR, LPCSTR> LL_MotionDefName_dbg(MotionID ID) override
    {
        if (ID.valid() && ID.slot < m_Motions.size())
        {
            shared_motions& sm = m_Motions[ID.slot].motions;
            if (sm.motion_map())
                for (const auto& kv : *sm.motion_map())
                    if (kv.second == ID.idx)
                        return std::make_pair(kv.first.c_str(), sm.id().c_str());
        }
        return {"", ""};
    }
    void LL_DumpBlends_dbg() override {}
    u32 LL_PartBlendsCount(u32 part) override { return part < MAX_PARTS ? u32(m_PartBlends[part].size()) : 0u; }
    CBlend* LL_PartBlend(u32 part, u32 n) override { return (part < MAX_PARTS && n < m_PartBlends[part].size()) ? m_PartBlends[part][n] : nullptr; }
    void LL_IterateBlends(IterateBlendsCallback& cb) override
    {
        if (!m_BlendPool) return;
        for (u32 i = 0; i < kMaxBlendPool; ++i)
            if (m_BlendPool[i].blend_state() != CBlend::eFREE_SLOT)
                cb(m_BlendPool[i]);
    }
    u16 LL_MotionsSlotCount() override { return u16(m_Motions.size()); }
    const shared_motions& LL_MotionsSlot(u16 idx) override { return idx < m_Motions.size() ? m_Motions[idx].motions : emptyMotions; }

    CMotionDef* LL_GetMotionDef(MotionID id) override
    {
        if (!id.valid() || id.slot >= m_Motions.size()) return nullptr;
        return m_Motions[id.slot].motions.motion_def(id.idx);
    }
    CMotion* LL_GetRootMotion(MotionID id) override { return LL_GetMotion(id, rootBone); }
    CMotion* LL_GetMotion(MotionID id, u16 bone_id) override
    {
        if (!id.valid() || id.slot >= m_Motions.size()) return nullptr;
        const auto& slot = m_Motions[id.slot];
        if (bone_id >= slot.bone_motions.size()) return nullptr;
        MotionVec* mv = slot.bone_motions[bone_id];
        if (!mv || id.idx >= mv->size()) return nullptr;
        return &(*mv)[id.idx];
    }
    void LL_BuldBoneMatrixDequatize(const CBoneData*, u8, SKeyTable&) override {}
    void LL_BoneMatrixBuild(CBoneInstance&, const Fmatrix*, const SKeyTable&) override {}
    IBlendDestroyCallback* GetBlendDestroyCallback() override { return blendDestroyCb; }
    void SetBlendDestroyCallback(IBlendDestroyCallback* cb) override { blendDestroyCb = cb; }
    void SetUpdateTracksCalback(IUpdateTracksCallback* cb) override { updateTracksCb = cb; }
    IUpdateTracksCallback* GetUpdateTracksCalback() override { return updateTracksCb; }

    MotionID LL_MotionID(LPCSTR B) override
    {
        MotionID res;
        if (!B || !B[0]) return res;
        for (int k = int(m_Motions.size()) - 1; k >= 0; --k)
        {
            auto* mp = m_Motions[k].motions.motion_map();
            if (!mp) continue;
            auto it = mp->find(B);
            if (it != mp->end()) { res.set(u16(k), it->second); break; }
        }
        return res;
    }
    u16 LL_PartID(LPCSTR B) override
    {
        if (!m_Partition || !B) return BI_NONE;
        for (u16 id = 0; id < MAX_PARTS; ++id)
            if ((*m_Partition)[id].Name.c_str() && _stricmp(B, (*m_Partition)[id].Name.c_str()) == 0)
                return id;
        return BI_NONE;
    }

    CBlend* LL_PlayCycle(u16 part, MotionID motion_ID, BOOL bMixing, float blendAccrue, float blendFalloff, float Speed, BOOL noloop, PlayCallback Callback, LPVOID CallbackParam, u8 channel) override
    {
        if (!motion_ID.valid() || channel >= MAX_CHANNELS)
            return nullptr;
        if (part == BI_NONE)
        {
            if (m_Partition)
            {
                bool any = false;
                for (u16 i = 0; i < MAX_PARTS; ++i)
                {
                    if (m_Partition->part(i).Name != nullptr)
                    {
                        LL_PlayCycle(i, motion_ID, bMixing, blendAccrue, blendFalloff, Speed, noloop, Callback, CallbackParam, channel);
                        any = true;
                    }
                }
                if (any) return nullptr;
            }
            // Fallback when model has no partition table: play on part 0 across all bones
            part = 0;
        }
        if (part >= MAX_PARTS)
            return nullptr;
        if (m_Partition && m_Partition->part(part).Name == nullptr)
        {
            // Only skip empty partition if at least one named partition exists
            bool hasNamed = false;
            for (u16 i = 0; i < MAX_PARTS; ++i)
                if (m_Partition->part(i).Name != nullptr) { hasNamed = true; break; }
            if (hasNamed)
                return nullptr;
        }
        CMotion* rootM = LL_GetRootMotion(motion_ID);
        if (!rootM)
            return nullptr;

        // Fade out or replace existing blends on the same (part, channel)
        auto& list = m_PartBlends[part];
        for (size_t i = 0; i < list.size();)
        {
            CBlend* old = list[i];
            if (old && old->channel == channel)
            {
                if (!bMixing)
                {
                    DestroyCycle(*old);
                    list.erase(list.begin() + i);
                    continue;
                }
                else
                {
                    old->set_falloff_state();
                    old->blendFalloff = blendFalloff > 0.f ? blendFalloff : 2.f;
                    old->Callback = nullptr;
                }
            }
            ++i;
        }

        CBlend* B = AllocBlend();
        if (!B) return nullptr;

        B->set_accrue_state();
        B->blendAmount = bMixing ? EPS_S : 1.f;
        B->blendAccrue = blendAccrue > 0.f ? blendAccrue : 2.f;
        B->blendFalloff = 0.f;
        B->blendPower = 1.f;
        B->speed = Speed;
        B->motionID = motion_ID;
        B->timeCurrent = 0.f;
        B->timeTotal = std::max(0.01f, rootM->GetLength());
        B->bone_or_part = part;
        B->channel = channel;
        B->stop_at_end = noloop;
        B->fall_at_end = noloop && (channel > 1);
        B->playing = TRUE;
        B->stop_at_end_callback = TRUE;
        B->Callback = Callback;
        B->CallbackParam = CallbackParam;
        B->dwFrame = 0;

        list.push_back(B);
        u32 attached = 0;
        if (m_Partition && !m_Partition->part(part).bones.empty())
        {
            for (u32 b : m_Partition->part(part).bones)
            {
                AttachBlendToBone(u16(b), B);
                ++attached;
            }
        }
        else
        {
            for (u16 b = 0; b < u16(boneData.size()); ++b)
            {
                AttachBlendToBone(b, B);
                ++attached;
            }
        }
        if (dbgName.c_str() && strstr(dbgName.c_str(), "trader"))
        {
            static int s_traderPlays = 0;
            if (s_traderPlays < 5)
            {
                ++s_traderPlays;
                auto nm = LL_MotionDefName_dbg(motion_ID);
                fprintf(stderr, "[ogsr/vita] TRADER PlayCycle #%d: '%s' part=%u attached=%u len=%.2f noloop=%d\n",
                        s_traderPlays, nm.first ? nm.first : "?", part, attached, B->timeTotal, (int)noloop);
                fflush(stderr);
            }
        }
        m_BonesDirty = true;
        return B;
    }

    CBlend* LL_PlayCycle(u16 part, MotionID motion_ID, BOOL bMixIn, PlayCallback Callback, LPVOID CallbackParam, u8 channel) override
    {
        CMotionDef* md = LL_GetMotionDef(motion_ID);
        if (!md) return nullptr;
        return LL_PlayCycle(part, motion_ID, bMixIn, md->Accrue(), md->Falloff(), md->Speed(), md->StopAtEnd(), Callback, CallbackParam, channel);
    }

    void LL_CloseCycle(u16 part, u8 mask_channel) override
    {
        if (part == BI_NONE)
        {
            for (u16 i = 0; i < MAX_PARTS; ++i)
                LL_CloseCycle(i, mask_channel);
            return;
        }
        if (part >= MAX_PARTS) return;
        auto& list = m_PartBlends[part];
        for (size_t i = 0; i < list.size();)
        {
            CBlend* B = list[i];
            if (B && (mask_channel & (1u << B->channel)))
            {
                DestroyCycle(*B);
                list.erase(list.begin() + i);
                continue;
            }
            ++i;
        }
        m_BonesDirty = true;
    }

    void LL_SetChannelFactor(u16 channel, float factor) override
    {
        if (channel < MAX_CHANNELS)
            m_ChannelFactors[channel] = factor;
    }

    void UpdateTracks() override
    {
        if (m_UpdateLastTime == Device.dwTimeGlobal)
            return;
        u32 dtMs = Device.dwTimeGlobal - m_UpdateLastTime;
        if (dtMs > 66) dtMs = 66;
        const float dt = float(dtMs) / 1000.f;
        if (updateTracksCb)
        {
            if ((*updateTracksCb)(float(Device.dwTimeGlobal - m_UpdateLastTime) / 1000.f, *this))
                m_UpdateLastTime = Device.dwTimeGlobal;
            return;
        }
        m_UpdateLastTime = Device.dwTimeGlobal;
        LL_UpdateTracks(dt, false, false);
    }

    void LL_UpdateTracks(float dt, bool b_force, bool leave_blends) override
    {
        for (u16 part = 0; part < MAX_PARTS; ++part)
        {
            auto& list = m_PartBlends[part];
            for (size_t i = 0; i < list.size();)
            {
                CBlend* B = list[i];
                if (!B || B->blend_state() == CBlend::eFREE_SLOT)
                {
                    list.erase(list.begin() + i);
                    continue;
                }
                if (!b_force && B->dwFrame == Device.dwFrame)
                {
                    ++i;
                    continue;
                }
                B->dwFrame = Device.dwFrame;
                if (B->update(dt, B->Callback) && !leave_blends)
                {
                    DestroyCycle(*B);
                    list.erase(list.begin() + i);
                    continue;
                }
                ++i;
            }
        }
        // Update FX blends
        for (size_t i = 0; i < m_FxBlends.size();)
        {
            CBlend* B = m_FxBlends[i];
            if (!B || B->blend_state() == CBlend::eFREE_SLOT)
            {
                m_FxBlends.erase(m_FxBlends.begin() + i);
                continue;
            }
            B->update_time(dt);
            if (B->blend_state() == CBlend::eAccrue)
            {
                B->blendAmount += dt * B->blendAccrue * B->blendPower * B->speed;
                if (B->blendAmount >= B->blendPower)
                {
                    B->blendAmount = B->blendPower;
                    B->set_falloff_state();
                }
            }
            else if (B->blend_state() == CBlend::eFalloff)
            {
                B->blendAmount -= dt * B->blendFalloff * B->blendPower * B->speed;
                if (B->blendAmount <= 0.f)
                {
                    B->set_free_state();
                    if (B->bone_or_part < boneData.size())
                        DetachBlendRecursive(boneData[B->bone_or_part], B);
                    m_FxBlends.erase(m_FxBlends.begin() + i);
                    continue;
                }
            }
            ++i;
        }
        m_BonesDirty = true;
    }

    MotionID ID_Cycle_Safe(const shared_str& N) override
    {
        MotionID res;
        if (!N.c_str() || !N.c_str()[0]) return res;
        for (int k = int(m_Motions.size()) - 1; k >= 0; --k)
        {
            auto* cy = m_Motions[k].motions.cycle();
            if (!cy) continue;
            auto it = cy->find(N);
            if (it != cy->end()) { res.set(u16(k), it->second); return res; }
        }
        // Case-insensitive fallback (Lua scripts sometimes pass mixed-case motion names)
        string256 low{};
        xr_strcpy(low, sizeof(low), N.c_str());
        _strlwr(low);
        const shared_str lowStr(low);
        for (int k = int(m_Motions.size()) - 1; k >= 0; --k)
        {
            auto* cy = m_Motions[k].motions.cycle();
            if (!cy) continue;
            auto it = cy->find(lowStr);
            if (it != cy->end()) { res.set(u16(k), it->second); return res; }
        }
        return res;
    }
    MotionID ID_Cycle(const shared_str& N) override { return ID_Cycle_Safe(N); }

    CBlend* PlayCycle(const shared_str& N, BOOL bMixIn, PlayCallback Callback, LPVOID CallbackParam, u8 channel) override
    {
        const MotionID id = ID_Cycle_Safe(N);
        return id.valid() ? PlayCycle(id, bMixIn, Callback, CallbackParam, channel) : nullptr;
    }
    CBlend* PlayCycle(MotionID motion_ID, BOOL bMixIn, PlayCallback Callback, LPVOID CallbackParam, u8 channel) override
    {
        CMotionDef* md = LL_GetMotionDef(motion_ID);
        if (!md) return nullptr;
        return LL_PlayCycle(md->bone_or_part, motion_ID, bMixIn, md->Accrue(), md->Falloff(), md->Speed(), md->StopAtEnd(), Callback, CallbackParam, channel);
    }
    CBlend* PlayCycle(u16 partition, MotionID motion_ID, BOOL bMixIn, PlayCallback Callback, LPVOID CallbackParam, u8 channel) override
    {
        CMotionDef* md = LL_GetMotionDef(motion_ID);
        if (!md) return nullptr;
        return LL_PlayCycle(partition, motion_ID, bMixIn, md->Accrue(), md->Falloff(), md->Speed(), md->StopAtEnd(), Callback, CallbackParam, channel);
    }

    MotionID ID_FX_Safe(LPCSTR N) override
    {
        MotionID res;
        if (!N || !N[0]) return res;
        for (int k = int(m_Motions.size()) - 1; k >= 0; --k)
        {
            auto* fx = m_Motions[k].motions.fx();
            if (!fx) continue;
            auto it = fx->find(N);
            if (it != fx->end()) { res.set(u16(k), it->second); break; }
        }
        return res;
    }
    MotionID ID_FX(LPCSTR N) override { return ID_FX_Safe(N); }

    CBlend* PlayFX(LPCSTR N, float power_scale) override { return PlayFX(ID_FX_Safe(N), power_scale); }
    CBlend* PlayFX(MotionID motion_ID, float power_scale) override
    {
        CMotionDef* md = LL_GetMotionDef(motion_ID);
        if (!md) return nullptr;
        u16 bone = (md->bone_or_part == BI_NONE || md->bone_or_part >= boneData.size()) ? rootBone : md->bone_or_part;
        CMotion* M = LL_GetMotion(motion_ID, bone);
        if (!M || m_FxBlends.size() >= MAX_BLENDED) return nullptr;
        CBlend* B = AllocBlend();
        if (!B) return nullptr;
        B->set_accrue_state();
        B->blendAmount = EPS_S;
        B->blendAccrue = md->Accrue() > 0.f ? md->Accrue() : 2.f;
        B->blendFalloff = md->Falloff() > 0.f ? md->Falloff() : 2.f;
        B->blendPower = md->Power() * power_scale;
        B->speed = md->Speed();
        B->motionID = motion_ID;
        B->timeCurrent = 0.f;
        B->timeTotal = std::max(0.01f, M->GetLength());
        B->bone_or_part = bone;
        B->channel = 0;
        B->playing = TRUE;
        B->stop_at_end_callback = TRUE;
        B->stop_at_end = FALSE;
        B->fall_at_end = FALSE;
        B->Callback = nullptr;
        B->CallbackParam = nullptr;
        B->dwFrame = Device.dwFrame;
        if (bone < boneData.size())
            AttachBlendRecursive(boneData[bone], B);
        m_FxBlends.push_back(B);
        m_BonesDirty = true;
        return B;
    }

    const CPartition& partitions() const override { return m_Partition ? *m_Partition : partitionsData; }
    float get_animation_length(MotionID motion_ID) override
    {
        CMotion* M = LL_GetRootMotion(motion_ID);
        if (!M) return 0.5f;
        CMotionDef* md = LL_GetMotionDef(motion_ID);
        const float spd = (md && md->Speed() > 0.001f) ? md->Speed() : 1.f;
        return M->GetLength() / spd;
    }
};

class CVitaParticleVisual final : public CVitaVisual, public IParticleCustom
{
    BOOL m_Playing = FALSE;
    BOOL m_Hud     = FALSE;
public:
    IParticleCustom* dcast_ParticleCustom() override { return this; }
    void OnDeviceCreate() override {}
    void OnDeviceDestroy() override {}
    void UpdateParent(const Fmatrix&, const Fvector&, BOOL) override {}
    void OnFrame(u32) override {}
    void Play() override { m_Playing = TRUE; }
    void Stop(BOOL = TRUE) override { m_Playing = FALSE; }
    BOOL IsPlaying() override { return m_Playing; }
    BOOL IsDeferredStopped() override { return !m_Playing; }
    u32 ParticlesCount() override { return 0; }
    float GetTimeLimit() override { return 1.0f; } // >0 so auto-remove particles (anomalies/impacts) never assert !m_bAutoRemove
    const shared_str Name() override { return dbgName; }
    void SetHudMode(BOOL b) override { m_Hud = b; }
    BOOL GetHudMode() override { return m_Hud; }
};

class CVitaLight;
static std::mutex              s_VitaLightsMx;
static xr_vector<CVitaLight*>  s_VitaLights;

class CVitaLight final : public IRender_Light
{
public:
    LT      m_Type = POINT;
    bool    m_Active = false;
    bool    m_Shadow = false;
    bool    m_Vol = false;
    bool    m_Flare = false;
    bool    m_Hud = false;
    bool    m_Moveable = false;
    Fvector m_Pos{};
    Fvector m_Dir{0.f, 0.f, 1.f};
    float   m_Range = 10.f;
    float   m_Cone = 1.0f;
    Fcolor  m_Color{1, 1, 1, 1};

    CVitaLight()
    {
        std::lock_guard<std::mutex> lk(s_VitaLightsMx);
        s_VitaLights.push_back(this);
    }
    ~CVitaLight() override
    {
        std::lock_guard<std::mutex> lk(s_VitaLightsMx);
        auto it = std::find(s_VitaLights.begin(), s_VitaLights.end(), this);
        if (it != s_VitaLights.end())
            s_VitaLights.erase(it);
    }

    void   set_type(LT t) override { m_Type = t; }
    void   set_active(bool b) override { m_Active = b; }
    bool   get_active() override { return m_Active; }
    void   set_shadow(bool b) override { m_Shadow = b; }
    bool   get_shadow() override { return m_Shadow; }
    void   set_volumetric(bool b) override { m_Vol = b; }
    bool   get_volumetric() override { return m_Vol; }
    void   set_volumetric_intensity(float) override {}
    void   set_volumetric_distance(float) override {}
    void   set_flare(bool b) override { m_Flare = b; }
    bool   get_flare() override { return m_Flare; }
    void   set_position(const Fvector& P) override { m_Pos = P; }
    void   set_rotation(const Fvector& D, const Fvector&) override { m_Dir = D; }
    void   set_cone(float c) override { m_Cone = c; }
    void   set_range(float R) override { m_Range = R; }
    float  get_range() const override { return m_Range; }
    void   set_virtual_size(float) override {}
    void   set_texture(LPCSTR) override {}
    void   set_color(const Fcolor& C) override { m_Color = C; }
    void   set_color(float r, float g, float b) override { m_Color.set(r, g, b, 1.f); }
    Fcolor get_color() const override { return m_Color; }
    void   set_hud_mode(bool b) override { m_Hud = b; }
    bool   get_hud_mode() override { return m_Hud; }
    void   set_moveable(bool b) override { m_Moveable = b; }
    bool   get_moveable() override { return m_Moveable; }
};

class CVitaROS final : public IRender_ObjectSpecific
{
    float m_HemiCube[6] = {0.6f, 0.6f, 0.6f, 0.6f, 0.6f, 0.6f};
public:
    float get_luminocity() override { return 0.7f; }
    float get_luminocity_hemi() override { return 0.7f; }
    const float* get_luminocity_hemi_cube() override { return m_HemiCube; }
};

class CVitaRenderTarget final : public IRender_Target
{
public:
    void set_blur(float) override {}
    void set_gray(float) override {}
    void set_duality_h(float) override {}
    void set_duality_v(float) override {}
    void set_noise(float) override {}
    void set_noise_scale(float) override {}
    void set_noise_fps(float) override {}
    void set_color_base(u32) override {}
    void set_color_gray(u32) override {}
    void set_color_add(const Fvector&) override {}
    u32  get_width(CBackend&) override { return Device.dwWidth ? Device.dwWidth : 960; }
    u32  get_height(CBackend&) override { return Device.dwHeight ? Device.dwHeight : 544; }
    void set_cm_imfluence(float) override {}
    void set_cm_interpolate(float) override {}
    void set_cm_textures(const shared_str&, const shared_str&) override {}
};

// Parse OGF_VERTICES chunk (standard FVF or 1L/2L/3L/4L skeletal vertices)
void DecodeOGFVertices(IReader* chunk, xr_vector<VitaVert>& out, xr_vector<VitaSkinVert>& skinOut)
{
    if (!chunk || chunk->elapsed() < 8)
        return;
    const u32 vType = chunk->r_u32();
    const u32 vCount = chunk->r_u32();
    if (vCount == 0 || vCount > 65535)
        return;

    const u8* ptr = static_cast<const u8*>(chunk->pointer());
    const size_t avail = size_t(chunk->elapsed());
    auto clampU8 = [](u32 v) -> u8 { return u8(v > 255u ? 255u : v); };
    auto quantW  = [](float f) -> int { int v = int(std::lround(std::clamp(f, 0.f, 1.f) * 255.f)); return std::clamp(v, 0, 255); };
    auto quantN  = [](float f) -> s8 { return s8(std::clamp(int(std::lround(std::clamp(f, -1.f, 1.f) * 127.f)), -127, 127)); };

    // Exact X-Ray OGF4 skeletal vertex layouts (from xr_3da/bone.h + skin_matrix.glsl)
    if ((vType == OGF_VERTEXFORMAT_FVF_1L || vType == 1u) && avail >= size_t(vCount) * sizeof(vertBoned1W))
    {
        const auto* src = reinterpret_cast<const vertBoned1W*>(ptr);
        skinOut.resize(vCount);
        for (u32 i = 0; i < vCount; ++i)
        {
            skinOut[i] = VitaSkinVert{src[i].P.x, src[i].P.y, src[i].P.z, src[i].u, src[i].v,
                                      quantN(src[i].N.x), quantN(src[i].N.y), quantN(src[i].N.z), 0,
                                      {clampU8(src[i].matrix), 0, 0, 0}, {255, 0, 0, 0}};
        }
        return;
    }
    if ((vType == OGF_VERTEXFORMAT_FVF_2L || vType == 2u) && avail >= size_t(vCount) * sizeof(vertBoned2W))
    {
        const auto* src = reinterpret_cast<const vertBoned2W*>(ptr);
        skinOut.resize(vCount);
        for (u32 i = 0; i < vCount; ++i)
        {
            // X-Ray 2W convention: lerp(matrix0, matrix1, w) -> matrix0 gets (1-w), matrix1 gets w
            const int w1 = quantW(src[i].w);
            const int w0 = 255 - w1;
            skinOut[i] = VitaSkinVert{src[i].P.x, src[i].P.y, src[i].P.z, src[i].u, src[i].v,
                                      quantN(src[i].N.x), quantN(src[i].N.y), quantN(src[i].N.z), 0,
                                      {clampU8(src[i].matrix0), clampU8(src[i].matrix1), 0, 0}, {u8(w0), u8(w1), 0, 0}};
        }
        return;
    }
    if ((vType == OGF_VERTEXFORMAT_FVF_3L || vType == 3u) && avail >= size_t(vCount) * sizeof(vertBoned3W))
    {
        const auto* src = reinterpret_cast<const vertBoned3W*>(ptr);
        skinOut.resize(vCount);
        for (u32 i = 0; i < vCount; ++i)
        {
            const int w0 = quantW(src[i].w[0]);
            const int w1 = std::min(255 - w0, quantW(src[i].w[1]));
            const int w2 = 255 - w0 - w1;
            skinOut[i] = VitaSkinVert{src[i].P.x, src[i].P.y, src[i].P.z, src[i].u, src[i].v,
                                      quantN(src[i].N.x), quantN(src[i].N.y), quantN(src[i].N.z), 0,
                                      {clampU8(src[i].m[0]), clampU8(src[i].m[1]), clampU8(src[i].m[2]), 0},
                                      {u8(w0), u8(w1), u8(w2), 0}};
        }
        return;
    }
    if ((vType == OGF_VERTEXFORMAT_FVF_4L || vType == 4u) && avail >= size_t(vCount) * sizeof(vertBoned4W))
    {
        const auto* src = reinterpret_cast<const vertBoned4W*>(ptr);
        skinOut.resize(vCount);
        for (u32 i = 0; i < vCount; ++i)
        {
            const int w0 = quantW(src[i].w[0]);
            const int w1 = std::min(255 - w0, quantW(src[i].w[1]));
            const int w2 = std::min(255 - w0 - w1, quantW(src[i].w[2]));
            const int w3 = 255 - w0 - w1 - w2;
            skinOut[i] = VitaSkinVert{src[i].P.x, src[i].P.y, src[i].P.z, src[i].u, src[i].v,
                                      quantN(src[i].N.x), quantN(src[i].N.y), quantN(src[i].N.z), 0,
                                      {clampU8(src[i].m[0]), clampU8(src[i].m[1]), clampU8(src[i].m[2]), clampU8(src[i].m[3])},
                                      {u8(w0), u8(w1), u8(w2), u8(w3)}};
        }
        return;
    }

    // Generic static OGF_VERTICES fallback (pos(12) + norm(12) + uv(8)...)
    out.resize(vCount);
    const size_t stride = avail / vCount;
    const size_t uvOff = (stride >= 32) ? 24 : 12;
    if (stride >= 12 && avail >= size_t(vCount) * stride)
    {
        for (u32 i = 0; i < vCount; ++i)
        {
            const u8* v = ptr + size_t(i) * stride;
            float p[3] = {0, 0, 0};
            float uv[2] = {0, 0};
            memcpy(p, v, 12);
            if (uvOff + 8 <= stride)
                memcpy(uv, v + uvOff, 8);
            out[i] = VitaVert{p[0], p[1], p[2], uv[0], uv[1], 0xFFE0E0E0u};
        }
    }
    else
    {
        out.clear();
    }
}

struct VitaPortal
{
    u16     sectorFront = 0;
    u16     sectorBack  = 0;
    Fvector verts[6]{};
    u32     count       = 0;
    Fbox    bbox{};
    Fvector center{};
    float   radius      = 0.f;
};

struct VitaSector
{
    u32                     rootVis = u32(-1);
    xr_vector<u16>          portalIds;
    xr_vector<CVitaVisual*> leafVisuals;
    Fbox                    bbox{};
    float                   volume = 0.f;
};

} // namespace

// ============================================================================
// CRenderVitaGL — Full IRender_interface implementation over vitaGL
// ============================================================================
class CRenderVitaGL final : public IRender_interface
{
public:
    struct DynDrawItem
    {
        CVitaVisual* visual;
        Fmatrix      xform;
        bool         hudMode;
    };

    CVitaRenderTarget        m_Target;
    xr_vector<VitaShaderInfo> m_LevelShaders;
    xr_vector<VitaSwiLod>    m_LevelSWIs; // 3-tier distance LOD slices per fsL_SWIS entry
    xr_vector<LevelVB>       m_LevelVBs;
    xr_vector<LevelIB>       m_LevelIBs;
    xr_vector<CVitaVisual*>  m_LevelVisuals;
    xr_vector<CVitaVisual*>  m_StaticDrawList;
    xr_vector<CVitaVisual*>  m_TreeQueue;
    xr_vector<CVitaVisual*>  m_TransQueue;
    xr_vector<VitaPortal>    m_Portals;
    xr_vector<VitaSector>    m_Sectors;
    int                      m_OutdoorSector = -1;
    int                      m_StartSector   = -1;
    bool                     m_OutdoorVisible = true;
    xr_vector<int>           m_VisSectors;
    xr_vector<DynDrawItem>   m_DynQueue;
    xr_vector<DynDrawItem>   m_HudQueue;
    std::mutex               m_MeshCacheMx;
    std::unordered_map<std::string, std::shared_ptr<VitaMeshBlob>> m_MeshCache;
    u32                      m_MeshCacheHits = 0;
    u32                      m_LastDrawCalls = 0;
    u32                      m_LastTris      = 0;
    u32                      m_LastVisSectors = 0;
    u32                      m_DrawFrameTag  = 0;
    Fmatrix                  m_View          = Fidentity;
    Fmatrix                  m_Proj          = Fidentity;
    bool                     m_InFrame       = false;

    void create() override
    {
        EnsureInitialized();
        if (!g_pMotionsContainer)
            g_pMotionsContainer = xr_new<motions_container>();
        vid_mode_token = s_VitaVidModes;
        RegisterConsoleCommands();
    }

    void destroy() override
    {
        level_Unload();
        if (g_pMotionsContainer)
            xr_delete(g_pMotionsContainer);
        Shutdown();
    }

    void reset_begin() override {}
    void reset_end() override {}

    void RegisterConsoleCommands()
    {
        static bool s_Reg = false;
        if (s_Reg || !Console) return;
        s_Reg = true;
        CMD4(CCC_Integer, "r_vita_tex_max_dim", &g_vita_tex_max_dim, 32, 1024);
        CMD4(CCC_Float,   "r_vita_draw_dist",   &g_vita_draw_dist,   25.f, 300.f);
        CMD4(CCC_Float,   "r_vita_dyn_dist",    &g_vita_dyn_dist,    15.f, 200.f);
        CMD4(CCC_Float,   "r_vita_fog_start",   &g_vita_fog_start,   5.f,  250.f);
        CMD4(CCC_Float,   "r_vita_fog_end",     &g_vita_fog_end,     20.f, 300.f);
        CMD4(CCC_Integer, "r_vita_fps_overlay", &g_vita_fps_overlay, 0,    1);
        CMD4(CCC_Integer, "r_vita_wireframe",   &g_vita_wireframe,   0,    1);
        CMD4(CCC_Integer, "r_vita_portals",     &g_vita_portals,     0,    1);
        CMD4(CCC_Integer, "r_vita_skinning",    &g_vita_skinning,    0,    1);
        CMD4(CCC_Integer, "r_vita_lightmaps",   &g_vita_lightmaps,   0,    1);
        CMD4(CCC_Integer, "r_vita_skybox",      &g_vita_skybox,      0,    1);
        CMD4(CCC_Integer, "r_vita_trees",       &g_vita_trees,       0,    1);
        CMD4(CCC_Integer, "r_vita_dyn_lights",  &g_vita_dyn_lights,  0,    1);
        CMD4(CCC_Integer, "r_vita_aniso",       &g_vita_aniso,       1,    8);
    }

    void LoadLevelGeometry()
    {
        string_path geomFn{};
        if (!FS.exist(geomFn, "$level$", "level.geom"))
            return;

        IReader* G = FS.r_open(geomFn);
        if (!G)
            return;

        // 1. Decode fsL_VB into compact GPU VBOs (32-byte VitaLevelVert ONLY when lmap UV exists;
        //    24-byte VitaVert for terrain/trees/vertex-lit meshes to save ~6 MB CDRAM VRAM!)
        size_t totalVbBytes = 0, totalIbBytes = 0;
        u32 lmVbCount = 0, flatVbCount = 0;
        if (IReader* vbChunk = G->open_chunk(fsL_VB))
        {
            const u32 count = vbChunk->r_u32();
            m_LevelVBs.resize(count);
            xr_vector<VitaLevelVert> tmpLm;
            xr_vector<VitaVert> tmpFlat;
            for (u32 i = 0; i < count; ++i)
            {
                // Read D3DVERTEXELEMENT9 declaration until end marker (Stream == 0xFF)
                xr_vector<D3DVertElem> elems;
                u32 stride = 0;
                while (!vbChunk->eof())
                {
                    D3DVertElem e{};
                    vbChunk->r(&e, sizeof(e));
                    if (e.Stream == 0xFF || e.Stream == 0xFFFF)
                        break;
                    const u32 end = u32(e.Offset) + VertElemSize(e.Type);
                    if (end > stride) stride = end;
                    elems.push_back(e);
                }

                const u32 vCount = vbChunk->r_u32();
                if (stride == 0 || vCount == 0 || vbChunk->elapsed() < int(size_t(vCount) * stride))
                    continue;

                int posOff = -1, uvOff = -1, uvType = 0, lmOff = -1, lmType = 0;
                int normOff = -1, normType = 0, colOff = -1, colType = 0;
                for (const auto& e : elems)
                {
                    if (e.Usage == kD3DUsage_Position && e.UsageIndex == 0) posOff = e.Offset;
                    else if (e.Usage == kD3DUsage_TexCoord && e.UsageIndex == 0) { uvOff = e.Offset; uvType = e.Type; }
                    else if (e.Usage == kD3DUsage_TexCoord && e.UsageIndex == 1) { lmOff = e.Offset; lmType = e.Type; }
                    else if (e.Usage == kD3DUsage_Normal && normOff < 0) { normOff = e.Offset; normType = e.Type; }
                    else if (e.Usage == kD3DUsage_Color && colOff < 0) { colOff = e.Offset; colType = e.Type; }
                }

                const u8* raw = static_cast<const u8*>(vbChunk->pointer());
                vbChunk->advance(int(size_t(vCount) * stride));

                auto& dst = m_LevelVBs[i];
                dst.hasLmapUV = (lmOff >= 0);
                if (dst.hasLmapUV) { tmpLm.resize(vCount); ++lmVbCount; }
                else               { tmpFlat.resize(vCount); ++flatVbCount; }
                // Tree VBs use SHORT4 UV quantized at 1/2048; regular statics use SHORT2 at 1/1024
                const float uvScale = (uvType == kD3DType_Short4) ? (1.0f / 2048.0f) : (1.0f / 1024.0f);

                for (u32 v = 0; v < vCount; ++v)
                {
                    const u8* vp = raw + size_t(v) * stride;
                    float x = 0, y = 0, z = 0, u = 0, tv = 0, lu = 0.5f, lv = 0.5f;
                    u32 abgr = 0xFFE6E6E6u;

                    if (posOff >= 0)
                    {
                        memcpy(&x, vp + posOff + 0, 4);
                        memcpy(&y, vp + posOff + 4, 4);
                        memcpy(&z, vp + posOff + 8, 4);
                    }
                    if (uvOff >= 0)
                    {
                        if (uvType == kD3DType_Float2)
                        {
                            memcpy(&u,  vp + uvOff + 0, 4);
                            memcpy(&tv, vp + uvOff + 4, 4);
                        }
                        else if (uvType == kD3DType_Short2 || uvType == kD3DType_Short4)
                        {
                            s16 su = 0, sv = 0;
                            memcpy(&su, vp + uvOff + 0, 2);
                            memcpy(&sv, vp + uvOff + 2, 2);
                            u  = float(su) * uvScale;
                            tv = float(sv) * uvScale;
                        }
                    }
                    if (lmOff >= 0)
                    {
                        if (lmType == kD3DType_Float2)
                        {
                            memcpy(&lu, vp + lmOff + 0, 4);
                            memcpy(&lv, vp + lmOff + 4, 4);
                        }
                        else if (lmType == kD3DType_Short2 || lmType == kD3DType_Short4)
                        {
                            s16 slu = 0, slv = 0;
                            memcpy(&slu, vp + lmOff + 0, 2);
                            memcpy(&slv, vp + lmOff + 2, 2);
                            lu = float(slu) * (1.0f / 32768.0f);
                            lv = float(slv) * (1.0f / 32768.0f);
                        }
                    }

                    // Extract directional normal shade (subtle sun contrast even on flat walls!)
                    float nShade = 1.0f;
                    float hemiN = 0.72f;
                    if (normOff >= 0 && normType == kD3DType_D3DColor)
                    {
                        u32 nd = 0;
                        memcpy(&nd, vp + normOff, 4);
                        // X-Ray packed normal: Z=B, Y=G, X=R, hemi=A (each 0..255 -> -1..+1)
                        const float nx = (float((nd >> 16) & 0xFFu) * (2.f / 255.f)) - 1.f;
                        const float ny = (float((nd >> 8)  & 0xFFu) * (2.f / 255.f)) - 1.f;
                        const float nz = (float((nd)       & 0xFFu) * (2.f / 255.f)) - 1.f;
                        hemiN = float((nd >> 24) & 0xFFu) * (1.f / 255.f);
                        // Warm overhead+angled sun gradient for crisp 3D depth on buildings/terrain
                        const float ndl = std::clamp(nx * 0.42f + ny * 0.78f + nz * 0.45f, -0.35f, 1.0f);
                        nShade = std::clamp(0.78f + ndl * 0.28f, 0.62f, 1.08f);
                    }

                    if (dst.hasLmapUV)
                    {
                        // Lightmapped surface: lightmap on GL_TEXTURE1 supplies full baked lamps + AO + shadows;
                        // vertex color applies subtle normal relief so angled faces pop with crisp 3D depth!
                        const u32 c = u32(std::clamp(nShade * 238.f, 130.f, 255.f));
                        abgr = 0xFF000000u | (c << 16) | (c << 8) | c;
                        tmpLm[v] = VitaLevelVert{x, y, z, u, tv, lu, lv, abgr};
                    }
                    else
                    {
                        if (colOff >= 0 && colType == kD3DType_D3DColor)
                        {
                            // Vertex-lit static surface (terrain, bushes, outdoor props): preserve baked RGB + hemi!
                            u32 d3dc = 0xFFFFFFFFu;
                            memcpy(&d3dc, vp + colOff, 4);
                            const float vr = float((d3dc >> 16) & 0xFFu) * (1.f / 255.f);
                            const float vg = float((d3dc >> 8)  & 0xFFu) * (1.f / 255.f);
                            const float vb = float((d3dc)       & 0xFFu) * (1.f / 255.f);
                            const float vh = float((d3dc >> 24) & 0xFFu) * (1.f / 255.f);
                            const float hBoost = 0.30f + vh * 0.65f;
                            const u32 r = u32(std::clamp((vr * 0.95f + hBoost) * nShade * 225.f, 48.f, 255.f));
                            const u32 g = u32(std::clamp((vg * 0.95f + hBoost) * nShade * 225.f, 48.f, 255.f));
                            const u32 b = u32(std::clamp((vb * 0.95f + hBoost) * nShade * 225.f, 48.f, 255.f));
                            abgr = 0xFF000000u | (b << 16) | (g << 8) | r;
                        }
                        else
                        {
                            const u32 lum = u32(std::clamp((0.36f + hemiN * 0.68f) * nShade * 235.f, 68.f, 255.f));
                            abgr = 0xFF000000u | (lum << 16) | (lum << 8) | lum;
                        }
                        tmpFlat[v] = VitaVert{x, y, z, u, tv, abgr};
                    }
                }

                if (EnsureInitialized() && vCount > 0)
                {
                    glGenBuffers(1, &dst.vbo);
                    glBindBuffer(GL_ARRAY_BUFFER, dst.vbo);
                    if (dst.hasLmapUV)
                    {
                        const size_t sz = size_t(vCount) * sizeof(VitaLevelVert);
                        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(sz), tmpLm.data(), GL_STATIC_DRAW);
                        totalVbBytes += sz;
                    }
                    else
                    {
                        const size_t sz = size_t(vCount) * sizeof(VitaVert);
                        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(sz), tmpFlat.data(), GL_STATIC_DRAW);
                        totalVbBytes += sz;
                    }
                    glBindBuffer(GL_ARRAY_BUFFER, 0);
                }
            }
            vbChunk->close();
        }

        // 2. Load fsL_IB into GPU IBOs and free CPU copies immediately
        if (IReader* ibChunk = G->open_chunk(fsL_IB))
        {
            const u32 count = ibChunk->r_u32();
            m_LevelIBs.resize(count);
            for (u32 i = 0; i < count; ++i)
            {
                const u32 iCount = ibChunk->r_u32();
                if (iCount == 0 || ibChunk->elapsed() < int(size_t(iCount) * 2))
                    continue;
                const u16* raw = static_cast<const u16*>(ibChunk->pointer());
                ibChunk->advance(int(size_t(iCount) * 2));

                if (EnsureInitialized())
                {
                    const size_t sz = size_t(iCount) * sizeof(u16);
                    glGenBuffers(1, &m_LevelIBs[i].ibo);
                    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_LevelIBs[i].ibo);
                    glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(sz), raw, GL_STATIC_DRAW);
                    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
                    totalIbBytes += sz;
                }
            }
            ibChunk->close();
        }
        fprintf(stderr, "[ogsr/vita] level.geom GPU: VB=%.1f MB (%u lmap32 + %u flat24), IB=%.1f MB\n",
                double(totalVbBytes) / (1024.0 * 1024.0), lmVbCount, flatVbCount,
                double(totalIbBytes) / (1024.0 * 1024.0));

        // 3. Load fsL_SWIS from level.geom (3-tier distance LODs: <35m full, 35..65m mid, >65m far)
        m_LevelSWIs.clear();
        if (IReader* swis = G->open_chunk(fsL_SWIS))
        {
            const u32 itemCount = swis->r_u32();
            m_LevelSWIs.resize(itemCount);
            for (u32 c = 0; c < itemCount && !swis->eof(); ++c)
            {
                swis->advance(16); // reserved[4]
                const u32 swCnt = swis->r_u32();
                const u32 idx1 = (swCnt > 2) ? (swCnt / 3u) : (swCnt > 1 ? 1u : 0u);
                const u32 idx2 = (swCnt > 2) ? ((swCnt * 2u) / 3u) : idx1;
                VitaSwiLod entry{};
                for (u32 k = 0; k < swCnt && swis->elapsed() >= int(sizeof(FSlideWindow)); ++k)
                {
                    FSlideWindow tmp{};
                    swis->r(&tmp, sizeof(tmp));
                    if (k == 0)    entry.lod[0] = tmp;
                    if (k == idx1) entry.lod[1] = tmp;
                    if (k == idx2) entry.lod[2] = tmp;
                }
                m_LevelSWIs[c] = entry;
            }
            swis->close();
        }

        FS.r_close(G);
        Msg("* [VitaGL] level.geom loaded: %u VBs, %u IBs, %u SWIs uploaded to GPU",
            (u32)m_LevelVBs.size(), (u32)m_LevelIBs.size(), (u32)m_LevelSWIs.size());
    }

    CVitaVisual* ParseVisualFromReader(IReader* data, LPCSTR name, bool isLevelVisual, const std::string& cacheKey = {})
    {
        if (!data)
            return xr_new<CVitaVisual>();

        ogf_header hdr{};
        if (!data->find_chunk(OGF_HEADER))
            return xr_new<CVitaVisual>();
        data->r(&hdr, sizeof(hdr));

        CVitaVisual* V = nullptr;
        CVitaKinematics* K = nullptr;
        const bool hasBones = (hdr.type == MT_SKELETON_ANIM || hdr.type == MT_SKELETON_RIGID || data->find_chunk(OGF_S_BONE_NAMES) != 0);
        if (hasBones)
        {
            K = xr_new<CVitaKinematics>();
            V = K;
        }
        else
        {
            V = xr_new<CVitaVisual>();
        }

        V->type = hdr.type;
        V->dbgName = name ? name : "";
        V->vis.box.set(hdr.bb.min, hdr.bb.max);
        V->vis.sphere.set(hdr.bs.c, hdr.bs.r);

        // Shader / Texture / Lightmap binding
        if (hdr.shader_id < m_LevelShaders.size())
        {
            VitaShaderInfo& si = m_LevelShaders[hdr.shader_id];
            if (!si.diffuseTex && !si.diffuseName.empty())
                si.diffuseTex = GetResourceManager().GetOrLoad(si.diffuseName.c_str());
            if (!si.lmapTex && (!si.lmap1Name.empty() || !si.lmap2Name.empty()))
                si.lmapTex = GetResourceManager().GetOrLoadLightmap(si.lmap1Name.c_str(), si.lmap2Name.c_str());
            V->texture    = si.diffuseTex;
            V->lightmap   = si.lmapTex;
            V->alphaBlend = si.alphaBlend;
            V->additive   = si.additive;
            V->water      = si.water;
            V->isTerrain  = si.isTerrain;
        }
        if (IReader* texC = data->open_chunk(OGF_TEXTURE))
        {
            string_path texName{}, shName{};
            texC->r_stringZ(texName, sizeof(texName));
            if (!texC->eof()) texC->r_stringZ(shName, sizeof(shName));
            texC->close();
            if (texName[0])
                V->texture = GetResourceManager().GetOrLoad(texName);
            if (shName[0])
            {
                string256 shLow{};
                xr_strcpy(shLow, sizeof(shLow), shName);
                _strlwr(shLow);
                if (strstr(shLow, "trans") || strstr(shLow, "glass") || strstr(shLow, "window"))
                    V->alphaBlend = true;
                if (strstr(shLow, "selflight") || strstr(shLow, "glow") || strstr(shLow, "lightplanes"))
                    V->additive = true;
            }
        }
        // Per-instance world transform for trees & bushes (MT_TREE_ST / MT_TREE_PM)
        if (isLevelVisual && (hdr.type == MT_TREE_ST || hdr.type == MT_TREE_PM))
        {
            if (IReader* td = data->open_chunk(OGF_TREEDEF2))
            {
                if (td->elapsed() >= int(sizeof(Fmatrix)))
                {
                    td->r(&V->treeXform, sizeof(Fmatrix));
                    V->hasTreeXform = true;
                }
                td->close();
            }
        }

        // Level geometry container reference (VB + IB range)
        if (IReader* gc = data->open_chunk(OGF_GCONTAINER))
        {
            V->levelVbIdx = (int)gc->r_u32();
            V->vBase      = gc->r_u32();
            V->vCount     = gc->r_u32();
            V->levelIbIdx = (int)gc->r_u32();
            V->iBase      = gc->r_u32();
            V->iCount     = gc->r_u32();
            gc->close();

            // Progressive static meshes concatenate all LOD levels in the IB: slice to 3 distance LODs!
            if (IReader* swc = data->open_chunk(OGF_SWICONTAINER))
            {
                const u32 swiId = swc->r_u32();
                swc->close();
                if (swiId < m_LevelSWIs.size() && m_LevelSWIs[swiId].lod[0].num_tris > 0)
                {
                    const u32 rawIBase = V->iBase;
                    const VitaSwiLod& sl = m_LevelSWIs[swiId];
                    V->iBase  = rawIBase + sl.lod[0].offset;
                    V->iCount = u32(sl.lod[0].num_tris) * 3u;
                    if (sl.lod[1].num_tris > 0 && sl.lod[1].num_tris < sl.lod[0].num_tris)
                    {
                        V->iBaseLod1  = rawIBase + sl.lod[1].offset;
                        V->iCountLod1 = u32(sl.lod[1].num_tris) * 3u;
                    }
                    if (sl.lod[2].num_tris > 0 && sl.lod[2].num_tris < sl.lod[0].num_tris)
                    {
                        V->iBaseLod2  = rawIBase + sl.lod[2].offset;
                        V->iCountLod2 = u32(sl.lod[2].num_tris) * 3u;
                    }
                }
            }
            else if (IReader* swd = data->open_chunk(OGF_SWIDATA))
            {
                if (swd->elapsed() >= 20)
                {
                    swd->advance(16); // reserved[4]
                    const u32 swCnt = swd->r_u32();
                    const u32 idx1 = (swCnt > 2) ? (swCnt / 3u) : (swCnt > 1 ? 1u : 0u);
                    const u32 idx2 = (swCnt > 2) ? ((swCnt * 2u) / 3u) : idx1;
                    VitaSwiLod sl{};
                    for (u32 k = 0; k < swCnt && swd->elapsed() >= int(sizeof(FSlideWindow)); ++k)
                    {
                        FSlideWindow tmp{};
                        swd->r(&tmp, sizeof(tmp));
                        if (k == 0)    sl.lod[0] = tmp;
                        if (k == idx1) sl.lod[1] = tmp;
                        if (k == idx2) sl.lod[2] = tmp;
                    }
                    if (sl.lod[0].num_tris > 0)
                    {
                        const u32 rawIBase = V->iBase;
                        V->iBase  = rawIBase + sl.lod[0].offset;
                        V->iCount = u32(sl.lod[0].num_tris) * 3u;
                        if (sl.lod[1].num_tris > 0 && sl.lod[1].num_tris < sl.lod[0].num_tris)
                        {
                            V->iBaseLod1  = rawIBase + sl.lod[1].offset;
                            V->iCountLod1 = u32(sl.lod[1].num_tris) * 3u;
                        }
                        if (sl.lod[2].num_tris > 0 && sl.lod[2].num_tris < sl.lod[0].num_tris)
                        {
                            V->iBaseLod2  = rawIBase + sl.lod[2].offset;
                            V->iCountLod2 = u32(sl.lod[2].num_tris) * 3u;
                        }
                    }
                }
                swd->close();
            }
        }
        else
        {
            std::shared_ptr<VitaMeshBlob> cached;
            if (!isLevelVisual && !cacheKey.empty())
            {
                std::lock_guard<std::mutex> lk(m_MeshCacheMx);
                auto it = m_MeshCache.find(cacheKey);
                if (it != m_MeshCache.end())
                {
                    cached = it->second;
                    ++m_MeshCacheHits;
                }
            }
            if (cached)
            {
                V->mesh = std::move(cached);
            }
            else
            {
                auto blob = std::make_shared<VitaMeshBlob>();
                if (IReader* vc = data->open_chunk(OGF_VERTICES))
                {
                    DecodeOGFVertices(vc, blob->localVerts, blob->skinVerts);
                    vc->close();
                }
                if (IReader* ic = data->open_chunk(OGF_INDICES))
                {
                    const u32 cnt = ic->r_u32();
                    if (cnt > 0 && ic->elapsed() >= int(cnt * 2))
                    {
                        blob->localIndices.resize(cnt);
                        ic->r(blob->localIndices.data(), int(cnt * 2));
                    }
                    ic->close();
                }
                // Slice progressive dynamic meshes to LOD0 so we don't draw 6 LODs stacked together
                if (!blob->localIndices.empty())
                {
                    if (IReader* swd = data->open_chunk(OGF_SWIDATA))
                    {
                        if (swd->elapsed() >= 20)
                        {
                            swd->advance(16);
                            const u32 swCnt = swd->r_u32();
                            if (swCnt > 0 && swd->elapsed() >= int(sizeof(FSlideWindow)))
                            {
                                FSlideWindow sw{};
                                swd->r(&sw, sizeof(sw));
                                const u32 ic = u32(sw.num_tris) * 3u;
                                if (ic > 0 && sw.offset + ic <= blob->localIndices.size())
                                {
                                    xr_vector<u16> sliced(blob->localIndices.begin() + sw.offset,
                                                          blob->localIndices.begin() + sw.offset + ic);
                                    blob->localIndices.swap(sliced);
                                }
                            }
                        }
                        swd->close();
                    }
                }
                if (!blob->localIndices.empty() && (!blob->skinVerts.empty() || !blob->localVerts.empty()))
                {
                    V->mesh = blob;
                    if (!isLevelVisual && !cacheKey.empty())
                    {
                        std::lock_guard<std::mutex> lk(m_MeshCacheMx);
                        m_MeshCache.emplace(cacheKey, std::move(blob));
                    }
                }
            }
        }

        // Child visuals (inline OGF_CHILDREN or level-indexed OGF_CHILDREN_L for sector hierarchy)
        if (IReader* ch = data->open_chunk(OGF_CHILDREN))
        {
            u32 idx = 0;
            while (IReader* sub = ch->open_chunk(idx))
            {
                std::string childKey;
                if (!isLevelVisual && !cacheKey.empty())
                    childKey = cacheKey + "#" + std::to_string(idx);
                V->children.push_back(ParseVisualFromReader(sub, name, isLevelVisual, childKey));
                sub->close();
                ++idx;
            }
            ch->close();
        }
        if (isLevelVisual)
        {
            if (IReader* chl = data->open_chunk(OGF_CHILDREN_L))
            {
                const u32 cnt = chl->r_u32();
                if (cnt > 0 && chl->elapsed() >= int(cnt * 4))
                {
                    V->childLevelIds.resize(cnt);
                    chl->r(V->childLevelIds.data(), int(cnt * 4));
                }
                chl->close();
            }
        }

        // Skeleton bones, hierarchy, IK physics shapes & userdata for MT_SKELETON_*
        if (K)
        {
            K->childFlags.assign(K->children.size(), true);
            xr_vector<shared_str> parentNames;
            if (IReader* bn = data->open_chunk(OGF_S_BONE_NAMES))
            {
                const u32 count = bn->r_u32();
                K->boneNames.reserve(count);
                K->boneInstances.reserve(count);
                K->boneData.reserve(count);
                K->boneBoxes.reserve(count);
                parentNames.reserve(count);
                for (u32 b = 0; b < count && !bn->eof(); ++b)
                {
                    string256 bname{}, pname{};
                    bn->r_stringZ(bname, sizeof(bname));
                    bn->r_stringZ(pname, sizeof(pname));
                    _strlwr(bname); // X-Ray SkeletonMotions matches bone names strictly lowercase!
                    _strlwr(pname);
                    Fobb obb{};
                    if (bn->elapsed() >= int(sizeof(Fobb)))
                        bn->r(&obb, sizeof(Fobb));

                    K->boneNames.emplace_back(bname);
                    parentNames.emplace_back(pname);
                    CBoneInstance bi{};
                    bi.construct();
                    K->boneInstances.push_back(bi);
                    auto* bd = xr_new<CBoneData>(u16(b));
                    bd->name = bname;
                    bd->obb = obb;
                    K->boneData.push_back(bd);
                    K->boneBoxes.push_back(obb);
                }
                bn->close();
            }

            // Wire bone parent-child hierarchy & rootBone
            K->rootBone = 0;
            for (u32 b = 0; b < K->boneData.size(); ++b)
            {
                const char* pn = (b < parentNames.size() && parentNames[b].c_str()) ? parentNames[b].c_str() : "";
                if (!pn[0])
                {
                    K->rootBone = u16(b);
                    K->boneData[b]->SetParentID(BI_NONE);
                }
                else
                {
                    const u16 pid = K->LL_BoneID(pn);
                    if (pid != BI_NONE && pid < K->boneData.size())
                    {
                        K->boneData[pid]->children.push_back(K->boneData[b]);
                        K->boneData[b]->SetParentID(pid);
                    }
                    else
                    {
                        K->boneData[b]->SetParentID(BI_NONE);
                    }
                }
            }

            if (IReader* ud = data->open_chunk(OGF_S_USERDATA))
            {
                K->userData = xr_new<CInifile>(ud, FS.get_path("$game_config$")->m_Path);
                ud->close();
            }

            // Parse real OGF_S_IKDATA so ODE physics (PHShell / ragdolls / props / doors) get exact bone shapes & mass!
            if (IReader* ikd = data->open_chunk(OGF_S_IKDATA))
            {
                for (CBoneData* B : K->boneData)
                {
                    if (ikd->eof()) break;
                    const u16 vers = static_cast<u16>(ikd->r_u32());
                    ikd->r_stringZ(B->game_mtl_name);
                    B->game_mtl_idx = GMLib.GetMaterialIdx(B->game_mtl_name.c_str());
                    ikd->r(&B->shape, sizeof(SBoneShape));
                    B->IK_data.Import(*ikd, vers);
                    ikd->r_fvector3(B->rotation);
                    ikd->r_fvector3(B->position);
                    B->bind_transform.setXYZi(B->rotation);
                    B->bind_transform.translate_over(B->position);
                    B->mass = ikd->r_float();
                    ikd->r_fvector3(B->center_of_mass);
                }
                ikd->close();
            }

            K->EnsureAtLeastOneBone();
            K->InitBindPoseMatrices();
            // Load .omf / inline skeletal motions so NPCs (Sidorovich, stalkers) & HUD weapons animate live!
            K->LoadMotionsFromOGF(data, name);

            // Safety fallback: ensure root bone always has a valid physics shape so PHShell never asserts on stub models
            if (K->rootBone < K->boneData.size())
            {
                CBoneData* rb = K->boneData[K->rootBone];
                if (rb->shape.type == SBoneShape::stNone)
                {
                    rb->shape.type = SBoneShape::stBox;
                    rb->shape.box.m_rotate.identity();
                    rb->shape.box.m_translate.set(0.f, 0.f, 0.f);
                    rb->shape.box.m_halfsize.set(0.25f, 0.25f, 0.25f);
                    if (rb->mass <= 0.f) rb->mass = 10.f;
                }
            }
        }

        return V;
    }

    void level_Load(IReader* fs) override
    {
        level_Unload();
        if (!fs)
            return;

        Msg("* [VitaGL] level_Load: loading level shaders, geometry, and visuals...");

        // 1. Parse fsL_SHADERS ("shader/diffuse,lmap#N_1,lmap#N_2")
        if (IReader* sh = fs->open_chunk(fsL_SHADERS))
        {
            const u32 count = sh->r_u32();
            m_LevelShaders.clear();
            m_LevelShaders.resize(count);
            for (u32 i = 0; i < count && !sh->eof(); ++i)
            {
                string512 line{};
                sh->r_stringZ(line, sizeof(line));
                VitaShaderInfo& si = m_LevelShaders[i];
                if (char* slash = strchr(line, '/'))
                {
                    *slash = 0;
                    string256 shLow{};
                    xr_strcpy(shLow, sizeof(shLow), line);
                    _strlwr(shLow);
                    if (strstr(shLow, "water"))        { si.water = true; si.alphaBlend = true; }
                    if (strstr(shLow, "def_trans") || strstr(shLow, "glass") || strstr(shLow, "model_trans"))
                        si.alphaBlend = true;
                    if (strstr(shLow, "lightplanes") || strstr(shLow, "glow") || strstr(shLow, "add"))
                        si.additive = true;
                    if (strstr(shLow, "terrain") || strstr(shLow, "escape_terrain"))
                        si.isTerrain = true;

                    // Split comma-separated texture slots: [0]=diffuse, [1]=lmap#N_1, [2]=lmap#N_2
                    const char* tlist = slash + 1;
                    const char* c1 = strchr(tlist, ',');
                    if (!c1)
                    {
                        si.diffuseName = tlist;
                    }
                    else
                    {
                        si.diffuseName.assign(tlist, c1);
                        const char* p2 = c1 + 1;
                        const char* c2 = strchr(p2, ',');
                        if (!c2)
                        {
                            if (strncmp(p2, "lmap", 4) == 0) si.lmap1Name = p2;
                        }
                        else
                        {
                            std::string s1(p2, c2);
                            std::string s2(c2 + 1);
                            if (s1.rfind("lmap", 0) == 0) si.lmap1Name = std::move(s1);
                            if (s2.rfind("lmap", 0) == 0) si.lmap2Name = std::move(s2);
                        }
                    }
                    if (!si.isTerrain && si.diffuseName.size() >= 8)
                    {
                        std::string dl = si.diffuseName;
                        for (char& ch : dl) ch = (char)tolower((unsigned char)ch);
                        if (dl.rfind("terrain\\", 0) == 0 || dl.rfind("terrain/", 0) == 0)
                            si.isTerrain = true;
                    }
                }
            }
            sh->close();
        }

        // 2. Load level.geom (VBs, IBs & fsL_SWIS straight into Vita GPU memory BEFORE visuals!)
        LoadLevelGeometry();

        // 3. Parse fsL_VISUALS
        if (IReader* vis = fs->open_chunk(fsL_VISUALS))
        {
            u32 idx = 0;
            while (IReader* sub = vis->open_chunk(idx))
            {
                CVitaVisual* V = ParseVisualFromReader(sub, "level_visual", true);
                m_LevelVisuals.push_back(V);
                if (V->levelVbIdx >= 0 && V->levelIbIdx >= 0 && V->iCount > 0)
                    m_StaticDrawList.push_back(V);
                sub->close();
                ++idx;
            }
            vis->close();
        }

        // 4. Parse fsL_PORTALS (80-byte b_portal records: u16 front, u16 back, Fvector[6], u32 count)
        m_Portals.clear();
        if (IReader* pc = fs->open_chunk(fsL_PORTALS))
        {
            constexpr int kPortalBytes = 2 + 2 + 6 * 12 + 4; // 80 bytes
            const int cnt = pc->length() / kPortalBytes;
            if (cnt > 0 && pc->length() % kPortalBytes == 0)
            {
                m_Portals.resize(cnt);
                for (int i = 0; i < cnt; ++i)
                {
                    VitaPortal& P = m_Portals[i];
                    P.sectorFront = pc->r_u16();
                    P.sectorBack  = pc->r_u16();
                    pc->r(P.verts, sizeof(P.verts));
                    P.count = std::min(pc->r_u32(), 6u);
                    P.bbox.invalidate();
                    for (u32 k = 0; k < P.count; ++k)
                        P.bbox.modify(P.verts[k]);
                    P.bbox.getsphere(P.center, P.radius);
                }
            }
            pc->close();
        }

        // 5. Parse fsL_SECTORS (fsP_Portals + fsP_Root -> collect static leaf visuals per sector!)
        m_Sectors.clear();
        m_OutdoorSector = -1;
        if (IReader* sc = fs->open_chunk(fsL_SECTORS))
        {
            u32 idx = 0;
            while (IReader* sub = sc->open_chunk(idx))
            {
                VitaSector S;
                S.bbox.invalidate();
                if (IReader* pr = sub->open_chunk(fsP_Root))
                {
                    if (pr->elapsed() >= 4)
                        S.rootVis = pr->r_u32();
                    pr->close();
                }
                if (IReader* pp = sub->open_chunk(fsP_Portals))
                {
                    const u32 nP = u32(pp->length() / 2);
                    S.portalIds.resize(nP);
                    if (nP > 0)
                        pp->r(S.portalIds.data(), int(nP * 2));
                    pp->close();
                }
                m_Sectors.push_back(std::move(S));
                sub->close();
                ++idx;
            }
            sc->close();
        }

        // Recursively map every sector's root hierarchy visual -> leaf static draws & tight bbox
        xr_vector<u8> visSeen;
        size_t maxLeaves = 0;
        for (size_t s = 0; s < m_Sectors.size(); ++s)
        {
            VitaSector& S = m_Sectors[s];
            if (S.rootVis >= m_LevelVisuals.size())
                continue;
            visSeen.assign(m_LevelVisuals.size(), 0);
            xr_vector<u32> stack;
            stack.push_back(S.rootVis);
            while (!stack.empty())
            {
                const u32 id = stack.back();
                stack.pop_back();
                if (id >= m_LevelVisuals.size() || visSeen[id])
                    continue;
                visSeen[id] = 1;
                CVitaVisual* V = m_LevelVisuals[id];
                if (!V) continue;
                if (V->levelVbIdx >= 0 && V->levelIbIdx >= 0 && V->iCount > 0)
                {
                    S.leafVisuals.push_back(V);
                    S.bbox.merge(V->vis.box);
                }
                for (u32 cid : V->childLevelIds)
                    if (cid < m_LevelVisuals.size() && !visSeen[cid])
                        stack.push_back(cid);
            }
            if (S.bbox.is_valid())
            {
                Fvector sz{};
                S.bbox.getsize(sz);
                S.volume = sz.x * sz.y * sz.z;
            }
            if (S.leafVisuals.size() > maxLeaves)
            {
                maxLeaves = S.leafVisuals.size();
                m_OutdoorSector = int(s);
            }
        }

        // State-sort static draw lists ONCE at load time to eliminate ~75% of GL VBO/IBO/lightmap/texture switches!
        auto sortStaticVis = [](const CVitaVisual* a, const CVitaVisual* b) {
            const int ka = (a->hasTreeXform ? 4 : 0) + ((a->alphaBlend || a->additive || a->water) ? 2 : 0) + (a->isTerrain ? 1 : 0);
            const int kb = (b->hasTreeXform ? 4 : 0) + ((b->alphaBlend || b->additive || b->water) ? 2 : 0) + (b->isTerrain ? 1 : 0);
            if (ka != kb) return ka < kb;
            if (a->lightmap != b->lightmap) return a->lightmap < b->lightmap;
            if (a->levelVbIdx != b->levelVbIdx) return a->levelVbIdx < b->levelVbIdx;
            if (a->levelIbIdx != b->levelIbIdx) return a->levelIbIdx < b->levelIbIdx;
            if (a->texture != b->texture) return a->texture < b->texture;
            return a->vBase < b->vBase;
        };
        std::sort(m_StaticDrawList.begin(), m_StaticDrawList.end(), sortStaticVis);
        for (VitaSector& S : m_Sectors)
            std::sort(S.leafVisuals.begin(), S.leafVisuals.end(), sortStaticVis);

        u32 texBytes = 0, texCnt = 0;
        GetResourceManager().GetMemoryUsage(texBytes, texCnt);
        const struct mallinfo mi = mallinfo();
        const unsigned freeHeapMB = (unsigned)((_newlib_heap_size_user > (unsigned)mi.uordblks)
                                                   ? ((_newlib_heap_size_user - (unsigned)mi.uordblks) >> 20)
                                                   : 0u);
        fprintf(stderr, "[ogsr/vita] level_Load done: visuals=%u leaves=%u sectors=%u portals=%u tex=%u (%u MB) freeHeap=%u MB\n",
                (u32)m_LevelVisuals.size(), (u32)m_StaticDrawList.size(),
                (u32)m_Sectors.size(), (u32)m_Portals.size(),
                texCnt, texBytes >> 20, freeHeapMB);
        Msg("* [VitaGL] level_Load complete: %u visuals (%u static leaves), %u SWIs, %u sectors (outdoor=%d), %u portals, %u shaders (tex=%u/%u MB, freeHeap=%u MB)",
            (u32)m_LevelVisuals.size(), (u32)m_StaticDrawList.size(), (u32)m_LevelSWIs.size(),
            (u32)m_Sectors.size(), m_OutdoorSector, (u32)m_Portals.size(), (u32)m_LevelShaders.size(),
            texCnt, texBytes >> 20, freeHeapMB);
    }

    void level_Unload() override
    {
        m_DynQueue.clear();
        m_HudQueue.clear();
        m_TreeQueue.clear();
        m_TransQueue.clear();
        m_StaticDrawList.clear();
        m_Sectors.clear();
        m_Portals.clear();
        m_VisSectors.clear();
        m_OutdoorSector = -1;
        m_StartSector = -1;
        m_OutdoorVisible = true;
        for (CVitaVisual* V : m_LevelVisuals)
            xr_delete(V);
        m_LevelVisuals.clear();
        m_LevelShaders.clear();
        m_LevelSWIs.clear();
        GetResourceManager().ClearLevelResources();

        if (IsInitialized())
        {
            for (auto& vb : m_LevelVBs)
                if (vb.vbo) glDeleteBuffers(1, &vb.vbo);
            for (auto& ib : m_LevelIBs)
                if (ib.ibo) glDeleteBuffers(1, &ib.ibo);
        }
        m_LevelVBs.clear();
        m_LevelIBs.clear();
        {
            std::lock_guard<std::mutex> lk(m_MeshCacheMx);
            m_MeshCache.clear();
            m_MeshCacheHits = 0;
        }
        FlushDeferredDynBuffers();
        if (g_pMotionsContainer)
            g_pMotionsContainer->clean(false);
    }

    HRESULT shader_compile(LPCSTR, DWORD const*, UINT, LPCSTR, LPCSTR, DWORD, void*&) override { return E_NOTIMPL; }
    LPCSTR getShaderPath() override { return "r1\\"; }
    IRenderVisual* getVisual(int id) override { return (id >= 0 && id < (int)m_LevelVisuals.size()) ? m_LevelVisuals[id] : nullptr; }
    u32 getVisualCount() override { return (u32)m_LevelVisuals.size(); }
    IRender_Target* getTarget() override { return &m_Target; }

    void add_Visual(u32 /*context_id*/, IRenderable* root, IRenderVisual* V, Fmatrix& m) override
    {
        if (!V) return;
        const bool isHud = hud_loading || (root && root->renderable_HUD());
        if (isHud)
            m_HudQueue.push_back(DynDrawItem{static_cast<CVitaVisual*>(V), m, true});
        else
            m_DynQueue.push_back(DynDrawItem{static_cast<CVitaVisual*>(V), m, false});
    }

    void add_StaticWallmark(const wm_shader&, const Fvector&, float, CDB::TRI*, Fvector*) override {}
    void add_StaticWallmark(IWallMarkArray*, const Fvector&, float, CDB::TRI*, Fvector*) override {}
    void add_SkeletonWallmark(Fmatrix*, IKinematics*, IWallMarkArray*, Fvector&, Fvector&, float) override {}
    void clear_static_wallmarks() override {}

    IRender_ObjectSpecific* ros_create(IRenderable*) override { return xr_new<CVitaROS>(); }
    void ros_destroy(IRender_ObjectSpecific*& p) override { xr_delete(p); }

    IRender_Light* light_create() override { return xr_new<CVitaLight>(); }

    void ParticleEffectFillName(xr_vector<shared_str>& s) override { s.clear(); }
    void ParticleGroupFillName(xr_vector<shared_str>& s) override { s.clear(); }
    float GetParticlesTimeLimit(LPCSTR) override { return 0.f; }

    IRenderVisual* model_CreateParticles(LPCSTR name, BOOL = FALSE) override
    {
        auto* p = xr_new<CVitaParticleVisual>();
        p->type = MT_PARTICLE_EFFECT;
        p->dbgName = name ? name : "";
        return p;
    }

    IRenderVisual* model_Create(LPCSTR name, IReader* data = nullptr) override
    {
        if (data)
            return ParseVisualFromReader(data, name, false);

        if (!name || !name[0])
            return xr_new<CVitaVisual>();

        string_path clean{};
        xr_strcpy(clean, sizeof(clean), name);
        for (char* p = clean; *p; ++p)
            if (*p == '/') *p = '\\';
        xr_strlwr(clean);
        if (!strext(clean))
            strcat_s(clean, ".ogf");

        string_path fn{};
        if (!FS.exist(fn, "$level$", clean) && !FS.exist(fn, "$game_meshes$", clean))
        {
            Msg("! [VitaGL] model_Create: missing visual '%s' (clean='%s')", name, clean);
            auto* stub = xr_new<CVitaKinematics>();
            stub->dbgName = name;
            stub->EnsureAtLeastOneBone();
            return stub;
        }

        IReader* R = FS.r_open(fn);
        if (!R)
            return xr_new<CVitaVisual>();

        CVitaVisual* V = ParseVisualFromReader(R, name, false, std::string(clean));
        FS.r_close(R);
        return V;
    }

    IRenderVisual* model_CreateChild(LPCSTR name, IReader* data) override
    {
        return ParseVisualFromReader(data, name, false);
    }

    IRenderVisual* model_Duplicate(IRenderVisual* V) override
    {
        if (!V) return nullptr;
        return model_Create(V->getDebugName().c_str(), nullptr);
    }

    void model_Delete(IRenderVisual*& V, BOOL = FALSE) override
    {
        if (!V) return;
        // Never delete level-owned visuals
        for (CVitaVisual* lv : m_LevelVisuals)
            if (lv == V) { V = nullptr; return; }
        xr_delete(V);
        V = nullptr;
    }

    void model_Logging(BOOL) override {}
    void models_Prefetch() override {}
    void models_Clear(BOOL) override {}
    void models_savePrefetch() override {}
    void models_begin_prefetch1(bool) override {}

    void BuildVisibleSectors(const Fvector& camPos)
    {
        m_VisSectors.clear();
        m_StartSector = m_OutdoorSector;
        m_OutdoorVisible = true;
        if (!g_vita_portals || m_Sectors.empty())
            return;

        m_StartSector = DetectCameraSector(camPos);
        static xr_vector<u8> s_secVisited;
        static xr_vector<std::pair<int, int>> s_secQueue;
        s_secVisited.assign(m_Sectors.size(), 0);
        s_secQueue.clear();
        if (m_StartSector >= 0 && m_StartSector < int(m_Sectors.size()))
        {
            s_secVisited[m_StartSector] = 1;
            s_secQueue.push_back({m_StartSector, 0});
        }
        m_OutdoorVisible = (m_OutdoorSector < 0);
        for (size_t qi = 0; qi < s_secQueue.size(); ++qi)
        {
            const int cur = s_secQueue[qi].first;
            const int depth = s_secQueue[qi].second;
            m_VisSectors.push_back(cur);
            if (cur == m_OutdoorSector)
                m_OutdoorVisible = true;
            if (depth >= 6) continue;

            for (u16 pid : m_Sectors[cur].portalIds)
            {
                if (pid >= m_Portals.size()) continue;
                const VitaPortal& P = m_Portals[pid];
                const int nxt = (int(P.sectorFront) == cur) ? int(P.sectorBack) : int(P.sectorFront);
                if (nxt < 0 || nxt >= int(m_Sectors.size()) || s_secVisited[nxt])
                    continue;
                const float pDist = camPos.distance_to(P.center);
                if (pDist - P.radius > g_vita_draw_dist)
                    continue;
                if (pDist > P.radius + 3.0f)
                {
                    u32 pMask = ViewBase.getMask();
                    if (ViewBase.testAABB(P.bbox.data(), pMask) == fcvNone)
                        continue;
                }
                s_secVisited[nxt] = 1;
                s_secQueue.push_back({nxt, depth + 1});
            }
        }
        if (m_VisSectors.empty())
            m_OutdoorVisible = true;
    }

    void Calculate() override
    {
        m_DynQueue.clear();
        m_HudQueue.clear();
        Fmatrix fullT = Device.mFullTransform;
        ViewBase.CreateFromMatrix(fullT, FRUSTUM_P_LRTB | FRUSTUM_P_FAR);

        const Fvector& camPos = Device.vCameraPosition;
        BuildVisibleSectors(camPos);

        // Collect visible dynamic objects (Sidorovich, stalkers, mutants, doors, weapons, props)
        if (!g_pGameLevel || !g_SpatialSpace)
            return;

        static xr_vector<ISpatial*> s_lstRenderables;
        s_lstRenderables.clear();
        g_SpatialSpace->q_frustum(s_lstRenderables, 0, STYPE_RENDERABLE, ViewBase);

        const float maxDynDist = std::min(g_vita_draw_dist, g_vita_dyn_dist);
        const bool indoorCull = (g_vita_portals != 0) && !m_OutdoorVisible && !m_VisSectors.empty();
        for (ISpatial* sp : s_lstRenderables)
        {
            if (!sp) continue;
            const Fvector& P = sp->spatial.sphere.P;
            const float R = sp->spatial.sphere.R;
            const float dSq = camPos.distance_to_sqr(P);
            const float r = maxDynDist + R;
            if (dSq > r * r)
                continue;
            // Skip tiny sub-pixel ground items (cans/bottles/medkits) beyond 26m on 960x544
            if (R < 0.35f && dSq > (26.f * 26.f))
                continue;
            // Indoor sector occlusion: when inside a closed bunker/underground with no visible outdoor portal,
            // reject outdoor stalkers/campfires/props behind solid concrete walls!
            if (indoorCull)
            {
                const float sr = R + 2.0f;
                bool inVisSec = false;
                for (int secIdx : m_VisSectors)
                {
                    const Fbox& B = m_Sectors[secIdx].bbox;
                    if (!B.is_valid()) continue;
                    if (P.x + sr >= B.min.x && P.x - sr <= B.max.x &&
                        P.y + sr >= B.min.y && P.y - sr <= B.max.y &&
                        P.z + sr >= B.min.z && P.z - sr <= B.max.z)
                    {
                        inVisSec = true;
                        break;
                    }
                }
                if (!inVisSec)
                    continue;
            }
            if (IRenderable* rObj = sp->dcast_Renderable())
                rObj->renderable_Render(0u, rObj);
        }

        // Collect first-person HUD hands & active weapon/item!
        if (g_hud)
            g_hud->Render_MAIN(0u);
    }

    struct ActiveLight
    {
        Fvector pos;
        float   invRangeSq;
        float   r, g, b;
    };

    struct DynLightRig
    {
        Fvector sunDirLocal{0.35f, 0.85f, 0.35f}; // unit dir TOWARD sun in model space
        float   sunR = 0.45f, sunG = 0.43f, sunB = 0.38f;
        float   ambR = 0.38f, ambG = 0.39f, ambB = 0.41f;
        float   hemiUpR = 0.14f, hemiUpG = 0.16f, hemiUpB = 0.18f;
        // Optional strongest local point light (campfire / desk lamp / flashlight) in model space
        bool    hasPt = false;
        Fvector ptDirLocal{0.f, 1.f, 0.f};
        float   ptR = 0.f, ptG = 0.f, ptB = 0.f;
    };

    static u32 PackRGBA(float r, float g, float b, float a = 1.f)
    {
        const u32 ri = u32(std::clamp(r, 0.f, 1.f) * 255.f);
        const u32 gi = u32(std::clamp(g, 0.f, 1.f) * 255.f);
        const u32 bi = u32(std::clamp(b, 0.f, 1.f) * 255.f);
        const u32 ai = u32(std::clamp(a, 0.f, 1.f) * 255.f);
        return (ai << 24) | (bi << 16) | (gi << 8) | ri;
    }

    void BuildDynLightRig(DynLightRig& rig, const Fmatrix& xform, bool isHud, bool isOutdoor,
                          const Fvector& worldSunDir, const Fvector& sunCol,
                          const Fvector& ambCol, const Fvector& hemiCol,
                          const xr_vector<ActiveLight>& lights) const
    {
        const Fvector objPos = isHud ? Device.vCameraPosition : Fvector{xform.c.x, xform.c.y + 0.9f, xform.c.z};
        // Transform sun direction into model-local space via transpose of 3x3 rotation
        rig.sunDirLocal.set(
            worldSunDir.x * xform.i.x + worldSunDir.y * xform.i.y + worldSunDir.z * xform.i.z,
            worldSunDir.x * xform.j.x + worldSunDir.y * xform.j.y + worldSunDir.z * xform.j.z,
            worldSunDir.x * xform.k.x + worldSunDir.y * xform.k.y + worldSunDir.z * xform.k.z);
        if (rig.sunDirLocal.square_magnitude() > 1e-4f)
            rig.sunDirLocal.normalize();
        else
            rig.sunDirLocal.set(0.3f, 0.85f, 0.4f);

        const float sunMul = isOutdoor ? 0.85f : 0.28f;
        rig.sunR = std::clamp(sunCol.x * sunMul, 0.05f, 0.95f);
        rig.sunG = std::clamp(sunCol.y * sunMul, 0.05f, 0.95f);
        rig.sunB = std::clamp(sunCol.z * sunMul, 0.05f, 0.95f);

        rig.ambR = std::clamp(hemiCol.x * 0.48f + ambCol.x * 0.45f + 0.24f, 0.28f, 0.85f);
        rig.ambG = std::clamp(hemiCol.y * 0.48f + ambCol.y * 0.45f + 0.24f, 0.28f, 0.85f);
        rig.ambB = std::clamp(hemiCol.z * 0.48f + ambCol.z * 0.45f + 0.24f, 0.28f, 0.85f);

        rig.hemiUpR = std::clamp(hemiCol.x * 0.22f + 0.08f, 0.04f, 0.35f);
        rig.hemiUpG = std::clamp(hemiCol.y * 0.22f + 0.08f, 0.04f, 0.35f);
        rig.hemiUpB = std::clamp(hemiCol.z * 0.22f + 0.08f, 0.04f, 0.35f);

        // Sum dynamic point lights (campfires, desk lamps, flashlight, muzzle flashes)
        rig.hasPt = false;
        rig.ptR = rig.ptG = rig.ptB = 0.f;
        float bestStr = 0.f;
        Fvector bestDirW{0.f, 1.f, 0.f};

        if (g_vita_dyn_lights && !lights.empty())
        {
            for (const ActiveLight& L : lights)
            {
                Fvector d;
                d.sub(L.pos, objPos);
                const float d2 = d.square_magnitude();
                if (d2 * L.invRangeSq >= 1.f)
                    continue;
                const float att = 1.f - std::sqrt(d2 * L.invRangeSq);
                const float att2 = att * att;
                const float lr = L.r * att2 * 0.85f;
                const float lg = L.g * att2 * 0.85f;
                const float lb = L.b * att2 * 0.85f;
                // Add omnidirectional bounce to ambient + strongest directional term for normal wrap
                rig.ambR += lr * 0.45f;
                rig.ambG += lg * 0.45f;
                rig.ambB += lb * 0.45f;
                const float str = lr + lg + lb;
                if (str > bestStr)
                {
                    bestStr = str;
                    rig.ptR = lr * 0.90f;
                    rig.ptG = lg * 0.90f;
                    rig.ptB = lb * 0.90f;
                    if (d2 > 1e-4f)
                        bestDirW.mul(d, 1.f / std::sqrt(d2));
                    else
                        bestDirW.set(0.f, 1.f, 0.f);
                    rig.hasPt = true;
                }
            }
            if (rig.hasPt)
            {
                rig.ptDirLocal.set(
                    bestDirW.x * xform.i.x + bestDirW.y * xform.i.y + bestDirW.z * xform.i.z,
                    bestDirW.x * xform.j.x + bestDirW.y * xform.j.y + bestDirW.z * xform.j.z,
                    bestDirW.x * xform.k.x + bestDirW.y * xform.k.y + bestDirW.z * xform.k.z);
                if (rig.ptDirLocal.square_magnitude() > 1e-4f)
                    rig.ptDirLocal.normalize();
            }
        }
    }

    void DrawLocalVisual(CVitaVisual* V, CVitaKinematics* ownerK, const DynLightRig& rig, u32 flatTintAbgr,
                         bool fastSkin, GLuint& curVbo, GLuint& curIbo, GLuint& curTex)
    {
        if (!V) return;
        VitaMeshBlob* M = V->mesh.get();
        if (M && !M->skinVerts.empty() && !M->localIndices.empty())
        {
            EnsureMeshBlobGpu(M);
            static xr_vector<VitaVert> s_SkinScratch;
            const size_t nV = M->skinVerts.size();
            s_SkinScratch.resize(nV);

            const bool doSkin = g_vita_skinning && ownerK && ownerK->m_BonesCalculated && !ownerK->boneInstances.empty();
            const size_t nB = doSkin ? ownerK->boneInstances.size() : 0;
            const bool doShade = (g_vita_dyn_lights != 0);
            constexpr float kInv127 = 1.f / 127.f;

            if (doSkin && fastSkin)
            {
                // Real Vita distance LOD (>22m): fast 1-bone skinning + per-object lit tint (3x less CPU!)
                const u32 objLitCol = doShade
                                          ? PackRGBA(rig.ambR + rig.hemiUpR * 0.5f + rig.sunR * 0.42f + rig.ptR * 0.55f,
                                                     rig.ambG + rig.hemiUpG * 0.5f + rig.sunG * 0.42f + rig.ptG * 0.55f,
                                                     rig.ambB + rig.hemiUpB * 0.5f + rig.sunB * 0.42f + rig.ptB * 0.55f)
                                          : flatTintAbgr;
                const CBoneInstance* bones = ownerK->boneInstances.data();
                for (size_t i = 0; i < nV; ++i)
                {
                    const VitaSkinVert& sv = M->skinVerts[i];
                    const u32 b0 = (sv.b[0] < nB) ? sv.b[0] : 0u;
                    Fvector dstP;
                    bones[b0].mRenderTransform.transform_tiny(dstP, Fvector{sv.x, sv.y, sv.z});
                    s_SkinScratch[i] = VitaVert{dstP.x, dstP.y, dstP.z, sv.u, sv.v, objLitCol};
                }
            }
            else if (doSkin)
            {
                const CBoneInstance* bones = ownerK->boneInstances.data();
                for (size_t i = 0; i < nV; ++i)
                {
                    const VitaSkinVert& sv = M->skinVerts[i];
                    const Fvector srcP{sv.x, sv.y, sv.z};
                    const u32 b0 = (sv.b[0] < nB) ? sv.b[0] : 0u;
                    Fvector dstP;
                    if (sv.w[0] == 255)
                    {
                        bones[b0].mRenderTransform.transform_tiny(dstP, srcP);
                    }
                    else
                    {
                        constexpr float kInv255 = 1.f / 255.f;
                        dstP.set(0.f, 0.f, 0.f);
                        for (int k = 0; k < 4; ++k)
                        {
                            if (sv.w[k] == 0) continue;
                            const u32 bi = (sv.b[k] < nB) ? sv.b[k] : 0u;
                            Fvector tp;
                            bones[bi].mRenderTransform.transform_tiny(tp, srcP);
                            dstP.mad(tp, float(sv.w[k]) * kInv255);
                        }
                    }

                    u32 col = flatTintAbgr;
                    if (doShade)
                    {
                        const Fvector srcN{float(sv.nx) * kInv127, float(sv.ny) * kInv127, float(sv.nz) * kInv127};
                        Fvector dstN;
                        bones[b0].mRenderTransform.transform_dir(dstN, srcN);
                        const float ndl = std::max(0.f, dstN.x * rig.sunDirLocal.x + dstN.y * rig.sunDirLocal.y + dstN.z * rig.sunDirLocal.z);
                        const float hUp = std::clamp(dstN.y * 0.5f + 0.5f, 0.f, 1.f);
                        float lr = rig.ambR + rig.hemiUpR * hUp + rig.sunR * ndl;
                        float lg = rig.ambG + rig.hemiUpG * hUp + rig.sunG * ndl;
                        float lb = rig.ambB + rig.hemiUpB * hUp + rig.sunB * ndl;
                        if (rig.hasPt)
                        {
                            const float pdl = std::max(0.15f, dstN.x * rig.ptDirLocal.x + dstN.y * rig.ptDirLocal.y + dstN.z * rig.ptDirLocal.z);
                            lr += rig.ptR * pdl;
                            lg += rig.ptG * pdl;
                            lb += rig.ptB * pdl;
                        }
                        col = PackRGBA(lr, lg, lb);
                    }
                    s_SkinScratch[i] = VitaVert{dstP.x, dstP.y, dstP.z, sv.u, sv.v, col};
                }
            }
            else
            {
                for (size_t i = 0; i < nV; ++i)
                {
                    const VitaSkinVert& sv = M->skinVerts[i];
                    s_SkinScratch[i] = VitaVert{sv.x, sv.y, sv.z, sv.u, sv.v, flatTintAbgr};
                }
            }

            const GLuint texId = (V->texture && V->texture->GetGLId()) ? V->texture->GetGLId() : GetResourceManager().GetWhiteTexture();
            if (curTex != texId) { glBindTexture(GL_TEXTURE_2D, texId); curTex = texId; }
            if (curVbo != 0)     { glBindBuffer(GL_ARRAY_BUFFER, 0); curVbo = 0; }
            glVertexPointer(3, GL_FLOAT, sizeof(VitaVert), &s_SkinScratch[0].x);
            glTexCoordPointer(2, GL_FLOAT, sizeof(VitaVert), &s_SkinScratch[0].u);
            glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(VitaVert), &s_SkinScratch[0].abgr);
            if (M->ibo)
            {
                if (curIbo != M->ibo) { glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, M->ibo); curIbo = M->ibo; }
                glDrawElements(GL_TRIANGLES, (GLsizei)M->localIndices.size(), GL_UNSIGNED_SHORT, (const void*)0);
            }
            else
            {
                if (curIbo != 0) { glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0); curIbo = 0; }
                glDrawElements(GL_TRIANGLES, (GLsizei)M->localIndices.size(), GL_UNSIGNED_SHORT, M->localIndices.data());
            }
            ++m_LastDrawCalls;
            m_LastTris += (u32)(M->localIndices.size() / 3);
        }
        else if (M && !M->localVerts.empty() && !M->localIndices.empty())
        {
            EnsureMeshBlobGpu(M);
            const GLuint texId = (V->texture && V->texture->GetGLId()) ? V->texture->GetGLId() : GetResourceManager().GetWhiteTexture();
            if (curTex != texId) { glBindTexture(GL_TEXTURE_2D, texId); curTex = texId; }
            if (M->vbo)
            {
                if (curVbo != M->vbo) { glBindBuffer(GL_ARRAY_BUFFER, M->vbo); curVbo = M->vbo; }
                glVertexPointer(3, GL_FLOAT, sizeof(VitaVert), (const void*)offsetof(VitaVert, x));
                glTexCoordPointer(2, GL_FLOAT, sizeof(VitaVert), (const void*)offsetof(VitaVert, u));
                glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(VitaVert), (const void*)offsetof(VitaVert, abgr));
            }
            else
            {
                if (curVbo != 0) { glBindBuffer(GL_ARRAY_BUFFER, 0); curVbo = 0; }
                glVertexPointer(3, GL_FLOAT, sizeof(VitaVert), &M->localVerts[0].x);
                glTexCoordPointer(2, GL_FLOAT, sizeof(VitaVert), &M->localVerts[0].u);
                glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(VitaVert), &M->localVerts[0].abgr);
            }
            if (M->ibo)
            {
                if (curIbo != M->ibo) { glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, M->ibo); curIbo = M->ibo; }
                glDrawElements(GL_TRIANGLES, (GLsizei)M->localIndices.size(), GL_UNSIGNED_SHORT, (const void*)0);
            }
            else
            {
                if (curIbo != 0) { glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0); curIbo = 0; }
                glDrawElements(GL_TRIANGLES, (GLsizei)M->localIndices.size(), GL_UNSIGNED_SHORT, M->localIndices.data());
            }
            ++m_LastDrawCalls;
            m_LastTris += (u32)(M->localIndices.size() / 3);
        }
        for (size_t c = 0; c < V->children.size(); ++c)
        {
            if (ownerK && !ownerK->GetRFlag(u32(c)))
                continue;
            DrawLocalVisual(V->children[c], ownerK, rig, flatTintAbgr, fastSkin, curVbo, curIbo, curTex);
        }
    }

    void DrawSkybox(const CEnvDescriptorMixer* env)
    {
        if (!g_vita_skybox || !env || !g_pGamePersistent)
            return;
        CEnvironment& E = g_pGamePersistent->Environment();
        const char* skyName = (E.Current[0] && E.Current[0]->sky_texture_name.size())
                                  ? E.Current[0]->sky_texture_name.c_str()
                                  : ((E.Current[1] && E.Current[1]->sky_texture_name.size()) ? E.Current[1]->sky_texture_name.c_str() : nullptr);
        if (!skyName || !skyName[0])
            return;
        CVitaSkyCube* cube = GetResourceManager().GetOrLoadSkyCube(skyName);
        if (!cube || !cube->valid)
            return;

        // Skybox color tint from live weather (lifted gently to match R1/R2 sky exposure)
        const u32 skyCol = PackRGBA(
            std::clamp(env->sky_color.x * 1.45f, 0.12f, 1.0f),
            std::clamp(env->sky_color.y * 1.45f, 0.12f, 1.0f),
            std::clamp(env->sky_color.z * 1.45f, 0.14f, 1.0f));

        // Camera-centered view matrix with weather sky rotation around Y
        Fmatrix skyView = Device.mView;
        skyView.c.set(0.f, 0.f, 0.f);
        Fmatrix skyRot;
        skyRot.rotateY(env->sky_rotation);
        Fmatrix skyMV;
        skyMV.mul_43(skyView, skyRot);

        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glDisable(GL_CULL_FACE);
        glDisable(GL_ALPHA_TEST);
        glDisable(GL_FOG);
        glDisable(GL_BLEND);

        glMatrixMode(GL_MODELVIEW);
        glLoadMatrixf(&skyMV.m[0][0]);

        constexpr float S = 20.0f;
        // 6 cube faces matching DirectX/DDS cubemap face order (+X, -X, +Y, -Y, +Z, -Z)
        const VitaVert faces[6][4] = {
            // 0: +X (right)
            {{ S,  S,  S, 0.f, 0.f, skyCol}, { S,  S, -S, 1.f, 0.f, skyCol}, { S, -S, -S, 1.f, 1.f, skyCol}, { S, -S,  S, 0.f, 1.f, skyCol}},
            // 1: -X (left)
            {{-S,  S, -S, 0.f, 0.f, skyCol}, {-S,  S,  S, 1.f, 0.f, skyCol}, {-S, -S,  S, 1.f, 1.f, skyCol}, {-S, -S, -S, 0.f, 1.f, skyCol}},
            // 2: +Y (top)
            {{-S,  S, -S, 0.f, 0.f, skyCol}, { S,  S, -S, 1.f, 0.f, skyCol}, { S,  S,  S, 1.f, 1.f, skyCol}, {-S,  S,  S, 0.f, 1.f, skyCol}},
            // 3: -Y (bottom)
            {{-S, -S,  S, 0.f, 0.f, skyCol}, { S, -S,  S, 1.f, 0.f, skyCol}, { S, -S, -S, 1.f, 1.f, skyCol}, {-S, -S, -S, 0.f, 1.f, skyCol}},
            // 4: +Z (front)
            {{-S,  S,  S, 0.f, 0.f, skyCol}, { S,  S,  S, 1.f, 0.f, skyCol}, { S, -S,  S, 1.f, 1.f, skyCol}, {-S, -S,  S, 0.f, 1.f, skyCol}},
            // 5: -Z (back)
            {{ S,  S, -S, 0.f, 0.f, skyCol}, {-S,  S, -S, 1.f, 0.f, skyCol}, {-S, -S, -S, 1.f, 1.f, skyCol}, { S, -S, -S, 0.f, 1.f, skyCol}},
        };
        static const u16 quadIdx[6] = {0, 1, 2, 0, 2, 3};

        for (int f = 0; f < 6; ++f)
        {
            if (!cube->faces[f]) continue;
            glBindTexture(GL_TEXTURE_2D, cube->faces[f]);
            glVertexPointer(3, GL_FLOAT, sizeof(VitaVert), &faces[f][0].x);
            glTexCoordPointer(2, GL_FLOAT, sizeof(VitaVert), &faces[f][0].u);
            glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(VitaVert), &faces[f][0].abgr);
            glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, quadIdx);
            ++m_LastDrawCalls;
            m_LastTris += 2;
        }

        // Restore world render states
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
        glEnable(GL_CULL_FACE);
        glEnable(GL_ALPHA_TEST);
        glEnable(GL_FOG);
        glLoadMatrixf(&Device.mView.m[0][0]);
    }

    int DetectCameraSector(const Fvector& camPos) const
    {
        if (m_Sectors.empty())
            return -1;
        int bestIndoor = -1;
        float bestVol = FLT_MAX;
        for (size_t s = 0; s < m_Sectors.size(); ++s)
        {
            if (int(s) == m_OutdoorSector) continue;
            const VitaSector& S = m_Sectors[s];
            if (S.leafVisuals.empty() || !S.bbox.is_valid()) continue;
            // Tight inward-inset AABB test so outdoor cameras walking next to houses or over underground
            // Rookie Village cellars NEVER get hijacked by an indoor sector and lose outdoor terrain!
            if (camPos.x >= S.bbox.min.x + 0.08f && camPos.x <= S.bbox.max.x - 0.08f &&
                camPos.y >= S.bbox.min.y + 0.05f && camPos.y <= S.bbox.max.y - 0.18f &&
                camPos.z >= S.bbox.min.z + 0.08f && camPos.z <= S.bbox.max.z - 0.08f)
            {
                if (S.volume < bestVol)
                {
                    bestVol = S.volume;
                    bestIndoor = int(s);
                }
            }
        }
        if (bestIndoor >= 0)
            return bestIndoor;
        return (m_OutdoorSector >= 0) ? m_OutdoorSector : 0;
    }

    static Fmatrix MakeGLProj(const Fmatrix& d3dProj)
    {
        Fmatrix projGL = d3dProj;
        projGL._13 = projGL._13 * 2.0f - projGL._14;
        projGL._23 = projGL._23 * 2.0f - projGL._24;
        projGL._33 = projGL._33 * 2.0f - projGL._34;
        projGL._43 = projGL._43 * 2.0f - projGL._44;
        return projGL;
    }

    void Render() override
    {
        if (!EnsureInitialized())
            return;
        GetResourceManager().FlushPendingUploads();
        FlushDeferredDynBuffers();

        const u32 w = Device.dwWidth ? Device.dwWidth : 960;
        const u32 h = Device.dwHeight ? Device.dwHeight : 544;

        // Pull live weather sky/fog/sun/hemi lighting from X-Ray Environment!
        // (Begin() already cleared color+depth to fog color — avoid a duplicate tile-GPU glClear!)
        GLfloat fogColor[4] = {0.38f, 0.43f, 0.48f, 1.0f};
        Fvector worldSunDir{0.35f, 0.85f, 0.35f};
        Fvector sunCol{0.65f, 0.60f, 0.52f};
        Fvector ambCol{0.25f, 0.26f, 0.28f};
        Fvector hemiCol{0.55f, 0.58f, 0.62f};
        u32 dynTintAbgr = 0xFFE8E8E8u;
        const CEnvDescriptorMixer* env = (g_pGameLevel && g_pGamePersistent) ? g_pGamePersistent->Environment().CurrentEnv : nullptr;
        if (env)
        {
            fogColor[0] = std::clamp(env->fog_color.x, 0.04f, 0.92f);
            fogColor[1] = std::clamp(env->fog_color.y, 0.04f, 0.92f);
            fogColor[2] = std::clamp(env->fog_color.z, 0.05f, 0.95f);

            worldSunDir.set(-env->sun_dir.x, -env->sun_dir.y, -env->sun_dir.z);
            if (worldSunDir.square_magnitude() > 1e-4f)
                worldSunDir.normalize();
            sunCol.set(env->sun_color.x, env->sun_color.y, env->sun_color.z);
            ambCol.set(env->ambient.x, env->ambient.y, env->ambient.z);
            hemiCol.set(env->hemi_color.x, env->hemi_color.y, env->hemi_color.z);

            const float r = std::clamp(hemiCol.x * 0.72f + ambCol.x * 0.55f + 0.35f, 0.48f, 1.0f);
            const float g = std::clamp(hemiCol.y * 0.72f + ambCol.y * 0.55f + 0.35f, 0.48f, 1.0f);
            const float b = std::clamp(hemiCol.z * 0.72f + ambCol.z * 0.55f + 0.35f, 0.48f, 1.0f);
            dynTintAbgr = PackRGBA(r, g, b);
        }

        glViewport(0, 0, (GLsizei)w, (GLsizei)h);
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
        glEnable(GL_CULL_FACE);
        glFrontFace(GL_CW); // X-Ray uses left-handed CW front faces
        glCullFace(GL_BACK);
        glActiveTexture(GL_TEXTURE0);
        glClientActiveTexture(GL_TEXTURE0);
        glEnable(GL_TEXTURE_2D);
        glEnable(GL_ALPHA_TEST);
        glAlphaFunc(GL_GREATER, 0.50f);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);

        const Fmatrix projGL = MakeGLProj(Device.mProject);
        glMatrixMode(GL_PROJECTION);
        glLoadMatrixf(&projGL.m[0][0]);
        glMatrixMode(GL_MODELVIEW);
        glLoadMatrixf(&Device.mView.m[0][0]);

        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        glEnableClientState(GL_COLOR_ARRAY);

        m_LastDrawCalls = 0;
        m_LastTris = 0;
        ++m_DrawFrameTag;
        m_TreeQueue.clear();
        m_TransQueue.clear();

        // 0. Real X-Ray Weather Skybox Pass (skip indoors when outdoor sector is not visible!)
        if (env && m_OutdoorVisible && !m_StaticDrawList.empty())
            DrawSkybox(env);

        // Hardware linear fog blends distant terrain cleanly into the weather sky horizon
        glEnable(GL_FOG);
        glFogi(GL_FOG_MODE, GL_LINEAR);
        glFogf(GL_FOG_START, g_vita_fog_start);
        glFogf(GL_FOG_END, g_vita_fog_end);
        glFogfv(GL_FOG_COLOR, fogColor);

        // 1. Static Level Geometry Pass (Sector/Portal + Hardware GL_TEXTURE1 Lightmaps & Terrain Micro-Detail!)
        const Fvector& camPos = Device.vCameraPosition;
        CVitaTexture* terrainDetailTex = GetResourceManager().GetTerrainDetailTexture();
        const GLuint terrainDetailId = terrainDetailTex ? terrainDetailTex->GetGLId() : 0u;
        int boundVb = -1;
        u32 boundVBase = u32(-1);
        int boundIb = -1;
        GLuint boundTex = 0;
        GLuint boundLmap = 0;
        bool lmapUnitEnabled = false;
        bool lmapIsDetail = false;

        auto setLmapState = [&](GLuint tex1Id, bool detailTiled) {
            if (tex1Id != 0)
            {
                if (!lmapUnitEnabled)
                {
                    glActiveTexture(GL_TEXTURE1);
                    glEnable(GL_TEXTURE_2D);
                    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
                    glClientActiveTexture(GL_TEXTURE1);
                    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
                    lmapUnitEnabled = true;
                    boundVBase = u32(-1); // force texcoord1 pointer refresh
                }
                if (lmapIsDetail != detailTiled)
                {
                    glActiveTexture(GL_TEXTURE1);
                    glMatrixMode(GL_TEXTURE);
                    glLoadIdentity();
                    if (detailTiled)
                        glScalef(160.f, 160.f, 1.f);
                    glMatrixMode(GL_MODELVIEW);
                    lmapIsDetail = detailTiled;
                    boundVBase = u32(-1); // switch texcoord1 between UV0 (detail) and UV1 (lightmap)
                }
                if (boundLmap != tex1Id)
                {
                    glActiveTexture(GL_TEXTURE1);
                    glBindTexture(GL_TEXTURE_2D, tex1Id);
                    boundLmap = tex1Id;
                }
                glActiveTexture(GL_TEXTURE0);
                glClientActiveTexture(GL_TEXTURE0);
            }
            else if (lmapUnitEnabled)
            {
                glActiveTexture(GL_TEXTURE1);
                if (lmapIsDetail)
                {
                    glMatrixMode(GL_TEXTURE);
                    glLoadIdentity();
                    glMatrixMode(GL_MODELVIEW);
                    lmapIsDetail = false;
                }
                glDisable(GL_TEXTURE_2D);
                glClientActiveTexture(GL_TEXTURE1);
                glDisableClientState(GL_TEXTURE_COORD_ARRAY);
                glActiveTexture(GL_TEXTURE0);
                glClientActiveTexture(GL_TEXTURE0);
                lmapUnitEnabled = false;
                boundLmap = 0;
            }
        };

        auto drawStaticList = [&](const xr_vector<CVitaVisual*>& list) {
            for (CVitaVisual* V : list)
            {
                if (!V || V->lastDrawFrame == m_DrawFrameTag)
                    continue;
                V->lastDrawFrame = m_DrawFrameTag;

                const float distSq = camPos.distance_to_sqr(V->vis.sphere.P);
                const float cullR = g_vita_draw_dist + V->vis.sphere.R;
                if (distSq > cullR * cullR)
                    continue;
                u32 mask = ViewBase.getMask();
                if (ViewBase.testAABB(V->vis.box.data(), mask) == fcvNone)
                    continue;

                if (V->levelVbIdx < 0 || V->levelVbIdx >= (int)m_LevelVBs.size()) continue;
                if (V->levelIbIdx < 0 || V->levelIbIdx >= (int)m_LevelIBs.size()) continue;
                const GLuint vbo = m_LevelVBs[V->levelVbIdx].vbo;
                const GLuint ibo = m_LevelIBs[V->levelIbIdx].ibo;
                if (!vbo || !ibo) continue;

                // Defer trees (per-instance OGF_TREEDEF2 xform) & transparent/water surfaces to their dedicated passes!
                if (V->hasTreeXform)
                {
                    if (g_vita_trees)
                        m_TreeQueue.push_back(V);
                    continue;
                }
                if (V->alphaBlend || V->additive || V->water)
                {
                    m_TransQueue.push_back(V);
                    continue;
                }

                const GLuint lmapId = (g_vita_lightmaps && m_LevelVBs[V->levelVbIdx].hasLmapUV && V->lightmap && V->lightmap->GetGLId())
                                          ? V->lightmap->GetGLId()
                                          : 0u;
                const bool useTerrainDetail = (lmapId == 0u) && V->isTerrain && (terrainDetailId != 0u);
                setLmapState(useTerrainDetail ? terrainDetailId : lmapId, useTerrainDetail);

                if (boundVb != V->levelVbIdx || boundVBase != V->vBase)
                {
                    if (boundVb != V->levelVbIdx)
                    {
                        glBindBuffer(GL_ARRAY_BUFFER, vbo);
                        boundVb = V->levelVbIdx;
                    }
                    if (m_LevelVBs[V->levelVbIdx].hasLmapUV)
                    {
                        const uintptr_t baseOff = uintptr_t(V->vBase) * sizeof(VitaLevelVert);
                        glVertexPointer(3, GL_FLOAT, sizeof(VitaLevelVert), (const void*)(baseOff + offsetof(VitaLevelVert, x)));
                        glClientActiveTexture(GL_TEXTURE0);
                        glTexCoordPointer(2, GL_FLOAT, sizeof(VitaLevelVert), (const void*)(baseOff + offsetof(VitaLevelVert, u)));
                        if (lmapUnitEnabled)
                        {
                            glClientActiveTexture(GL_TEXTURE1);
                            const size_t uv1Off = lmapIsDetail ? offsetof(VitaLevelVert, u) : offsetof(VitaLevelVert, lu);
                            glTexCoordPointer(2, GL_FLOAT, sizeof(VitaLevelVert), (const void*)(baseOff + uv1Off));
                            glClientActiveTexture(GL_TEXTURE0);
                        }
                        glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(VitaLevelVert), (const void*)(baseOff + offsetof(VitaLevelVert, abgr)));
                    }
                    else
                    {
                        const uintptr_t baseOff = uintptr_t(V->vBase) * sizeof(VitaVert);
                        glVertexPointer(3, GL_FLOAT, sizeof(VitaVert), (const void*)(baseOff + offsetof(VitaVert, x)));
                        glClientActiveTexture(GL_TEXTURE0);
                        glTexCoordPointer(2, GL_FLOAT, sizeof(VitaVert), (const void*)(baseOff + offsetof(VitaVert, u)));
                        if (lmapUnitEnabled)
                        {
                            glClientActiveTexture(GL_TEXTURE1);
                            glTexCoordPointer(2, GL_FLOAT, sizeof(VitaVert), (const void*)(baseOff + offsetof(VitaVert, u)));
                            glClientActiveTexture(GL_TEXTURE0);
                        }
                        glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(VitaVert), (const void*)(baseOff + offsetof(VitaVert, abgr)));
                    }
                    boundVBase = V->vBase;
                }
                if (boundIb != V->levelIbIdx)
                {
                    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
                    boundIb = V->levelIbIdx;
                }

                const GLuint texId = (V->texture && V->texture->GetGLId()) ? V->texture->GetGLId() : GetResourceManager().GetWhiteTexture();
                if (boundTex != texId)
                {
                    glActiveTexture(GL_TEXTURE0);
                    glBindTexture(GL_TEXTURE_2D, texId);
                    boundTex = texId;
                }

                u32 drawIBase = V->iBase;
                u32 drawICount = V->iCount;
                if (distSq > (65.f * 65.f) && V->iCountLod2 > 0)
                {
                    drawIBase = V->iBaseLod2;
                    drawICount = V->iCountLod2;
                }
                else if (distSq > (35.f * 35.f) && V->iCountLod1 > 0)
                {
                    drawIBase = V->iBaseLod1;
                    drawICount = V->iCountLod1;
                }

                glDrawElements(GL_TRIANGLES, (GLsizei)drawICount, GL_UNSIGNED_SHORT, (const void*)(uintptr_t)(drawIBase * sizeof(u16)));
                ++m_LastDrawCalls;
                m_LastTris += drawICount / 3;
            }
        };

        m_LastVisSectors = 0;
        const int startSec = m_StartSector;
        if (g_vita_portals && !m_Sectors.empty() && !m_VisSectors.empty())
        {
            for (int secIdx : m_VisSectors)
            {
                ++m_LastVisSectors;
                drawStaticList(m_Sectors[secIdx].leafVisuals);
            }
        }
        else
        {
            drawStaticList(m_StaticDrawList);
        }

        // Cleanly disable GL_TEXTURE1 lightmap/detail unit before Trees, Dynamic Models & UI!
        setLmapState(0u, false);

        // 1b. Level Trees & Foliage Pass (per-instance OGF_TREEDEF2 world transforms!)
        if (!m_TreeQueue.empty())
        {
            glDisable(GL_CULL_FACE); // Two-sided foliage branches/leaves
            glAlphaFunc(GL_GREATER, 0.40f);
            for (CVitaVisual* V : m_TreeQueue)
            {
                const GLuint vbo = m_LevelVBs[V->levelVbIdx].vbo;
                const GLuint ibo = m_LevelIBs[V->levelIbIdx].ibo;
                if (boundVb != V->levelVbIdx || boundVBase != V->vBase)
                {
                    if (boundVb != V->levelVbIdx)
                    {
                        glBindBuffer(GL_ARRAY_BUFFER, vbo);
                        boundVb = V->levelVbIdx;
                    }
                    if (m_LevelVBs[V->levelVbIdx].hasLmapUV)
                    {
                        const uintptr_t baseOff = uintptr_t(V->vBase) * sizeof(VitaLevelVert);
                        glVertexPointer(3, GL_FLOAT, sizeof(VitaLevelVert), (const void*)(baseOff + offsetof(VitaLevelVert, x)));
                        glTexCoordPointer(2, GL_FLOAT, sizeof(VitaLevelVert), (const void*)(baseOff + offsetof(VitaLevelVert, u)));
                        glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(VitaLevelVert), (const void*)(baseOff + offsetof(VitaLevelVert, abgr)));
                    }
                    else
                    {
                        const uintptr_t baseOff = uintptr_t(V->vBase) * sizeof(VitaVert);
                        glVertexPointer(3, GL_FLOAT, sizeof(VitaVert), (const void*)(baseOff + offsetof(VitaVert, x)));
                        glTexCoordPointer(2, GL_FLOAT, sizeof(VitaVert), (const void*)(baseOff + offsetof(VitaVert, u)));
                        glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(VitaVert), (const void*)(baseOff + offsetof(VitaVert, abgr)));
                    }
                    boundVBase = V->vBase;
                }
                if (boundIb != V->levelIbIdx)
                {
                    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
                    boundIb = V->levelIbIdx;
                }
                const GLuint texId = (V->texture && V->texture->GetGLId()) ? V->texture->GetGLId() : GetResourceManager().GetWhiteTexture();
                if (boundTex != texId)
                {
                    glBindTexture(GL_TEXTURE_2D, texId);
                    boundTex = texId;
                }
                Fmatrix mv;
                mv.mul_43(Device.mView, V->treeXform);
                glLoadMatrixf(&mv.m[0][0]);
                glDrawElements(GL_TRIANGLES, (GLsizei)V->iCount, GL_UNSIGNED_SHORT, (const void*)(uintptr_t)(V->iBase * sizeof(u16)));
                ++m_LastDrawCalls;
                m_LastTris += V->iCount / 3;
            }
            glLoadMatrixf(&Device.mView.m[0][0]);
            glEnable(GL_CULL_FACE);
            glAlphaFunc(GL_GREATER, 0.45f);
        }

        // 1c. Snapshot active dynamic lights (campfires, bunker lamps, player flashlight) for character/HUD lighting
        static xr_vector<ActiveLight> s_ActiveLights;
        s_ActiveLights.clear();
        if (g_vita_dyn_lights)
        {
            std::lock_guard<std::mutex> lk(s_VitaLightsMx);
            const float maxLightDistSq = (g_vita_draw_dist + 25.f) * (g_vita_draw_dist + 25.f);
            for (const CVitaLight* L : s_VitaLights)
            {
                if (!L || !L->m_Active || L->m_Range < 0.25f) continue;
                const float lum = L->m_Color.r + L->m_Color.g + L->m_Color.b;
                if (lum < 0.05f) continue;
                if (camPos.distance_to_sqr(L->m_Pos) > maxLightDistSq) continue;
                s_ActiveLights.push_back(ActiveLight{L->m_Pos, 1.f / (L->m_Range * L->m_Range), L->m_Color.r, L->m_Color.g, L->m_Color.b});
                if (s_ActiveLights.size() >= 32) break;
            }
        }

        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

        // 2. World Dynamic Models Pass (animated NPCs, Sidorovich, campfire stalkers, mutants, props, doors)
        const bool isOutdoor = (startSec == m_OutdoorSector || startSec < 0);
        const u32 dynCount = (u32)m_DynQueue.size();
        GLuint curDynVbo = 0, curDynIbo = 0, curDynTex = 0;
        for (const auto& item : m_DynQueue)
        {
            if (!item.visual) continue;
            const float dSq = camPos.distance_to_sqr(item.xform.c);
            const bool fastSkin = (dSq > (22.f * 22.f));
            CVitaKinematics* K = static_cast<CVitaKinematics*>(item.visual->dcast_PKinematics());
            if (K && g_vita_skinning)
            {
                // Distant NPCs (>45m): update skeletal animation at half rate (saves ~50% bone math on 444 MHz CPU)
                const bool farThrottle = (dSq > (45.f * 45.f)) && K->m_BonesCalculated &&
                                         (((m_DrawFrameTag + u32(uintptr_t(K) >> 4)) & 1u) != 0);
                if (!farThrottle)
                    K->CalculateBones(FALSE);
            }
            DynLightRig rig;
            BuildDynLightRig(rig, item.xform, false, isOutdoor, worldSunDir, sunCol, ambCol, hemiCol, s_ActiveLights);
            Fmatrix mv;
            mv.mul_43(Device.mView, item.xform);
            glLoadMatrixf(&mv.m[0][0]);
            DrawLocalVisual(item.visual, K, rig, dynTintAbgr, fastSkin, curDynVbo, curDynIbo, curDynTex);
        }
        if (curDynVbo != 0) { glBindBuffer(GL_ARRAY_BUFFER, 0); curDynVbo = 0; }
        if (curDynIbo != 0) { glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0); curDynIbo = 0; }
        m_DynQueue.clear();

        // 2b. Transparent / Water / Glass / Glow Pass (blended after opaque + dynamics!)
        if (!m_TransQueue.empty())
        {
            glEnable(GL_BLEND);
            glDepthMask(GL_FALSE);
            glDisable(GL_ALPHA_TEST);
            glDisable(GL_CULL_FACE);
            glLoadMatrixf(&Device.mView.m[0][0]);
            boundVb = -1;
            boundVBase = u32(-1);
            boundIb = -1;
            boundTex = 0;
            for (CVitaVisual* V : m_TransQueue)
            {
                const GLuint vbo = m_LevelVBs[V->levelVbIdx].vbo;
                const GLuint ibo = m_LevelIBs[V->levelIbIdx].ibo;
                if (boundVb != V->levelVbIdx || boundVBase != V->vBase)
                {
                    if (boundVb != V->levelVbIdx)
                    {
                        glBindBuffer(GL_ARRAY_BUFFER, vbo);
                        boundVb = V->levelVbIdx;
                    }
                    if (m_LevelVBs[V->levelVbIdx].hasLmapUV)
                    {
                        const uintptr_t baseOff = uintptr_t(V->vBase) * sizeof(VitaLevelVert);
                        glVertexPointer(3, GL_FLOAT, sizeof(VitaLevelVert), (const void*)(baseOff + offsetof(VitaLevelVert, x)));
                        glTexCoordPointer(2, GL_FLOAT, sizeof(VitaLevelVert), (const void*)(baseOff + offsetof(VitaLevelVert, u)));
                        glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(VitaLevelVert), (const void*)(baseOff + offsetof(VitaLevelVert, abgr)));
                    }
                    else
                    {
                        const uintptr_t baseOff = uintptr_t(V->vBase) * sizeof(VitaVert);
                        glVertexPointer(3, GL_FLOAT, sizeof(VitaVert), (const void*)(baseOff + offsetof(VitaVert, x)));
                        glTexCoordPointer(2, GL_FLOAT, sizeof(VitaVert), (const void*)(baseOff + offsetof(VitaVert, u)));
                        glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(VitaVert), (const void*)(baseOff + offsetof(VitaVert, abgr)));
                    }
                    boundVBase = V->vBase;
                }
                if (boundIb != V->levelIbIdx)
                {
                    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
                    boundIb = V->levelIbIdx;
                }
                const GLuint texId = (V->texture && V->texture->GetGLId()) ? V->texture->GetGLId() : GetResourceManager().GetWhiteTexture();
                if (boundTex != texId)
                {
                    glBindTexture(GL_TEXTURE_2D, texId);
                    boundTex = texId;
                }
                if (V->additive)
                    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
                else
                    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                glDrawElements(GL_TRIANGLES, (GLsizei)V->iCount, GL_UNSIGNED_SHORT, (const void*)(uintptr_t)(V->iBase * sizeof(u16)));
                ++m_LastDrawCalls;
                m_LastTris += V->iCount / 3;
            }
            glBindBuffer(GL_ARRAY_BUFFER, 0);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
            glDisable(GL_BLEND);
            glDepthMask(GL_TRUE);
            glEnable(GL_CULL_FACE);
            glEnable(GL_ALPHA_TEST);
        }

        // 3. First-Person HUD Hands & Active Weapon Pass (dedicated HUD FOV + near depth + live lighting!)
        const u32 hudCount = (u32)m_HudQueue.size();
        if (hudCount > 0)
        {
            glDisable(GL_FOG);
            glClear(GL_DEPTH_BUFFER_BIT);
            glDepthRange(0.0, 0.05);
            const Fmatrix hudProjGL = MakeGLProj(Device.mProject_hud);
            glMatrixMode(GL_PROJECTION);
            glLoadMatrixf(&hudProjGL.m[0][0]);
            glMatrixMode(GL_MODELVIEW);
            curDynVbo = 0; curDynIbo = 0; curDynTex = 0;
            for (const auto& item : m_HudQueue)
            {
                if (!item.visual) continue;
                CVitaKinematics* K = static_cast<CVitaKinematics*>(item.visual->dcast_PKinematics());
                if (K && g_vita_skinning)
                    K->CalculateBones(FALSE);
                DynLightRig rig;
                BuildDynLightRig(rig, item.xform, true, isOutdoor, worldSunDir, sunCol, ambCol, hemiCol, s_ActiveLights);
                Fmatrix mv;
                mv.mul_43(Device.mView_hud, item.xform);
                glLoadMatrixf(&mv.m[0][0]);
                DrawLocalVisual(item.visual, K, rig, 0xFFF0F0F0u, false, curDynVbo, curDynIbo, curDynTex);
            }
            if (curDynVbo != 0) glBindBuffer(GL_ARRAY_BUFFER, 0);
            if (curDynIbo != 0) glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
            glDepthRange(0.0, 1.0);
        }
        m_HudQueue.clear();

        glDisableClientState(GL_COLOR_ARRAY);
        glDisableClientState(GL_TEXTURE_COORD_ARRAY);
        glDisableClientState(GL_VERTEX_ARRAY);
        glDisable(GL_FOG);
        glDisable(GL_ALPHA_TEST);
        glFrontFace(GL_CCW);
        glDisable(GL_CULL_FACE);

        if (!m_StaticDrawList.empty())
        {
            static u32 s_worldFrames = 0;
            ++s_worldFrames;
            if (s_worldFrames == 1 || s_worldFrames == 30 || s_worldFrames == 120 || s_worldFrames == 600 || s_worldFrames == 1500)
            {
                const struct mallinfo mi = mallinfo();
                const unsigned usedMB = (unsigned)(size_t(mi.uordblks) >> 20);
                const unsigned freeMB = (_newlib_heap_size_user > size_t(mi.uordblks)) ? (unsigned)((_newlib_heap_size_user - size_t(mi.uordblks)) >> 20) : 0u;
                fprintf(stderr, "[ogsr/vita] WORLD 3D frame #%u: sec=%u/%u dyn=%u hud=%u DC=%u TRI=%u meshHits=%u heap=%uM/%uM(free=%uM) cam=(%.1f,%.1f,%.1f) glErr=0x%X\n",
                        s_worldFrames, m_LastVisSectors, (u32)m_Sectors.size(), dynCount, hudCount, m_LastDrawCalls, m_LastTris, m_MeshCacheHits,
                        usedMB, (unsigned)(_newlib_heap_size_user >> 20), freeMB,
                        camPos.x, camPos.y, camPos.z, (unsigned)glGetError());
                fflush(stderr);
            }
        }
    }

    void AfterWorldRender() override {}
    void AfterUIRender() override {}
    void Screenshot(ScreenshotMode, LPCSTR) override {}
    void ScreenshotImpl(ScreenshotMode, LPCSTR) override {}

    void rmNear(CBackend&) override { glDepthRange(0.0, 0.02); }
    void rmFar(CBackend&) override  { glDepthRange(0.99999, 1.0); }
    void rmNormal(CBackend&) override { glDepthRange(0.0, 1.0); }

    u32 memory_usage() override
    {
        u32 bytes = 0, cnt = 0;
        GetResourceManager().GetMemoryUsage(bytes, cnt);
        return bytes;
    }

    u32 GetCacheStatPolys() override { return m_LastTris; }

    void Begin() override
    {
        if (!EnsureInitialized())
            return;
        GetResourceManager().FlushPendingUploads();
        FlushDeferredDynBuffers();
        m_InFrame = true;
        const CEnvDescriptorMixer* env = (g_pGameLevel && g_pGamePersistent) ? g_pGamePersistent->Environment().CurrentEnv : nullptr;
        if (env)
        {
            glClearColor(std::clamp(env->fog_color.x, 0.04f, 0.92f),
                         std::clamp(env->fog_color.y, 0.04f, 0.92f),
                         std::clamp(env->fog_color.z, 0.05f, 0.95f), 1.0f);
        }
        else
        {
            glClearColor(0.05f, 0.06f, 0.07f, 1.0f);
        }
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    }

    void Clear() override
    {
        if (!EnsureInitialized())
            return;
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    }

    void End() override
    {
        if (!m_InFrame || !IsInitialized())
            return;

        if (g_vita_fps_overlay)
        {
            static u32 s_LastTick = 0;
            static u32 s_Frames = 0;
            static float s_Fps = 0.f;
            static unsigned s_FreeHeapMB = 0;
            static unsigned s_TexMB = 0;
            ++s_Frames;
            const u32 now = (u32)(xr_nx_ticks() / 1000ull);
            if (now - s_LastTick >= 500 || s_LastTick == 0)
            {
                if (s_LastTick != 0)
                    s_Fps = float(s_Frames) * 1000.f / float(std::max(1u, now - s_LastTick));
                s_Frames = 0;
                s_LastTick = now;
                // Only walk newlib's heap via mallinfo() twice per second instead of every frame!
                const struct mallinfo mi = mallinfo();
                s_FreeHeapMB = (_newlib_heap_size_user > size_t(mi.uordblks)) ? (unsigned)((_newlib_heap_size_user - size_t(mi.uordblks)) >> 20) : 0u;
                u32 texBytes = 0, texCnt = 0;
                GetResourceManager().GetMemoryUsage(texBytes, texCnt);
                s_TexMB = (unsigned)(texBytes >> 20);
            }
            char hud[128];
            snprintf(hud, sizeof(hud), "VITA FPS:%.0f DC:%u TRI:%uK FREE:%uM TEX:%uM",
                     s_Fps, m_LastDrawCalls, m_LastTris / 1000u,
                     s_FreeHeapMB, s_TexMB);
            DrawOverlayText(8.f, 8.f, 1.5f, 0xFF66FFAAu, hud);
        }

        vglSwapBuffers(GL_FALSE);
        static u32 s_SwapCount = 0;
        if (++s_SwapCount == 1 || s_SwapCount == 30)
        {
            u32 tBytes = 0, tCnt = 0;
            GetResourceManager().GetMemoryUsage(tBytes, tCnt);
            fprintf(stderr, "[ogsr/vita] swap #%u ok (textures=%u, %u KB, glErr=0x%x)\n",
                    s_SwapCount, tCnt, tBytes >> 10, (unsigned)glGetError());
        }
        m_InFrame = false;
    }

    void ClearTarget() override
    {
        if (!EnsureInitialized())
            return;
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    }

    void SetCacheXform(Fmatrix& mView, Fmatrix& mProject) override { m_View = mView; m_Proj = mProject; }
    void SetCacheXformOld(Fmatrix&, Fmatrix&) override {}
    CBackend& get_imm_command_list() override { return g_VitaImmCmdList; }
    void OnCameraUpdated(bool) override {}
};

static CRenderVitaGL g_VitaRender;

// ============================================================================
// CVitaRenderDeviceRender (IRenderDeviceRender)
// ============================================================================
class CVitaRenderDeviceRender final : public IRenderDeviceRender
{
public:
    void Copy(IRenderDeviceRender&) override {}
    void OnDeviceDestroy(BOOL) override {}
    void Destroy() override { Shutdown(); }

    void Create(HWND, u32& dwWidth, u32& dwHeight, float& fWidth_2, float& fHeight_2) override
    {
        EnsureInitialized();
        if (!g_pMotionsContainer)
            g_pMotionsContainer = xr_new<motions_container>();
        g_VitaRender.RegisterConsoleCommands();
        dwWidth = 960;
        dwHeight = 544;
        fWidth_2 = 480.f;
        fHeight_2 = 272.f;
    }

    void Reset(HWND hWnd, u32& dwWidth, u32& dwHeight, float& fWidth_2, float& fHeight_2) override
    {
        Create(hWnd, dwWidth, dwHeight, fWidth_2, fHeight_2);
    }

    void SetupStates() override {}
    void OnDeviceCreate() override { EnsureInitialized(); }
    void DeferredLoad(BOOL) override {}
    void ResourcesDeferredUpload() override {}
    void ResourcesGetMemoryUsage(u32& m_base, u32& c_base, u32& m_lmaps, u32& c_lmaps) override
    {
        VitaGL::GetResourceManager().GetMemoryUsage(m_base, c_base);
        m_lmaps = 0;
        c_lmaps = 0;
    }
    void ResourcesDumpMemoryUsage() override {}
    void ResourcesPrefetchCreateTexture(LPCSTR) override {}
    DeviceState GetDeviceState() override { return dsOK; }
    void OnAssetsChanged() override {}
    IResourceManager* GetResourceManager() const override { return &VitaGL::GetResourceManager(); }
};

IRenderDeviceRender* CreateVitaDeviceRender() { return xr_new<CVitaRenderDeviceRender>(); }
void                 DestroyVitaDeviceRender(IRenderDeviceRender* p) { xr_delete(p); }

} // namespace VitaGL

// luabind global allocator hook (mirrors xrRenderVulkan/vk_engine_stubs.cpp; without this
// luabind::allocator stays nullptr and crashes in class_exporter<Fvector>::script_register).
namespace luabind
{
typedef void* memory_allocation_function_parameter;
typedef void*(__cdecl* memory_allocation_function_pointer)(memory_allocation_function_parameter, void const*, size_t);
extern memory_allocation_function_pointer allocator;
extern memory_allocation_function_parameter allocator_parameter;
} // namespace luabind

static void* __cdecl vita_luabind_allocator(luabind::memory_allocation_function_parameter,
                                            const void* pointer, size_t const size)
{
    if (!size)
    {
        void* p = const_cast<void*>(pointer);
        xr_free(p);
        return nullptr;
    }
    if (!pointer)
        return Memory.mem_alloc(size);
    return Memory.mem_realloc(const_cast<void*>(pointer), size);
}

namespace
{
struct VitaLuabindAllocatorInstaller
{
    VitaLuabindAllocatorInstaller()
    {
        luabind::allocator = &vita_luabind_allocator;
        luabind::allocator_parameter = nullptr;
    }
};
VitaLuabindAllocatorInstaller g_VitaLuabindAllocatorInstaller;
} // namespace

// Globals & helper entry points referenced by xr_3da / xrGame / xrCore
struct ImDrawData;
bool     RESET_SECTORS_HACK = false;
float    ps_lens_flare_sun_blend = 1.0f;
Fvector4 ps_ssfx_int_grass_params_1 = {1.0f, 1.0f, 1.0f, 0.0f};
void Cleanup_R_occlusion() {}
void LogRenderDebugMessages() {}
void ImGui_Backend_NewFrame() {}
void ImGui_Backend_RenderDrawData(ImDrawData*) {}

// EngineAPI entry point — replaces Vulkan's AttachRender() on PS Vita
void AttachRender()
{
    luabind::allocator = &vita_luabind_allocator;
    luabind::allocator_parameter = nullptr;
    if (!g_pMotionsContainer)
        g_pMotionsContainer = xr_new<motions_container>();
    ::Render        = &VitaGL::g_VitaRender;
    ::RenderFactory = &VitaGL::GetRenderFactory();
    ::UIRender      = &VitaGL::GetUIRender();
    ::DRender       = &VitaGL::GetDebugRender();
    ::DU            = &VitaGL::GetDrawUtils();
    vid_mode_token  = s_VitaVidModes;
    Msg("* [VitaGL] PlayStation Vita Forward Renderer attached (author: Tsifrokayf)");
}
