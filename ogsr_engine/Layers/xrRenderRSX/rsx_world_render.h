#pragma once
// PlayStation 3 RSX Forward World Renderer, OGF/Level Loader & CRenderRSX
// Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

#include "rsx_common.h"
#include "rsx_device.h"
#include "rsx_texture.h"

#include "../../xr_3da/Render.h"
#include "../../Include/xrRender/RenderDeviceRender.h"
#include "../../Include/xrRender/RenderVisual.h"

namespace RsxRender
{

IRenderDeviceRender* CreateRsxDeviceRender();
void                 DestroyRsxDeviceRender(IRenderDeviceRender* p);

} // namespace RsxRender
