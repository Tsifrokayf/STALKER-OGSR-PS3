#pragma once
// S.T.A.L.K.E.R. OGSR Engine — PlayStation Vita Forward Renderer (vitaGL / SGX543MP4+)
// Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

#include "../../xrCore/xrCore.h"
#include "../../xr_3da/stdafx.h"

#include <vitaGL.h>

namespace VitaGL
{

// Compact 24-byte vertex format for UI, skybox & dynamic models:
// Position (12B) + UV (8B) + RGBA8 color/lighting (4B)
struct VitaVert
{
    float x, y, z;
    float u, v;
    u32   abgr; // GL_UNSIGNED_BYTE RGBA order on little-endian ARMv7
};

// 32-byte static level vertex format (uploaded to GPU VBO and freed from CPU RAM):
// Position (12B) + Diffuse UV (8B) + Lightmap UV (8B) + RGBA8 baked vertex color/hemi (4B)
struct VitaLevelVert
{
    float x, y, z;
    float u, v;
    float lu, lv;
    u32   abgr;
};

// PS Vita graphics tuning variables (console commands r_vita_* — default tuned for 30+ FPS High Quality)
extern int   g_vita_tex_max_dim;   // Max uploaded DDS mip dimension (64/128/256/512/1024; default 512)
extern float g_vita_draw_dist;     // World geometry draw distance in meters (default 145.0f)
extern float g_vita_fog_start;     // Linear fog start distance (default 48.0f)
extern float g_vita_fog_end;       // Linear fog end distance (default 145.0f)
extern int   g_vita_fps_overlay;   // Draw compact FPS + free RAM counter (default 1)
extern int   g_vita_wireframe;     // Diagnostic wireframe toggle (default 0)
extern int   g_vita_lightmaps;     // Hardware multitexture X-Ray baked lightmaps (default 1)
extern int   g_vita_skybox;        // X-Ray weather DDS cubemap skybox (default 1)
extern int   g_vita_trees;         // Render level trees/foliage with OGF_TREEDEF2 xforms (default 1)
extern int   g_vita_dyn_lights;    // Live sun + campfire/flashlight dynamic lighting on models (default 1)
extern int   g_vita_aniso;         // Hardware anisotropic filtering level (1..4; default 4)

// Convert X-Ray BGRA (D3DCOLOR 0xAARRGGBB) to OpenGL RGBA bytes (0xAABBGGRR on LE)
inline u32 D3DColorToGL(u32 d3d)
{
    const u32 a = (d3d >> 24) & 0xFFu;
    const u32 r = (d3d >> 16) & 0xFFu;
    const u32 g = (d3d >> 8)  & 0xFFu;
    const u32 b = (d3d)       & 0xFFu;
    return (a << 24) | (b << 16) | (g << 8) | r;
}

bool EnsureInitialized();
void Shutdown();
bool IsInitialized();
bool IsGLThread();

} // namespace VitaGL
