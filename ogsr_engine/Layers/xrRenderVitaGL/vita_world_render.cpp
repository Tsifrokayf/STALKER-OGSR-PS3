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
#include "../../xrCDB/ISpatial.h"
#include "../../Include/xrRender/Kinematics.h"
#include "../../Include/xrRender/KinematicsAnimated.h"
#include "../../Include/xrRender/ParticleCustom.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <malloc.h>
#include <string>
#include <unordered_map>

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

// Potato graphics defaults tuned for PS Vita (SGX543MP4+, ~330 MB usable RAM + 128 MB CDRAM)
int   g_vita_tex_max_dim = 256;    // Skip top DDS mipmaps above 256px (cuts VRAM/RAM 16x!)
float g_vita_draw_dist   = 75.0f;  // Cull static world visuals beyond 75m
float g_vita_fog_start   = 32.0f;  // Hardware linear fog start
float g_vita_fog_end     = 75.0f;  // Hardware linear fog end
int   g_vita_fps_overlay = 1;      // Show compact FPS + Free RAM + DrawCalls counter
int   g_vita_wireframe   = 0;

static bool s_VglInited = false;

bool EnsureInitialized()
{
    if (s_VglInited)
        return true;

    // Initialize vitaGL with explicit pools via vglInitWithCustomSizes (bypasses sceAppMgrGetBudgetInfo
    // which is stubbed in Vita3K and gives deterministic memory budgets on real PS Vita hardware!):
    //   - 4 MB legacy/scratch pool for 2D UI/fonts/RmlUi
    //   - 12 MB LPDDR2 RAM pool for vitaGL buffers/shaders (leaves 304 MB LPDDR2 for X-Ray ALife/CDB!)
    //   - 96 MB dedicated CDRAM VRAM pool for textures & framebuffers (out of 128 MB CDRAM)
    vglUseCachedMem(GL_TRUE);
    const GLboolean ok = vglInitWithCustomSizes(
        4 * 1024 * 1024,
        960, 544,
        12 * 1024 * 1024,
        96 * 1024 * 1024,
        0, 0,
        SCE_GXM_MULTISAMPLE_NONE);
    fprintf(stderr, "[ogsr/vita] vglInitWithCustomSizes ok=%d (total RAM=%u MB, VRAM=%u MB)\n",
            (int)ok,
            (unsigned)(vglMemTotal(VGL_MEM_RAM) >> 20),
            (unsigned)(vglMemTotal(VGL_MEM_VRAM) >> 20));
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
        fprintf(stderr, "[ogsr/vita] vitaGL initialized (960x544, potato max_tex=%d, dist=%.0fm, freeSysRAM=%u MB, freeCDRAM=%u MB)\n",
                g_vita_tex_max_dim, g_vita_draw_dist, (unsigned)(freeRam >> 20), (unsigned)(freeCdram >> 20));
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
    xr_vector<VitaVert> verts;
    GLuint              vbo = 0;
};

struct LevelIB
{
    xr_vector<u16> indices;
    GLuint         ibo = 0;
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

    // Optional mesh data (either pointing into level VB/IB or owning local VB/IB)
    int                 levelVbIdx = -1;
    u32                 vBase = 0, vCount = 0;
    int                 levelIbIdx = -1;
    u32                 iBase = 0, iCount = 0;
    xr_vector<VitaVert> localVerts;
    xr_vector<u16>      localIndices;
    CVitaTexture*       texture = nullptr;
    bool                alphaBlend = false;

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

// Lightweight IKinematics + IKinematicsAnimated visual:
// Parses real OGF_S_BONE_NAMES + OGF_S_USERDATA + child geometry so game logic (hit bones, weapon slots,
// NPC/actor skeletons, animations) works safely while rendering child meshes in VitaGL!
class CVitaKinematics final : public CVitaVisual, public IKinematics, public IKinematicsAnimated
{
public:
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
    CPartition                    partitionsData{};
    shared_motions                emptyMotions{};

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

    void Bone_Calculate(CBoneData*, Fmatrix*) override {}
    void Bone_GetAnimPos(Fmatrix& pos, u16 id, u8, bool) override
    {
        if (id < boneInstances.size()) pos = boneInstances[id].mTransform;
        else pos.identity();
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
        matrices.resize(boneNames.size());
        for (auto& m : matrices) m.identity();
    }
    int LL_GetBoneGroups(xr_vector<xr_vector<u16>>& groups) override { groups.clear(); return 0; }

    u16  LL_GetBoneRoot() override { return rootBone; }
    void LL_SetBoneRoot(u16 id) override { rootBone = id; }
    BOOL LL_GetBoneVisible(u16 id) override { return id < boneNames.size() ? (visMask.is(id) ? TRUE : FALSE) : FALSE; }
    void LL_SetBoneVisible(u16 id, BOOL val, BOOL) override { if (id < 64) visMask.set(id, val != FALSE); }
    VisMask LL_GetBonesVisible() override { return visMask; }
    void LL_SetBonesVisible(VisMask mask) override { visMask = mask; }

    void CalculateBones(BOOL = FALSE) override
    {
        if (updateCb) updateCb(this);
    }
    void CalculateBones_Invalidate() override {}
    void Callback(UpdateCallback C, void* Param) override { updateCb = C; updateParam = Param; }
    void SetUpdateCallback(UpdateCallback p) override { updateCb = p; }
    void SetUpdateCallbackParam(void* p) override { updateParam = p; }
    UpdateCallback GetUpdateCallback() override { return updateCb; }
    void* GetUpdateCallbackParam() override { return updateParam; }

    // IKinematicsAnimated
    void OnCalculateBones() override {}
    std::pair<LPCSTR, LPCSTR> LL_MotionDefName_dbg(MotionID) override { return {"", ""}; }
    void LL_DumpBlends_dbg() override {}
    u32 LL_PartBlendsCount(u32) override { return 0; }
    CBlend* LL_PartBlend(u32, u32) override { return nullptr; }
    void LL_IterateBlends(IterateBlendsCallback&) override {}
    u16 LL_MotionsSlotCount() override { return 0; }
    const shared_motions& LL_MotionsSlot(u16) override { return emptyMotions; }
    CMotionDef* LL_GetMotionDef(MotionID) override { return nullptr; }
    CMotion* LL_GetRootMotion(MotionID) override { return nullptr; }
    CMotion* LL_GetMotion(MotionID, u16) override { return nullptr; }
    void LL_BuldBoneMatrixDequatize(const CBoneData*, u8, SKeyTable&) override {}
    void LL_BoneMatrixBuild(CBoneInstance&, const Fmatrix*, const SKeyTable&) override {}
    IBlendDestroyCallback* GetBlendDestroyCallback() override { return blendDestroyCb; }
    void SetBlendDestroyCallback(IBlendDestroyCallback* cb) override { blendDestroyCb = cb; }
    void SetUpdateTracksCalback(IUpdateTracksCallback* cb) override { updateTracksCb = cb; }
    IUpdateTracksCallback* GetUpdateTracksCalback() override { return updateTracksCb; }
    MotionID LL_MotionID(LPCSTR) override { return MotionID(); }
    u16 LL_PartID(LPCSTR) override { return 0; }
    CBlend* LL_PlayCycle(u16, MotionID, BOOL, float, float, float, BOOL, PlayCallback, LPVOID, u8) override { return nullptr; }
    CBlend* LL_PlayCycle(u16, MotionID, BOOL, PlayCallback, LPVOID, u8) override { return nullptr; }
    void LL_CloseCycle(u16, u8) override {}
    void LL_SetChannelFactor(u16, float) override {}
    void UpdateTracks() override {}
    void LL_UpdateTracks(float, bool, bool) override {}
    MotionID ID_Cycle(const shared_str&) override { return MotionID(); }
    MotionID ID_Cycle_Safe(const shared_str&) override { return MotionID(); }
    CBlend* PlayCycle(const shared_str&, BOOL, PlayCallback, LPVOID, u8) override { return nullptr; }
    CBlend* PlayCycle(MotionID, BOOL, PlayCallback, LPVOID, u8) override { return nullptr; }
    CBlend* PlayCycle(u16, MotionID, BOOL, PlayCallback, LPVOID, u8) override { return nullptr; }
    MotionID ID_FX(LPCSTR) override { return MotionID(); }
    MotionID ID_FX_Safe(LPCSTR) override { return MotionID(); }
    CBlend* PlayFX(LPCSTR, float) override { return nullptr; }
    CBlend* PlayFX(MotionID, float) override { return nullptr; }
    const CPartition& partitions() const override { return partitionsData; }
    float get_animation_length(MotionID) override { return 0.5f; }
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

class CVitaLight final : public IRender_Light
{
    LT      m_Type = POINT;
    bool    m_Active = false;
    bool    m_Shadow = false;
    bool    m_Vol = false;
    bool    m_Flare = false;
    bool    m_Hud = false;
    bool    m_Moveable = false;
    Fvector m_Pos{};
    Fvector m_Dir{};
    float   m_Range = 10.f;
    Fcolor  m_Color{1, 1, 1, 1};
public:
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
    void   set_cone(float) override {}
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

// Parse OGF_VERTICES chunk (standard FVF or 1L/2L/3L/4L skeletal vertices) into VitaVert
void DecodeOGFVertices(IReader* chunk, xr_vector<VitaVert>& out)
{
    if (!chunk || chunk->elapsed() < 8)
        return;
    const u32 vType = chunk->r_u32();
    const u32 vCount = chunk->r_u32();
    if (vCount == 0 || vCount > 65535)
        return;

    const u8* ptr = static_cast<const u8*>(chunk->pointer());
    const size_t avail = size_t(chunk->elapsed());
    out.resize(vCount);

    // Exact X-Ray OGF4 skeletal vertex layouts (from xr_3da/bone.h)
    if ((vType == OGF_VERTEXFORMAT_FVF_1L || vType == 1u) && avail >= size_t(vCount) * sizeof(vertBoned1W))
    {
        const auto* src = reinterpret_cast<const vertBoned1W*>(ptr);
        for (u32 i = 0; i < vCount; ++i)
            out[i] = VitaVert{src[i].P.x, src[i].P.y, src[i].P.z, src[i].u, src[i].v, 0xFFE8E8E8u};
        return;
    }
    if ((vType == OGF_VERTEXFORMAT_FVF_2L || vType == 2u) && avail >= size_t(vCount) * sizeof(vertBoned2W))
    {
        const auto* src = reinterpret_cast<const vertBoned2W*>(ptr);
        for (u32 i = 0; i < vCount; ++i)
            out[i] = VitaVert{src[i].P.x, src[i].P.y, src[i].P.z, src[i].u, src[i].v, 0xFFE8E8E8u};
        return;
    }
    if ((vType == OGF_VERTEXFORMAT_FVF_3L || vType == 3u) && avail >= size_t(vCount) * sizeof(vertBoned3W))
    {
        const auto* src = reinterpret_cast<const vertBoned3W*>(ptr);
        for (u32 i = 0; i < vCount; ++i)
            out[i] = VitaVert{src[i].P.x, src[i].P.y, src[i].P.z, src[i].u, src[i].v, 0xFFE8E8E8u};
        return;
    }
    if ((vType == OGF_VERTEXFORMAT_FVF_4L || vType == 4u) && avail >= size_t(vCount) * sizeof(vertBoned4W))
    {
        const auto* src = reinterpret_cast<const vertBoned4W*>(ptr);
        for (u32 i = 0; i < vCount; ++i)
            out[i] = VitaVert{src[i].P.x, src[i].P.y, src[i].P.z, src[i].u, src[i].v, 0xFFE8E8E8u};
        return;
    }

    // Generic static OGF_VERTICES fallback (pos(12) + norm(12) + uv(8)...)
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
    xr_vector<std::string>   m_LevelTextures;
    xr_vector<FSlideWindow>  m_LevelSWIs; // LOD0 slice per fsL_SWIS entry (cuts 5x progressive LOD overdraw!)
    xr_vector<LevelVB>       m_LevelVBs;
    xr_vector<LevelIB>       m_LevelIBs;
    xr_vector<CVitaVisual*>  m_LevelVisuals;
    xr_vector<CVitaVisual*>  m_StaticDrawList;
    xr_vector<DynDrawItem>   m_DynQueue;
    u32                      m_LastDrawCalls = 0;
    u32                      m_LastTris      = 0;
    Fmatrix                  m_View          = Fidentity;
    Fmatrix                  m_Proj          = Fidentity;
    bool                     m_InFrame       = false;

    void create() override
    {
        EnsureInitialized();
        vid_mode_token = s_VitaVidModes;
        RegisterConsoleCommands();
    }

    void destroy() override
    {
        level_Unload();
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
        CMD4(CCC_Float,   "r_vita_draw_dist",   &g_vita_draw_dist,   15.f, 250.f);
        CMD4(CCC_Float,   "r_vita_fog_start",   &g_vita_fog_start,   5.f,  150.f);
        CMD4(CCC_Float,   "r_vita_fog_end",     &g_vita_fog_end,     15.f, 250.f);
        CMD4(CCC_Integer, "r_vita_fps_overlay", &g_vita_fps_overlay, 0,    1);
        CMD4(CCC_Integer, "r_vita_wireframe",   &g_vita_wireframe,   0,    1);
    }

    void LoadLevelGeometry()
    {
        string_path geomFn{};
        if (!FS.exist(geomFn, "$level$", "level.geom"))
            return;

        IReader* G = FS.r_open(geomFn);
        if (!G)
            return;

        // 1. Decode fsL_VB into compact 24-byte VitaVert buffers + GPU VBOs
        if (IReader* vbChunk = G->open_chunk(fsL_VB))
        {
            const u32 count = vbChunk->r_u32();
            m_LevelVBs.resize(count);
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

                int posOff = -1, uvOff = -1, uvType = 0, colOff = -1, colType = 0;
                for (const auto& e : elems)
                {
                    if (e.Usage == kD3DUsage_Position && e.UsageIndex == 0) posOff = e.Offset;
                    else if (e.Usage == kD3DUsage_TexCoord && e.UsageIndex == 0) { uvOff = e.Offset; uvType = e.Type; }
                    else if ((e.Usage == kD3DUsage_Color || e.Usage == kD3DUsage_Normal) && colOff < 0) { colOff = e.Offset; colType = e.Type; }
                }

                const u8* raw = static_cast<const u8*>(vbChunk->pointer());
                vbChunk->advance(int(size_t(vCount) * stride));

                auto& dst = m_LevelVBs[i];
                dst.verts.resize(vCount);
                for (u32 v = 0; v < vCount; ++v)
                {
                    const u8* vp = raw + size_t(v) * stride;
                    float x = 0, y = 0, z = 0, u = 0, tv = 0;
                    u32 abgr = 0xFFD8D8D8u;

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
                            u  = float(su) / 1024.0f;
                            tv = float(sv) / 1024.0f;
                        }
                    }
                    if (colOff >= 0 && colType == kD3DType_D3DColor)
                    {
                        u32 d3dc = 0xFFFFFFFFu;
                        memcpy(&d3dc, vp + colOff, 4);
                        // Extract baked hemi / sun brightness from X-Ray vertex color
                        const u32 hemi = (d3dc >> 24) & 0xFFu;
                        const u32 lum = std::clamp(80u + (hemi * 175u) / 255u, 64u, 255u);
                        abgr = 0xFF000000u | (lum << 16) | (lum << 8) | lum;
                    }
                    dst.verts[v] = VitaVert{x, y, z, u, tv, abgr};
                }

                if (EnsureInitialized() && !dst.verts.empty())
                {
                    glGenBuffers(1, &dst.vbo);
                    glBindBuffer(GL_ARRAY_BUFFER, dst.vbo);
                    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(dst.verts.size() * sizeof(VitaVert)), dst.verts.data(), GL_STATIC_DRAW);
                    glBindBuffer(GL_ARRAY_BUFFER, 0);
                    // Free CPU copy immediately to save PS Vita LPDDR2 RAM!
                    xr_vector<VitaVert>().swap(dst.verts);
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
                    glGenBuffers(1, &m_LevelIBs[i].ibo);
                    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_LevelIBs[i].ibo);
                    glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(size_t(iCount) * sizeof(u16)), raw, GL_STATIC_DRAW);
                    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
                }
            }
            ibChunk->close();
        }

        FS.r_close(G);
        Msg("* [VitaGL] level.geom loaded: %u VBs, %u IBs uploaded to GPU", (u32)m_LevelVBs.size(), (u32)m_LevelIBs.size());
    }

    CVitaVisual* ParseVisualFromReader(IReader* data, LPCSTR name, bool isLevelVisual)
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

        // Shader / Texture binding
        if (hdr.shader_id < m_LevelTextures.size() && !m_LevelTextures[hdr.shader_id].empty())
        {
            V->texture = GetResourceManager().GetOrLoad(m_LevelTextures[hdr.shader_id].c_str());
        }
        if (IReader* texC = data->open_chunk(OGF_TEXTURE))
        {
            string_path texName{}, shName{};
            texC->r_stringZ(texName, sizeof(texName));
            if (!texC->eof()) texC->r_stringZ(shName, sizeof(shName));
            texC->close();
            if (texName[0])
                V->texture = GetResourceManager().GetOrLoad(texName);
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

            // Progressive static meshes concatenate all LOD levels in the IB: slice to a single LOD!
            if (IReader* swc = data->open_chunk(OGF_SWICONTAINER))
            {
                const u32 swiId = swc->r_u32();
                swc->close();
                if (swiId < m_LevelSWIs.size() && m_LevelSWIs[swiId].num_tris > 0)
                {
                    V->iBase += m_LevelSWIs[swiId].offset;
                    V->iCount = u32(m_LevelSWIs[swiId].num_tris) * 3u;
                }
            }
            else if (IReader* swd = data->open_chunk(OGF_SWIDATA))
            {
                if (swd->elapsed() >= 20)
                {
                    swd->advance(16); // reserved[4]
                    const u32 swCnt = swd->r_u32();
                    if (swCnt > 0 && swd->elapsed() >= int(sizeof(FSlideWindow)))
                    {
                        FSlideWindow sw{};
                        swd->r(&sw, sizeof(sw));
                        if (sw.num_tris > 0)
                        {
                            V->iBase += sw.offset;
                            V->iCount = u32(sw.num_tris) * 3u;
                        }
                    }
                }
                swd->close();
            }
        }
        else
        {
            if (IReader* vc = data->open_chunk(OGF_VERTICES))
            {
                DecodeOGFVertices(vc, V->localVerts);
                vc->close();
            }
            if (IReader* ic = data->open_chunk(OGF_INDICES))
            {
                const u32 cnt = ic->r_u32();
                if (cnt > 0 && ic->elapsed() >= int(cnt * 2))
                {
                    V->localIndices.resize(cnt);
                    ic->r(V->localIndices.data(), int(cnt * 2));
                }
                ic->close();
            }
            // Slice progressive dynamic meshes to LOD0 so we don't draw 6 LODs stacked together
            if (!V->localIndices.empty())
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
                            if (ic > 0 && sw.offset + ic <= V->localIndices.size())
                            {
                                xr_vector<u16> sliced(V->localIndices.begin() + sw.offset,
                                                      V->localIndices.begin() + sw.offset + ic);
                                V->localIndices.swap(sliced);
                            }
                        }
                    }
                    swd->close();
                }
            }
        }

        // Child visuals
        if (IReader* ch = data->open_chunk(OGF_CHILDREN))
        {
            u32 idx = 0;
            while (IReader* sub = ch->open_chunk(idx++))
            {
                V->children.push_back(ParseVisualFromReader(sub, name, isLevelVisual));
                sub->close();
            }
            ch->close();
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
                if (!K->boneData.empty() && K->rootBone < K->boneData.size())
                {
                    K->boneData[K->rootBone]->CalculateM2B(Fidentity);
                    for (size_t i = 0; i < K->boneData.size() && i < K->boneInstances.size(); ++i)
                        K->boneInstances[i].mTransform.invert(K->boneData[i]->m2b_transform);
                }
            }

            K->EnsureAtLeastOneBone();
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

        // 1. Parse fsL_SHADERS ("shader/texture1,texture2")
        if (IReader* sh = fs->open_chunk(fsL_SHADERS))
        {
            const u32 count = sh->r_u32();
            m_LevelTextures.resize(count);
            for (u32 i = 0; i < count && !sh->eof(); ++i)
            {
                string512 line{};
                sh->r_stringZ(line, sizeof(line));
                if (const char* slash = strchr(line, '/'))
                {
                    std::string tex = slash + 1;
                    if (size_t comma = tex.find(','); comma != std::string::npos)
                        tex.resize(comma);
                    m_LevelTextures[i] = tex;
                }
            }
            sh->close();
        }

        // 1b. Parse fsL_SWIS (sliding window LOD ranges so progressive meshes draw 1 LOD instead of all 6!)
        m_LevelSWIs.clear();
        if (IReader* swis = fs->open_chunk(fsL_SWIS))
        {
            const u32 itemCount = swis->r_u32();
            m_LevelSWIs.resize(itemCount);
            for (u32 c = 0; c < itemCount && !swis->eof(); ++c)
            {
                swis->advance(16); // reserved[4]
                const u32 swCnt = swis->r_u32();
                FSlideWindow best{};
                for (u32 k = 0; k < swCnt && swis->elapsed() >= int(sizeof(FSlideWindow)); ++k)
                {
                    FSlideWindow tmp{};
                    swis->r(&tmp, sizeof(tmp));
                    // Pick LOD0 (or LOD1 on very dense meshes >1200 tris for Vita SGX speed)
                    if (k == 0 || (k == 1 && best.num_tris > 1200 && tmp.num_tris >= 200))
                        best = tmp;
                }
                m_LevelSWIs[c] = best;
            }
            swis->close();
        }

        // 2. Load level.geom (VBs & IBs straight into Vita GPU memory)
        LoadLevelGeometry();

        // 3. Parse fsL_VISUALS
        if (IReader* vis = fs->open_chunk(fsL_VISUALS))
        {
            u32 idx = 0;
            while (IReader* sub = vis->open_chunk(idx))
            {
                CVitaVisual* V = ParseVisualFromReader(sub, "level_visual", true);
                m_LevelVisuals.push_back(V);
                // Collect drawable static leaf meshes (skip trees/LODs on ultra-potato if desired)
                if (V->levelVbIdx >= 0 && V->levelIbIdx >= 0 && V->iCount > 0)
                    m_StaticDrawList.push_back(V);
                sub->close();
                ++idx;
            }
            vis->close();
        }

        Msg("* [VitaGL] level_Load complete: %u visuals (%u static leaf draws), %u shader slots",
            (u32)m_LevelVisuals.size(), (u32)m_StaticDrawList.size(), (u32)m_LevelTextures.size());
    }

    void level_Unload() override
    {
        m_DynQueue.clear();
        m_StaticDrawList.clear();
        for (CVitaVisual* V : m_LevelVisuals)
            xr_delete(V);
        m_LevelVisuals.clear();
        m_LevelTextures.clear();
        m_LevelSWIs.clear();

        if (IsInitialized())
        {
            for (auto& vb : m_LevelVBs)
                if (vb.vbo) glDeleteBuffers(1, &vb.vbo);
            for (auto& ib : m_LevelIBs)
                if (ib.ibo) glDeleteBuffers(1, &ib.ibo);
        }
        m_LevelVBs.clear();
        m_LevelIBs.clear();
    }

    HRESULT shader_compile(LPCSTR, DWORD const*, UINT, LPCSTR, LPCSTR, DWORD, void*&) override { return E_NOTIMPL; }
    LPCSTR getShaderPath() override { return "r1\\"; }
    IRenderVisual* getVisual(int id) override { return (id >= 0 && id < (int)m_LevelVisuals.size()) ? m_LevelVisuals[id] : nullptr; }
    u32 getVisualCount() override { return (u32)m_LevelVisuals.size(); }
    IRender_Target* getTarget() override { return &m_Target; }

    void add_Visual(u32 /*context_id*/, IRenderable* /*root*/, IRenderVisual* V, Fmatrix& m) override
    {
        if (!V) return;
        m_DynQueue.push_back(DynDrawItem{static_cast<CVitaVisual*>(V), m, hud_loading});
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

        CVitaVisual* V = ParseVisualFromReader(R, name, false);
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

    void Calculate() override
    {
        m_DynQueue.clear();
        Fmatrix fullT = Device.mFullTransform;
        ViewBase.CreateFromMatrix(fullT, FRUSTUM_P_LRTB | FRUSTUM_P_FAR);

        // Collect visible dynamic objects (Sidorovich, stalkers, mutants, doors, weapons, props)
        if (!g_pGameLevel || !g_SpatialSpace)
            return;

        static xr_vector<ISpatial*> s_lstRenderables;
        s_lstRenderables.clear();
        g_SpatialSpace->q_frustum(s_lstRenderables, 0, STYPE_RENDERABLE, ViewBase);

        const Fvector& camPos = Device.vCameraPosition;
        const float maxDistSq = g_vita_draw_dist * g_vita_draw_dist;
        for (ISpatial* sp : s_lstRenderables)
        {
            if (!sp) continue;
            const float dSq = camPos.distance_to_sqr(sp->spatial.sphere.P);
            const float r = g_vita_draw_dist + sp->spatial.sphere.R;
            if (dSq > r * r)
                continue;
            if (IRenderable* rObj = sp->dcast_Renderable())
                rObj->renderable_Render(0u, rObj);
        }
        (void)maxDistSq;
    }

    void DrawLocalVisual(CVitaVisual* V)
    {
        if (!V) return;
        if (!V->localVerts.empty() && !V->localIndices.empty())
        {
            const GLuint texId = (V->texture && V->texture->GetGLId()) ? V->texture->GetGLId() : GetResourceManager().GetWhiteTexture();
            glBindTexture(GL_TEXTURE_2D, texId);
            glVertexPointer(3, GL_FLOAT, sizeof(VitaVert), &V->localVerts[0].x);
            glTexCoordPointer(2, GL_FLOAT, sizeof(VitaVert), &V->localVerts[0].u);
            glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(VitaVert), &V->localVerts[0].abgr);
            glDrawElements(GL_TRIANGLES, (GLsizei)V->localIndices.size(), GL_UNSIGNED_SHORT, V->localIndices.data());
            ++m_LastDrawCalls;
            m_LastTris += (u32)(V->localIndices.size() / 3);
        }
        for (CVitaVisual* child : V->children)
            DrawLocalVisual(child);
    }

    void Render() override
    {
        if (!EnsureInitialized())
            return;

        const u32 w = Device.dwWidth ? Device.dwWidth : 960;
        const u32 h = Device.dwHeight ? Device.dwHeight : 544;

        glViewport(0, 0, (GLsizei)w, (GLsizei)h);
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
        glEnable(GL_CULL_FACE);
        glFrontFace(GL_CW); // X-Ray uses left-handed CW front faces
        glCullFace(GL_BACK);
        glEnable(GL_TEXTURE_2D);
        glEnable(GL_ALPHA_TEST);
        glAlphaFunc(GL_GREATER, 0.45f); // Crisp alpha cutouts for wire fences, bunker grates & foliage
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);

        // Convert X-Ray Direct3D clip-space Z [0..1] to OpenGL [-1..1]
        Fmatrix projGL = Device.mProject;
        projGL._13 = projGL._13 * 2.0f - projGL._14;
        projGL._23 = projGL._23 * 2.0f - projGL._24;
        projGL._33 = projGL._33 * 2.0f - projGL._34;
        projGL._43 = projGL._43 * 2.0f - projGL._44;

        glMatrixMode(GL_PROJECTION);
        glLoadMatrixf(&projGL.m[0][0]);
        glMatrixMode(GL_MODELVIEW);
        glLoadMatrixf(&Device.mView.m[0][0]);

        // Hardware linear fog hides our short potato draw distance smoothly on Vita
        glEnable(GL_FOG);
        glFogi(GL_FOG_MODE, GL_LINEAR);
        glFogf(GL_FOG_START, g_vita_fog_start);
        glFogf(GL_FOG_END, g_vita_fog_end);
        const GLfloat fogColor[4] = {0.38f, 0.43f, 0.48f, 1.0f};
        glFogfv(GL_FOG_COLOR, fogColor);

        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        glEnableClientState(GL_COLOR_ARRAY);

        m_LastDrawCalls = 0;
        m_LastTris = 0;

        // 1. Static Level Geometry Pass (distance + frustum culled!)
        const Fvector& camPos = Device.vCameraPosition;
        const float maxDistSq = g_vita_draw_dist * g_vita_draw_dist;
        int boundVb = -1;
        u32 boundVBase = u32(-1);
        int boundIb = -1;
        GLuint boundTex = 0;

        for (CVitaVisual* V : m_StaticDrawList)
        {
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

            if (boundVb != V->levelVbIdx || boundVBase != V->vBase)
            {
                if (boundVb != V->levelVbIdx)
                {
                    glBindBuffer(GL_ARRAY_BUFFER, vbo);
                    boundVb = V->levelVbIdx;
                }
                const uintptr_t baseOff = uintptr_t(V->vBase) * sizeof(VitaVert);
                glVertexPointer(3, GL_FLOAT, sizeof(VitaVert), (const void*)(baseOff + offsetof(VitaVert, x)));
                glTexCoordPointer(2, GL_FLOAT, sizeof(VitaVert), (const void*)(baseOff + offsetof(VitaVert, u)));
                glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(VitaVert), (const void*)(baseOff + offsetof(VitaVert, abgr)));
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

            glDrawElements(GL_TRIANGLES, (GLsizei)V->iCount, GL_UNSIGNED_SHORT, (const void*)(uintptr_t)(V->iBase * sizeof(u16)));
            ++m_LastDrawCalls;
            m_LastTris += V->iCount / 3;
            (void)maxDistSq;
        }

        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

        // 2. Dynamic Models Pass (NPCs, props, weapons)
        const u32 dynCount = (u32)m_DynQueue.size();
        for (const auto& item : m_DynQueue)
        {
            if (!item.visual) continue;
            if (item.hudMode) glDepthRange(0.0, 0.05);
            Fmatrix mv;
            mv.mul_43(Device.mView, item.xform);
            glLoadMatrixf(&mv.m[0][0]);
            DrawLocalVisual(item.visual);
            if (item.hudMode) glDepthRange(0.0, 1.0);
        }
        m_DynQueue.clear();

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
            if (s_worldFrames == 1 || s_worldFrames == 30 || s_worldFrames == 120)
            {
                fprintf(stderr, "[ogsr/vita] WORLD 3D frame #%u: staticList=%u dyn=%u DC=%u TRI=%u cam=(%.1f,%.1f,%.1f) glErr=0x%X\n",
                        s_worldFrames, (u32)m_StaticDrawList.size(), dynCount, m_LastDrawCalls, m_LastTris,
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
        m_InFrame = true;
        glClearColor(0.05f, 0.06f, 0.07f, 1.0f);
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
            ++s_Frames;
            const u32 now = (u32)(xr_nx_ticks() / 1000ull);
            if (now - s_LastTick >= 500)
            {
                s_Fps = float(s_Frames) * 1000.f / float(std::max(1u, now - s_LastTick));
                s_Frames = 0;
                s_LastTick = now;
            }
            uint64_t tot = 0, freeRam = 0, freeCdram = 0;
            xr_vita_get_mem_info(&tot, &freeRam, &freeCdram);
            const struct mallinfo mi = mallinfo();
            const unsigned freeHeapMB = (unsigned)((size_t(mi.fordblks) + size_t(freeRam)) >> 20);
            u32 texBytes = 0, texCnt = 0;
            GetResourceManager().GetMemoryUsage(texBytes, texCnt);
            char hud[128];
            snprintf(hud, sizeof(hud), "VITA FPS:%.0f DC:%u TRI:%uK FREE:%uM TEX:%uM",
                     s_Fps, m_LastDrawCalls, m_LastTris / 1000u,
                     freeHeapMB, (unsigned)(texBytes >> 20));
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
    ::Render        = &VitaGL::g_VitaRender;
    ::RenderFactory = &VitaGL::GetRenderFactory();
    ::UIRender      = &VitaGL::GetUIRender();
    ::DRender       = &VitaGL::GetDebugRender();
    ::DU            = &VitaGL::GetDrawUtils();
    vid_mode_token  = s_VitaVidModes;
    Msg("* [VitaGL] PlayStation Vita Forward Renderer attached (author: Tsifrokayf)");
}
