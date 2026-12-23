#pragma once
// S.T.A.L.K.E.R. OGSR Engine — PlayStation 3 RSX Hardware Forward Renderer
// Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

#include "../../xrCore/xrCore.h"
#include "../../xrCore/xr_endian.h"
#include "../../xr_3da/stdafx.h"

#include <rsx/rsx.h>
#include <rsx/gcm_sys.h>
#include <sysutil/video.h>
#include <sysutil/sysutil.h>

namespace RsxRender
{

// Compact 24-byte vertex format for UI, skybox, flat statics & dynamic models:
// Position (12B) + UV (8B) + RGBA8 color/lighting (4B)
struct RsxVert
{
    float x, y, z;
    float u, v;
    u32   rgba; // Big-endian byte order [R, G, B, A] for RSX GCM_VERTEX_DATA_TYPE_U8
};

// 32-byte lightmapped static level vertex format (stored in GDDR3 VRAM):
// Position (12B) + Diffuse UV (8B) + Lightmap UV (8B) + RGBA8 baked vertex color/hemi (4B)
struct RsxLevelVert
{
    float x, y, z;
    float u, v;
    float lu, lv;
    u32   rgba;
};

struct RsxGpuBuffer
{
    void* ptr    = nullptr;
    u32   offset = 0;
    u32   size   = 0;
    bool  valid() const { return ptr != nullptr && size > 0; }
};

struct RsxTexHandle
{
    gcmTexture gcm{};
    void*      vramPtr  = nullptr;
    u32        width    = 0;
    u32        height   = 0;
    u32        memBytes = 0;
    u8         wrap     = GCM_TEXTURE_REPEAT;
    u8         minFilt  = GCM_TEXTURE_LINEAR;
    u8         magFilt  = GCM_TEXTURE_LINEAR;
    u8         maxAniso = GCM_TEXTURE_MAX_ANISO_4;
    u8         mipCount = 1;
    bool       valid    = false;
};

// PlayStation 3 graphics tuning variables (console commands r_ps3_*)
extern int   g_ps3_tex_max_dim;   // Max uploaded DDS mip dimension (128..2048; default 1024)
extern float g_ps3_draw_dist;     // World geometry draw distance in meters (default 180.0f)
extern float g_ps3_dyn_dist;      // Dynamic NPC/prop culling distance (default 85.0f)
extern float g_ps3_fog_start;     // Linear fog start distance (default 58.0f)
extern float g_ps3_fog_end;       // Linear fog end distance (default 180.0f)
extern int   g_ps3_fps_overlay;   // Compact FPS + free RAM + DC counter (default 1)
extern int   g_ps3_portals;       // Sector/portal occlusion culling (default 1)
extern int   g_ps3_skinning;      // Live skeletal animation & skinning (default 1)
extern int   g_ps3_lightmaps;     // Hardware TEXUNIT1 baked X-Ray lightmaps (default 1)
extern int   g_ps3_skybox;        // X-Ray weather DDS cubemap skybox (default 1)
extern int   g_ps3_trees;         // Level trees/foliage with OGF_TREEDEF2 xforms (default 1)
extern int   g_ps3_dyn_lights;    // Live sun + campfire/flashlight dynamic lighting (default 1)
extern int   g_ps3_aniso;         // Hardware anisotropic filtering (1..8; default 4)

// Convert X-Ray BGRA (D3DCOLOR 0xAARRGGBB) to RSX U8[4] vertex color (memory bytes [R,G,B,A])
inline u32 D3DColorToRSX(u32 d3d)
{
    const u32 a = (d3d >> 24) & 0xFFu;
    const u32 r = (d3d >> 16) & 0xFFu;
    const u32 g = (d3d >> 8)  & 0xFFu;
    const u32 b = (d3d)       & 0xFFu;
#if XR_BIG_ENDIAN
    return (r << 24) | (g << 16) | (b << 8) | a;
#else
    return (a << 24) | (b << 16) | (g << 8) | r;
#endif
}

// Pack 0..1 RGB (A=1) into RSX U8[4] vertex color (memory bytes [R,G,B,255])
inline u32 PackRSXRGBA(float r, float g, float b, float a = 1.0f)
{
    const u32 cr = u32(std::clamp(r, 0.f, 1.f) * 255.f);
    const u32 cg = u32(std::clamp(g, 0.f, 1.f) * 255.f);
    const u32 cb = u32(std::clamp(b, 0.f, 1.f) * 255.f);
    const u32 ca = u32(std::clamp(a, 0.f, 1.f) * 255.f);
#if XR_BIG_ENDIAN
    return (cr << 24) | (cg << 16) | (cb << 8) | ca;
#else
    return (ca << 24) | (cb << 16) | (cg << 8) | cr;
#endif
}

// Pack RGBA8 bytes [r,g,b,a] into RSX U8[4] vertex color
inline u32 PackRSXBytes(u8 r, u8 g, u8 b, u8 a = 255u)
{
#if XR_BIG_ENDIAN
    return (u32(r) << 24) | (u32(g) << 16) | (u32(b) << 8) | u32(a);
#else
    return (u32(a) << 24) | (u32(b) << 16) | (u32(g) << 8) | u32(r);
#endif
}

// Pack ARGB8888 clear color for rsxSetClearColor (0xAARRGGBB)
inline u32 PackClearARGB(float r, float g, float b, float a = 1.0f)
{
    const u32 cr = u32(std::clamp(r, 0.f, 1.f) * 255.f);
    const u32 cg = u32(std::clamp(g, 0.f, 1.f) * 255.f);
    const u32 cb = u32(std::clamp(b, 0.f, 1.f) * 255.f);
    const u32 ca = u32(std::clamp(a, 0.f, 1.f) * 255.f);
    return (ca << 24) | (cr << 16) | (cg << 8) | cb;
}

bool EnsureInitialized();
void Shutdown();
bool IsInitialized();
bool IsRenderThread();

} // namespace RsxRender
