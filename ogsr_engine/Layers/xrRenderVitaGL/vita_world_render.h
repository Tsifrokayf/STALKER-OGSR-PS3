#pragma once
// PS Vita vitaGL Forward World Renderer, OGF/Level Loader & CRenderVitaGL
// Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

#include "vita_gl_common.h"
#include "vita_texture.h"

#include "../../xr_3da/Render.h"
#include "../../Include/xrRender/RenderDeviceRender.h"
#include "../../Include/xrRender/RenderVisual.h"

namespace VitaGL
{

IRenderDeviceRender* CreateVitaDeviceRender();
void                 DestroyVitaDeviceRender(IRenderDeviceRender* p);

} // namespace VitaGL
