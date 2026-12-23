// PlayStation 3 RSX Forward World Renderer, Big-Endian OGF/Level Loader & CRenderRSX
// Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

#include "rsx_world_render.h"
#include "rsx_ui_render.h"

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
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

extern "C" void xr_ps3_get_mem_info(uint64_t* total_ram, uint64_t* free_ram, uint64_t* free_vram);
extern "C" void xr_ps3_vram_spill_pause(int paused);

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

class CBackend
{
public:
    int dummy = 0;
};
static CBackend g_RsxImmCmdList;

static xr_token s_Ps3VidModes[] = {
    {"1280x720", 0},
    {"1920x1080", 1},
    {"720x480", 2},
    {nullptr, -1}
};

namespace RsxRender
{

// PlayStation 3 RSX 720p balanced defaults (Cell PPE + NV47 RSX, ~213 MB XDR RAM + 249 MB GDDR3 VRAM)
int   g_ps3_tex_max_dim = 1024;
float g_ps3_draw_dist   = 180.0f;
float g_ps3_dyn_dist    = 85.0f;
float g_ps3_fog_start   = 58.0f;
float g_ps3_fog_end     = 180.0f;
int   g_ps3_fps_overlay = 1;
int   g_ps3_portals     = 1;
int   g_ps3_skinning    = 1;
int   g_ps3_lightmaps   = 1;
int   g_ps3_skybox      = 1;
int   g_ps3_trees       = 1;
int   g_ps3_dyn_lights  = 1;
int   g_ps3_aniso       = 4;

namespace
{

// Big-Endian struct byte-swap helpers
inline void SwapFloatsInPlace(void* p, size_t count)
{
#if XR_BIG_ENDIAN
    float* f = static_cast<float*>(p);
    for (size_t i = 0; i < count; ++i)
        f[i] = xr_lef32(f[i]);
#else
    (void)p; (void)count;
#endif
}

inline void SwapFvector(Fvector& v)
{
#if XR_BIG_ENDIAN
    v.x = xr_lef32(v.x);
    v.y = xr_lef32(v.y);
    v.z = xr_lef32(v.z);
#else
    (void)v;
#endif
}

inline void SwapFobb(Fobb& o)
{
#if XR_BIG_ENDIAN
    SwapFloatsInPlace(&o.m_rotate, 9);
    SwapFvector(o.m_translate);
    SwapFvector(o.m_halfsize);
#else
    (void)o;
#endif
}

inline void SwapBoneShape(SBoneShape& s)
{
#if XR_BIG_ENDIAN
    s.type = xr_le16(s.type);
    s.flags.flags = xr_le16(s.flags.flags);
    SwapFobb(s.box);
    SwapFvector(s.sphere.P);
    s.sphere.R = xr_lef32(s.sphere.R);
    SwapFvector(s.cylinder.m_center);
    SwapFvector(s.cylinder.m_direction);
    s.cylinder.m_height = xr_lef32(s.cylinder.m_height);
    s.cylinder.m_radius = xr_lef32(s.cylinder.m_radius);
#else
    (void)s;
#endif
}

inline void SwapOgfHeader(ogf_header& h)
{
#if XR_BIG_ENDIAN
    h.shader_id = xr_le16(h.shader_id);
    SwapFvector(h.bb.min);
    SwapFvector(h.bb.max);
    SwapFvector(h.bs.c);
    h.bs.r = xr_lef32(h.bs.r);
#else
    (void)h;
#endif
}

inline void SwapSlideWindow(FSlideWindow& sw)
{
#if XR_BIG_ENDIAN
    sw.offset = xr_le32(sw.offset);
    sw.num_tris = xr_le16(sw.num_tris);
    sw.num_verts = xr_le16(sw.num_verts);
#else
    (void)sw;
#endif
}

inline size_t GetFreeSysRamBytes()
{
    uint64_t tot = 0, freeR = 0, freeV = 0;
    xr_ps3_get_mem_info(&tot, &freeR, &freeV);
    return size_t(freeR);
}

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
    case 0:  return 4;
    case 1:  return 8;
    case 2:  return 12;
    case 3:  return 16;
    case 4:  return 4;
    case 5:  return 4;
    case 6:  return 4;
    case 7:  return 8;
    case 8:  return 4;
    case 9:  return 4;
    case 10: return 8;
    case 11: return 4;
    case 12: return 8;
    case 15: return 4;
    case 16: return 8;
    default: return 4;
    }
}

struct LevelVB
{
    RsxGpuBuffer vbo{};
    bool         hasLmapUV = false;
};

struct LevelIB
{
    RsxGpuBuffer ibo{};
};

struct RsxSkinVert
{
    float x, y, z;
    float u, v;
    s8    nx, ny, nz, pad;
    u8    b[4];
    u8    w[4];
};

// VRAM budget for shared dynamic OGF mesh VBO/IBOs (PS3 has 249 MB GDDR3 -> 16 MB cap!)
static std::mutex s_DynGpuMx;
static u32        s_DynGpuBytes = 0;
constexpr u32     kMaxDynGpuBytes = 16u << 20;

struct RsxMeshBlob
{
    xr_vector<RsxVert>     localVerts;
    xr_vector<RsxSkinVert> skinVerts;
    xr_vector<u16>         localIndices;
    RsxGpuBuffer           vbo{};
    RsxGpuBuffer           ibo{};
    u32                    gpuBytes = 0;
    bool                   gpuTried = false;

    ~RsxMeshBlob()
    {
        if (vbo.valid() || ibo.valid() || gpuBytes)
        {
            if (vbo.valid()) GetDevice().DeferFreeVram(vbo.ptr, vbo.size);
            if (ibo.valid()) GetDevice().DeferFreeVram(ibo.ptr, ibo.size);
            std::lock_guard<std::mutex> lk(s_DynGpuMx);
            s_DynGpuBytes = (s_DynGpuBytes > gpuBytes) ? (s_DynGpuBytes - gpuBytes) : 0u;
        }
    }
};

static void EnsureMeshBlobGpu(RsxMeshBlob* M)
{
    if (!M || M->gpuTried || !IsInitialized() || !IsRenderThread() || M->localIndices.empty())
        return;
    M->gpuTried = true;

    const u32 ibBytes = u32(M->localIndices.size() * sizeof(u16));
    const bool uploadVb = M->skinVerts.empty() && !M->localVerts.empty();
    const u32 vbBytes = uploadVb ? u32(M->localVerts.size() * sizeof(RsxVert)) : 0u;
    const u32 needBytes = ibBytes + vbBytes;

    {
        std::lock_guard<std::mutex> lk(s_DynGpuMx);
        if (s_DynGpuBytes + needBytes > kMaxDynGpuBytes)
            return;
        s_DynGpuBytes += needBytes;
    }

    M->ibo = GetDevice().AllocStaticBuffer(M->localIndices.data(), ibBytes, 16);
    if (M->ibo.valid())
        M->gpuBytes += M->ibo.size;
    if (uploadVb)
    {
        M->vbo = GetDevice().AllocStaticBuffer(M->localVerts.data(), vbBytes, 16);
        if (M->vbo.valid())
            M->gpuBytes += M->vbo.size;
    }
    if (M->gpuBytes < needBytes)
    {
        std::lock_guard<std::mutex> lk(s_DynGpuMx);
        const u32 diff = needBytes - M->gpuBytes;
        s_DynGpuBytes = (s_DynGpuBytes > diff) ? (s_DynGpuBytes - diff) : 0u;
    }
}

struct RsxSwiLod
{
    FSlideWindow lod[3]{};
};

struct RsxShaderInfo
{
    std::string  diffuseName;
    std::string  lmap1Name;
    std::string  lmap2Name;
    CRsxTexture* diffuseTex  = nullptr;
    CRsxTexture* lmapTex     = nullptr;
    bool         alphaBlend  = false;
    bool         additive    = false;
    bool         water       = false;
    bool         isTerrain   = false;
};

class CRsxVisual : public IRenderVisual
{
public:
    vis_data                     vis{};
    u32                          type = MT_NORMAL;
    shared_str                   dbgName;

    int                          levelVbIdx = -1;
    u32                          vBase = 0, vCount = 0;
    int                          levelIbIdx = -1;
    u32                          iBase = 0, iCount = 0;
    u32                          iBaseLod1 = 0, iCountLod1 = 0;
    u32                          iBaseLod2 = 0, iCountLod2 = 0;
    std::shared_ptr<RsxMeshBlob> mesh;
    xr_vector<u32>               childLevelIds;
    CRsxTexture*                 texture = nullptr;
    CRsxTexture*                 lightmap = nullptr;
    Fmatrix                      treeXform = Fidentity;
    bool                         hasTreeXform = false;
    bool                         alphaBlend = false;
    bool                         additive = false;
    bool                         water = false;
    bool                         isTerrain = false;
    u32                          lastDrawFrame = 0;

    xr_vector<CRsxVisual*>       children;
    bool                         ownsChildren = true;

    ~CRsxVisual() override
    {
        if (ownsChildren)
            for (CRsxVisual* c : children)
                xr_delete(c);
        children.clear();
    }

    vis_data&  getVisData() override { return vis; }
    u32        getType() override { return type; }
    shared_str getDebugName() const override { return dbgName; }
    shared_str getDebugInfo() const override { return dbgName; }
};

static inline void RsxDequantizeKey(CKey& out, const CBlend& B, CMotion& M)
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

class CRsxKinematics final : public CRsxVisual, public IKinematics, public IKinematicsAnimated
{
public:
    static constexpr u32 kMaxBlendPool = MAX_BLENDED_POOL;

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

    CRsxKinematics() { visMask.set_all(); }

    ~CRsxKinematics() override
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
                // PS3 XDR RAM budget (~213 MB): keep slot 0 base animation bank, skip optional secondary OMF banks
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
                        const size_t freeRam = GetFreeSysRamBytes();
                        const size_t freeTotal = freeRam + static_cast<size_t>(GetDevice().GetFreeVramBytes());
                        if (fi && fi->size_real > (36u << 20) && freeTotal < (fi->size_real + (16u << 20)))
                        {
                            Msg("! [RSX] skip huge OMF '%s' (%u MB, freeTotal=%u MB)", nm, u32(fi->size_real >> 20), u32(freeTotal >> 20));
                        }
                        else if (IReader* MS = FS.r_open(fn))
                        {
                            ok = m_Motions.back().motions.create(nm, MS, &boneData);
                            FS.r_close(MS);
                            if (ok)
                                Msg("~ [RSX] docked OMF '%s' for '%s' (freeRAM=%u MB)", nm, modelName ? modelName : "", u32(GetFreeSysRamBytes() >> 20));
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
            m_Motions.emplace_back();
            if (!m_Motions.back().motions.create(key, data, &boneData))
                m_Motions.pop_back();
        }

        if (!m_Motions.empty())
        {
            m_Partition = m_Motions[0].motions.partition();
            if (m_Partition)
                m_Partition->load(this, modelName ? modelName : "");
            for (auto& slot : m_Motions)
            {
                slot.bone_motions.resize(boneData.size(), nullptr);
                for (size_t b = 0; b < boneData.size(); ++b)
                    slot.bone_motions[b] = slot.motions.bone_motions(boneData[b]->name);
            }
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
                    RsxDequantizeKey(k, *B, *M);
                    if (!hasAnim) { resKey = k; wSum = w; hasAnim = true; }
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
            part = 0;
        }
        if (part >= MAX_PARTS) return nullptr;
        if (m_Partition && m_Partition->part(part).Name == nullptr)
        {
            bool hasNamed = false;
            for (u16 i = 0; i < MAX_PARTS; ++i)
                if (m_Partition->part(i).Name != nullptr) { hasNamed = true; break; }
            if (hasNamed) return nullptr;
        }
        CMotion* rootM = LL_GetRootMotion(motion_ID);
        if (!rootM) return nullptr;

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
        if (m_Partition && !m_Partition->part(part).bones.empty())
            for (u32 b : m_Partition->part(part).bones)
                AttachBlendToBone(u16(b), B);
        else
            for (u16 b = 0; b < u16(boneData.size()); ++b)
                AttachBlendToBone(b, B);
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

class CRsxParticleVisual final : public CRsxVisual, public IParticleCustom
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
    float GetTimeLimit() override { return 1.0f; }
    const shared_str Name() override { return dbgName; }
    void SetHudMode(BOOL b) override { m_Hud = b; }
    BOOL GetHudMode() override { return m_Hud; }
};

class CRsxLight;
static std::mutex             s_RsxLightsMx;
static xr_vector<CRsxLight*>  s_RsxLights;

class CRsxLight final : public IRender_Light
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

    CRsxLight()
    {
        std::lock_guard<std::mutex> lk(s_RsxLightsMx);
        s_RsxLights.push_back(this);
    }
    ~CRsxLight() override
    {
        std::lock_guard<std::mutex> lk(s_RsxLightsMx);
        auto it = std::find(s_RsxLights.begin(), s_RsxLights.end(), this);
        if (it != s_RsxLights.end())
            s_RsxLights.erase(it);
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

class CRsxROS final : public IRender_ObjectSpecific
{
    float m_HemiCube[6] = {0.6f, 0.6f, 0.6f, 0.6f, 0.6f, 0.6f};
public:
    float get_luminocity() override { return 0.7f; }
    float get_luminocity_hemi() override { return 0.7f; }
    const float* get_luminocity_hemi_cube() override { return m_HemiCube; }
};

class CRsxRenderTarget final : public IRender_Target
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
    u32  get_width(CBackend&) override { return Device.dwWidth ? Device.dwWidth : GetDevice().GetWidth(); }
    u32  get_height(CBackend&) override { return Device.dwHeight ? Device.dwHeight : GetDevice().GetHeight(); }
    void set_cm_imfluence(float) override {}
    void set_cm_interpolate(float) override {}
    void set_cm_textures(const shared_str&, const shared_str&) override {}
};

// Big-Endian-safe OGF_VERTICES decoder (1W/2W/3W/4W skeletal & static FVF)
void DecodeOGFVertices(IReader* chunk, xr_vector<RsxVert>& out, xr_vector<RsxSkinVert>& skinOut)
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

    if ((vType == OGF_VERTEXFORMAT_FVF_1L || vType == 1u) && avail >= size_t(vCount) * sizeof(vertBoned1W))
    {
        const auto* src = reinterpret_cast<const vertBoned1W*>(ptr);
        skinOut.resize(vCount);
        for (u32 i = 0; i < vCount; ++i)
        {
            skinOut[i] = RsxSkinVert{
                xr_lef32(src[i].P.x), xr_lef32(src[i].P.y), xr_lef32(src[i].P.z),
                xr_lef32(src[i].u), xr_lef32(src[i].v),
                quantN(xr_lef32(src[i].N.x)), quantN(xr_lef32(src[i].N.y)), quantN(xr_lef32(src[i].N.z)), 0,
                {clampU8(xr_le32(src[i].matrix)), 0, 0, 0}, {255, 0, 0, 0}};
        }
        return;
    }
    if ((vType == OGF_VERTEXFORMAT_FVF_2L || vType == 2u) && avail >= size_t(vCount) * sizeof(vertBoned2W))
    {
        const auto* src = reinterpret_cast<const vertBoned2W*>(ptr);
        skinOut.resize(vCount);
        for (u32 i = 0; i < vCount; ++i)
        {
            const int w1 = quantW(xr_lef32(src[i].w));
            const int w0 = 255 - w1;
            skinOut[i] = RsxSkinVert{
                xr_lef32(src[i].P.x), xr_lef32(src[i].P.y), xr_lef32(src[i].P.z),
                xr_lef32(src[i].u), xr_lef32(src[i].v),
                quantN(xr_lef32(src[i].N.x)), quantN(xr_lef32(src[i].N.y)), quantN(xr_lef32(src[i].N.z)), 0,
                {clampU8(xr_le16(src[i].matrix0)), clampU8(xr_le16(src[i].matrix1)), 0, 0}, {u8(w0), u8(w1), 0, 0}};
        }
        return;
    }
    if ((vType == OGF_VERTEXFORMAT_FVF_3L || vType == 3u) && avail >= size_t(vCount) * sizeof(vertBoned3W))
    {
        const auto* src = reinterpret_cast<const vertBoned3W*>(ptr);
        skinOut.resize(vCount);
        for (u32 i = 0; i < vCount; ++i)
        {
            const int w0 = quantW(xr_lef32(src[i].w[0]));
            const int w1 = std::min(255 - w0, quantW(xr_lef32(src[i].w[1])));
            const int w2 = 255 - w0 - w1;
            skinOut[i] = RsxSkinVert{
                xr_lef32(src[i].P.x), xr_lef32(src[i].P.y), xr_lef32(src[i].P.z),
                xr_lef32(src[i].u), xr_lef32(src[i].v),
                quantN(xr_lef32(src[i].N.x)), quantN(xr_lef32(src[i].N.y)), quantN(xr_lef32(src[i].N.z)), 0,
                {clampU8(xr_le16(src[i].m[0])), clampU8(xr_le16(src[i].m[1])), clampU8(xr_le16(src[i].m[2])), 0},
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
            const int w0 = quantW(xr_lef32(src[i].w[0]));
            const int w1 = std::min(255 - w0, quantW(xr_lef32(src[i].w[1])));
            const int w2 = std::min(255 - w0 - w1, quantW(xr_lef32(src[i].w[2])));
            const int w3 = 255 - w0 - w1 - w2;
            skinOut[i] = RsxSkinVert{
                xr_lef32(src[i].P.x), xr_lef32(src[i].P.y), xr_lef32(src[i].P.z),
                xr_lef32(src[i].u), xr_lef32(src[i].v),
                quantN(xr_lef32(src[i].N.x)), quantN(xr_lef32(src[i].N.y)), quantN(xr_lef32(src[i].N.z)), 0,
                {clampU8(xr_le16(src[i].m[0])), clampU8(xr_le16(src[i].m[1])), clampU8(xr_le16(src[i].m[2])), clampU8(xr_le16(src[i].m[3]))},
                {u8(w0), u8(w1), u8(w2), u8(w3)}};
        }
        return;
    }

    // Generic static OGF_VERTICES fallback
    out.resize(vCount);
    const size_t stride = avail / vCount;
    const size_t uvOff = (stride >= 32) ? 24 : 12;
    const u32 defaultCol = PackRSXBytes(224, 224, 224, 255);
    if (stride >= 12 && avail >= size_t(vCount) * stride)
    {
        for (u32 i = 0; i < vCount; ++i)
        {
            const u8* v = ptr + size_t(i) * stride;
            const float px = xr_read_lef32(v + 0);
            const float py = xr_read_lef32(v + 4);
            const float pz = xr_read_lef32(v + 8);
            float u = 0.f, tv = 0.f;
            if (uvOff + 8 <= stride)
            {
                u  = xr_read_lef32(v + uvOff + 0);
                tv = xr_read_lef32(v + uvOff + 4);
            }
            out[i] = RsxVert{px, py, pz, u, tv, defaultCol};
        }
    }
    else
    {
        out.clear();
    }
}

struct RsxPortal
{
    u16     sectorFront = 0;
    u16     sectorBack  = 0;
    Fvector verts[6]{};
    u32     count       = 0;
    Fbox    bbox{};
    Fvector center{};
    float   radius      = 0.f;
};

struct RsxSector
{
    u32                    rootVis = u32(-1);
    xr_vector<u16>         portalIds;
    xr_vector<CRsxVisual*> leafVisuals;
    Fbox                   bbox{};
    float                  volume = 0.f;
};

} // namespace

// ============================================================================
// CRenderRSX — Full IRender_interface implementation over PlayStation 3 RSX
// ============================================================================
class CRenderRSX final : public IRender_interface
{
public:
    struct DynDrawItem
    {
        CRsxVisual* visual;
        Fmatrix     xform;
        bool        hudMode;
    };

    CRsxRenderTarget         m_Target;
    xr_vector<RsxShaderInfo> m_LevelShaders;
    xr_vector<RsxSwiLod>     m_LevelSWIs;
    xr_vector<LevelVB>       m_LevelVBs;
    xr_vector<LevelIB>       m_LevelIBs;
    xr_vector<CRsxVisual*>   m_LevelVisuals;
    xr_vector<CRsxVisual*>   m_StaticDrawList;
    xr_vector<CRsxVisual*>   m_TreeQueue;
    xr_vector<CRsxVisual*>   m_TransQueue;
    xr_vector<RsxPortal>     m_Portals;
    xr_vector<RsxSector>     m_Sectors;
    int                      m_OutdoorSector = -1;
    int                      m_StartSector   = -1;
    bool                     m_OutdoorVisible = true;
    xr_vector<int>           m_VisSectors;
    xr_vector<DynDrawItem>   m_DynQueue;
    xr_vector<DynDrawItem>   m_HudQueue;
    std::mutex               m_MeshCacheMx;
    std::unordered_map<std::string, std::shared_ptr<RsxMeshBlob>> m_MeshCache;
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
        vid_mode_token = s_Ps3VidModes;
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
        CMD4(CCC_Integer, "r_ps3_tex_max_dim", &g_ps3_tex_max_dim, 128, 2048);
        CMD4(CCC_Float,   "r_ps3_draw_dist",   &g_ps3_draw_dist,   40.f, 400.f);
        CMD4(CCC_Float,   "r_ps3_dyn_dist",    &g_ps3_dyn_dist,    20.f, 250.f);
        CMD4(CCC_Float,   "r_ps3_fog_start",   &g_ps3_fog_start,   10.f, 300.f);
        CMD4(CCC_Float,   "r_ps3_fog_end",     &g_ps3_fog_end,     30.f, 400.f);
        CMD4(CCC_Integer, "r_ps3_fps_overlay", &g_ps3_fps_overlay, 0,    1);
        CMD4(CCC_Integer, "r_ps3_portals",     &g_ps3_portals,     0,    1);
        CMD4(CCC_Integer, "r_ps3_skinning",    &g_ps3_skinning,    0,    1);
        CMD4(CCC_Integer, "r_ps3_lightmaps",   &g_ps3_lightmaps,   0,    1);
        CMD4(CCC_Integer, "r_ps3_skybox",      &g_ps3_skybox,      0,    1);
        CMD4(CCC_Integer, "r_ps3_trees",       &g_ps3_trees,       0,    1);
        CMD4(CCC_Integer, "r_ps3_dyn_lights",  &g_ps3_dyn_lights,  0,    1);
        CMD4(CCC_Integer, "r_ps3_aniso",       &g_ps3_aniso,       1,    8);
    }

    void LoadLevelGeometry()
    {
        string_path geomFn{};
        if (!FS.exist(geomFn, "$level$", "level.geom"))
            return;

        // Keep temporary level.geom read buffer (~55 MB) and scratch vectors in XDR RAM
        // so all ~137 MB of GDDR3 VRAM stays free for 100% intact level VB + IB upload!
        struct ScopedSpillPause
        {
            ScopedSpillPause()  { xr_ps3_vram_spill_pause(1); }
            ~ScopedSpillPause() { xr_ps3_vram_spill_pause(0); }
        } spillGuard;

        IReader* G = FS.r_open(geomFn);
        if (!G)
            return;

        size_t totalVbBytes = 0, totalIbBytes = 0;
        u32 lmVbCount = 0, flatVbCount = 0;
        if (IReader* vbChunk = G->open_chunk(fsL_VB))
        {
            const u32 count = vbChunk->r_u32();
            m_LevelVBs.resize(count);
            xr_vector<RsxLevelVert> tmpLm;
            xr_vector<RsxVert> tmpFlat;
            for (u32 i = 0; i < count; ++i)
            {
                xr_vector<D3DVertElem> elems;
                u32 stride = 0;
                while (!vbChunk->eof())
                {
                    D3DVertElem e{};
                    vbChunk->r(&e, sizeof(e));
                    e.Stream = xr_le16(e.Stream);
                    e.Offset = xr_le16(e.Offset);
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
                const float uvScale = (uvType == kD3DType_Short4) ? (1.0f / 2048.0f) : (1.0f / 1024.0f);

                for (u32 v = 0; v < vCount; ++v)
                {
                    const u8* vp = raw + size_t(v) * stride;
                    float x = 0, y = 0, z = 0, u = 0, tv = 0, lu = 0.5f, lv = 0.5f;
                    u32 rgba = PackRSXBytes(230, 230, 230, 255);

                    if (posOff >= 0)
                    {
                        x = xr_read_lef32(vp + posOff + 0);
                        y = xr_read_lef32(vp + posOff + 4);
                        z = xr_read_lef32(vp + posOff + 8);
                    }
                    if (uvOff >= 0)
                    {
                        if (uvType == kD3DType_Float2)
                        {
                            u  = xr_read_lef32(vp + uvOff + 0);
                            tv = xr_read_lef32(vp + uvOff + 4);
                        }
                        else if (uvType == kD3DType_Short2 || uvType == kD3DType_Short4)
                        {
                            const s16 su = (s16)xr_read_le16(vp + uvOff + 0);
                            const s16 sv = (s16)xr_read_le16(vp + uvOff + 2);
                            u  = float(su) * uvScale;
                            tv = float(sv) * uvScale;
                        }
                    }
                    if (lmOff >= 0)
                    {
                        if (lmType == kD3DType_Float2)
                        {
                            lu = xr_read_lef32(vp + lmOff + 0);
                            lv = xr_read_lef32(vp + lmOff + 4);
                        }
                        else if (lmType == kD3DType_Short2 || lmType == kD3DType_Short4)
                        {
                            const s16 slu = (s16)xr_read_le16(vp + lmOff + 0);
                            const s16 slv = (s16)xr_read_le16(vp + lmOff + 2);
                            lu = float(slu) * (1.0f / 32768.0f);
                            lv = float(slv) * (1.0f / 32768.0f);
                        }
                    }

                    float nShade = 1.0f;
                    float hemiN = 0.72f;
                    if (normOff >= 0 && normType == kD3DType_D3DColor)
                    {
                        const u32 nd = xr_read_le32(vp + normOff);
                        const float nx = (float((nd >> 16) & 0xFFu) * (2.f / 255.f)) - 1.f;
                        const float ny = (float((nd >> 8)  & 0xFFu) * (2.f / 255.f)) - 1.f;
                        const float nz = (float((nd)       & 0xFFu) * (2.f / 255.f)) - 1.f;
                        hemiN = float((nd >> 24) & 0xFFu) * (1.f / 255.f);
                        const float ndl = std::clamp(nx * 0.42f + ny * 0.78f + nz * 0.45f, -0.35f, 1.0f);
                        nShade = std::clamp(0.78f + ndl * 0.28f, 0.62f, 1.08f);
                    }

                    if (dst.hasLmapUV)
                    {
                        const u8 c = u8(std::clamp(nShade * 238.f, 130.f, 255.f));
                        rgba = PackRSXBytes(c, c, c, 255u);
                        tmpLm[v] = RsxLevelVert{x, y, z, u, tv, lu, lv, rgba};
                    }
                    else
                    {
                        if (colOff >= 0 && colType == kD3DType_D3DColor)
                        {
                            const u32 d3dc = xr_read_le32(vp + colOff);
                            const float vr = float((d3dc >> 16) & 0xFFu) * (1.f / 255.f);
                            const float vg = float((d3dc >> 8)  & 0xFFu) * (1.f / 255.f);
                            const float vb = float((d3dc)       & 0xFFu) * (1.f / 255.f);
                            const float vh = float((d3dc >> 24) & 0xFFu) * (1.f / 255.f);
                            const float hBoost = 0.30f + vh * 0.65f;
                            const u8 r = u8(std::clamp((vr * 0.95f + hBoost) * nShade * 225.f, 48.f, 255.f));
                            const u8 g = u8(std::clamp((vg * 0.95f + hBoost) * nShade * 225.f, 48.f, 255.f));
                            const u8 b = u8(std::clamp((vb * 0.95f + hBoost) * nShade * 225.f, 48.f, 255.f));
                            rgba = PackRSXBytes(r, g, b, 255u);
                        }
                        else
                        {
                            const u8 lum = u8(std::clamp((0.36f + hemiN * 0.68f) * nShade * 235.f, 68.f, 255.f));
                            rgba = PackRSXBytes(lum, lum, lum, 255u);
                        }
                        tmpFlat[v] = RsxVert{x, y, z, u, tv, rgba};
                    }
                }

                if (EnsureInitialized() && vCount > 0)
                {
                    if (dst.hasLmapUV)
                    {
                        const u32 sz = u32(size_t(vCount) * sizeof(RsxLevelVert));
                        dst.vbo = GetDevice().AllocStaticBuffer(tmpLm.data(), sz, 16);
                        totalVbBytes += dst.vbo.size;
                    }
                    else
                    {
                        const u32 sz = u32(size_t(vCount) * sizeof(RsxVert));
                        dst.vbo = GetDevice().AllocStaticBuffer(tmpFlat.data(), sz, 16);
                        totalVbBytes += dst.vbo.size;
                    }
                }
            }
            vbChunk->close();
        }

        // Load fsL_IB into GDDR3 VRAM (byte-swapping u16 indices from LE disk -> BE RSX)
        if (IReader* ibChunk = G->open_chunk(fsL_IB))
        {
            const u32 count = ibChunk->r_u32();
            m_LevelIBs.resize(count);
            xr_vector<u16> tmpIb;
            for (u32 i = 0; i < count; ++i)
            {
                const u32 iCount = ibChunk->r_u32();
                if (iCount == 0 || ibChunk->elapsed() < int(size_t(iCount) * 2))
                    continue;
                const u16* raw = static_cast<const u16*>(ibChunk->pointer());
                ibChunk->advance(int(size_t(iCount) * 2));

                if (EnsureInitialized())
                {
                    tmpIb.resize(iCount);
                    for (u32 k = 0; k < iCount; ++k)
                        tmpIb[k] = xr_le16(raw[k]);
                    const u32 sz = u32(size_t(iCount) * sizeof(u16));
                    m_LevelIBs[i].ibo = GetDevice().AllocStaticBuffer(tmpIb.data(), sz, 16);
                    totalIbBytes += m_LevelIBs[i].ibo.size;
                }
            }
            ibChunk->close();
        }

        fprintf(stderr, "[ogsr/ps3] level.geom VRAM: VB=%.1f MB (%u lmap32 + %u flat24), IB=%.1f MB, freeVRAM=%u MB\n",
                double(totalVbBytes) / (1024.0 * 1024.0), lmVbCount, flatVbCount,
                double(totalIbBytes) / (1024.0 * 1024.0), GetDevice().GetFreeVramBytes() >> 20);
        fflush(stderr);

        // Load fsL_SWIS (3-tier distance LODs)
        m_LevelSWIs.clear();
        if (IReader* swis = G->open_chunk(fsL_SWIS))
        {
            const u32 itemCount = swis->r_u32();
            m_LevelSWIs.resize(itemCount);
            for (u32 c = 0; c < itemCount && !swis->eof(); ++c)
            {
                swis->advance(16);
                const u32 swCnt = swis->r_u32();
                const u32 idx1 = (swCnt > 2) ? (swCnt / 3u) : (swCnt > 1 ? 1u : 0u);
                const u32 idx2 = (swCnt > 2) ? ((swCnt * 2u) / 3u) : idx1;
                RsxSwiLod entry{};
                for (u32 k = 0; k < swCnt && swis->elapsed() >= int(sizeof(FSlideWindow)); ++k)
                {
                    FSlideWindow tmp{};
                    swis->r(&tmp, sizeof(tmp));
                    SwapSlideWindow(tmp);
                    if (k == 0)    entry.lod[0] = tmp;
                    if (k == idx1) entry.lod[1] = tmp;
                    if (k == idx2) entry.lod[2] = tmp;
                }
                m_LevelSWIs[c] = entry;
            }
            swis->close();
        }

        FS.r_close(G);
        Msg("* [RSX] level.geom loaded: %u VBs, %u IBs, %u SWIs in GDDR3 VRAM",
            (u32)m_LevelVBs.size(), (u32)m_LevelIBs.size(), (u32)m_LevelSWIs.size());
    }

    CRsxVisual* ParseVisualFromReader(IReader* data, LPCSTR name, bool isLevelVisual, const std::string& cacheKey = {})
    {
        if (!data)
            return xr_new<CRsxVisual>();

        ogf_header hdr{};
        if (!data->find_chunk(OGF_HEADER))
            return xr_new<CRsxVisual>();
        data->r(&hdr, sizeof(hdr));
        SwapOgfHeader(hdr);

        CRsxVisual* V = nullptr;
        CRsxKinematics* K = nullptr;
        const bool hasBones = (hdr.type == MT_SKELETON_ANIM || hdr.type == MT_SKELETON_RIGID || data->find_chunk(OGF_S_BONE_NAMES) != 0);
        if (hasBones)
        {
            K = xr_new<CRsxKinematics>();
            V = K;
        }
        else
        {
            V = xr_new<CRsxVisual>();
        }

        V->type = hdr.type;
        V->dbgName = name ? name : "";
        V->vis.box.set(hdr.bb.min, hdr.bb.max);
        V->vis.sphere.set(hdr.bs.c, hdr.bs.r);

        if (hdr.shader_id < m_LevelShaders.size())
        {
            RsxShaderInfo& si = m_LevelShaders[hdr.shader_id];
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
        if (isLevelVisual && (hdr.type == MT_TREE_ST || hdr.type == MT_TREE_PM))
        {
            if (IReader* td = data->open_chunk(OGF_TREEDEF2))
            {
                if (td->elapsed() >= int(sizeof(Fmatrix)))
                {
                    td->r(&V->treeXform, sizeof(Fmatrix));
                    SwapFloatsInPlace(&V->treeXform, 16);
                    V->hasTreeXform = true;
                }
                td->close();
            }
        }

        if (IReader* gc = data->open_chunk(OGF_GCONTAINER))
        {
            V->levelVbIdx = (int)gc->r_u32();
            V->vBase      = gc->r_u32();
            V->vCount     = gc->r_u32();
            V->levelIbIdx = (int)gc->r_u32();
            V->iBase      = gc->r_u32();
            V->iCount     = gc->r_u32();
            gc->close();

            if (IReader* swc = data->open_chunk(OGF_SWICONTAINER))
            {
                const u32 swiId = swc->r_u32();
                swc->close();
                if (swiId < m_LevelSWIs.size() && m_LevelSWIs[swiId].lod[0].num_tris > 0)
                {
                    const u32 rawIBase = V->iBase;
                    const RsxSwiLod& sl = m_LevelSWIs[swiId];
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
                    swd->advance(16);
                    const u32 swCnt = swd->r_u32();
                    const u32 idx1 = (swCnt > 2) ? (swCnt / 3u) : (swCnt > 1 ? 1u : 0u);
                    const u32 idx2 = (swCnt > 2) ? ((swCnt * 2u) / 3u) : idx1;
                    RsxSwiLod sl{};
                    for (u32 k = 0; k < swCnt && swd->elapsed() >= int(sizeof(FSlideWindow)); ++k)
                    {
                        FSlideWindow tmp{};
                        swd->r(&tmp, sizeof(tmp));
                        SwapSlideWindow(tmp);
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
            std::shared_ptr<RsxMeshBlob> cached;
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
                auto blob = std::make_shared<RsxMeshBlob>();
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
                        for (u32 k = 0; k < cnt; ++k)
                            blob->localIndices[k] = xr_le16(blob->localIndices[k]);
                    }
                    ic->close();
                }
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
                                SwapSlideWindow(sw);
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
                    for (u32 k = 0; k < cnt; ++k)
                        V->childLevelIds[k] = xr_le32(V->childLevelIds[k]);
                }
                chl->close();
            }
        }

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
                    _strlwr(bname);
                    _strlwr(pname);
                    Fobb obb{};
                    if (bn->elapsed() >= int(sizeof(Fobb)))
                    {
                        bn->r(&obb, sizeof(Fobb));
                        SwapFobb(obb);
                    }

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

            if (IReader* ikd = data->open_chunk(OGF_S_IKDATA))
            {
                for (CBoneData* B : K->boneData)
                {
                    if (ikd->eof()) break;
                    const u16 vers = static_cast<u16>(ikd->r_u32());
                    ikd->r_stringZ(B->game_mtl_name);
                    B->game_mtl_idx = GMLib.GetMaterialIdx(B->game_mtl_name.c_str());
                    ikd->r(&B->shape, sizeof(SBoneShape));
                    SwapBoneShape(B->shape);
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
            K->LoadMotionsFromOGF(data, name);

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
        if (!fs) return;

        Msg("* [RSX] level_Load: loading level shaders, geometry, and visuals...");

        if (IReader* sh = fs->open_chunk(fsL_SHADERS))
        {
            const u32 count = sh->r_u32();
            m_LevelShaders.clear();
            m_LevelShaders.resize(count);
            for (u32 i = 0; i < count && !sh->eof(); ++i)
            {
                string512 line{};
                sh->r_stringZ(line, sizeof(line));
                RsxShaderInfo& si = m_LevelShaders[i];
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

        LoadLevelGeometry();

        if (IReader* vis = fs->open_chunk(fsL_VISUALS))
        {
            u32 idx = 0;
            while (IReader* sub = vis->open_chunk(idx))
            {
                CRsxVisual* V = ParseVisualFromReader(sub, "level_visual", true);
                m_LevelVisuals.push_back(V);
                if (V->levelVbIdx >= 0 && V->levelIbIdx >= 0 && V->iCount > 0)
                    m_StaticDrawList.push_back(V);
                sub->close();
                ++idx;
            }
            vis->close();
        }

        m_Portals.clear();
        if (IReader* pc = fs->open_chunk(fsL_PORTALS))
        {
            constexpr int kPortalBytes = 2 + 2 + 6 * 12 + 4;
            const int cnt = pc->length() / kPortalBytes;
            if (cnt > 0 && pc->length() % kPortalBytes == 0)
            {
                m_Portals.resize(cnt);
                for (int i = 0; i < cnt; ++i)
                {
                    RsxPortal& P = m_Portals[i];
                    P.sectorFront = pc->r_u16();
                    P.sectorBack  = pc->r_u16();
                    pc->r(P.verts, sizeof(P.verts));
                    SwapFloatsInPlace(P.verts, 18);
                    P.count = std::min(pc->r_u32(), 6u);
                    P.bbox.invalidate();
                    for (u32 k = 0; k < P.count; ++k)
                        P.bbox.modify(P.verts[k]);
                    P.bbox.getsphere(P.center, P.radius);
                }
            }
            pc->close();
        }

        m_Sectors.clear();
        m_OutdoorSector = -1;
        if (IReader* sc = fs->open_chunk(fsL_SECTORS))
        {
            u32 idx = 0;
            while (IReader* sub = sc->open_chunk(idx))
            {
                RsxSector S;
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
                    {
                        pp->r(S.portalIds.data(), int(nP * 2));
                        for (u32 k = 0; k < nP; ++k)
                            S.portalIds[k] = xr_le16(S.portalIds[k]);
                    }
                    pp->close();
                }
                m_Sectors.push_back(std::move(S));
                sub->close();
                ++idx;
            }
            sc->close();
        }

        xr_vector<u8> visSeen;
        size_t maxLeaves = 0;
        for (size_t s = 0; s < m_Sectors.size(); ++s)
        {
            RsxSector& S = m_Sectors[s];
            if (S.rootVis >= m_LevelVisuals.size()) continue;
            visSeen.assign(m_LevelVisuals.size(), 0);
            xr_vector<u32> stack;
            stack.push_back(S.rootVis);
            while (!stack.empty())
            {
                const u32 id = stack.back();
                stack.pop_back();
                if (id >= m_LevelVisuals.size() || visSeen[id]) continue;
                visSeen[id] = 1;
                CRsxVisual* V = m_LevelVisuals[id];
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

        auto sortStaticVis = [](const CRsxVisual* a, const CRsxVisual* b) {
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
        for (RsxSector& S : m_Sectors)
            std::sort(S.leafVisuals.begin(), S.leafVisuals.end(), sortStaticVis);

        u32 texBytes = 0, texCnt = 0;
        GetResourceManager().GetMemoryUsage(texBytes, texCnt);
        fprintf(stderr, "[ogsr/ps3] level_Load done: visuals=%u leaves=%u sectors=%u portals=%u tex=%u (%u MB) freeRAM=%u MB freeVRAM=%u MB\n",
                (u32)m_LevelVisuals.size(), (u32)m_StaticDrawList.size(),
                (u32)m_Sectors.size(), (u32)m_Portals.size(),
                texCnt, texBytes >> 20, u32(GetFreeSysRamBytes() >> 20), GetDevice().GetFreeVramBytes() >> 20);
        fflush(stderr);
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
        for (CRsxVisual* V : m_LevelVisuals)
            xr_delete(V);
        m_LevelVisuals.clear();
        m_LevelShaders.clear();
        m_LevelSWIs.clear();
        GetResourceManager().ClearLevelResources();

        for (auto& vb : m_LevelVBs)
            if (vb.vbo.valid()) GetDevice().DeferFreeVram(vb.vbo.ptr, vb.vbo.size);
        for (auto& ib : m_LevelIBs)
            if (ib.ibo.valid()) GetDevice().DeferFreeVram(ib.ibo.ptr, ib.ibo.size);
        m_LevelVBs.clear();
        m_LevelIBs.clear();
        {
            std::lock_guard<std::mutex> lk(m_MeshCacheMx);
            m_MeshCache.clear();
            m_MeshCacheHits = 0;
        }
        if (g_pMotionsContainer)
            g_pMotionsContainer->clean(false);
    }

    HRESULT shader_compile(LPCSTR, DWORD const*, UINT, LPCSTR, LPCSTR, DWORD, void*&) override { return E_NOTIMPL; }
    LPCSTR getShaderPath() override { return "r1\\"; }
    IRenderVisual* getVisual(int id) override { return (id >= 0 && id < (int)m_LevelVisuals.size()) ? m_LevelVisuals[id] : nullptr; }
    u32 getVisualCount() override { return (u32)m_LevelVisuals.size(); }
    IRender_Target* getTarget() override { return &m_Target; }

    void add_Visual(u32, IRenderable* root, IRenderVisual* V, Fmatrix& m) override
    {
        if (!V) return;
        const bool isHud = hud_loading || (root && root->renderable_HUD());
        if (isHud) m_HudQueue.push_back(DynDrawItem{static_cast<CRsxVisual*>(V), m, true});
        else       m_DynQueue.push_back(DynDrawItem{static_cast<CRsxVisual*>(V), m, false});
    }

    void add_StaticWallmark(const wm_shader&, const Fvector&, float, CDB::TRI*, Fvector*) override {}
    void add_StaticWallmark(IWallMarkArray*, const Fvector&, float, CDB::TRI*, Fvector*) override {}
    void add_SkeletonWallmark(Fmatrix*, IKinematics*, IWallMarkArray*, Fvector&, Fvector&, float) override {}
    void clear_static_wallmarks() override {}

    IRender_ObjectSpecific* ros_create(IRenderable*) override { return xr_new<CRsxROS>(); }
    void ros_destroy(IRender_ObjectSpecific*& p) override { xr_delete(p); }
    IRender_Light* light_create() override { return xr_new<CRsxLight>(); }

    void ParticleEffectFillName(xr_vector<shared_str>& s) override { s.clear(); }
    void ParticleGroupFillName(xr_vector<shared_str>& s) override { s.clear(); }
    float GetParticlesTimeLimit(LPCSTR) override { return 0.f; }

    IRenderVisual* model_CreateParticles(LPCSTR name, BOOL = FALSE) override
    {
        auto* p = xr_new<CRsxParticleVisual>();
        p->type = MT_PARTICLE_EFFECT;
        p->dbgName = name ? name : "";
        return p;
    }

    IRenderVisual* model_Create(LPCSTR name, IReader* data = nullptr) override
    {
        if (data)
            return ParseVisualFromReader(data, name, false);
        if (!name || !name[0])
            return xr_new<CRsxVisual>();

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
            auto* stub = xr_new<CRsxKinematics>();
            stub->dbgName = name;
            stub->EnsureAtLeastOneBone();
            return stub;
        }

        IReader* R = FS.r_open(fn);
        if (!R) return xr_new<CRsxVisual>();
        CRsxVisual* V = ParseVisualFromReader(R, name, false, std::string(clean));
        FS.r_close(R);
        return V;
    }

    IRenderVisual* model_CreateChild(LPCSTR name, IReader* data) override { return ParseVisualFromReader(data, name, false); }
    IRenderVisual* model_Duplicate(IRenderVisual* V) override { return V ? model_Create(V->getDebugName().c_str(), nullptr) : nullptr; }

    void model_Delete(IRenderVisual*& V, BOOL = FALSE) override
    {
        if (!V) return;
        for (CRsxVisual* lv : m_LevelVisuals)
            if (lv == V) { V = nullptr; return; }
        xr_delete(V);
        V = nullptr;
    }

    void model_Logging(BOOL) override {}
    void models_Prefetch() override {}
    void models_Clear(BOOL) override {}
    void models_savePrefetch() override {}
    void models_begin_prefetch1(bool) override {}

    int DetectCameraSector(const Fvector& camPos) const
    {
        if (m_Sectors.empty()) return -1;
        int bestIndoor = -1;
        float bestVol = FLT_MAX;
        for (size_t s = 0; s < m_Sectors.size(); ++s)
        {
            if (int(s) == m_OutdoorSector) continue;
            const RsxSector& S = m_Sectors[s];
            if (S.leafVisuals.empty() || !S.bbox.is_valid()) continue;
            if (camPos.x >= S.bbox.min.x + 0.08f && camPos.x <= S.bbox.max.x - 0.08f &&
                camPos.y >= S.bbox.min.y + 0.05f && camPos.y <= S.bbox.max.y - 0.18f &&
                camPos.z >= S.bbox.min.z + 0.08f && camPos.z <= S.bbox.max.z - 0.08f)
            {
                if (S.volume < bestVol) { bestVol = S.volume; bestIndoor = int(s); }
            }
        }
        if (bestIndoor >= 0) return bestIndoor;
        return (m_OutdoorSector >= 0) ? m_OutdoorSector : 0;
    }

    void BuildVisibleSectors(const Fvector& camPos)
    {
        m_VisSectors.clear();
        m_StartSector = m_OutdoorSector;
        m_OutdoorVisible = true;
        if (!g_ps3_portals || m_Sectors.empty()) return;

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
            if (cur == m_OutdoorSector) m_OutdoorVisible = true;
            if (depth >= 6) continue;

            for (u16 pid : m_Sectors[cur].portalIds)
            {
                if (pid >= m_Portals.size()) continue;
                const RsxPortal& P = m_Portals[pid];
                const int nxt = (int(P.sectorFront) == cur) ? int(P.sectorBack) : int(P.sectorFront);
                if (nxt < 0 || nxt >= int(m_Sectors.size()) || s_secVisited[nxt]) continue;
                const float pDist = camPos.distance_to(P.center);
                if (pDist - P.radius > g_ps3_draw_dist) continue;
                if (pDist > P.radius + 3.0f)
                {
                    u32 pMask = ViewBase.getMask();
                    if (ViewBase.testAABB(P.bbox.data(), pMask) == fcvNone) continue;
                }
                s_secVisited[nxt] = 1;
                s_secQueue.push_back({nxt, depth + 1});
            }
        }
        if (m_VisSectors.empty()) m_OutdoorVisible = true;
    }

    void Calculate() override
    {
        m_DynQueue.clear();
        m_HudQueue.clear();
        Fmatrix fullT = Device.mFullTransform;
        ViewBase.CreateFromMatrix(fullT, FRUSTUM_P_LRTB | FRUSTUM_P_FAR);

        const Fvector& camPos = Device.vCameraPosition;
        BuildVisibleSectors(camPos);

        if (!g_pGameLevel || !g_SpatialSpace) return;

        static xr_vector<ISpatial*> s_lstRenderables;
        s_lstRenderables.clear();
        g_SpatialSpace->q_frustum(s_lstRenderables, 0, STYPE_RENDERABLE, ViewBase);

        const float maxDynDist = std::min(g_ps3_draw_dist, g_ps3_dyn_dist);
        const bool indoorCull = (g_ps3_portals != 0) && !m_OutdoorVisible && !m_VisSectors.empty();
        for (ISpatial* sp : s_lstRenderables)
        {
            if (!sp) continue;
            const Fvector& P = sp->spatial.sphere.P;
            const float R = sp->spatial.sphere.R;
            const float dSq = camPos.distance_to_sqr(P);
            const float r = maxDynDist + R;
            if (dSq > r * r) continue;
            if (R < 0.30f && dSq > (35.f * 35.f)) continue;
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
                if (!inVisSec) continue;
            }
            if (IRenderable* rObj = sp->dcast_Renderable())
                rObj->renderable_Render(0u, rObj);
        }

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
        Fvector sunDirLocal{0.35f, 0.85f, 0.35f};
        float   sunR = 0.45f, sunG = 0.43f, sunB = 0.38f;
        float   ambR = 0.38f, ambG = 0.39f, ambB = 0.41f;
        float   hemiUpR = 0.14f, hemiUpG = 0.16f, hemiUpB = 0.18f;
        bool    hasPt = false;
        Fvector ptDirLocal{0.f, 1.f, 0.f};
        float   ptR = 0.f, ptG = 0.f, ptB = 0.f;
    };

    void BuildDynLightRig(DynLightRig& rig, const Fmatrix& xform, bool isHud, bool isOutdoor,
                          const Fvector& worldSunDir, const Fvector& sunCol,
                          const Fvector& ambCol, const Fvector& hemiCol,
                          const xr_vector<ActiveLight>& lights) const
    {
        const Fvector objPos = isHud ? Device.vCameraPosition : Fvector{xform.c.x, xform.c.y + 0.9f, xform.c.z};
        rig.sunDirLocal.set(
            worldSunDir.x * xform.i.x + worldSunDir.y * xform.i.y + worldSunDir.z * xform.i.z,
            worldSunDir.x * xform.j.x + worldSunDir.y * xform.j.y + worldSunDir.z * xform.j.z,
            worldSunDir.x * xform.k.x + worldSunDir.y * xform.k.y + worldSunDir.z * xform.k.z);
        if (rig.sunDirLocal.square_magnitude() > 1e-4f) rig.sunDirLocal.normalize();
        else rig.sunDirLocal.set(0.3f, 0.85f, 0.4f);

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

        rig.hasPt = false;
        rig.ptR = rig.ptG = rig.ptB = 0.f;
        float bestStr = 0.f;
        Fvector bestDirW{0.f, 1.f, 0.f};

        if (g_ps3_dyn_lights && !lights.empty())
        {
            for (const ActiveLight& L : lights)
            {
                Fvector d;
                d.sub(L.pos, objPos);
                const float d2 = d.square_magnitude();
                if (d2 * L.invRangeSq >= 1.f) continue;
                const float att = 1.f - std::sqrt(d2 * L.invRangeSq);
                const float att2 = att * att;
                const float lr = L.r * att2 * 0.85f;
                const float lg = L.g * att2 * 0.85f;
                const float lb = L.b * att2 * 0.85f;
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
                    if (d2 > 1e-4f) bestDirW.mul(d, 1.f / std::sqrt(d2));
                    else bestDirW.set(0.f, 1.f, 0.f);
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

    void DrawLocalVisual(CRsxVisual* V, CRsxKinematics* ownerK, const DynLightRig& rig, u32 flatTintRgba,
                         bool fastSkin, const RsxTexHandle*& curTex)
    {
        if (!V) return;
        CRsxDevice& dev = GetDevice();
        const RsxTexHandle* whiteTex = GetResourceManager().GetWhiteTexture();
        RsxMeshBlob* M = V->mesh.get();
        if (M && !M->skinVerts.empty() && !M->localIndices.empty())
        {
            EnsureMeshBlobGpu(M);
            static xr_vector<RsxVert> s_SkinScratch;
            const size_t nV = M->skinVerts.size();
            s_SkinScratch.resize(nV);

            const bool doSkin = g_ps3_skinning && ownerK && ownerK->m_BonesCalculated && !ownerK->boneInstances.empty();
            const size_t nB = doSkin ? ownerK->boneInstances.size() : 0;
            const bool doShade = (g_ps3_dyn_lights != 0);
            constexpr float kInv127 = 1.f / 127.f;

            if (doSkin && fastSkin)
            {
                const u32 objLitCol = doShade
                                          ? PackRSXRGBA(rig.ambR + rig.hemiUpR * 0.5f + rig.sunR * 0.42f + rig.ptR * 0.55f,
                                                        rig.ambG + rig.hemiUpG * 0.5f + rig.sunG * 0.42f + rig.ptG * 0.55f,
                                                        rig.ambB + rig.hemiUpB * 0.5f + rig.sunB * 0.42f + rig.ptB * 0.55f)
                                          : flatTintRgba;
                const CBoneInstance* bones = ownerK->boneInstances.data();
                for (size_t i = 0; i < nV; ++i)
                {
                    const RsxSkinVert& sv = M->skinVerts[i];
                    const u32 b0 = (sv.b[0] < nB) ? sv.b[0] : 0u;
                    Fvector dstP;
                    bones[b0].mRenderTransform.transform_tiny(dstP, Fvector{sv.x, sv.y, sv.z});
                    s_SkinScratch[i] = RsxVert{dstP.x, dstP.y, dstP.z, sv.u, sv.v, objLitCol};
                }
            }
            else if (doSkin)
            {
                const CBoneInstance* bones = ownerK->boneInstances.data();
                for (size_t i = 0; i < nV; ++i)
                {
                    const RsxSkinVert& sv = M->skinVerts[i];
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

                    u32 col = flatTintRgba;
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
                        col = PackRSXRGBA(lr, lg, lb);
                    }
                    s_SkinScratch[i] = RsxVert{dstP.x, dstP.y, dstP.z, sv.u, sv.v, col};
                }
            }
            else
            {
                for (size_t i = 0; i < nV; ++i)
                {
                    const RsxSkinVert& sv = M->skinVerts[i];
                    s_SkinScratch[i] = RsxVert{sv.x, sv.y, sv.z, sv.u, sv.v, flatTintRgba};
                }
            }

            const RsxTexHandle* tex = (V->texture && V->texture->GetHandle()) ? V->texture->GetHandle() : whiteTex;
            if (curTex != tex) { dev.BindTexture(0, tex); curTex = tex; }
            dev.DrawWorldScratch(s_SkinScratch.data(), u32(nV),
                                 M->ibo.valid() ? nullptr : M->localIndices.data(),
                                 u32(M->localIndices.size()),
                                 M->ibo.valid() ? M->ibo.offset : 0xFFFFFFFFu);
            ++m_LastDrawCalls;
            m_LastTris += u32(M->localIndices.size() / 3);
        }
        else if (M && !M->localVerts.empty() && !M->localIndices.empty())
        {
            EnsureMeshBlobGpu(M);
            const RsxTexHandle* tex = (V->texture && V->texture->GetHandle()) ? V->texture->GetHandle() : whiteTex;
            if (curTex != tex) { dev.BindTexture(0, tex); curTex = tex; }
            if (M->vbo.valid() && M->ibo.valid())
            {
                dev.DrawWorldIndexed(M->vbo.offset, sizeof(RsxVert), false, M->ibo.offset, u32(M->localIndices.size()));
            }
            else
            {
                dev.DrawWorldScratch(M->localVerts.data(), u32(M->localVerts.size()),
                                     M->ibo.valid() ? nullptr : M->localIndices.data(),
                                     u32(M->localIndices.size()),
                                     M->ibo.valid() ? M->ibo.offset : 0xFFFFFFFFu);
            }
            ++m_LastDrawCalls;
            m_LastTris += u32(M->localIndices.size() / 3);
        }

        for (size_t c = 0; c < V->children.size(); ++c)
        {
            if (ownerK && !ownerK->GetRFlag(u32(c))) continue;
            DrawLocalVisual(V->children[c], ownerK, rig, flatTintRgba, fastSkin, curTex);
        }
    }

    void DrawSkybox(const CEnvDescriptorMixer* env)
    {
        if (!g_ps3_skybox || !env || !g_pGamePersistent)
            return;
        CEnvironment& E = g_pGamePersistent->Environment();
        const char* skyName = (E.Current[0] && E.Current[0]->sky_texture_name.size())
                                  ? E.Current[0]->sky_texture_name.c_str()
                                  : ((E.Current[1] && E.Current[1]->sky_texture_name.size()) ? E.Current[1]->sky_texture_name.c_str() : nullptr);
        if (!skyName || !skyName[0]) return;
        CRsxSkyCube* cube = GetResourceManager().GetOrLoadSkyCube(skyName);
        if (!cube || !cube->valid) return;

        CRsxDevice& dev = GetDevice();
        const u32 skyCol = PackRSXRGBA(
            std::clamp(env->sky_color.x * 1.45f, 0.12f, 1.0f),
            std::clamp(env->sky_color.y * 1.45f, 0.12f, 1.0f),
            std::clamp(env->sky_color.z * 1.45f, 0.14f, 1.0f));

        Fmatrix skyView = Device.mView;
        skyView.c.set(0.f, 0.f, 0.f);
        Fmatrix skyRot;
        skyRot.rotateY(env->sky_rotation);
        Fmatrix skyMV;
        skyMV.mul_43(skyView, skyRot);

        WorldShaderParams sp{};
        sp.mvp.mul(Device.mProject, skyMV);
        sp.fogEnable = 0.0f;
        sp.useD3DZ = 1.0f;
        sp.lmEnable = 0.0f;
        sp.detailEnable = 0.0f;
        dev.SetWorldConstants(sp);

        dev.SetDepthState(false, false);
        dev.SetCullState(false, true);
        dev.SetAlphaTestState(false, 0);
        dev.SetBlendState(false, false);
        dev.BindTexture(1, GetResourceManager().GetWhiteTexture());

        constexpr float S = 20.0f;
        const RsxVert faces[6][4] = {
            {{ S,  S,  S, 0.f, 0.f, skyCol}, { S,  S, -S, 1.f, 0.f, skyCol}, { S, -S, -S, 1.f, 1.f, skyCol}, { S, -S,  S, 0.f, 1.f, skyCol}},
            {{-S,  S, -S, 0.f, 0.f, skyCol}, {-S,  S,  S, 1.f, 0.f, skyCol}, {-S, -S,  S, 1.f, 1.f, skyCol}, {-S, -S, -S, 0.f, 1.f, skyCol}},
            {{-S,  S, -S, 0.f, 0.f, skyCol}, { S,  S, -S, 1.f, 0.f, skyCol}, { S,  S,  S, 1.f, 1.f, skyCol}, {-S,  S,  S, 0.f, 1.f, skyCol}},
            {{-S, -S,  S, 0.f, 0.f, skyCol}, { S, -S,  S, 1.f, 0.f, skyCol}, { S, -S, -S, 1.f, 1.f, skyCol}, {-S, -S, -S, 0.f, 1.f, skyCol}},
            {{-S,  S,  S, 0.f, 0.f, skyCol}, { S,  S,  S, 1.f, 0.f, skyCol}, { S, -S,  S, 1.f, 1.f, skyCol}, {-S, -S,  S, 0.f, 1.f, skyCol}},
            {{ S,  S, -S, 0.f, 0.f, skyCol}, {-S,  S, -S, 1.f, 0.f, skyCol}, {-S, -S, -S, 1.f, 1.f, skyCol}, { S, -S, -S, 0.f, 1.f, skyCol}},
        };
        static const u16 quadIdx[6] = {0, 1, 2, 0, 2, 3};

        for (int f = 0; f < 6; ++f)
        {
            if (!cube->faces[f].valid) continue;
            dev.BindTexture(0, &cube->faces[f]);
            dev.DrawWorldScratch(faces[f], 4, quadIdx, 6);
            ++m_LastDrawCalls;
            m_LastTris += 2;
        }
    }

    void Render() override
    {
        if (!EnsureInitialized())
            return;
        GetResourceManager().FlushPendingUploads();

        CRsxDevice& dev = GetDevice();
        const u32 w = Device.dwWidth ? Device.dwWidth : dev.GetWidth();
        const u32 h = Device.dwHeight ? Device.dwHeight : dev.GetHeight();

        float fogR = 0.38f, fogG = 0.43f, fogB = 0.48f;
        Fvector worldSunDir{0.35f, 0.85f, 0.35f};
        Fvector sunCol{0.65f, 0.60f, 0.52f};
        Fvector ambCol{0.25f, 0.26f, 0.28f};
        Fvector hemiCol{0.55f, 0.58f, 0.62f};
        u32 dynTintRgba = PackRSXBytes(232, 232, 232, 255);
        const CEnvDescriptorMixer* env = (g_pGameLevel && g_pGamePersistent) ? g_pGamePersistent->Environment().CurrentEnv : nullptr;
        if (env)
        {
            fogR = std::clamp(env->fog_color.x, 0.04f, 0.92f);
            fogG = std::clamp(env->fog_color.y, 0.04f, 0.92f);
            fogB = std::clamp(env->fog_color.z, 0.05f, 0.95f);

            worldSunDir.set(-env->sun_dir.x, -env->sun_dir.y, -env->sun_dir.z);
            if (worldSunDir.square_magnitude() > 1e-4f) worldSunDir.normalize();
            sunCol.set(env->sun_color.x, env->sun_color.y, env->sun_color.z);
            ambCol.set(env->ambient.x, env->ambient.y, env->ambient.z);
            hemiCol.set(env->hemi_color.x, env->hemi_color.y, env->hemi_color.z);

            const float r = std::clamp(hemiCol.x * 0.72f + ambCol.x * 0.55f + 0.35f, 0.48f, 1.0f);
            const float g = std::clamp(hemiCol.y * 0.72f + ambCol.y * 0.55f + 0.35f, 0.48f, 1.0f);
            const float b = std::clamp(hemiCol.z * 0.72f + ambCol.z * 0.55f + 0.35f, 0.48f, 1.0f);
            dynTintRgba = PackRSXRGBA(r, g, b);
        }

        dev.SetViewport(0, 0, u16(w), u16(h), 0.0f, 1.0f);
        dev.SetScissor(false, 0, 0, int(w), int(h));
        dev.BindWorldPipeline();

        m_LastDrawCalls = 0;
        m_LastTris = 0;
        ++m_DrawFrameTag;
        m_TreeQueue.clear();
        m_TransQueue.clear();

        // 0. Weather Skybox Pass
        if (env && m_OutdoorVisible && !m_StaticDrawList.empty())
            DrawSkybox(env);

        // World state setup
        dev.SetDepthState(true, true);
        dev.SetBlendState(false, false);
        dev.SetCullState(true, true); // X-Ray left-handed CW front faces
        dev.SetAlphaTestState(true, 128);

        const RsxTexHandle* whiteTex = GetResourceManager().GetWhiteTexture();
        CRsxTexture* terrainDetailTex = GetResourceManager().GetTerrainDetailTexture();
        const RsxTexHandle* terrainDetailHandle = terrainDetailTex ? terrainDetailTex->GetHandle() : nullptr;

        WorldShaderParams wp{};
        wp.mvp       = Device.mFullTransform;
        wp.fogStart  = g_ps3_fog_start;
        wp.fogEnd    = g_ps3_fog_end;
        wp.fogEnable = 1.0f;
        wp.useD3DZ   = 1.0f;
        wp.fogR      = fogR;
        wp.fogG      = fogG;
        wp.fogB      = fogB;
        wp.colorMul  = 1.0f;
        wp.lmEnable  = 0.0f;
        wp.detailEnable   = 0.0f;
        wp.detailScale    = 160.0f;
        wp.detailStrength = 0.72f;
        dev.SetWorldConstants(wp);

        const Fvector& camPos = Device.vCameraPosition;
        const RsxTexHandle* boundTex0 = nullptr;
        const RsxTexHandle* boundTex1 = nullptr;
        int curMode = 0; // 0=plain, 1=lightmap, 2=terrainDetail

        auto setTex1Mode = [&](int newMode, const RsxTexHandle* tex1) {
            const RsxTexHandle* effTex1 = (tex1 && tex1->valid) ? tex1 : whiteTex;
            if (boundTex1 != effTex1)
            {
                dev.BindTexture(1, effTex1);
                boundTex1 = effTex1;
            }
            if (curMode != newMode)
            {
                curMode = newMode;
                wp.lmEnable     = (newMode == 1) ? 1.0f : 0.0f;
                wp.detailEnable = (newMode == 2) ? 1.0f : 0.0f;
                dev.SetWorldConstants(wp);
            }
        };
        dev.BindTexture(1, whiteTex);
        boundTex1 = whiteTex;

        auto drawStaticList = [&](const xr_vector<CRsxVisual*>& list) {
            for (CRsxVisual* V : list)
            {
                if (!V || V->lastDrawFrame == m_DrawFrameTag) continue;
                V->lastDrawFrame = m_DrawFrameTag;

                const float distSq = camPos.distance_to_sqr(V->vis.sphere.P);
                const float cullR = g_ps3_draw_dist + V->vis.sphere.R;
                if (distSq > cullR * cullR) continue;
                u32 mask = ViewBase.getMask();
                if (ViewBase.testAABB(V->vis.box.data(), mask) == fcvNone) continue;

                if (V->levelVbIdx < 0 || V->levelVbIdx >= (int)m_LevelVBs.size()) continue;
                if (V->levelIbIdx < 0 || V->levelIbIdx >= (int)m_LevelIBs.size()) continue;
                const LevelVB& lvb = m_LevelVBs[V->levelVbIdx];
                const LevelIB& lib = m_LevelIBs[V->levelIbIdx];
                if (!lvb.vbo.valid() || !lib.ibo.valid()) continue;

                if (V->hasTreeXform)
                {
                    if (g_ps3_trees) m_TreeQueue.push_back(V);
                    continue;
                }
                if (V->alphaBlend || V->additive || V->water)
                {
                    m_TransQueue.push_back(V);
                    continue;
                }

                const RsxTexHandle* lmapH = (g_ps3_lightmaps && lvb.hasLmapUV && V->lightmap && V->lightmap->GetHandle())
                                                ? V->lightmap->GetHandle()
                                                : nullptr;
                if (lmapH)
                    setTex1Mode(1, lmapH);
                else if (V->isTerrain && terrainDetailHandle)
                    setTex1Mode(2, terrainDetailHandle);
                else
                    setTex1Mode(0, whiteTex);

                const RsxTexHandle* tex0 = (V->texture && V->texture->GetHandle()) ? V->texture->GetHandle() : whiteTex;
                if (boundTex0 != tex0)
                {
                    dev.BindTexture(0, tex0);
                    boundTex0 = tex0;
                }

                u32 drawIBase = V->iBase;
                u32 drawICount = V->iCount;
                if (distSq > (85.f * 85.f) && V->iCountLod2 > 0)      { drawIBase = V->iBaseLod2; drawICount = V->iCountLod2; }
                else if (distSq > (45.f * 45.f) && V->iCountLod1 > 0) { drawIBase = V->iBaseLod1; drawICount = V->iCountLod1; }

                const u32 stride = lvb.hasLmapUV ? sizeof(RsxLevelVert) : sizeof(RsxVert);
                const u32 vbOff = lvb.vbo.offset + V->vBase * stride;
                const u32 ibOff = lib.ibo.offset + drawIBase * sizeof(u16);
                dev.DrawWorldIndexed(vbOff, stride, lvb.hasLmapUV, ibOff, drawICount);
                ++m_LastDrawCalls;
                m_LastTris += drawICount / 3;
            }
        };

        m_LastVisSectors = 0;
        const int startSec = m_StartSector;
        if (g_ps3_portals && !m_Sectors.empty() && !m_VisSectors.empty())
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

        setTex1Mode(0, whiteTex);

        // 1b. Level Trees & Foliage Pass
        if (!m_TreeQueue.empty())
        {
            dev.SetCullState(false, true);
            dev.SetAlphaTestState(true, 102);
            for (CRsxVisual* V : m_TreeQueue)
            {
                const LevelVB& lvb = m_LevelVBs[V->levelVbIdx];
                const LevelIB& lib = m_LevelIBs[V->levelIbIdx];
                const RsxTexHandle* tex0 = (V->texture && V->texture->GetHandle()) ? V->texture->GetHandle() : whiteTex;
                if (boundTex0 != tex0) { dev.BindTexture(0, tex0); boundTex0 = tex0; }

                Fmatrix mv;
                mv.mul_43(Device.mView, V->treeXform);
                wp.mvp.mul(Device.mProject, mv);
                dev.SetWorldConstants(wp);

                const u32 stride = lvb.hasLmapUV ? sizeof(RsxLevelVert) : sizeof(RsxVert);
                dev.DrawWorldIndexed(lvb.vbo.offset + V->vBase * stride, stride, lvb.hasLmapUV,
                                     lib.ibo.offset + V->iBase * sizeof(u16), V->iCount);
                ++m_LastDrawCalls;
                m_LastTris += V->iCount / 3;
            }
            wp.mvp = Device.mFullTransform;
            dev.SetWorldConstants(wp);
            dev.SetCullState(true, true);
            dev.SetAlphaTestState(true, 115);
        }

        // 1c. Active Dynamic Lights Snapshot
        static xr_vector<ActiveLight> s_ActiveLights;
        s_ActiveLights.clear();
        if (g_ps3_dyn_lights)
        {
            std::lock_guard<std::mutex> lk(s_RsxLightsMx);
            const float maxLightDistSq = (g_ps3_draw_dist + 25.f) * (g_ps3_draw_dist + 25.f);
            for (const CRsxLight* L : s_RsxLights)
            {
                if (!L || !L->m_Active || L->m_Range < 0.25f) continue;
                if (L->m_Color.r + L->m_Color.g + L->m_Color.b < 0.05f) continue;
                if (camPos.distance_to_sqr(L->m_Pos) > maxLightDistSq) continue;
                s_ActiveLights.push_back(ActiveLight{L->m_Pos, 1.f / (L->m_Range * L->m_Range), L->m_Color.r, L->m_Color.g, L->m_Color.b});
                if (s_ActiveLights.size() >= 32) break;
            }
        }

        // 2. Dynamic Models Pass (NPCs, Sidorovich, mutants, props, doors)
        const bool isOutdoor = (startSec == m_OutdoorSector || startSec < 0);
        const u32 dynCount = (u32)m_DynQueue.size();
        for (const auto& item : m_DynQueue)
        {
            if (!item.visual) continue;
            const float dSq = camPos.distance_to_sqr(item.xform.c);
            const bool fastSkin = (dSq > (30.f * 30.f));
            CRsxKinematics* K = static_cast<CRsxKinematics*>(item.visual->dcast_PKinematics());
            if (K && g_ps3_skinning)
            {
                const bool farThrottle = (dSq > (55.f * 55.f)) && K->m_BonesCalculated &&
                                         (((m_DrawFrameTag + u32(uintptr_t(K) >> 4)) & 1u) != 0);
                if (!farThrottle)
                    K->CalculateBones(FALSE);
            }
            DynLightRig rig;
            BuildDynLightRig(rig, item.xform, false, isOutdoor, worldSunDir, sunCol, ambCol, hemiCol, s_ActiveLights);
            Fmatrix mv;
            mv.mul_43(Device.mView, item.xform);
            wp.mvp.mul(Device.mProject, mv);
            dev.SetWorldConstants(wp);
            DrawLocalVisual(item.visual, K, rig, dynTintRgba, fastSkin, boundTex0);
        }
        m_DynQueue.clear();

        // 2b. Transparent / Water / Glass / Glow Pass
        if (!m_TransQueue.empty())
        {
            dev.SetDepthState(true, false);
            dev.SetAlphaTestState(false, 0);
            dev.SetCullState(false, true);
            wp.mvp = Device.mFullTransform;
            dev.SetWorldConstants(wp);
            for (CRsxVisual* V : m_TransQueue)
            {
                const LevelVB& lvb = m_LevelVBs[V->levelVbIdx];
                const LevelIB& lib = m_LevelIBs[V->levelIbIdx];
                const RsxTexHandle* tex0 = (V->texture && V->texture->GetHandle()) ? V->texture->GetHandle() : whiteTex;
                if (boundTex0 != tex0) { dev.BindTexture(0, tex0); boundTex0 = tex0; }
                dev.SetBlendState(true, V->additive);
                const u32 stride = lvb.hasLmapUV ? sizeof(RsxLevelVert) : sizeof(RsxVert);
                dev.DrawWorldIndexed(lvb.vbo.offset + V->vBase * stride, stride, lvb.hasLmapUV,
                                     lib.ibo.offset + V->iBase * sizeof(u16), V->iCount);
                ++m_LastDrawCalls;
                m_LastTris += V->iCount / 3;
            }
            dev.SetBlendState(false, false);
            dev.SetDepthState(true, true);
            dev.SetCullState(true, true);
            dev.SetAlphaTestState(true, 115);
        }

        // 3. First-Person HUD Hands & Weapon Pass
        const u32 hudCount = (u32)m_HudQueue.size();
        if (hudCount > 0)
        {
            dev.Clear(false, true, 0.f, 0.f, 0.f);
            dev.SetViewport(0, 0, u16(w), u16(h), 0.0f, 0.05f);
            wp.fogEnable = 0.0f;
            for (const auto& item : m_HudQueue)
            {
                if (!item.visual) continue;
                CRsxKinematics* K = static_cast<CRsxKinematics*>(item.visual->dcast_PKinematics());
                if (K && g_ps3_skinning)
                    K->CalculateBones(FALSE);
                DynLightRig rig;
                BuildDynLightRig(rig, item.xform, true, isOutdoor, worldSunDir, sunCol, ambCol, hemiCol, s_ActiveLights);
                Fmatrix mv;
                mv.mul_43(Device.mView_hud, item.xform);
                wp.mvp.mul(Device.mProject_hud, mv);
                dev.SetWorldConstants(wp);
                DrawLocalVisual(item.visual, K, rig, PackRSXBytes(240, 240, 240, 255), false, boundTex0);
            }
            dev.SetViewport(0, 0, u16(w), u16(h), 0.0f, 1.0f);
        }
        m_HudQueue.clear();

        dev.SetAlphaTestState(false, 0);
        dev.SetCullState(false, true);

        if (!m_StaticDrawList.empty())
        {
            static u32 s_worldFrames = 0;
            ++s_worldFrames;
            if (s_worldFrames == 1 || s_worldFrames == 30 || s_worldFrames == 120 || s_worldFrames == 600)
            {
                fprintf(stderr, "[ogsr/ps3] WORLD 3D frame #%u: sec=%u/%u dyn=%u hud=%u DC=%u TRI=%u freeRAM=%uM freeVRAM=%uM cam=(%.1f,%.1f,%.1f)\n",
                        s_worldFrames, m_LastVisSectors, (u32)m_Sectors.size(), dynCount, hudCount, m_LastDrawCalls, m_LastTris,
                        u32(GetFreeSysRamBytes() >> 20), dev.GetFreeVramBytes() >> 20, camPos.x, camPos.y, camPos.z);
                fflush(stderr);
            }
        }
    }

    void AfterWorldRender() override {}
    void AfterUIRender() override {}
    void Screenshot(ScreenshotMode, LPCSTR) override {}
    void ScreenshotImpl(ScreenshotMode, LPCSTR) override {}

    void rmNear(CBackend&) override   { GetDevice().SetViewport(0, 0, u16(Device.dwWidth), u16(Device.dwHeight), 0.0f, 0.02f); }
    void rmFar(CBackend&) override    { GetDevice().SetViewport(0, 0, u16(Device.dwWidth), u16(Device.dwHeight), 0.99999f, 1.0f); }
    void rmNormal(CBackend&) override { GetDevice().SetViewport(0, 0, u16(Device.dwWidth), u16(Device.dwHeight), 0.0f, 1.0f); }

    u32 memory_usage() override
    {
        u32 bytes = 0, cnt = 0;
        GetResourceManager().GetMemoryUsage(bytes, cnt);
        return bytes;
    }

    u32 GetCacheStatPolys() override { return m_LastTris; }

    void Begin() override
    {
        if (!EnsureInitialized()) return;
        GetResourceManager().FlushPendingUploads();
        m_InFrame = true;
        const CEnvDescriptorMixer* env = (g_pGameLevel && g_pGamePersistent) ? g_pGamePersistent->Environment().CurrentEnv : nullptr;
        if (env)
            GetDevice().BeginFrame(std::clamp(env->fog_color.x, 0.04f, 0.92f),
                                   std::clamp(env->fog_color.y, 0.04f, 0.92f),
                                   std::clamp(env->fog_color.z, 0.05f, 0.95f));
        else
            GetDevice().BeginFrame(0.05f, 0.06f, 0.07f);
    }

    void Clear() override
    {
        if (!EnsureInitialized()) return;
        GetDevice().Clear(true, true, 0.05f, 0.06f, 0.07f);
    }

    void End() override
    {
        if (!m_InFrame || !IsInitialized()) return;

        if (g_ps3_fps_overlay)
        {
            static u32 s_LastTick = 0;
            static u32 s_Frames = 0;
            static float s_Fps = 0.f;
            static unsigned s_FreeRamMB = 0;
            static unsigned s_FreeVramMB = 0;
            static unsigned s_TexMB = 0;
            ++s_Frames;
            const u32 now = u32(xr_nx_ticks() / 1000ull);
            if (now - s_LastTick >= 500 || s_LastTick == 0)
            {
                if (s_LastTick != 0)
                    s_Fps = float(s_Frames) * 1000.f / float(std::max(1u, now - s_LastTick));
                s_Frames = 0;
                s_LastTick = now;
                s_FreeRamMB = unsigned(GetFreeSysRamBytes() >> 20);
                s_FreeVramMB = unsigned(GetDevice().GetFreeVramBytes() >> 20);
                u32 texBytes = 0, texCnt = 0;
                GetResourceManager().GetMemoryUsage(texBytes, texCnt);
                s_TexMB = unsigned(texBytes >> 20);
            }
            char hud[128];
            snprintf(hud, sizeof(hud), "PS3 RSX 720P FPS:%.0f DC:%u TRI:%uK RAM:%uM VRAM:%uM TEX:%uM",
                     s_Fps, m_LastDrawCalls, m_LastTris / 1000u,
                     s_FreeRamMB, s_FreeVramMB, s_TexMB);
            DrawOverlayText(470.f, 8.f, 1.45f, 0xFFAAFF66u, hud);
        }

        GetDevice().EndFrameAndFlip();
        static u32 s_SwapCount = 0;
        if (++s_SwapCount == 1 || s_SwapCount == 30)
        {
            u32 tBytes = 0, tCnt = 0;
            GetResourceManager().GetMemoryUsage(tBytes, tCnt);
            fprintf(stderr, "[ogsr/ps3] RSX flip #%u ok (textures=%u, %u KB, freeVRAM=%u MB)\n",
                    s_SwapCount, tCnt, tBytes >> 10, GetDevice().GetFreeVramBytes() >> 20);
            fflush(stderr);
        }
        m_InFrame = false;
    }

    void ClearTarget() override
    {
        if (!EnsureInitialized()) return;
        GetDevice().Clear(true, true, 0.f, 0.f, 0.f);
    }

    void SetCacheXform(Fmatrix& mView, Fmatrix& mProject) override { m_View = mView; m_Proj = mProject; }
    void SetCacheXformOld(Fmatrix&, Fmatrix&) override {}
    CBackend& get_imm_command_list() override { return g_RsxImmCmdList; }
    void OnCameraUpdated(bool) override {}
};

static CRenderRSX g_RsxRender;

class CRsxRenderDeviceRender final : public IRenderDeviceRender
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
        g_RsxRender.RegisterConsoleCommands();
        dwWidth  = GetDevice().GetWidth();
        dwHeight = GetDevice().GetHeight();
        fWidth_2  = float(dwWidth) * 0.5f;
        fHeight_2 = float(dwHeight) * 0.5f;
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
        RsxRender::GetResourceManager().GetMemoryUsage(m_base, c_base);
        m_lmaps = 0;
        c_lmaps = 0;
    }
    void ResourcesDumpMemoryUsage() override {}
    void ResourcesPrefetchCreateTexture(LPCSTR) override {}
    DeviceState GetDeviceState() override { return dsOK; }
    void OnAssetsChanged() override {}
    IResourceManager* GetResourceManager() const override { return &RsxRender::GetResourceManager(); }
};

IRenderDeviceRender* CreateRsxDeviceRender() { return xr_new<CRsxRenderDeviceRender>(); }
void                 DestroyRsxDeviceRender(IRenderDeviceRender* p) { xr_delete(p); }

} // namespace RsxRender

// luabind global allocator hook
namespace luabind
{
typedef void* memory_allocation_function_parameter;
typedef void*(__cdecl* memory_allocation_function_pointer)(memory_allocation_function_parameter, void const*, size_t);
extern memory_allocation_function_pointer allocator;
extern memory_allocation_function_parameter allocator_parameter;
} // namespace luabind

static void* __cdecl ps3_luabind_allocator(luabind::memory_allocation_function_parameter,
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
struct Ps3LuabindAllocatorInstaller
{
    Ps3LuabindAllocatorInstaller()
    {
        luabind::allocator = &ps3_luabind_allocator;
        luabind::allocator_parameter = nullptr;
    }
};
Ps3LuabindAllocatorInstaller g_Ps3LuabindAllocatorInstaller;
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

void AttachRender()
{
    luabind::allocator = &ps3_luabind_allocator;
    luabind::allocator_parameter = nullptr;
    if (!g_pMotionsContainer)
        g_pMotionsContainer = xr_new<motions_container>();
    ::Render        = &RsxRender::g_RsxRender;
    ::RenderFactory = &RsxRender::GetRenderFactory();
    ::UIRender      = &RsxRender::GetUIRender();
    ::DRender       = &RsxRender::GetDebugRender();
    ::DU            = &RsxRender::GetDrawUtils();
    vid_mode_token  = s_Ps3VidModes;
    Msg("* [RSX] PlayStation 3 Hardware Forward Renderer attached (author: Tsifrokayf)");
}
