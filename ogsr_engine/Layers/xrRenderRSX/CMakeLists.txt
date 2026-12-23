# PlayStation 3 RSX hardware forward renderer (PSL1GHT / NV47 RSX + S3TC DXT1/3/5)
# Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

add_library(xrRenderRSX STATIC
    rsx_device.cpp
    rsx_texture.cpp
    rsx_ui_render.cpp
    rsx_world_render.cpp
)

target_include_directories(xrRenderRSX PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_include_directories(xrRenderRSX PRIVATE
    ${OGSR_ENGINE_DIR}/xr_3da
    ${OGSR_ENGINE_DIR}/Include
    ${OGSR_ENGINE_DIR}/Layers/xrRender
)

target_compile_definitions(xrRenderRSX PUBLIC
    XRRENDER_STATIC
    XR_RENDER_RSX
)
target_compile_definitions(xrRenderRSX PRIVATE
    NDEBUG
)

target_link_libraries(xrRenderRSX PUBLIC
    xrCore
    xrCDB
    xrParticles
    Luabind
    rsx
    gcm_sys
    sysutil
    sysmodule
    io
)
